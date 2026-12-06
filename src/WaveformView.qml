import QtQuick

Item {
    id: root

    property var originalPeaks: []
    property var cleanedPeaks: []
    property bool showCleaned: true
    property real positionFraction: 0.0
    property color accentColor: "#FFD60A"
    property color foregroundColor: "#FFFFFF"
    property color mutedColor: "#888888"
    property bool interactive: true

    signal seekRequested(real fraction)

    onOriginalPeaksChanged: canvas.requestPaint()
    onCleanedPeaksChanged: canvas.requestPaint()
    onShowCleanedChanged: canvas.requestPaint()
    onPositionFractionChanged: canvas.requestPaint()
    onAccentColorChanged: canvas.requestPaint()
    onForegroundColorChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Canvas {
        id: canvas
        anchors.fill: parent
        renderStrategy: Canvas.Cooperative

        onPaint: {
            var ctx = getContext("2d");
            ctx.clearRect(0, 0, width, height);
            if (width <= 0 || height <= 0)
                return;

            var primary = root.showCleaned ? root.cleanedPeaks : root.originalPeaks;
            var ghost = root.showCleaned ? root.originalPeaks : root.cleanedPeaks;
            var count = primary ? primary.length : 0;

            var midY = height * 0.5;
            var maxHalf = Math.max(8, height * 0.42);

            // Subtle baseline across the center.
            ctx.fillStyle = Qt.rgba(root.foregroundColor.r, root.foregroundColor.g, root.foregroundColor.b, 0.12);
            ctx.fillRect(0, midY - 0.5, width, 1);

            if (count === 0)
                return;

            var step = width / count;
            var barW = Math.max(2, Math.floor(step * 0.62));
            var playX = Math.max(0, Math.min(width, root.positionFraction * width));

            // Draw the opposite waveform softly behind so the user can see the
            // noise floor drop between Original and Cleaned.
            if (ghost && ghost.length === count) {
                ctx.fillStyle = Qt.rgba(root.mutedColor.r, root.mutedColor.g, root.mutedColor.b, 0.18);
                for (let g = 0; g < count; ++g) {
                    const gx = g * step + (step - barW) * 0.5;
                    const gh = Math.max(2, ghost[g] * maxHalf);
                    ctx.fillRect(gx, midY - gh, barW, gh * 2);
                }
            }

            const activeBase = root.showCleaned ? root.accentColor : root.foregroundColor;
            const playedColor = Qt.rgba(activeBase.r, activeBase.g, activeBase.b, 0.96);
            const unplayedColor = Qt.rgba(activeBase.r, activeBase.g, activeBase.b, 0.42);

            for (let i = 0; i < count; ++i) {
                const x = i * step + (step - barW) * 0.5;
                const amp = primary[i];
                const h = Math.max(2, amp * maxHalf);
                ctx.fillStyle = (x + barW * 0.5 <= playX) ? playedColor : unplayedColor;
                ctx.fillRect(x, midY - h, barW, h * 2);
            }

            // Crisp playhead marker.
            if (root.positionFraction > 0.0 || root.interactive) {
                ctx.fillStyle = root.showCleaned ? root.accentColor : root.foregroundColor;
                ctx.fillRect(Math.round(playX) - 1, 4, 2, height - 8);
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: root.interactive && ((root.cleanedPeaks && root.cleanedPeaks.length > 0)
                                      || (root.originalPeaks && root.originalPeaks.length > 0))
        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor

        function emitSeek(mouseX) {
            if (width <= 0)
                return;
            var f = Math.max(0.0, Math.min(1.0, mouseX / width));
            root.seekRequested(f);
        }

        onPressed: function(mouse) { emitSeek(mouse.x); }
        onPositionChanged: function(mouse) {
            if (pressed)
                emitSeek(mouse.x);
        }
    }
}
