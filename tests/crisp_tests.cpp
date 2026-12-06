#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "audiocleaner.h"
#include "backend.h"
#include "filepicker.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

// A lightweight stand-in for deep-filter that records its arguments and copies
// the input WAV into the requested -o output directory.
QString fakeDeepFilter(const QString &directory) {
    const QString command = directory + "/deep-filter";
    const QByteArray script =
        "#!/bin/bash\n"
        "set -e\n"
        "printf '%s\\n' \"$*\" >> '" + directory.toUtf8() + "/df_args.log'\n"
        "out=\"out\"\n"
        "files=()\n"
        "while [[ $# -gt 0 ]]; do\n"
        "  case \"$1\" in\n"
        "    -o|--output-dir) out=\"$2\"; shift 2 ;;\n"
        "    -a|--atten-lim-db|--pf-beta) shift 2 ;;\n"
        "    -D|--compensate-delay|--pf) shift ;;\n"
        "    *) files+=(\"$1\"); shift ;;\n"
        "  esac\n"
        "done\n"
        "mkdir -p \"$out\"\n"
        "for f in \"${files[@]}\"; do\n"
        "  cp \"$f\" \"$out/$(basename \"$f\")\"\n"
        "done\n";
    write(command, script);
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

bool makeSampleWav(const QString &path) {
    QProcess p;
    p.start("ffmpeg", {
        "-y", "-v", "error",
        "-f", "lavfi", "-i", "sine=frequency=320:duration=0.6:sample_rate=48000",
        "-ac", "1", "-acodec", "pcm_s16le", path,
    });
    return p.waitForFinished(10000) && p.exitCode() == 0;
}

bool makeSampleMp4(const QString &path) {
    QProcess p;
    p.start("ffmpeg", {
        "-y", "-v", "error",
        "-f", "lavfi", "-i", "color=c=black:s=160x90:r=15:d=0.6",
        "-f", "lavfi", "-i", "sine=frequency=440:duration=0.6:sample_rate=48000",
        "-c:v", "mpeg4", "-c:a", "aac", "-b:a", "96k", path,
    });
    return p.waitForFinished(10000) && p.exitCode() == 0;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

class FakeFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit FakeFilePicker(QObject *parent = nullptr) : FilePicker(parent) {}

    QUrl nextOpenUrl;
    QUrl nextExportUrl;
    int openCalls = 0;
    int exportCalls = 0;
    QUrl lastSuggestedExportUrl;
    bool lastExportVideoOutput = false;

    void openMedia() override {
        ++openCalls;
        if (nextOpenUrl.isValid())
            emit openSelected(nextOpenUrl);
    }

    void exportMedia(const QUrl &suggestedUrl, bool videoOutput) override {
        ++exportCalls;
        lastSuggestedExportUrl = suggestedUrl;
        lastExportVideoOutput = videoOutput;
        if (nextExportUrl.isValid())
            emit exportSelected(nextExportUrl);
    }
};

struct ScopedEnv {
    QByteArray name;
    QByteArray previous;
    bool hadPrevious = false;

    ScopedEnv(const char *varName, const QString &value) : name(varName) {
        hadPrevious = qEnvironmentVariableIsSet(varName);
        if (hadPrevious)
            previous = qgetenv(varName);
        qputenv(varName, value.toUtf8());
    }
    ~ScopedEnv() {
        if (hadPrevious)
            qputenv(name.constData(), previous);
        else
            qunsetenv(name.constData());
    }
};

} // namespace

class CrispTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void audioCleanerPresetsAndMapping() {
        AudioCleaner::Preset preset = AudioCleaner::Preset::EnhanceVoice;
        QVERIFY(AudioCleaner::parsePreset("enhance", &preset));
        QCOMPARE(preset, AudioCleaner::Preset::EnhanceVoice);
        QVERIFY(AudioCleaner::parsePreset("podcast", &preset));
        QCOMPARE(preset, AudioCleaner::Preset::Broadcast);
        QVERIFY(AudioCleaner::parsePreset("natural", &preset));
        QCOMPARE(preset, AudioCleaner::Preset::CleanNatural);
        QVERIFY(AudioCleaner::parsePreset("denoise", &preset));
        QCOMPARE(preset, AudioCleaner::Preset::DenoiseOnly);
        QVERIFY(!AudioCleaner::parsePreset("unknown", &preset));

        QCOMPARE(AudioCleaner::attenuationLimitDb(0), 0.0);
        QVERIFY(AudioCleaner::attenuationLimitDb(40) < AudioCleaner::attenuationLimitDb(75));
        QCOMPARE(AudioCleaner::attenuationLimitDb(100), 100.0);

