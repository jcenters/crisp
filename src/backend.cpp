#include "backend.h"

#include "portalfilepicker.h"

#include <QClipboard>
#include <QDir>
#include <QEventLoopLocker>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMetaObject>
#include <QPointer>

#include <algorithm>
#include <thread>

Backend::Backend(FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_picker(picker ? picker : new PortalFilePicker(this)),
      m_tools(AudioCleaner::detectTools()),
      m_settings(AudioCleaner::defaultsForPreset(AudioCleaner::Preset::EnhanceVoice)) {
    connect(m_picker, &FilePicker::openSelected, this, [this](const QUrl &url) {
        openFile(url.toLocalFile());
    });
    connect(m_picker, &FilePicker::exportSelected, this, [this](const QUrl &url) {
        exportToPath(url.toLocalFile());
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &msg) {
        setError(msg);
    });

    m_reprocessTimer.setSingleShot(true);
    m_reprocessTimer.setInterval(350);
    connect(&m_reprocessTimer, &QTimer::timeout, this, &Backend::startCleanJob);

    m_copiedTimer.setSingleShot(true);
    m_copiedTimer.setInterval(2000);
    connect(&m_copiedTimer, &QTimer::timeout, this, [this] {
        m_copiedCommand = false;
        emit copiedCommandChanged();
    });
}

Backend::~Backend() {
    m_reprocessTimer.stop();
    if (m_activeCancel)
        m_activeCancel->store(true);
}

QString Backend::toLocalPath(const QString &pathOrUrl) {
    const QString trimmed = pathOrUrl.trimmed();
    if (trimmed.isEmpty())
        return {};
    if (trimmed.startsWith(QStringLiteral("file://")))
        return QUrl(trimmed).toLocalFile();
    return QFileInfo(trimmed).absoluteFilePath();
}

QVariantList Backend::toVariantList(const QVector<float> &peaks) {
    QVariantList out;
    out.reserve(peaks.size());
    for (float p : peaks)
        out.append(double(p));
    return out;
}

void Backend::setError(const QString &message) {
    m_errorText = message;
    emit messageChanged();
}

void Backend::clearError() {
    if (!m_errorText.isEmpty()) {
        m_errorText.clear();
        emit messageChanged();
    }
}

void Backend::refreshTools() {
    const AudioCleaner::ToolStatus updated = AudioCleaner::detectTools();
    const bool wasDeepFilter = m_tools.hasDeepFilter();
    m_tools = updated;
    emit toolsChanged();

    // If deep-filter was just installed while a file is loaded without a preview,
    // kick off cleanup automatically.
    if (!wasDeepFilter && m_tools.hasDeepFilter() && hasFile() && !m_hasPreview && !m_processing) {
        clearError();
        startCleanJob();
    }
}

void Backend::copyInstallCommand() {
    if (QClipboard *clipboard = QGuiApplication::clipboard())
        clipboard->setText(QStringLiteral("omarchy pkg add deepfilternet-cli"));
    m_copiedCommand = true;
    emit copiedCommandChanged();
    m_copiedTimer.start();
}

void Backend::openFileDialog() {
    clearError();
    m_picker->openMedia();
}

void Backend::openFile(const QString &pathOrUrl) {
    const QString path = toLocalPath(pathOrUrl);
    if (path.isEmpty())
        return;

    m_reprocessTimer.stop();
    if (m_activeCancel)
        m_activeCancel->store(true);

    m_errorText.clear();
    m_exportedPath.clear();
    m_exportedFileName.clear();
    emit messageChanged();

    const int gen = ++m_fileGeneration;
    ++m_cleanGeneration;

    m_processing = true;
    m_progress = 0.04;
    m_stage = QStringLiteral("probing");
    emit stateChanged();

    QPointer<Backend> self(this);
    std::thread([self, path, gen] {
        const AudioCleaner::MediaInfo info = AudioCleaner::probeMedia(path);
        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, path, gen, info] {
            if (!self || gen != self->m_fileGeneration)
                return;

            if (!info.valid) {
                self->m_processing = false;
                self->m_progress = 0.0;
                self->m_stage.clear();
                emit self->stateChanged();
                self->setError(info.error);
                return;
            }
            if (!info.hasAudio) {
                self->m_processing = false;
                self->m_progress = 0.0;
                self->m_stage.clear();
                emit self->stateChanged();
                self->setError(QStringLiteral("This file has no audio track."));
                return;
            }

            self->m_filePath = path;
            self->m_fileName = QFileInfo(path).fileName();
            self->m_mediaInfo = info;
            self->m_audioOnlyExport = !info.hasVideo;
            self->m_hasPreview = false;
            self->m_originalAudioUrl.clear();
            self->m_cleanedAudioUrl.clear();
            self->m_cleanedWavPath.clear();
            self->m_originalPeaks.clear();
            self->m_cleanedPeaks.clear();
            self->m_loudness = {};
            self->m_workDir = std::make_unique<QTemporaryDir>();

            emit self->fileChanged();
            emit self->settingsChanged();
            emit self->previewChanged();

            self->startCleanJob();
        }, Qt::QueuedConnection);
    }).detach();
}

void Backend::selectPreset(int presetIndex) {
    const int clamped = std::clamp(presetIndex, 0, 3);
    m_settings = AudioCleaner::defaultsForPreset(static_cast<AudioCleaner::Preset>(clamped));
    emit settingsChanged();
    scheduleReprocess();
}

void Backend::setStrength(int value) {
    const int clamped = std::clamp(value, 0, 100);
    if (m_settings.strength == clamped)
        return;
    m_settings.strength = clamped;
    emit settingsChanged();
    scheduleReprocess();
}

