import QtQuick
import QtMultimedia

// Lazy-loaded dual audio player for instantaneous, glitch-free A/B switching
// between Original and Cleaned previews. Kept behind a Loader so Qt Multimedia
// never probes hardware decoders at startup.
Item {
    id: root

    property url originalSource
    property url cleanedSource
    property bool listenCleaned: true

    readonly property bool playing: cleanedPlayer.playbackState === MediaPlayer.PlayingState
    readonly property int positionMs: cleanedPlayer.position
    readonly property int durationMs: Math.max(cleanedPlayer.duration, originalPlayer.duration)

    function togglePlay() {
        if (playing) {
            pause();
        } else {
            play();
        }
    }

    function play() {
        if (durationMs > 0 && positionMs >= durationMs - 80) {
            originalPlayer.position = 0;
            cleanedPlayer.position = 0;
        } else {
            originalPlayer.position = cleanedPlayer.position;
        }
        originalPlayer.play();
        cleanedPlayer.play();
    }

    function pause() {
        originalPlayer.pause();
        cleanedPlayer.pause();
    }

    function stop() {
        originalPlayer.stop();
        cleanedPlayer.stop();
    }

    function seekToFraction(fraction) {
        if (durationMs <= 0)
            return;
        var target = Math.round(Math.max(0.0, Math.min(1.0, fraction)) * durationMs);
        originalPlayer.position = target;
        cleanedPlayer.position = target;
    }

    onCleanedSourceChanged: {
        stop();
    }

    MediaPlayer {
        id: originalPlayer
        source: root.originalSource
        audioOutput: AudioOutput {
            muted: root.listenCleaned
            volume: 1.0
        }
    }

    MediaPlayer {
        id: cleanedPlayer
        source: root.cleanedSource
        audioOutput: AudioOutput {
            muted: !root.listenCleaned
            volume: 1.0
        }
        onPlaybackStateChanged: {
            if (playbackState === MediaPlayer.StoppedState)
                originalPlayer.stop();
        }
    }
}
