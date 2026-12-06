#pragma once

#include <atomic>
#include <functional>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace AudioCleaner {

enum class Preset {
    EnhanceVoice = 0,
    Broadcast = 1,
    CleanNatural = 2,
    DenoiseOnly = 3,
};

struct Settings {
    Preset preset = Preset::EnhanceVoice;
    int strength = 75;          // 0..100
    bool voicePolish = true;    // highpass, declick, vocal EQ, deesser, compressor
    bool normalizeLoudness = true; // two-pass EBU R128 loudnorm
};

struct MediaInfo {
    bool valid = false;
    bool hasAudio = false;
    bool hasVideo = false;
    double durationSec = 0.0;
    int sampleRate = 0;
    int channels = 0;
    QString audioCodec;
    QString videoCodec;
    QString formatName;
    qint64 fileSize = 0;
    QString error;
};

struct LoudnessStats {
    bool valid = false;
    double inputI = 0.0;
    double inputTp = 0.0;
    double inputLra = 0.0;
    double inputThresh = 0.0;
    double outputI = 0.0;
    double targetOffset = 0.0;
};

struct CleanResult {
    bool ok = false;
    QString originalWav;
    QString cleanedWav;
    QVector<float> originalPeaks;
    QVector<float> cleanedPeaks;
    LoudnessStats loudness;
    QString error;
};

struct ToolStatus {
    QString ffmpegPath;
    QString ffprobePath;
    QString deepFilterPath;

    bool hasFfmpeg() const { return !ffmpegPath.isEmpty(); }
    bool hasFfprobe() const { return !ffprobePath.isEmpty(); }
    bool hasDeepFilter() const { return !deepFilterPath.isEmpty(); }
};

QString presetId(Preset preset);
bool parsePreset(const QString &name, Preset *out);
Settings defaultsForPreset(Preset preset);

ToolStatus detectTools();

// Maps strength (0..100) to DeepFilterNet3 attenuation limit in dB (0..100).
double attenuationLimitDb(int strength);
// Whether DeepFilterNet3 post-filter should be enabled, and its beta value.
bool usePostFilter(const Settings &settings, double *betaOut = nullptr);

// Builds the FFmpeg audio filter chain (excluding loudnorm) for the given settings.
QString buildPolishFilter(const Settings &settings);
// Target integrated loudness (LUFS), true peak (dBTP), and loudness range (LU).
void loudnessTargets(Preset preset, double *targetI, double *targetTp, double *targetLra);
// Parses FFmpeg loudnorm JSON output from stderr.
LoudnessStats parseLoudnormJson(const QString &ffmpegStderr);

// Suggests a safe default output file path that never overwrites the source.
QString suggestOutputPath(const QString &inputPath, bool audioOnly = false,
                          const QString &outputDir = QString());
// Returns FFmpeg audio encoding arguments for the given output extension.
QStringList audioCodecArgsForExtension(const QString &extension);
bool isVideoExtension(const QString &extension);

// Probes a media file with ffprobe.
MediaInfo probeMedia(const QString &inputPath, const QString &ffprobePath = QString());

// Computes downsampled peak waveform bars (0.0..1.0) from an audio file via ffmpeg.
QVector<float> computeWaveformPeaks(const QString &audioPath, int barCount = 160,
                                    const QString &ffmpegPath = QString());

// Runs the full cleanup pipeline (extract -> deep-filter -> polish & loudnorm)
// into workDir. Writes original.wav and cleaned.wav in workDir.
// Optional progress callback receives (fraction 0..1, stageKey).
// Optional cancelFlag pointer is checked between stages and terminates the active process.
CleanResult cleanAudioToWorkDir(const QString &inputPath,
                                const QString &workDir,
                                const Settings &settings,
                                const std::function<void(double, const QString &)> &onProgress = {},
                                const std::atomic<bool> *cancelFlag = nullptr);

// Exports cleanedWav into outputPath, remuxing video losslessly when inputPath
// has video and outputPath is a video container (and !audioOnly).
// Always writes atomically via a temporary file in the destination directory.
bool exportCleaned(const QString &inputPath,
                   const MediaInfo &info,
                   const QString &cleanedWav,
                   const QString &outputPath,
                   bool audioOnly,
                   QString *errorOut,
                   const std::atomic<bool> *cancelFlag = nullptr);

} // namespace AudioCleaner
