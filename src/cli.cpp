#include "cli.h"

#include "audiocleaner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <cstdio>
#include <cstring>

namespace {

void printOut(const QString &text) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stdout);
    std::fflush(stdout);
}

void printErr(const QString &text) {
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, size_t(bytes.size()), stderr);
    std::fflush(stderr);
}

void printJson(const QJsonObject &obj) {
    printOut(QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented)));
}

void printHelp() {
    printOut(QStringLiteral(
        "Crisp — Clean up voice audio in videos and recordings.\n\n"
        "Usage:\n"
        "  crisp [file]                     Open the desktop app (optionally loading a file)\n"
        "  crisp open [file]                Open the desktop app\n"
        "  crisp clean <file...> [options]  Clean one or more video or audio files\n"
        "  crisp inspect <file> [--json]    Inspect media streams and duration\n"
        "  crisp doctor [--json]            Check required tools (ffmpeg, ffprobe, deep-filter)\n\n"
        "Clean options:\n"
        "  -o, --output <path>              Output file (single input) or directory (batch)\n"
        "  -p, --preset <name>              enhance (default), broadcast, natural, denoise\n"
        "  -s, --strength <0-100>           AI noise suppression strength (default: preset value)\n"
        "      --polish / --no-polish       Enable or disable vocal EQ, de-click, de-ess, compression\n"
        "      --normalize / --no-normalize Enable or disable two-pass EBU R128 loudness leveling\n"
        "      --audio-only                 Export cleaned audio even when input is a video\n"
        "      --overwrite                  Allow replacing an existing output file (never the input)\n"
        "      --json                       Emit machine-readable JSON output\n"
        "  -h, --help                       Show this help\n"
        "  -v, --version                    Show version\n"));
}

int runDoctor(bool json) {
    const AudioCleaner::ToolStatus tools = AudioCleaner::detectTools();
    const bool ok = tools.hasFfmpeg() && tools.hasFfprobe() && tools.hasDeepFilter();

    if (json) {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), ok);
        obj.insert(QStringLiteral("ffmpeg"), tools.ffmpegPath);
        obj.insert(QStringLiteral("ffprobe"), tools.ffprobePath);
        obj.insert(QStringLiteral("deep_filter"), tools.deepFilterPath);
        if (!tools.hasDeepFilter())
            obj.insert(QStringLiteral("install_hint"), QStringLiteral("omarchy pkg add deepfilternet-cli"));
        printJson(obj);
        return ok ? 0 : 1;
    }

    auto line = [](const QString &name, const QString &path, const QString &hint) {
        if (!path.isEmpty())
            printOut(QStringLiteral("  [ok] %1: %2\n").arg(name, path));
        else
            printErr(QStringLiteral("  [missing] %1 — %2\n").arg(name, hint));
    };

    line(QStringLiteral("ffmpeg"), tools.ffmpegPath, QStringLiteral("install with: omarchy pkg add ffmpeg"));
    line(QStringLiteral("ffprobe"), tools.ffprobePath, QStringLiteral("install with: omarchy pkg add ffmpeg"));
    line(QStringLiteral("deep-filter"), tools.deepFilterPath, QStringLiteral("install with: omarchy pkg add deepfilternet-cli"));
    return ok ? 0 : 1;
}

