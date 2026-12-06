#pragma once

#include <atomic>
#include <memory>

#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include "audiocleaner.h"

class FilePicker;

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool hasFile READ hasFile NOTIFY fileChanged)
    Q_PROPERTY(QString filePath READ filePath NOTIFY fileChanged)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(bool hasVideo READ hasVideo NOTIFY fileChanged)
    Q_PROPERTY(double durationSec READ durationSec NOTIFY fileChanged)
    Q_PROPERTY(int sampleRate READ sampleRate NOTIFY fileChanged)
    Q_PROPERTY(int channels READ channels NOTIFY fileChanged)
    Q_PROPERTY(QString audioCodec READ audioCodec NOTIFY fileChanged)

    Q_PROPERTY(int preset READ preset NOTIFY settingsChanged)
    Q_PROPERTY(int strength READ strength NOTIFY settingsChanged)
    Q_PROPERTY(bool voicePolish READ voicePolish NOTIFY settingsChanged)
    Q_PROPERTY(bool normalizeLoudness READ normalizeLoudness NOTIFY settingsChanged)
    Q_PROPERTY(bool audioOnlyExport READ audioOnlyExport NOTIFY settingsChanged)

    Q_PROPERTY(bool listenCleaned READ listenCleaned NOTIFY listenCleanedChanged)

    Q_PROPERTY(bool processing READ processing NOTIFY stateChanged)
    Q_PROPERTY(bool exporting READ exporting NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY stateChanged)
    Q_PROPERTY(QString stage READ stage NOTIFY stateChanged)
    Q_PROPERTY(bool hasPreview READ hasPreview NOTIFY previewChanged)
    Q_PROPERTY(QUrl originalAudioUrl READ originalAudioUrl NOTIFY previewChanged)
    Q_PROPERTY(QUrl cleanedAudioUrl READ cleanedAudioUrl NOTIFY previewChanged)
    Q_PROPERTY(QVariantList originalPeaks READ originalPeaks NOTIFY previewChanged)
    Q_PROPERTY(QVariantList cleanedPeaks READ cleanedPeaks NOTIFY previewChanged)
    Q_PROPERTY(bool hasLoudnessStats READ hasLoudnessStats NOTIFY previewChanged)
    Q_PROPERTY(double inputLufs READ inputLufs NOTIFY previewChanged)
    Q_PROPERTY(double outputLufs READ outputLufs NOTIFY previewChanged)

    Q_PROPERTY(bool ffmpegAvailable READ ffmpegAvailable NOTIFY toolsChanged)
    Q_PROPERTY(bool deepFilterAvailable READ deepFilterAvailable NOTIFY toolsChanged)
    Q_PROPERTY(bool copiedCommand READ copiedCommand NOTIFY copiedCommandChanged)

    Q_PROPERTY(QString errorText READ errorText NOTIFY messageChanged)
    Q_PROPERTY(QString exportedPath READ exportedPath NOTIFY messageChanged)
    Q_PROPERTY(QString exportedFileName READ exportedFileName NOTIFY messageChanged)