        AudioCleaner::Settings s = AudioCleaner::defaultsForPreset(AudioCleaner::Preset::EnhanceVoice);
        double beta = 0.0;
        QVERIFY(AudioCleaner::usePostFilter(s, &beta));
        QVERIFY(beta > 0.01);
        const QString polish = AudioCleaner::buildPolishFilter(s);
        QVERIFY(polish.contains("highpass="));
        QVERIFY(polish.contains("adeclick"));
        QVERIFY(polish.contains("acompressor="));

        const AudioCleaner::LoudnessStats parsed = AudioCleaner::parseLoudnormJson(
            "[Parsed_loudnorm] {\n"
            "  \"input_i\" : \"-24.10\",\n"
            "  \"input_tp\" : \"-5.20\",\n"
            "  \"input_lra\" : \"6.40\",\n"
            "  \"input_thresh\" : \"-34.50\",\n"
            "  \"output_i\" : \"-16.00\",\n"
            "  \"target_offset\" : \"0.12\"\n"
            "}");
        QVERIFY(parsed.valid);
        QCOMPARE(parsed.inputI, -24.10);
        QCOMPARE(parsed.targetOffset, 0.12);

        // Silent inputs report -inf in loudnorm JSON and must not be treated as finite.
        const AudioCleaner::LoudnessStats silent = AudioCleaner::parseLoudnormJson(
            "{ \"input_i\" : \"-inf\", \"input_tp\" : \"-inf\", \"input_lra\" : \"0.00\", "
            "\"input_thresh\" : \"-inf\", \"target_offset\" : \"inf\" }");
        QVERIFY(!silent.valid);