int runInspect(const QStringList &args) {
    bool json = false;
    QString inputPath;
    for (const QString &arg : args) {
        if (arg == QStringLiteral("--json"))
            json = true;
        else if (arg == QStringLiteral("-h") || arg == QStringLiteral("--help")) {
            printHelp();
            return 0;
        } else if (arg.startsWith('-')) {
            printErr(QStringLiteral("Unknown option: %1\n").arg(arg));
            return 1;
        } else if (inputPath.isEmpty()) {
            inputPath = arg;
        } else {
            printErr(QStringLiteral("inspect accepts a single file.\n"));
            return 1;
        }
    }

    if (inputPath.isEmpty()) {
        printErr(QStringLiteral("Usage: crisp inspect <file> [--json]\n"));
        return 1;
    }

    const AudioCleaner::MediaInfo info = AudioCleaner::probeMedia(inputPath);
    if (!info.valid) {
        if (json) {
            printJson({{QStringLiteral("ok"), false}, {QStringLiteral("error"), info.error}});
        } else {
            printErr(info.error + '\n');
        }
        return 1;
    }

    if (json) {
        QJsonObject obj;
        obj.insert(QStringLiteral("ok"), true);
        obj.insert(QStringLiteral("input"), QFileInfo(inputPath).absoluteFilePath());
        obj.insert(QStringLiteral("has_audio"), info.hasAudio);
        obj.insert(QStringLiteral("has_video"), info.hasVideo);
        obj.insert(QStringLiteral("duration_sec"), info.durationSec);
        obj.insert(QStringLiteral("sample_rate"), info.sampleRate);
        obj.insert(QStringLiteral("channels"), info.channels);
        obj.insert(QStringLiteral("audio_codec"), info.audioCodec);
        obj.insert(QStringLiteral("video_codec"), info.videoCodec);
        obj.insert(QStringLiteral("file_size"), info.fileSize);
        printJson(obj);
        return 0;
    }

    printOut(QStringLiteral("File:       %1\n").arg(QFileInfo(inputPath).fileName()));
    printOut(QStringLiteral("Type:       %1\n").arg(info.hasVideo ? QStringLiteral("Video") : QStringLiteral("Audio")));
    printOut(QStringLiteral("Duration:   %1s\n").arg(info.durationSec, 0, 'f', 2));
    printOut(QStringLiteral("Audio:      %1 (%2 Hz, %3 ch)\n")
                 .arg(info.hasAudio ? info.audioCodec : QStringLiteral("none"))
                 .arg(info.sampleRate)
                 .arg(info.channels));
    if (info.hasVideo)
        printOut(QStringLiteral("Video:      %1\n").arg(info.videoCodec));
    return 0;
}