void Backend::setVoicePolish(bool enabled) {
    if (m_settings.voicePolish == enabled)
        return;
    m_settings.voicePolish = enabled;
    emit settingsChanged();
    scheduleReprocess();
}

void Backend::setNormalizeLoudness(bool enabled) {
    if (m_settings.normalizeLoudness == enabled)
        return;
    m_settings.normalizeLoudness = enabled;
    emit settingsChanged();
    scheduleReprocess();
}

void Backend::setAudioOnlyExport(bool enabled) {
    if (m_audioOnlyExport == enabled)
        return;
    m_audioOnlyExport = enabled;
    emit settingsChanged();
}

void Backend::toggleListenMode() {
    setListenCleaned(!m_listenCleaned);
}

void Backend::setListenCleaned(bool cleaned) {
    if (m_listenCleaned == cleaned)
        return;
    m_listenCleaned = cleaned;
    emit listenCleanedChanged();
}

void Backend::scheduleReprocess() {
    if (!hasFile())
        return;
    m_exportedPath.clear();
    m_exportedFileName.clear();
    emit messageChanged();
    m_reprocessTimer.start();
}

void Backend::reprocessNow() {
    if (!hasFile())
        return;
    m_reprocessTimer.stop();
    startCleanJob();
}

void Backend::cancelWork() {
    m_reprocessTimer.stop();
    if (m_activeCancel)
        m_activeCancel->store(true);
}

void Backend::startCleanJob() {
    if (!hasFile() || !m_workDir || !m_workDir->isValid())
        return;

    m_tools = AudioCleaner::detectTools();
    emit toolsChanged();

    if (m_activeCancel)
        m_activeCancel->store(true);

    auto cancel = std::make_shared<std::atomic<bool>>(false);
    m_activeCancel = cancel;

    const int gen = ++m_cleanGeneration;
    const QString inputPath = m_filePath;
    const QString runDir = QDir(m_workDir->path()).filePath(QStringLiteral("run_%1").arg(gen));
    const AudioCleaner::Settings settings = m_settings;

    m_errorText.clear();
    emit messageChanged();

    m_processing = true;
    m_progress = 0.05;
    m_stage = QStringLiteral("extracting");
    emit stateChanged();

    QPointer<Backend> self(this);
    std::thread([self, inputPath, runDir, settings, gen, cancel] {
        const AudioCleaner::CleanResult result = AudioCleaner::cleanAudioToWorkDir(
            inputPath, runDir, settings,
            [self, gen](double frac, const QString &stage) {
                QMetaObject::invokeMethod(QCoreApplication::instance(), [self, gen, frac, stage] {
                    if (!self || gen != self->m_cleanGeneration)
                        return;
                    self->m_progress = frac;
                    self->m_stage = stage;
                    emit self->stateChanged();
                }, Qt::QueuedConnection);
            },
            cancel.get());

        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, gen, result, cancel] {
            if (!self || gen != self->m_cleanGeneration)
                return;

            self->m_processing = false;
            self->m_stage.clear();
            self->m_progress = result.ok ? 1.0 : 0.0;
            emit self->stateChanged();

            if (cancel->load())
                return;

            if (!result.ok) {
                self->setError(result.error);
                return;
            }

            self->m_originalAudioUrl = QUrl::fromLocalFile(result.originalWav);
            self->m_cleanedAudioUrl = QUrl::fromLocalFile(result.cleanedWav);
            self->m_cleanedWavPath = result.cleanedWav;
            self->m_originalPeaks = toVariantList(result.originalPeaks);
            self->m_cleanedPeaks = toVariantList(result.cleanedPeaks);
            self->m_loudness = result.loudness;
            self->m_hasPreview = true;
            emit self->previewChanged();
        }, Qt::QueuedConnection);
    }).detach();
}

void Backend::exportFileDialog() {
    if (!hasFile() || !m_hasPreview || m_processing || m_exporting)
        return;

    clearError();
    const bool videoOut = m_mediaInfo.hasVideo && !m_audioOnlyExport;
    const QString suggested = AudioCleaner::suggestOutputPath(m_filePath, !videoOut);
    m_picker->exportMedia(QUrl::fromLocalFile(suggested), videoOut);
}

void Backend::exportToPath(const QString &pathOrUrl) {
    const QString destPath = toLocalPath(pathOrUrl);
    if (destPath.isEmpty() || !m_hasPreview || m_cleanedWavPath.isEmpty() || m_exporting)
        return;

    m_errorText.clear();
    m_exportedPath.clear();
    m_exportedFileName.clear();
    emit messageChanged();

    m_exporting = true;
    m_stage = QStringLiteral("exporting");
    emit stateChanged();

    const QString inputPath = m_filePath;
    const AudioCleaner::MediaInfo info = m_mediaInfo;
    const QString cleanedWav = m_cleanedWavPath;
    const bool audioOnly = m_audioOnlyExport;

    // Hold a QEventLoopLocker so closing the window mid-export still lets
    // the file finish writing cleanly instead of cutting off ffmpeg.
    auto locker = std::make_shared<QEventLoopLocker>();
    QPointer<Backend> self(this);

    std::thread([self, inputPath, info, cleanedWav, destPath, audioOnly, locker] {
        QString err;
        const bool ok = AudioCleaner::exportCleaned(inputPath, info, cleanedWav, destPath, audioOnly, &err);

        QMetaObject::invokeMethod(QCoreApplication::instance(), [self, ok, destPath, err, locker] {
            if (!self)
                return;
            self->m_exporting = false;
            self->m_stage.clear();
            emit self->stateChanged();

            if (!ok) {
                self->setError(err);
                return;
            }
            self->m_exportedPath = destPath;
            self->m_exportedFileName = QFileInfo(destPath).fileName();
            emit self->messageChanged();
        }, Qt::QueuedConnection);
    }).detach();
}