        QCOMPARE(AudioCleaner::suggestOutputPath("/tmp/clip.mp4", false), QString("/tmp/clip_clean.mp4"));
        QCOMPARE(AudioCleaner::suggestOutputPath("/tmp/clip.mp4", true), QString("/tmp/clip_clean.wav"));
        QCOMPARE(AudioCleaner::suggestOutputPath("/tmp/voice.wav", false, "/out"), QString("/out/voice_clean.wav"));
    }

    void audioCleanerEndToEndVideoRemux() {
        QTemporaryDir dir;
        const QString dfBin = fakeDeepFilter(dir.path());
        ScopedEnv envDf("CRISP_DEEP_FILTER", dfBin);

        const QString inputMp4 = dir.filePath("interview.mp4");
        QVERIFY(makeSampleMp4(inputMp4));

        const AudioCleaner::MediaInfo info = AudioCleaner::probeMedia(inputMp4);
        QVERIFY2(info.valid, qPrintable(info.error));
        QVERIFY(info.hasAudio);
        QVERIFY(info.hasVideo);
        QVERIFY(info.durationSec > 0.3);

        const AudioCleaner::Settings settings = AudioCleaner::defaultsForPreset(AudioCleaner::Preset::EnhanceVoice);
        const AudioCleaner::CleanResult cleaned = AudioCleaner::cleanAudioToWorkDir(
            inputMp4, dir.filePath("work"), settings);
        QVERIFY2(cleaned.ok, qPrintable(cleaned.error));
        QVERIFY(QFileInfo::exists(cleaned.originalWav));
        QVERIFY(QFileInfo::exists(cleaned.cleanedWav));
        QCOMPARE(cleaned.originalPeaks.size(), 160);
        QCOMPARE(cleaned.cleanedPeaks.size(), 160);
        QVERIFY(cleaned.loudness.valid);

        // Confirm deep-filter received delay compensation and post-filter flags.
        QFile logFile(dir.filePath("df_args.log"));
        QVERIFY(logFile.open(QIODevice::ReadOnly));
        const QString logged = QString::fromUtf8(logFile.readAll());
        QVERIFY(logged.contains("-D"));
        QVERIFY(logged.contains("--atten-lim-db"));
        QVERIFY(logged.contains("--pf"));

        // Export remuxed video and verify video stream survived losslessly.
        const QString outMp4 = dir.filePath("interview_clean.mp4");
        QString exportErr;
        QVERIFY2(AudioCleaner::exportCleaned(inputMp4, info, cleaned.cleanedWav, outMp4, false, &exportErr),
                 qPrintable(exportErr));
        const AudioCleaner::MediaInfo outInfo = AudioCleaner::probeMedia(outMp4);
        QVERIFY(outInfo.valid);
        QVERIFY(outInfo.hasVideo);
        QVERIFY(outInfo.hasAudio);
        QCOMPARE(outInfo.videoCodec, info.videoCodec);

        // Refuses overwriting the original file in place.
        QString overwriteErr;
        QVERIFY(!AudioCleaner::exportCleaned(inputMp4, info, cleaned.cleanedWav, inputMp4, false, &overwriteErr));
        QVERIFY(overwriteErr.contains("original", Qt::CaseInsensitive));
    }

    void audioCleanerReportsMissingDeepFilter() {
        QTemporaryDir dir;
        ScopedEnv envDf("CRISP_DEEP_FILTER", dir.filePath("missing-deep-filter"));

        const QString inputWav = dir.filePath("clip.wav");
        QVERIFY(makeSampleWav(inputWav));

        AudioCleaner::Settings settings = AudioCleaner::defaultsForPreset(AudioCleaner::Preset::EnhanceVoice);
        const AudioCleaner::CleanResult failed = AudioCleaner::cleanAudioToWorkDir(
            inputWav, dir.filePath("work1"), settings);
        QVERIFY(!failed.ok);
        QVERIFY(failed.error.contains("deepfilternet-cli"));

        // Strength 0 bypasses deep-filter and still runs polish + loudness cleanly.
        settings.strength = 0;
        const AudioCleaner::CleanResult bypass = AudioCleaner::cleanAudioToWorkDir(
            inputWav, dir.filePath("work2"), settings);
        QVERIFY2(bypass.ok, qPrintable(bypass.error));
        QVERIFY(QFileInfo::exists(bypass.cleanedWav));
    }

    void backendLoadsCleansAndExports() {
        QTemporaryDir dir;
        const QString dfBin = fakeDeepFilter(dir.path());
        ScopedEnv envDf("CRISP_DEEP_FILTER", dfBin);

        const QString sampleWav = dir.filePath("voice.wav");
        QVERIFY(makeSampleWav(sampleWav));
        const QString exportWav = dir.filePath("voice_clean.wav");

        FakeFilePicker picker;
        picker.nextOpenUrl = QUrl::fromLocalFile(sampleWav);
        picker.nextExportUrl = QUrl::fromLocalFile(exportWav);

        Backend backend(&picker);
        QVERIFY(backend.deepFilterAvailable());
        QVERIFY(!backend.hasFile());

        backend.openFileDialog();
        QCOMPARE(picker.openCalls, 1);
        QTRY_VERIFY_WITH_TIMEOUT(backend.hasPreview() && !backend.processing(), 10000);
        QCOMPARE(backend.fileName(), QString("voice.wav"));
        QVERIFY(!backend.hasVideo());
        QVERIFY(backend.hasLoudnessStats());
        QCOMPARE(backend.cleanedPeaks().size(), 160);

        // Toggle A/B listening mode.
        QVERIFY(backend.listenCleaned());
        backend.toggleListenMode();
        QVERIFY(!backend.listenCleaned());

        // Export via injected fake picker.
        backend.exportFileDialog();
        QCOMPARE(picker.exportCalls, 1);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.exporting() && !backend.exportedPath().isEmpty(), 10000);
        QCOMPARE(backend.exportedFileName(), QString("voice_clean.wav"));
        QVERIFY(QFileInfo::exists(exportWav));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        QTemporaryDir dir;
        const QString dfBin = fakeDeepFilter(dir.path());
        ScopedEnv envDf("CRISP_DEEP_FILTER", dfBin);

        const QString sampleWav = dir.filePath("demo.wav");
        QVERIFY(makeSampleWav(sampleWav));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        FakeFilePicker picker;
        picker.nextOpenUrl = QUrl::fromLocalFile(sampleWav);
        Backend backend(&picker);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        // Highlighted Open File button reads clearly on the fallback yellow accent.
        auto *openBtn = item(window->contentItem(), "openButton");
        QVERIFY(openBtn);
        QCOMPARE(openBtn->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 theme.accentForeground());

        // Press O to load a file through the fake picker and clean it.
        QTest::keyClick(window, Qt::Key_O);
        QCOMPARE(picker.openCalls, 1);
        QTRY_VERIFY_WITH_TIMEOUT(backend.hasPreview() && !backend.processing(), 10000);

        auto *fileLabel = item(window->contentItem(), "fileNameLabel");
        QVERIFY(fileLabel);
        QCOMPARE(fileLabel->property("text").toString(), QString("demo.wav"));

        // Tab flips between Cleaned and Original preview modes.
        QVERIFY(backend.listenCleaned());
        QTest::keyClick(window, Qt::Key_Tab);
        QVERIFY(!backend.listenCleaned());

        // Preset & strength shortcuts update Backend state.
        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(backend.preset(), int(AudioCleaner::Preset::Broadcast));
        QCOMPARE(backend.strength(), 85);

        QTest::keyClick(window, '-');
        QCOMPARE(backend.strength(), 75);

        // Help popup opens on '?' and closes on Escape.
        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Wait briefly so any debounced reprocess settles cleanly before teardown.
        QTRY_VERIFY_WITH_TIMEOUT(!backend.processing(), 10000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(CrispTests)
#include "crisp_tests.moc"