public:
    explicit Backend(FilePicker *picker = nullptr, QObject *parent = nullptr);
    ~Backend() override;

    bool hasFile() const { return !m_filePath.isEmpty(); }
    QString filePath() const { return m_filePath; }
    QString fileName() const { return m_fileName; }
    bool hasVideo() const { return m_mediaInfo.hasVideo; }
    double durationSec() const { return m_mediaInfo.durationSec; }
    int sampleRate() const { return m_mediaInfo.sampleRate; }
    int channels() const { return m_mediaInfo.channels; }
    QString audioCodec() const { return m_mediaInfo.audioCodec; }

    int preset() const { return int(m_settings.preset); }
    int strength() const { return m_settings.strength; }
    bool voicePolish() const { return m_settings.voicePolish; }
    bool normalizeLoudness() const { return m_settings.normalizeLoudness; }
    bool audioOnlyExport() const { return m_audioOnlyExport; }

    bool listenCleaned() const { return m_listenCleaned; }

    bool processing() const { return m_processing; }
    bool exporting() const { return m_exporting; }
    double progress() const { return m_progress; }
    QString stage() const { return m_stage; }
    bool hasPreview() const { return m_hasPreview; }
    QUrl originalAudioUrl() const { return m_originalAudioUrl; }
    QUrl cleanedAudioUrl() const { return m_cleanedAudioUrl; }
    QVariantList originalPeaks() const { return m_originalPeaks; }
    QVariantList cleanedPeaks() const { return m_cleanedPeaks; }
    bool hasLoudnessStats() const { return m_loudness.valid; }
    double inputLufs() const { return m_loudness.inputI; }
    double outputLufs() const { return m_loudness.outputI; }

    bool ffmpegAvailable() const { return m_tools.hasFfmpeg() && m_tools.hasFfprobe(); }
    bool deepFilterAvailable() const { return m_tools.hasDeepFilter(); }
    bool copiedCommand() const { return m_copiedCommand; }

    QString errorText() const { return m_errorText; }
    QString exportedPath() const { return m_exportedPath; }
    QString exportedFileName() const { return m_exportedFileName; }

    Q_INVOKABLE void openFileDialog();
    Q_INVOKABLE void openFile(const QString &pathOrUrl);
    Q_INVOKABLE void selectPreset(int presetIndex);
    Q_INVOKABLE void setStrength(int value);
    Q_INVOKABLE void setVoicePolish(bool enabled);
    Q_INVOKABLE void setNormalizeLoudness(bool enabled);
    Q_INVOKABLE void setAudioOnlyExport(bool enabled);
    Q_INVOKABLE void toggleListenMode();
    Q_INVOKABLE void setListenCleaned(bool cleaned);
    Q_INVOKABLE void reprocessNow();
    Q_INVOKABLE void cancelWork();
    Q_INVOKABLE void exportFileDialog();
    Q_INVOKABLE void exportToPath(const QString &pathOrUrl);
    Q_INVOKABLE void refreshTools();
    Q_INVOKABLE void copyInstallCommand();
    Q_INVOKABLE void clearError();

signals:
    void fileChanged();
    void settingsChanged();
    void listenCleanedChanged();
    void stateChanged();
    void previewChanged();
    void toolsChanged();
    void copiedCommandChanged();
    void messageChanged();

private:
    static QString toLocalPath(const QString &pathOrUrl);
    static QVariantList toVariantList(const QVector<float> &peaks);
    void scheduleReprocess();
    void startCleanJob();
    void setError(const QString &message);

    FilePicker *m_picker = nullptr;
    AudioCleaner::ToolStatus m_tools;
    AudioCleaner::Settings m_settings;
    AudioCleaner::MediaInfo m_mediaInfo;
    AudioCleaner::LoudnessStats m_loudness;

    QString m_filePath;
    QString m_fileName;
    bool m_audioOnlyExport = false;
    bool m_listenCleaned = true;

    bool m_processing = false;
    bool m_exporting = false;
    double m_progress = 0.0;
    QString m_stage;
    bool m_hasPreview = false;

    std::unique_ptr<QTemporaryDir> m_workDir;
    QUrl m_originalAudioUrl;
    QUrl m_cleanedAudioUrl;
    QString m_cleanedWavPath;
    QVariantList m_originalPeaks;
    QVariantList m_cleanedPeaks;

    QString m_errorText;
    QString m_exportedPath;
    QString m_exportedFileName;
    bool m_copiedCommand = false;

    int m_fileGeneration = 0;
    int m_cleanGeneration = 0;
    std::shared_ptr<std::atomic<bool>> m_activeCancel;

    QTimer m_reprocessTimer;
    QTimer m_copiedTimer;
};