int runClean(const QStringList &args) {
    AudioCleaner::Preset preset = AudioCleaner::Preset::EnhanceVoice;
    bool presetSet = false;
    int strengthOverride = -1;
    int polishOverride = -1;     // -1 unset, 0 false, 1 true
    int normalizeOverride = -1;  // -1 unset, 0 false, 1 true
    bool audioOnly = false;
    bool overwrite = false;
    bool json = false;
    QString outputArg;
    QStringList inputs;

    auto fail = [&](const QString &msg) -> int {
        if (json)
            printJson({{QStringLiteral("ok"), false}, {QStringLiteral("error"), msg}});
        else
            printErr(msg + '\n');
        return 1;
    };

    for (int i = 0; i < args.size(); ++i) {
        const QString &arg = args[i];
        if (arg == QStringLiteral("-h") || arg == QStringLiteral("--help")) {
            printHelp();
            return 0;
        } else if (arg == QStringLiteral("--json")) {
            json = true;
        } else if (arg == QStringLiteral("--audio-only")) {
            audioOnly = true;
        } else if (arg == QStringLiteral("--overwrite")) {
            overwrite = true;
        } else if (arg == QStringLiteral("--polish")) {
            polishOverride = 1;
        } else if (arg == QStringLiteral("--no-polish")) {
            polishOverride = 0;
        } else if (arg == QStringLiteral("--normalize")) {
            normalizeOverride = 1;
        } else if (arg == QStringLiteral("--no-normalize")) {
            normalizeOverride = 0;
        } else if (arg == QStringLiteral("-o") || arg == QStringLiteral("--output")) {
            if (i + 1 >= args.size())
                return fail(QStringLiteral("Missing argument after %1").arg(arg));
            outputArg = args[++i];
        } else if (arg == QStringLiteral("-p") || arg == QStringLiteral("--preset")) {
            if (i + 1 >= args.size())
                return fail(QStringLiteral("Missing argument after %1").arg(arg));
            const QString val = args[++i];
            if (!AudioCleaner::parsePreset(val, &preset))
                return fail(QStringLiteral("Unknown preset '%1'. Use: enhance, broadcast, natural, or denoise.").arg(val));
            presetSet = true;
        } else if (arg == QStringLiteral("-s") || arg == QStringLiteral("--strength")) {
            if (i + 1 >= args.size())
                return fail(QStringLiteral("Missing argument after %1").arg(arg));
            bool ok = false;
            const int val = args[++i].toInt(&ok);
            if (!ok || val < 0 || val > 100)
                return fail(QStringLiteral("Strength must be an integer between 0 and 100."));
            strengthOverride = val;
        } else if (arg == QStringLiteral("--")) {
            for (int j = i + 1; j < args.size(); ++j)
                inputs << args[j];
            break;
        } else if (arg.startsWith('-')) {
            return fail(QStringLiteral("Unknown option: %1").arg(arg));
        } else {
            inputs << arg;
        }
    }

    if (inputs.isEmpty())
        return fail(QStringLiteral("No input files specified. Usage: crisp clean <file...> [options]"));

    AudioCleaner::Settings settings = AudioCleaner::defaultsForPreset(presetSet ? preset : AudioCleaner::Preset::EnhanceVoice);
    if (strengthOverride >= 0)
        settings.strength = strengthOverride;
    if (polishOverride >= 0)
        settings.voicePolish = (polishOverride == 1);
    if (normalizeOverride >= 0)
        settings.normalizeLoudness = (normalizeOverride == 1);

    const bool multi = inputs.size() > 1;
    if (multi && !outputArg.isEmpty()) {
        const QFileInfo outInfo(outputArg);
        if (outInfo.exists() && !outInfo.isDir())
            return fail(QStringLiteral("With multiple inputs, --output must be a directory: %1").arg(outputArg));
        if (!QDir().mkpath(outputArg))
            return fail(QStringLiteral("Could not create output directory: %1").arg(outputArg));
    }

    QJsonArray resultsJson;
    bool allOk = true;

    for (const QString &inputPath : inputs) {
        QJsonObject item;
        item.insert(QStringLiteral("input"), QFileInfo(inputPath).absoluteFilePath());

        const AudioCleaner::MediaInfo info = AudioCleaner::probeMedia(inputPath);
        if (!info.valid) {
            allOk = false;
            item.insert(QStringLiteral("ok"), false);
            item.insert(QStringLiteral("error"), info.error);
            resultsJson.append(item);
            if (!json)
                printErr(QStringLiteral("%1: %2\n").arg(inputPath, info.error));
            continue;
        }
        if (!info.hasAudio) {
            allOk = false;
            const QString msg = QStringLiteral("File has no audio track.");
            item.insert(QStringLiteral("ok"), false);
            item.insert(QStringLiteral("error"), msg);
            resultsJson.append(item);
            if (!json)
                printErr(QStringLiteral("%1: %2\n").arg(inputPath, msg));
            continue;
        }

        QString destPath;
        if (outputArg.isEmpty()) {
            destPath = AudioCleaner::suggestOutputPath(inputPath, audioOnly);
        } else if (multi || QFileInfo(outputArg).isDir()) {
            destPath = AudioCleaner::suggestOutputPath(inputPath, audioOnly, outputArg);
        } else {
            destPath = outputArg;
        }

        if (QFileInfo::exists(destPath) && !overwrite) {
            allOk = false;
            const QString msg = QStringLiteral("Output already exists (pass --overwrite to replace): %1").arg(destPath);
            item.insert(QStringLiteral("ok"), false);
            item.insert(QStringLiteral("output"), QFileInfo(destPath).absoluteFilePath());
            item.insert(QStringLiteral("error"), msg);
            resultsJson.append(item);
            if (!json)
                printErr(QStringLiteral("%1: %2\n").arg(inputPath, msg));
            continue;
        }

        QTemporaryDir workDir;
        if (!workDir.isValid()) {
            allOk = false;
            const QString msg = QStringLiteral("Could not create temporary directory.");
            item.insert(QStringLiteral("ok"), false);
            item.insert(QStringLiteral("error"), msg);
            resultsJson.append(item);
            if (!json)
                printErr(msg + '\n');
            continue;
        }

        const AudioCleaner::CleanResult cleaned = AudioCleaner::cleanAudioToWorkDir(
            inputPath, workDir.path(), settings,
            [&](double, const QString &stage) {
                if (!json) {
                    if (stage == QStringLiteral("extracting"))
                        printErr(QStringLiteral("Cleaning %1...\n").arg(QFileInfo(inputPath).fileName()));
                }
            });

        if (!cleaned.ok) {
            allOk = false;
            item.insert(QStringLiteral("ok"), false);
            item.insert(QStringLiteral("error"), cleaned.error);
            resultsJson.append(item);
            if (!json)
                printErr(QStringLiteral("%1: %2\n").arg(inputPath, cleaned.error));
            continue;
        }

        QString exportError;
        if (!AudioCleaner::exportCleaned(inputPath, info, cleaned.cleanedWav, destPath, audioOnly, &exportError)) {
            allOk = false;
            item.insert(QStringLiteral("ok"), false);
            item.insert(QStringLiteral("output"), QFileInfo(destPath).absoluteFilePath());
            item.insert(QStringLiteral("error"), exportError);
            resultsJson.append(item);
            if (!json)
                printErr(QStringLiteral("%1: %2\n").arg(inputPath, exportError));
            continue;
        }

        item.insert(QStringLiteral("ok"), true);
        item.insert(QStringLiteral("output"), QFileInfo(destPath).absoluteFilePath());
        item.insert(QStringLiteral("preset"), AudioCleaner::presetId(settings.preset));
        item.insert(QStringLiteral("strength"), settings.strength);
        item.insert(QStringLiteral("remuxed_video"),
                    info.hasVideo && !audioOnly && AudioCleaner::isVideoExtension(QFileInfo(destPath).suffix()));
        if (cleaned.loudness.valid) {
            item.insert(QStringLiteral("input_lufs"), cleaned.loudness.inputI);
            item.insert(QStringLiteral("output_lufs"), cleaned.loudness.outputI);
        }
        resultsJson.append(item);

        if (!json) {
            if (cleaned.loudness.valid) {
                printOut(QStringLiteral("Saved %1 (%2 -> %3 LUFS)\n")
                             .arg(destPath)
                             .arg(cleaned.loudness.inputI, 0, 'f', 1)
                             .arg(cleaned.loudness.outputI, 0, 'f', 1));
            } else {
                printOut(QStringLiteral("Saved %1\n").arg(destPath));
            }
        }
    }

    if (json) {
        QJsonObject out;
        out.insert(QStringLiteral("ok"), allOk);
        out.insert(QStringLiteral("files"), resultsJson);
        printJson(out);
    }
    return allOk ? 0 : 1;
}

} // namespace

