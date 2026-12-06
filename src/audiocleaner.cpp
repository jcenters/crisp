#include "audiocleaner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRandomGenerator>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sys/stat.h>

namespace AudioCleaner {
namespace {

QString findTool(const char *envVar, const QString &name) {
    if (const QString overridePath = qEnvironmentVariable(envVar); !overridePath.isEmpty()) {
        const QFileInfo info(overridePath);
        if (info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
        // Explicit override set to a non-existent path disables fallback so
        // tests can simulate a missing dependency cleanly.
        return {};
    }
    if (const QString found = QStandardPaths::findExecutable(name); !found.isEmpty())
        return found;
    const QString localBin = QDir::homePath() + "/.local/bin/" + name;
    const QFileInfo localInfo(localBin);
    if (localInfo.isFile() && localInfo.isExecutable())
        return localInfo.absoluteFilePath();
    return {};
}

struct ProcessResult {
    bool started = false;
    bool canceled = false;
    int exitCode = -1;
    QByteArray stdoutData;
    QByteArray stderrData;
    QString errorString;
};

ProcessResult runProcess(const QString &program,
                         const QStringList &arguments,
                         const std::atomic<bool> *cancelFlag = nullptr) {
    ProcessResult result;
    if (cancelFlag && cancelFlag->load()) {
        result.canceled = true;
        return result;
    }

    QProcess process;
    process.start(program, arguments);
    if (!process.waitForStarted(10000)) {
        result.errorString = process.errorString();
        return result;
    }
    result.started = true;

    while (process.state() != QProcess::NotRunning) {
        if (cancelFlag && cancelFlag->load()) {
            process.terminate();
            if (!process.waitForFinished(500)) {
                process.kill();
                process.waitForFinished(500);
            }
            result.canceled = true;
            return result;
        }
        process.waitForFinished(50);
    }

    result.stdoutData = process.readAllStandardOutput();
    result.stderrData = process.readAllStandardError();
    result.exitCode = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    return result;
}

QString firstUsefulErrorLine(const QByteArray &stderrData) {
    const QString text = QString::fromUtf8(stderrData).trimmed();
    const QStringList lines = text.split('\n', Qt::SkipEmptyParts);
    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        const QString line = it->trimmed();
        if (!line.isEmpty())
            return line;
    }
    return {};
}

bool atomicMoveIntoPlace(const QString &tempPath, const QString &destPath, QString *errorOut) {
    // Preserve permissions of an existing target file, or apply standard umask
    // permissions (0666 & ~umask) for a new file rather than leaving temp perms.
    struct stat st {};
    if (::stat(QFile::encodeName(destPath).constData(), &st) == 0) {
        ::chmod(QFile::encodeName(tempPath).constData(), st.st_mode & 07777);
    } else {
        const mode_t currentUmask = ::umask(0);
        ::umask(currentUmask);
        ::chmod(QFile::encodeName(tempPath).constData(), 0666 & ~currentUmask);
    }

    if (::rename(QFile::encodeName(tempPath).constData(), QFile::encodeName(destPath).constData()) == 0)
        return true;

    if (errorOut)
        *errorOut = QStringLiteral("Could not move exported file into place: %1").arg(destPath);
    QFile::remove(tempPath);
    return false;
}

} // namespace

QString presetId(Preset preset) {
    switch (preset) {
    case Preset::EnhanceVoice:
        return QStringLiteral("enhance");
    case Preset::Broadcast:
        return QStringLiteral("broadcast");
    case Preset::CleanNatural:
        return QStringLiteral("natural");
    case Preset::DenoiseOnly:
        return QStringLiteral("denoise");
    }
    return QStringLiteral("enhance");
}

bool parsePreset(const QString &name, Preset *out) {
    const QString lowered = name.trimmed().toLower();
    if (lowered == QStringLiteral("enhance") || lowered == QStringLiteral("enhance-voice")
        || lowered == QStringLiteral("voice")) {
        if (out)
            *out = Preset::EnhanceVoice;
        return true;
    }
    if (lowered == QStringLiteral("broadcast") || lowered == QStringLiteral("podcast")) {
        if (out)
            *out = Preset::Broadcast;
        return true;
    }
    if (lowered == QStringLiteral("natural") || lowered == QStringLiteral("clean")
        || lowered == QStringLiteral("clean-natural")) {
        if (out)
            *out = Preset::CleanNatural;
        return true;
    }
    if (lowered == QStringLiteral("denoise") || lowered == QStringLiteral("denoise-only")) {
        if (out)
            *out = Preset::DenoiseOnly;
        return true;
    }
    return false;
}

Settings defaultsForPreset(Preset preset) {
    Settings s;
    s.preset = preset;
    switch (preset) {
    case Preset::EnhanceVoice:
        s.strength = 75;
        s.voicePolish = true;
        s.normalizeLoudness = true;
        break;
    case Preset::Broadcast:
        s.strength = 85;
        s.voicePolish = true;
        s.normalizeLoudness = true;
        break;
    case Preset::CleanNatural:
        s.strength = 60;
        s.voicePolish = false;
        s.normalizeLoudness = true;
        break;
    case Preset::DenoiseOnly:
        s.strength = 75;
        s.voicePolish = false;
        s.normalizeLoudness = false;
        break;
    }
    return s;
}

ToolStatus detectTools() {
    ToolStatus status;
    status.ffmpegPath = findTool("CRISP_FFMPEG", QStringLiteral("ffmpeg"));
    status.ffprobePath = findTool("CRISP_FFPROBE", QStringLiteral("ffprobe"));
    status.deepFilterPath = findTool("CRISP_DEEP_FILTER", QStringLiteral("deep-filter"));
    return status;
}

double attenuationLimitDb(int strength) {
    const int clamped = std::clamp(strength, 0, 100);
    if (clamped == 0)
        return 0.0;
    // Perceptual curve: 1..40 -> 6..22 dB (gentle), 41..75 -> 22..50 dB (balanced),
    // 76..100 -> 50..100 dB (maximum suppression).
    if (clamped <= 40)
        return 6.0 + (clamped - 1) * (16.0 / 39.0);
    if (clamped <= 75)
        return 22.0 + (clamped - 40) * (28.0 / 35.0);
    return 50.0 + (clamped - 75) * (50.0 / 25.0);
}

bool usePostFilter(const Settings &settings, double *betaOut) {
    const int strength = std::clamp(settings.strength, 0, 100);
    const int threshold = settings.preset == Preset::Broadcast ? 50 : 60;
    if (strength < threshold)
        return false;
    if (betaOut) {
        const double t = double(strength - threshold) / double(100 - threshold);
        const double minBeta = settings.preset == Preset::Broadcast ? 0.02 : 0.015;
        const double maxBeta = settings.preset == Preset::Broadcast ? 0.045 : 0.035;
        *betaOut = minBeta + t * (maxBeta - minBeta);
    }
    return true;
}

QString buildPolishFilter(const Settings &settings) {
    QStringList filters;

    if (!settings.voicePolish) {
        if (settings.preset == Preset::CleanNatural)
            filters << QStringLiteral("highpass=f=60:poles=2");
        return filters.join(',');
    }

    // Scale EQ gain subtly with strength (keeping at least 55% of preset polish
    // so enabling Voice Polish always delivers clear studio character).
    const double scale = 0.55 + 0.45 * (std::clamp(settings.strength, 0, 100) / 100.0);

    if (settings.preset == Preset::Broadcast) {
        const double warmth = 2.4 * scale;
        const double mudCut = -2.4 * scale;
        const double presence = 2.8 * scale;
        const double air = 1.6 * scale;
        filters << QStringLiteral("highpass=f=75:poles=2")
                << QStringLiteral("adeclick")
                << QStringLiteral("equalizer=f=130:t=q:w=1.0:g=%1").arg(warmth, 0, 'f', 2)
                << QStringLiteral("equalizer=f=260:t=q:w=1.2:g=%1").arg(mudCut, 0, 'f', 2)
                << QStringLiteral("equalizer=f=3000:t=q:w=1.1:g=%1").arg(presence, 0, 'f', 2)
                << QStringLiteral("highshelf=f=9500:g=%1").arg(air, 0, 'f', 2)
                << QStringLiteral("deesser=i=0.35:m=0.5:f=0.5:s=o")
                << QStringLiteral("acompressor=threshold=-22dB:ratio=4:attack=5:release=100:makeup=3");
    } else {
        // Enhance Voice (and when voicePolish is manually toggled on for other presets)
        const double warmth = 1.5 * scale;
        const double mudCut = -2.0 * scale;
        const double presence = 2.4 * scale;
        const double air = 1.4 * scale;
        filters << QStringLiteral("highpass=f=80:poles=2")
                << QStringLiteral("adeclick")
                << QStringLiteral("equalizer=f=140:t=q:w=1.0:g=%1").arg(warmth, 0, 'f', 2)
                << QStringLiteral("equalizer=f=280:t=q:w=1.2:g=%1").arg(mudCut, 0, 'f', 2)
                << QStringLiteral("equalizer=f=3200:t=q:w=1.1:g=%1").arg(presence, 0, 'f', 2)
                << QStringLiteral("highshelf=f=9500:g=%1").arg(air, 0, 'f', 2)
                << QStringLiteral("deesser=i=0.25:m=0.5:f=0.5:s=o")
                << QStringLiteral("acompressor=threshold=-20dB:ratio=3:attack=8:release=120:makeup=2");
    }

    return filters.join(',');
}

void loudnessTargets(Preset preset, double *targetI, double *targetTp, double *targetLra) {
    if (preset == Preset::Broadcast) {
        if (targetI)
            *targetI = -14.0;
        if (targetTp)
            *targetTp = -1.5;
        if (targetLra)
            *targetLra = 9.0;
    } else if (preset == Preset::CleanNatural) {
        if (targetI)
            *targetI = -16.0;
        if (targetTp)
            *targetTp = -1.5;
        if (targetLra)
            *targetLra = 13.0;
    } else {
        if (targetI)
            *targetI = -16.0;
        if (targetTp)
            *targetTp = -1.5;
        if (targetLra)
            *targetLra = 11.0;
    }
}

LoudnessStats parseLoudnormJson(const QString &ffmpegStderr) {
    LoudnessStats stats;
    const qsizetype end = ffmpegStderr.lastIndexOf('}');
    if (end < 0)
        return stats;
    const qsizetype start = ffmpegStderr.lastIndexOf('{', end);
    if (start < 0)
        return stats;

    const QJsonDocument doc = QJsonDocument::fromJson(ffmpegStderr.mid(start, end - start + 1).toUtf8());
    if (!doc.isObject())
        return stats;

    const QJsonObject obj = doc.object();
    auto readNumber = [&](const char *key, double *out) -> bool {
        bool ok = false;
        const double val = obj.value(QLatin1String(key)).toString().toDouble(&ok);
        if (!ok || !std::isfinite(val))
            return false;
        *out = val;
        return true;
    };

    if (!readNumber("input_i", &stats.inputI)
        || !readNumber("input_tp", &stats.inputTp)
        || !readNumber("input_lra", &stats.inputLra)
        || !readNumber("input_thresh", &stats.inputThresh)
        || !readNumber("target_offset", &stats.targetOffset)) {
        return stats;
    }
    readNumber("output_i", &stats.outputI);
    stats.valid = true;
    return stats;
}

bool isVideoExtension(const QString &extension) {
    const QString ext = extension.toLower();
    static const QStringList videoExts = {
        QStringLiteral("mp4"), QStringLiteral("mov"), QStringLiteral("mkv"),
        QStringLiteral("webm"), QStringLiteral("m4v"), QStringLiteral("avi"),
        QStringLiteral("mpeg"), QStringLiteral("mpg"), QStringLiteral("ts"),
    };
    return videoExts.contains(ext);
}

QString suggestOutputPath(const QString &inputPath, bool audioOnly, const QString &outputDir) {
    const QFileInfo info(inputPath);
    const QString dir = outputDir.isEmpty() ? info.absolutePath() : outputDir;
    const QString base = info.completeBaseName();
    QString ext = info.suffix().toLower();
    if (audioOnly && (ext.isEmpty() || isVideoExtension(ext)))
        ext = QStringLiteral("wav");
    if (ext.isEmpty())
        ext = QStringLiteral("wav");
    return QDir(dir).filePath(QStringLiteral("%1_clean.%2").arg(base, ext));
}

QStringList audioCodecArgsForExtension(const QString &extension) {
    const QString ext = extension.toLower();
    if (ext == QStringLiteral("wav"))
        return {QStringLiteral("-c:a"), QStringLiteral("pcm_s24le"), QStringLiteral("-ar"), QStringLiteral("48000")};
    if (ext == QStringLiteral("flac"))
        return {QStringLiteral("-c:a"), QStringLiteral("flac"), QStringLiteral("-ar"), QStringLiteral("48000")};
    if (ext == QStringLiteral("mp3"))
        return {QStringLiteral("-c:a"), QStringLiteral("libmp3lame"), QStringLiteral("-b:a"), QStringLiteral("256k")};
    if (ext == QStringLiteral("webm") || ext == QStringLiteral("opus") || ext == QStringLiteral("ogg"))
        return {QStringLiteral("-c:a"), QStringLiteral("libopus"), QStringLiteral("-b:a"), QStringLiteral("160k")};
    // mp4, mov, m4v, mkv, m4a, aac
    return {QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-b:a"), QStringLiteral("192k")};
}

MediaInfo probeMedia(const QString &inputPath, const QString &ffprobePath) {
    MediaInfo info;
    const QFileInfo fileInfo(inputPath);
    if (!fileInfo.exists() || !fileInfo.isFile()) {
        info.error = QStringLiteral("File not found: %1").arg(inputPath);
        return info;
    }
    info.fileSize = fileInfo.size();

    const QString probe = ffprobePath.isEmpty() ? detectTools().ffprobePath : ffprobePath;
    if (probe.isEmpty()) {
        info.error = QStringLiteral("ffprobe is not installed.");
        return info;
    }

    const ProcessResult res = runProcess(probe, {
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-print_format"), QStringLiteral("json"),
        QStringLiteral("-show_format"),
        QStringLiteral("-show_streams"),
        inputPath,
    });
    if (!res.started || res.exitCode != 0) {
        const QString detail = firstUsefulErrorLine(res.stderrData);
        info.error = detail.isEmpty()
            ? QStringLiteral("Could not inspect media file.")
            : QStringLiteral("Could not inspect media file: %1").arg(detail);
        return info;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(res.stdoutData);
    if (!doc.isObject()) {
        info.error = QStringLiteral("Unexpected ffprobe output.");
        return info;
    }

    const QJsonObject root = doc.object();
    const QJsonObject format = root.value(QStringLiteral("format")).toObject();
    info.durationSec = format.value(QStringLiteral("duration")).toString().toDouble();
    info.formatName = format.value(QStringLiteral("format_name")).toString();

    for (const QJsonValue &streamVal : root.value(QStringLiteral("streams")).toArray()) {
        const QJsonObject stream = streamVal.toObject();
        const QString type = stream.value(QStringLiteral("codec_type")).toString();
        if (type == QStringLiteral("audio") && !info.hasAudio) {
            info.hasAudio = true;
            info.sampleRate = stream.value(QStringLiteral("sample_rate")).toString().toInt();
            info.channels = stream.value(QStringLiteral("channels")).toInt();
            info.audioCodec = stream.value(QStringLiteral("codec_name")).toString();
            if (info.durationSec <= 0.0)
                info.durationSec = stream.value(QStringLiteral("duration")).toString().toDouble();
        } else if (type == QStringLiteral("video") && !info.hasVideo) {
            // Skip embedded album cover art streams in audio files.
            const QJsonObject disp = stream.value(QStringLiteral("disposition")).toObject();
            if (disp.value(QStringLiteral("attached_pic")).toInt() == 1)
                continue;
            info.hasVideo = true;
            info.videoCodec = stream.value(QStringLiteral("codec_name")).toString();
        }
    }

    info.valid = true;
    return info;
}

QVector<float> computeWaveformPeaks(const QString &audioPath, int barCount, const QString &ffmpegPath) {
    QVector<float> peaks;
    if (barCount <= 0)
        return peaks;

    const QString ffmpeg = ffmpegPath.isEmpty() ? detectTools().ffmpegPath : ffmpegPath;
    if (ffmpeg.isEmpty())
        return peaks;

    const ProcessResult res = runProcess(ffmpeg, {
        QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-i"), audioPath,
        QStringLiteral("-ac"), QStringLiteral("1"),
        QStringLiteral("-ar"), QStringLiteral("2000"),
        QStringLiteral("-f"), QStringLiteral("f32le"),
        QStringLiteral("pipe:1"),
    });
    if (!res.started || res.exitCode != 0 || res.stdoutData.size() < int(sizeof(float)))
        return peaks;

    const qsizetype sampleCount = res.stdoutData.size() / qsizetype(sizeof(float));
    const auto *samples = reinterpret_cast<const float *>(res.stdoutData.constData());

    peaks.resize(barCount);
    float globalMax = 0.0f;
    for (int i = 0; i < barCount; ++i) {
        const qsizetype start = (sampleCount * i) / barCount;
        const qsizetype end = std::max(start + 1, (sampleCount * (i + 1)) / barCount);
        float maxAmp = 0.0f;
        for (qsizetype s = start; s < end && s < sampleCount; ++s) {
            const float a = std::fabs(samples[s]);
            if (std::isfinite(a) && a > maxAmp)
                maxAmp = a;
        }
        peaks[i] = maxAmp;
        if (maxAmp > globalMax)
            globalMax = maxAmp;
    }

    if (globalMax > 0.0001f) {
        for (float &p : peaks)
            p = std::clamp(p / globalMax, 0.0f, 1.0f);
    }
    return peaks;
}

CleanResult cleanAudioToWorkDir(const QString &inputPath,
                                const QString &workDir,
                                const Settings &settings,
                                const std::function<void(double, const QString &)> &onProgress,
                                const std::atomic<bool> *cancelFlag) {
    CleanResult result;
    const ToolStatus tools = detectTools();
    if (!tools.hasFfmpeg()) {
        result.error = QStringLiteral("ffmpeg is not installed.");
        return result;
    }

    const bool needDeepFilter = settings.strength > 0;
    if (needDeepFilter && !tools.hasDeepFilter()) {
        result.error = QStringLiteral("deep-filter is not installed. Install it with: omarchy pkg add deepfilternet-cli");
        return result;
    }

    QDir dir(workDir);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        result.error = QStringLiteral("Could not create temporary workspace.");
        return result;
    }

    auto progress = [&](double frac, const QString &stage) {
        if (onProgress)
            onProgress(frac, stage);
    };

    // Stage 1: Extract audio to 48 kHz 16-bit PCM WAV.
    progress(0.08, QStringLiteral("extracting"));
    const QString originalWav = dir.filePath(QStringLiteral("original.wav"));
    {
        const ProcessResult res = runProcess(tools.ffmpegPath, {
            QStringLiteral("-y"),
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-i"), inputPath,
            QStringLiteral("-vn"),
            QStringLiteral("-map"), QStringLiteral("0:a:0"),
            QStringLiteral("-acodec"), QStringLiteral("pcm_s16le"),
            QStringLiteral("-ar"), QStringLiteral("48000"),
            originalWav,
        }, cancelFlag);
        if (res.canceled) {
            result.error = QStringLiteral("Canceled");
            return result;
        }
        if (!res.started || res.exitCode != 0) {
            const QString detail = firstUsefulErrorLine(res.stderrData);
            result.error = detail.isEmpty()
                ? QStringLiteral("Could not extract audio track.")
                : QStringLiteral("Could not extract audio track: %1").arg(detail);
            return result;
        }
    }
    result.originalWav = originalWav;
    result.originalPeaks = computeWaveformPeaks(originalWav, 160, tools.ffmpegPath);

    // Stage 2: DeepFilterNet3 AI noise & reverb suppression.
    QString currentWav = originalWav;
    if (needDeepFilter) {
        progress(0.32, QStringLiteral("denoising"));
        const QString dfOutDir = dir.filePath(QStringLiteral("df"));
        dir.mkpath(QStringLiteral("df"));

        QStringList dfArgs;
        dfArgs << QStringLiteral("-D")
               << QStringLiteral("--atten-lim-db")
               << QString::number(attenuationLimitDb(settings.strength), 'f', 1);

        double pfBeta = 0.02;
        if (usePostFilter(settings, &pfBeta)) {
            dfArgs << QStringLiteral("--pf")
                   << QStringLiteral("--pf-beta")
                   << QString::number(pfBeta, 'f', 3);
        }

        dfArgs << QStringLiteral("-o") << dfOutDir << originalWav;

        const ProcessResult res = runProcess(tools.deepFilterPath, dfArgs, cancelFlag);
        if (res.canceled) {
            result.error = QStringLiteral("Canceled");
            return result;
        }
        if (!res.started || res.exitCode != 0) {
            const QString detail = firstUsefulErrorLine(res.stderrData);
            result.error = detail.isEmpty()
                ? QStringLiteral("AI denoising failed.")
                : QStringLiteral("AI denoising failed: %1").arg(detail);
            return result;
        }

        const QString expectedDfOut = QDir(dfOutDir).filePath(QFileInfo(originalWav).fileName());
        if (!QFileInfo::exists(expectedDfOut)) {
            result.error = QStringLiteral("AI denoiser produced no output file.");
            return result;
        }
        currentWav = expectedDfOut;
    }

    // Stage 3: Voice polish EQ/compression & two-pass EBU R128 loudness normalization.
    const QString polishFilter = buildPolishFilter(settings);
    const QString cleanedWav = dir.filePath(QStringLiteral("cleaned.wav"));

    if (!settings.normalizeLoudness) {
        if (polishFilter.isEmpty()) {
            // Pure denoise (or bypass): copy currentWav to cleaned.wav.
            QFile::remove(cleanedWav);
            if (!QFile::copy(currentWav, cleanedWav)) {
                result.error = QStringLiteral("Could not prepare cleaned audio.");
                return result;
            }
        } else {
            progress(0.72, QStringLiteral("polishing"));
            const ProcessResult res = runProcess(tools.ffmpegPath, {
                QStringLiteral("-y"),
                QStringLiteral("-v"), QStringLiteral("error"),
                QStringLiteral("-i"), currentWav,
                QStringLiteral("-af"), polishFilter,
                QStringLiteral("-acodec"), QStringLiteral("pcm_s16le"),
                QStringLiteral("-ar"), QStringLiteral("48000"),
                cleanedWav,
            }, cancelFlag);
            if (res.canceled) {
                result.error = QStringLiteral("Canceled");
                return result;
            }
            if (!res.started || res.exitCode != 0) {
                const QString detail = firstUsefulErrorLine(res.stderrData);
                result.error = detail.isEmpty()
                    ? QStringLiteral("Voice polishing failed.")
                    : QStringLiteral("Voice polishing failed: %1").arg(detail);
                return result;
            }
        }
    } else {
        double targetI = -16.0, targetTp = -1.5, targetLra = 11.0;
        loudnessTargets(settings.preset, &targetI, &targetTp, &targetLra);

        // Pass 1: Measure loudness after polish filter.
        progress(0.65, QStringLiteral("measuring"));
        const QString measureLoudnorm = QStringLiteral("loudnorm=I=%1:TP=%2:LRA=%3:print_format=json")
                                            .arg(targetI, 0, 'f', 1)
                                            .arg(targetTp, 0, 'f', 1)
                                            .arg(targetLra, 0, 'f', 1);
        const QString pass1Filter = polishFilter.isEmpty()
            ? measureLoudnorm
            : (polishFilter + QStringLiteral(",") + measureLoudnorm);

        const ProcessResult pass1 = runProcess(tools.ffmpegPath, {
            QStringLiteral("-hide_banner"),
            QStringLiteral("-v"), QStringLiteral("info"),
            QStringLiteral("-i"), currentWav,
            QStringLiteral("-af"), pass1Filter,
            QStringLiteral("-f"), QStringLiteral("null"),
            QStringLiteral("-"),
        }, cancelFlag);
        if (pass1.canceled) {
            result.error = QStringLiteral("Canceled");
            return result;
        }
        if (!pass1.started || pass1.exitCode != 0) {
            const QString detail = firstUsefulErrorLine(pass1.stderrData);
            result.error = detail.isEmpty()
                ? QStringLiteral("Loudness analysis failed.")
                : QStringLiteral("Loudness analysis failed: %1").arg(detail);
            return result;
        }

        const LoudnessStats measured = parseLoudnormJson(QString::fromUtf8(pass1.stderrData));
        result.loudness = measured;

        // Pass 2: Apply linear two-pass loudness normalization (or single-pass fallback for silence).
        progress(0.84, QStringLiteral("polishing"));
        QString applyLoudnorm;
        if (measured.valid) {
            applyLoudnorm = QStringLiteral(
                                "loudnorm=I=%1:TP=%2:LRA=%3:measured_I=%4:measured_TP=%5:"
                                "measured_LRA=%6:measured_thresh=%7:offset=%8:linear=true")
                                .arg(targetI, 0, 'f', 1)
                                .arg(targetTp, 0, 'f', 1)
                                .arg(targetLra, 0, 'f', 1)
                                .arg(measured.inputI, 0, 'f', 2)
                                .arg(measured.inputTp, 0, 'f', 2)
                                .arg(measured.inputLra, 0, 'f', 2)
                                .arg(measured.inputThresh, 0, 'f', 2)
                                .arg(measured.targetOffset, 0, 'f', 2);
            result.loudness.outputI = targetI;
        } else {
            applyLoudnorm = QStringLiteral("loudnorm=I=%1:TP=%2:LRA=%3")
                                .arg(targetI, 0, 'f', 1)
                                .arg(targetTp, 0, 'f', 1)
                                .arg(targetLra, 0, 'f', 1);
        }

        const QString pass2Filter = polishFilter.isEmpty()
            ? applyLoudnorm
            : (polishFilter + QStringLiteral(",") + applyLoudnorm);

        const ProcessResult pass2 = runProcess(tools.ffmpegPath, {
            QStringLiteral("-y"),
            QStringLiteral("-v"), QStringLiteral("error"),
            QStringLiteral("-i"), currentWav,
            QStringLiteral("-af"), pass2Filter,
            QStringLiteral("-acodec"), QStringLiteral("pcm_s16le"),
            QStringLiteral("-ar"), QStringLiteral("48000"),
            cleanedWav,
        }, cancelFlag);
        if (pass2.canceled) {
            result.error = QStringLiteral("Canceled");
            return result;
        }
        if (!pass2.started || pass2.exitCode != 0) {
            const QString detail = firstUsefulErrorLine(pass2.stderrData);
            result.error = detail.isEmpty()
                ? QStringLiteral("Loudness normalization failed.")
                : QStringLiteral("Loudness normalization failed: %1").arg(detail);
            return result;
        }
    }

    result.cleanedWav = cleanedWav;
    result.cleanedPeaks = computeWaveformPeaks(cleanedWav, 160, tools.ffmpegPath);
    result.ok = true;
    progress(1.0, QStringLiteral("done"));
    return result;
}

bool exportCleaned(const QString &inputPath,
                   const MediaInfo &info,
                   const QString &cleanedWav,
                   const QString &outputPath,
                   bool audioOnly,
                   QString *errorOut,
                   const std::atomic<bool> *cancelFlag) {
    const ToolStatus tools = detectTools();
    if (!tools.hasFfmpeg()) {
        if (errorOut)
            *errorOut = QStringLiteral("ffmpeg is not installed.");
        return false;
    }

    const QFileInfo inInfo(inputPath);
    const QFileInfo outInfo(outputPath);
    if (inInfo.canonicalFilePath() == outInfo.canonicalFilePath() && !inInfo.canonicalFilePath().isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Refusing to overwrite the original file. Choose a different output path.");
        return false;
    }

    QDir destDir(outInfo.absolutePath());
    if (!destDir.exists() && !destDir.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not create destination folder: %1").arg(outInfo.absolutePath());
        return false;
    }

    const QString ext = outInfo.suffix().toLower();
    const bool remuxVideo = info.hasVideo && !audioOnly && isVideoExtension(ext);
    const QString tempExt = ext.isEmpty() ? QStringLiteral("wav") : ext;
    const QString tempPath = destDir.filePath(
        QStringLiteral(".crisp-tmp-%1.%2").arg(QRandomGenerator::global()->generate()).arg(tempExt));

    QStringList args;
    args << QStringLiteral("-y")
         << QStringLiteral("-v") << QStringLiteral("error");

    if (remuxVideo) {
        args << QStringLiteral("-i") << inputPath
             << QStringLiteral("-i") << cleanedWav
             << QStringLiteral("-map") << QStringLiteral("0:v")
             << QStringLiteral("-map") << QStringLiteral("1:a:0")
             << QStringLiteral("-map") << QStringLiteral("0:s?")
             << QStringLiteral("-c:v") << QStringLiteral("copy")
             << QStringLiteral("-c:s") << QStringLiteral("copy");
        args << audioCodecArgsForExtension(tempExt);
        if (tempExt == QStringLiteral("mp4") || tempExt == QStringLiteral("mov")
            || tempExt == QStringLiteral("m4v")) {
            args << QStringLiteral("-movflags") << QStringLiteral("+faststart");
        }
    } else {
        args << QStringLiteral("-i") << cleanedWav;
        args << audioCodecArgsForExtension(tempExt);
    }
    args << tempPath;

    const ProcessResult res = runProcess(tools.ffmpegPath, args, cancelFlag);
    if (res.canceled) {
        QFile::remove(tempPath);
        if (errorOut)
            *errorOut = QStringLiteral("Canceled");
        return false;
    }
    if (!res.started || res.exitCode != 0) {
        QFile::remove(tempPath);
        if (errorOut) {
            const QString detail = firstUsefulErrorLine(res.stderrData);
            *errorOut = detail.isEmpty()
                ? QStringLiteral("Export failed.")
                : QStringLiteral("Export failed: %1").arg(detail);
        }
        return false;
    }

    return atomicMoveIntoPlace(tempPath, outputPath, errorOut);
}

} // namespace AudioCleaner
