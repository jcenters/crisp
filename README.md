# Crisp

![Crisp window showing overlaid before/after audio waveforms and Enhance Voice controls](docs/screenshot.png)

Standalone, local **Enhance Voice** audio cleanup for Linux — built for [Omarchy](https://omarchy.org).

Drop in a video or voice recording, audition **Original** vs **Cleaned** instantaneously, and export with lossless video remuxing. No cloud uploads, no subscriptions, and originals are never modified.

## Features

- **AI noise & echo removal** — Powered by [DeepFilterNet3](https://github.com/Rikorose/DeepFilterNet) (`deep-filter` at 48 kHz with `-D` delay compensation so video lip-sync stays locked).
- **Studio voice polish** — Rumble high-pass, de-click, vocal warmth & presence EQ, de-essing, and smooth vocal compression via FFmpeg.
- **Two-pass EBU R128 loudness leveling** — Consistent `-16 LUFS` (video/web) or `-14 LUFS` (broadcast/podcast) output with live before → after LUFS readout.
- **Lossless video remux** — Copies video and subtitle streams untouched (`-c:v copy`) for `.mp4`, `.mov`, `.mkv`, `.webm`, and `.m4v`, or exports clean standalone audio (`.wav`, `.flac`, `.mp3`, `.m4a`, `.opus`).
- **Instant A/B preview** — Synchronized dual playback (`Tab` switches live between Original and Cleaned with zero seek glitch) over an overlaid before/after waveform.
- **Omarchy native** — Single C++/Qt Quick binary that follows your Omarchy theme, Hyprland corner rounding, and desktop language live, plus a headless CLI for batch scripts and agents.

## Install on Omarchy

### 1. Install dependencies

```bash
omarchy pkg add base-devel cmake qt6-base qt6-declarative qt6-multimedia qt6-svg qt6-wayland ffmpeg deepfilternet-cli
```

### 2. Build and install

```bash
git clone https://github.com/jcenters/crisp.git
cd crisp
./bin/build
cmake --install build --prefix ~/.local
```

Crisp will appear in the Omarchy app launcher (`Super + Space`) and on your `PATH` as `crisp`. Verify all tools are found with:

```bash
crisp doctor
```

## Presets

| Preset | Key | Strength | Voice Polish | Loudness Target | Best for |
| --- | --- | --- | --- | --- | --- |
| **Enhance Voice** | `1` | 75% | On | `-16 LUFS` | Talking-head videos, screen recordings, general speech |
| **Broadcast** | `2` | 85% | On (warmer & punchier) | `-14 LUFS` | Podcasts, voiceovers, streaming clips |
| **Clean & Natural** | `3` | 60% | Off (gentle high-pass only) | `-16 LUFS` | Preserving natural mic tone while stripping noise |
| **Denoise Only** | `4` | 75% | Off | Off | Pure AI noise suppression before editing in a DAW |

Every preset can be fine-tuned with the **Strength** slider (`0–100%`) and individual **Voice Polish** and **Loudness** toggles.

## Desktop Usage & Shortcuts

Launch **Crisp** from `Super + Space`, or open a file directly from your terminal:

```bash
crisp
crisp clip.mp4
```

| Key | Action |
| --- | --- |
| `O` | Open a video or audio file |
| `Space` | Play or pause preview |
| `Tab` | Switch between Original and Cleaned (A/B) |
| `1`–`4` | Choose cleanup preset |
| `-` / `+` | Adjust cleanup strength |
| `R` | Re-run cleanup |
| `E` | Export cleaned file |
| `Esc` | Cancel cleanup or close dialog |
| `?` | Show or hide shortcuts |
| `Q` | Quit |

## CLI Usage (Headless & Batch)

Every CLI subcommand runs without a display (`QT_QPA_PLATFORM=offscreen`) and supports `--json` for scripts and automation.

```bash
# Clean a video (copies video losslessly -> clip_clean.mp4)
crisp clean clip.mp4

# Broadcast preset with custom strength and output path
crisp clean interview.mov --preset broadcast --strength 85 -o interview_studio.mov

# Batch clean multiple files into a directory
crisp clean *.mp4 -o cleaned/

# Export cleaned audio only from a video
crisp clean talk.mp4 --audio-only -o talk_voice.wav

# Disable voice polish or loudness leveling
crisp clean raw.wav --no-polish --no-normalize

# Inspect a file or check tool status
crisp inspect clip.mp4 --json
crisp doctor --json
```

## Development & Tests

```bash
./bin/build          # Release build into build/
./bin/test           # Build + run C++ unit, offscreen UI, i18n, and CLI tests
./bin/test -V        # Verbose test output
```

## License

MIT — see [LICENSE](LICENSE).
