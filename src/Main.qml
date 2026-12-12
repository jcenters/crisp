import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    width: 920
    height: 640
    minimumWidth: 680
    minimumHeight: 480
    visible: true
    title: "Crisp"
    // Omarchy sets the monospace alias through Fontconfig.
    font.family: "monospace"
    color: theme.background

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.background: theme.background
    Material.foreground: theme.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color surfaceColor: theme.colors.lighter_background || (theme.light ? "#F3F3F5" : "#1E1E22")
    readonly property color borderColor: theme.colors.selection || (theme.light ? "#D4D4D8" : "#34343C")
    readonly property color mutedColor: theme.colors.dark_foreground || theme.colors.muted || (theme.light ? "#52525B" : "#A1A1AA")
    readonly property color dangerColor: theme.colors.red || "#E5484D"
    readonly property color okColor: theme.colors.green || "#30A46C"
    readonly property color warnColor: theme.colors.yellow || "#E5A00D"

    // Audio playback stays behind a Loader so Qt Multimedia is never touched
    // until the user plays a preview.
    property bool playPending: false
    readonly property var player: audioLoader.item
    readonly property bool isPlaying: player ? Boolean(player.playing) : false
    readonly property int playPositionMs: player ? Number(player.positionMs) : 0
    readonly property int playDurationMs: {
        if (player && Number(player.durationMs) > 0)
            return Number(player.durationMs);
        return Math.round(backend.durationSec * 1000);
    }
    readonly property real playFraction: playDurationMs > 0 ? Math.min(1.0, playPositionMs / playDurationMs) : 0.0

    function formatTime(ms) {
        var lang = translator.language;
        void lang;
        var totalSec = Math.max(0, Math.floor(ms / 1000));
        var mins = Math.floor(totalSec / 60);
        var secs = totalSec % 60;
        var secStr = secs < 10 ? ("0" + secs.toLocaleString(Qt.locale(), "f", 0))
                               : secs.toLocaleString(Qt.locale(), "f", 0);
        return mins.toLocaleString(Qt.locale(), "f", 0) + ":" + secStr;
    }

    function formatNumber(val, decimals) {
        var lang = translator.language;
        void lang;
        return val.toLocaleString(Qt.locale(), "f", decimals);
    }

    function stageLabel(stageKey) {
        if (stageKey === "probing")
            return qsTr("Inspecting media…");
        if (stageKey === "extracting")
            return qsTr("Extracting audio…");
        if (stageKey === "denoising")
            return qsTr("Removing noise with DeepFilterNet3…");
        if (stageKey === "measuring")
            return qsTr("Analyzing loudness…");
        if (stageKey === "polishing")
            return qsTr("Polishing voice and leveling volume…");
        if (stageKey === "exporting")
            return qsTr("Exporting cleaned file…");
        return "";
    }

    function togglePlayback() {
        if (!backend.hasPreview || backend.processing)
            return;
        if (!audioLoader.active) {
            win.playPending = true;
            audioLoader.active = true;
        } else if (win.player) {
            win.player.togglePlay();
        }
    }

    function seekTo(fraction) {
        if (!backend.hasPreview || backend.processing)
            return;
        if (!audioLoader.active)
            audioLoader.active = true;
        if (win.player)
            win.player.seekToFraction(fraction);
    }

    function requestQuit() {
        if (backend.exporting) {
            quitDialog.open();
            return;
        }
        Qt.quit();
    }

    onClosing: function(close) {
        if (backend.exporting) {
            close.accepted = false;
            quitDialog.open();
        }
    }

    Loader {
        id: audioLoader
        active: false
        source: "qrc:/AudioPreview.qml"
        onLoaded: {
            if (win.playPending && win.player) {
                win.playPending = false;
                win.player.play();
            }
        }
    }

    Binding {
        target: audioLoader.item
        property: "originalSource"
        value: backend.originalAudioUrl
        when: audioLoader.item !== null
    }
    Binding {
        target: audioLoader.item
        property: "cleanedSource"
        value: backend.cleanedAudioUrl
        when: audioLoader.item !== null
    }
    Binding {
        target: audioLoader.item
        property: "listenCleaned"
        value: backend.listenCleaned
        when: audioLoader.item !== null
    }

    readonly property bool modalOpen: help.opened || quitDialog.opened

    Shortcut { sequence: "?"; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: !win.modalOpen; onActivated: win.requestQuit() }
    Shortcut { sequence: "O"; enabled: !win.modalOpen; onActivated: backend.openFileDialog() }
    Shortcut { sequence: "Space"; enabled: !win.modalOpen && backend.hasPreview && !backend.processing; onActivated: win.togglePlayback() }
    Shortcut { sequence: "Tab"; enabled: !win.modalOpen && backend.hasFile; onActivated: backend.toggleListenMode() }
    Shortcut { sequence: "1"; enabled: !win.modalOpen; onActivated: backend.selectPreset(0) }
    Shortcut { sequence: "2"; enabled: !win.modalOpen; onActivated: backend.selectPreset(1) }
    Shortcut { sequence: "3"; enabled: !win.modalOpen; onActivated: backend.selectPreset(2) }
    Shortcut { sequence: "4"; enabled: !win.modalOpen; onActivated: backend.selectPreset(3) }
    Shortcut { sequence: "-"; enabled: !win.modalOpen; onActivated: backend.setStrength(backend.strength - 10) }
    Shortcut { sequence: "+"; enabled: !win.modalOpen; onActivated: backend.setStrength(backend.strength + 10) }
    Shortcut { sequence: "="; enabled: !win.modalOpen; onActivated: backend.setStrength(backend.strength + 10) }
    Shortcut { sequence: "R"; enabled: !win.modalOpen && backend.hasFile && !backend.processing; onActivated: backend.reprocessNow() }
    Shortcut { sequence: "E"; enabled: !win.modalOpen && backend.hasPreview && !backend.processing && !backend.exporting; onActivated: backend.exportFileDialog() }
    Shortcut {
        sequence: "Escape"
        onActivated: {
            if (help.opened)
                help.close();
            else if (quitDialog.opened)
                quitDialog.close();
            else if (backend.processing)
                backend.cancelWork();
        }
    }

    Item {
        id: rootItem
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Missing dependency notice — never silently degrade.
            Rectangle {
                id: missingBanner
                objectName: "missingBanner"
                Layout.fillWidth: true
                visible: !backend.deepFilterAvailable || !backend.ffmpegAvailable
                implicitHeight: bannerRow.implicitHeight + 16
                color: Qt.rgba(win.warnColor.r, win.warnColor.g, win.warnColor.b, theme.light ? 0.16 : 0.14)

                RowLayout {
                    id: bannerRow
                    anchors.fill: parent
                    anchors.leftMargin: 20
                    anchors.rightMargin: 20
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    spacing: 12

                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        font.pixelSize: 13
                        text: !backend.ffmpegAvailable
                            ? qsTr("FFmpeg is not installed. Run: %1").arg("omarchy pkg add ffmpeg")
                            : qsTr("AI denoiser not installed. Run: %1").arg("omarchy pkg add deepfilternet-cli")
                    }

                    Button {
                        visible: backend.ffmpegAvailable && !backend.deepFilterAvailable
                        text: backend.copiedCommand ? qsTr("Copied") : qsTr("Copy command")
                        flat: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.copyInstallCommand()
                    }

                    Button {
                        text: qsTr("Retry")
                        flat: true
                        Material.roundedScale: theme.radius
                        focusPolicy: Qt.NoFocus
                        onClicked: backend.refreshTools()
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: backend.hasFile ? 1 : 0

                // Mode 0: Empty landing / drop state
                Item {
                    id: emptyPage
                    objectName: "emptyPage"

                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 28
                        radius: theme.radius
                        color: win.surfaceColor
                        border.color: dropArea.containsDrag ? theme.accent : win.borderColor
                        border.width: dropArea.containsDrag ? 2 : 1

                        ColumnLayout {
                            anchors.centerIn: parent
                            width: Math.min(parent.width - 64, 480)
                            spacing: 16

                            Image {
                                Layout.alignment: Qt.AlignHCenter
                                source: "qrc:/crisp.svg"
                                sourceSize.width: 64
                                sourceSize.height: 64
                                Layout.preferredWidth: 64
                                Layout.preferredHeight: 64
                            }

                            Label {
                                objectName: "emptyTitle"
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("Drop a video or audio file")
                                font.pixelSize: 24
                                font.bold: true
                                wrapMode: Text.Wrap
                            }

                            Label {
                                Layout.fillWidth: true
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("AI noise and echo cleanup, studio voice clarity, and consistent loudness. Originals are never modified.")
                                color: win.mutedColor
                                font.pixelSize: 14
                                wrapMode: Text.Wrap
                            }

                            Button {
                                id: openHeroButton
                                objectName: "openButton"
                                Layout.alignment: Qt.AlignHCenter
                                Layout.topMargin: 6
                                text: qsTr("Open File")
                                highlighted: true
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.openFileDialog()
                                contentItem: Label {
                                    text: openHeroButton.text
                                    font: openHeroButton.font
                                    color: theme.accentForeground
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    leftPadding: 12
                                    rightPadding: 12
                                }
                            }

                            Label {
                                Layout.fillWidth: true
                                Layout.topMargin: 8
                                horizontalAlignment: Text.AlignHCenter
                                text: qsTr("MP4 · MOV · MKV · WEBM · WAV · MP3 · M4A · FLAC")
                                color: win.mutedColor
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                            }

                            Label {
                                Layout.fillWidth: true
                                visible: backend.errorText.length > 0
                                horizontalAlignment: Text.AlignHCenter
                                text: backend.errorText
                                color: win.dangerColor
                                font.pixelSize: 13
                                wrapMode: Text.Wrap
                            }
                        }

                        Button {
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.margins: 12
                            text: qsTr("? Shortcuts")
                            flat: true
                            Material.roundedScale: theme.radius
                            focusPolicy: Qt.NoFocus
                            onClicked: help.open()
                        }
                    }
                }

                // Mode 1: Workspace with loaded file
                Item {
                    id: workspacePage
                    objectName: "workspacePage"

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 24
                        spacing: 16

                        // Header: file identity, specs, open/help actions
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 4

                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 10

                                    Label {
                                        objectName: "fileNameLabel"
                                        Layout.maximumWidth: Math.max(120, workspacePage.width - 260)
                                        text: backend.fileName
                                        font.pixelSize: 20
                                        font.bold: true
                                        elide: Text.ElideMiddle
                                    }

                                    Rectangle {
                                        implicitWidth: kindLabel.implicitWidth + 16
                                        implicitHeight: 24
                                        radius: Math.min(4, theme.radius)
                                        color: win.surfaceColor
                                        border.color: win.borderColor

                                        Label {
                                            id: kindLabel
                                            anchors.centerIn: parent
                                            font.pixelSize: 11
                                            font.bold: true
                                            color: win.mutedColor
                                            text: backend.hasVideo ? qsTr("Video") : qsTr("Audio")
                                        }
                                    }

                                    Item { Layout.fillWidth: true }
                                }

                                Label {
                                    Layout.fillWidth: true
                                    font.pixelSize: 13
                                    color: win.mutedColor
                                    elide: Text.ElideRight
                                    text: {
                                        var parts = [];
                                        parts.push(win.formatTime(Math.round(backend.durationSec * 1000)));
                                        if (backend.sampleRate > 0)
                                            parts.push(qsTr("%1 kHz").arg(win.formatNumber(backend.sampleRate / 1000.0, 1)));
                                        if (backend.channels === 1)
                                            parts.push(qsTr("Mono"));
                                        else if (backend.channels === 2)
                                            parts.push(qsTr("Stereo"));
                                        else if (backend.channels > 2)
                                            parts.push(qsTr("%1 ch").arg(win.formatNumber(backend.channels, 0)));
                                        if (backend.hasLoudnessStats) {
                                            parts.push(qsTr("%1 → %2 LUFS")
                                                           .arg(win.formatNumber(backend.inputLufs, 1))
                                                           .arg(win.formatNumber(backend.outputLufs, 1)));
                                        }
                                        return parts.join(" · ");
                                    }
                                }
                            }

                            Button {
                                text: qsTr("Open")
                                flat: true
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.openFileDialog()
                            }

                            Button {
                                text: "?"
                                flat: true
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                implicitWidth: 40
                                onClicked: help.open()
                            }
                        }

                        // Waveform & A/B comparison card
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            Layout.minimumHeight: 190
                            radius: theme.radius
                            color: win.surfaceColor
                            border.color: dropArea.containsDrag ? theme.accent : win.borderColor
                            border.width: dropArea.containsDrag ? 2 : 1

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.margins: 16
                                spacing: 12

                                // Top bar inside waveform card: A/B switcher + status
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    // Segmented A/B pill
                                    Rectangle {
                                        implicitWidth: abRow.implicitWidth + 6
                                        implicitHeight: 34
                                        radius: Math.min(4, theme.radius)
                                        color: theme.background
                                        border.color: win.borderColor

                                        RowLayout {
                                            id: abRow
                                            anchors.fill: parent
                                            anchors.margins: 3
                                            spacing: 3

                                            Rectangle {
                                                objectName: "originalTab"
                                                implicitWidth: origText.implicitWidth + 20
                                                Layout.fillHeight: true
                                                radius: Math.min(3, theme.radius)
                                                color: !backend.listenCleaned ? theme.accent : "transparent"

                                                Label {
                                                    id: origText
                                                    anchors.centerIn: parent
                                                    text: qsTr("Original")
                                                    font.pixelSize: 13
                                                    font.bold: !backend.listenCleaned
                                                    color: !backend.listenCleaned ? theme.accentForeground : theme.foreground
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: backend.setListenCleaned(false)
                                                }
                                            }

                                            Rectangle {
                                                objectName: "cleanedTab"
                                                implicitWidth: cleanText.implicitWidth + 20
                                                Layout.fillHeight: true
                                                radius: Math.min(3, theme.radius)
                                                color: backend.listenCleaned ? theme.accent : "transparent"

                                                Label {
                                                    id: cleanText
                                                    anchors.centerIn: parent
                                                    text: qsTr("Cleaned")
                                                    font.pixelSize: 13
                                                    font.bold: backend.listenCleaned
                                                    color: backend.listenCleaned ? theme.accentForeground : theme.foreground
                                                }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: backend.setListenCleaned(true)
                                                }
                                            }
                                        }
                                    }

                                    Item { Layout.fillWidth: true }

                                    Label {
                                        objectName: "stageLabel"
                                        font.pixelSize: 13
                                        color: backend.processing ? theme.accent : win.mutedColor
                                        text: backend.processing
                                            ? win.stageLabel(backend.stage)
                                            : (backend.hasPreview
                                               ? (backend.listenCleaned ? qsTr("Previewing cleaned audio")
                                                                        : qsTr("Previewing original audio"))
                                               : "")
                                    }

                                    Button {
                                        visible: backend.processing
                                        text: qsTr("Cancel")
                                        flat: true
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: backend.cancelWork()
                                    }
                                }

                                // Waveform canvas
                                Item {
                                    Layout.fillWidth: true
                                    Layout.fillHeight: true

                                    WaveformView {
                                        id: waveform
                                        anchors.fill: parent
                                        originalPeaks: backend.originalPeaks
                                        cleanedPeaks: backend.cleanedPeaks
                                        showCleaned: backend.listenCleaned
                                        positionFraction: win.playFraction
                                        accentColor: theme.accent
                                        foregroundColor: theme.foreground
                                        mutedColor: win.mutedColor
                                        interactive: backend.hasPreview && !backend.processing
                                        opacity: backend.processing ? 0.45 : 1.0
                                        onSeekRequested: function(fraction) { win.seekTo(fraction); }
                                    }

                                    ProgressBar {
                                        anchors.left: parent.left
                                        anchors.right: parent.right
                                        anchors.bottom: parent.bottom
                                        visible: backend.processing
                                        from: 0
                                        to: 1
                                        value: backend.progress
                                    }
                                }

                                // Transport controls
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 12

                                    Button {
                                        id: playButton
                                        objectName: "playButton"
                                        enabled: backend.hasPreview && !backend.processing
                                        text: win.isPlaying ? qsTr("Pause") : qsTr("Play")
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: win.togglePlayback()
                                    }

                                    Label {
                                        font.pixelSize: 13
                                        color: win.mutedColor
                                        text: win.formatTime(win.playPositionMs) + " / " + win.formatTime(win.playDurationMs)
                                    }

                                    Item { Layout.fillWidth: true }

                                    Button {
                                        enabled: backend.hasFile && !backend.processing
                                        text: qsTr("Re-run")
                                        flat: true
                                        Material.roundedScale: theme.radius
                                        focusPolicy: Qt.NoFocus
                                        onClicked: backend.reprocessNow()
                                    }
                                }
                            }
                        }

                        // Presets & fine-tuning panel
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: controlsCol.implicitHeight + 28
                            radius: theme.radius
                            color: win.surfaceColor
                            border.color: win.borderColor

                            ColumnLayout {
                                id: controlsCol
                                anchors.fill: parent
                                anchors.margins: 14
                                spacing: 12

                                // Preset buttons
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 8

                                    Repeater {
                                        model: [
                                            { idx: 0, label: qsTr("Enhance Voice") },
                                            { idx: 1, label: qsTr("Broadcast") },
                                            { idx: 2, label: qsTr("Clean & Natural") },
                                            { idx: 3, label: qsTr("Denoise Only") }
                                        ]

                                        delegate: Button {
                                            id: presetBtn
                                            required property var modelData
                                            readonly property bool selected: backend.preset === modelData.idx
                                            objectName: "presetButton_" + modelData.idx
                                            Layout.fillWidth: true
                                            text: modelData.label
                                            highlighted: selected
                                            flat: !selected
                                            Material.roundedScale: theme.radius
                                            focusPolicy: Qt.NoFocus
                                            onClicked: backend.selectPreset(modelData.idx)
                                            contentItem: Label {
                                                text: presetBtn.text
                                                font: presetBtn.font
                                                color: presetBtn.selected ? theme.accentForeground : theme.foreground
                                                horizontalAlignment: Text.AlignHCenter
                                                verticalAlignment: Text.AlignVCenter
                                                elide: Text.ElideRight
                                            }
                                        }
                                    }
                                }

                                // Strength slider + polish & loudness switches
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: 16

                                    Label {
                                        text: qsTr("Strength")
                                        font.pixelSize: 13
                                        color: win.mutedColor
                                    }

                                    Slider {
                                        id: strengthSlider
                                        objectName: "strengthSlider"
                                        Layout.fillWidth: true
                                        from: 0
                                        to: 100
                                        stepSize: 5
                                        value: backend.strength
                                        focusPolicy: Qt.NoFocus
                                        onMoved: backend.setStrength(Math.round(value))
                                    }

                                    Label {
                                        objectName: "strengthValue"
                                        Layout.preferredWidth: 44
                                        horizontalAlignment: Text.AlignRight
                                        font.pixelSize: 13
                                        font.bold: true
                                        text: qsTr("%1%").arg(win.formatNumber(backend.strength, 0))
                                    }

                                    CheckBox {
                                        objectName: "polishCheck"
                                        text: qsTr("Voice Polish")
                                        checked: backend.voicePolish
                                        focusPolicy: Qt.NoFocus
                                        onToggled: backend.setVoicePolish(checked)
                                    }

                                    CheckBox {
                                        objectName: "normalizeCheck"
                                        text: qsTr("Loudness")
                                        checked: backend.normalizeLoudness
                                        focusPolicy: Qt.NoFocus
                                        onToggled: backend.setNormalizeLoudness(checked)
                                    }
                                }
                            }
                        }

                        // Bottom action bar: status & export
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 12

                            Label {
                                objectName: "statusLabel"
                                Layout.fillWidth: true
                                font.pixelSize: 13
                                wrapMode: Text.Wrap
                                color: backend.errorText.length > 0
                                    ? win.dangerColor
                                    : (backend.exportedFileName.length > 0 ? win.okColor : win.mutedColor)
                                text: {
                                    if (backend.errorText.length > 0)
                                        return backend.errorText;
                                    if (backend.exporting)
                                        return qsTr("Exporting cleaned file…");
                                    if (backend.exportedFileName.length > 0)
                                        return qsTr("Saved %1").arg(backend.exportedFileName);
                                    if (backend.hasVideo && !backend.audioOnlyExport)
                                        return qsTr("Video stream is copied losslessly; only audio is cleaned.");
                                    return qsTr("Originals are never modified.");
                                }
                            }

                            CheckBox {
                                visible: backend.hasVideo
                                text: qsTr("Audio only")
                                checked: backend.audioOnlyExport
                                focusPolicy: Qt.NoFocus
                                onToggled: backend.setAudioOnlyExport(checked)
                            }

                            Button {
                                id: exportButton
                                objectName: "exportButton"
                                enabled: backend.hasPreview && !backend.processing && !backend.exporting
                                text: backend.exporting ? qsTr("Exporting…") : qsTr("Export…")
                                highlighted: true
                                Material.roundedScale: theme.radius
                                focusPolicy: Qt.NoFocus
                                onClicked: backend.exportFileDialog()
                                contentItem: Label {
                                    text: exportButton.text
                                    font: exportButton.font
                                    color: exportButton.enabled ? theme.accentForeground : win.mutedColor
                                    horizontalAlignment: Text.AlignHCenter
                                    verticalAlignment: Text.AlignVCenter
                                    leftPadding: 14
                                    rightPadding: 14
                                }
                            }
                        }
                    }
                }
            }
        }

        // Window-wide drag and drop for video and audio files.
        DropArea {
            id: dropArea
            anchors.fill: parent
            keys: ["text/uri-list"]
            onDropped: function(drop) {
                if (drop.hasUrls && drop.urls.length > 0) {
                    backend.openFile(drop.urls[0].toString());
                    drop.acceptProposedAction();
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }

        ColumnLayout {
            spacing: 10
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                text: qsTr("Keyboard Shortcuts")
                font.pixelSize: 16
                font.bold: true
                Layout.bottomMargin: 4
            }

            Repeater {
                model: [
                    { keys: "O", action: qsTr("Open a video or audio file") },
                    { keys: "Space", action: qsTr("Play or pause preview") },
                    { keys: "Tab", action: qsTr("Switch between Original and Cleaned") },
                    { keys: "1–4", action: qsTr("Choose a cleanup preset") },
                    { keys: "- / +", action: qsTr("Adjust cleanup strength") },
                    { keys: "R", action: qsTr("Re-run cleanup") },
                    { keys: "E", action: qsTr("Export cleaned file") },
                    { keys: "Esc", action: qsTr("Cancel cleanup or close dialog") },
                    { keys: "?", action: qsTr("Show or hide shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: 72
                        text: modelData.keys
                        color: theme.accent
                        font.bold: true
                    }
                    Label { text: modelData.action }
                }
            }
        }
    }

    Dialog {
        id: quitDialog
        objectName: "quitDialog"
        anchors.centerIn: Overlay.overlay
        modal: true
        title: qsTr("Export in progress")
        Material.roundedScale: theme.radius
        background: Rectangle {
            color: theme.background
            border.color: win.borderColor
            radius: theme.radius
        }
        standardButtons: Dialog.Cancel | Dialog.Ok
        onAccepted: Qt.quit()

        ColumnLayout {
            implicitWidth: 340
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("A cleaned file is still exporting. Closing the window will keep finishing the export in the background.")
            }
        }
    }
}