bool isCliCommand(const char *arg) {
    if (!arg)
        return false;
    return std::strcmp(arg, "clean") == 0
        || std::strcmp(arg, "inspect") == 0
        || std::strcmp(arg, "doctor") == 0
        || std::strcmp(arg, "help") == 0
        || std::strcmp(arg, "--help") == 0
        || std::strcmp(arg, "-h") == 0
        || std::strcmp(arg, "--version") == 0
        || std::strcmp(arg, "-v") == 0;
}

int runCli(const QStringList &arguments) {
    if (arguments.size() < 2) {
        printHelp();
        return 0;
    }

    const QString cmd = arguments[1];
    const QStringList rest = arguments.mid(2);

    if (cmd == QStringLiteral("help") || cmd == QStringLiteral("--help") || cmd == QStringLiteral("-h")) {
        printHelp();
        return 0;
    }
    if (cmd == QStringLiteral("--version") || cmd == QStringLiteral("-v")) {
        printOut(QStringLiteral("crisp %1\n").arg(QCoreApplication::applicationVersion()));
        return 0;
    }
    if (cmd == QStringLiteral("doctor"))
        return runDoctor(rest.contains(QStringLiteral("--json")));
    if (cmd == QStringLiteral("inspect"))
        return runInspect(rest);
    if (cmd == QStringLiteral("clean"))
        return runClean(rest);

    printErr(QStringLiteral("Unknown command: %1\n").arg(cmd));
    return 1;
}
