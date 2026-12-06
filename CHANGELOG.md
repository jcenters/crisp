# Changelog

All notable changes to Crisp are documented in this file.

## [0.1.0] - 2026-12-06

### Added
- Standalone Omarchy desktop app (`crisp`) built with C++17 and Qt Quick (Material style), following Omarchy's theme, Hyprland rounding, and language live.
- AI speech denoising and echo cleanup via DeepFilterNet3 (`deep-filter` at 48 kHz with delay compensation).
- Studio voice polish pipeline (high-pass, de-click, vocal EQ, de-esser, compressor) and two-pass EBU R128 loudness normalization (`-16 LUFS` / `-14 LUFS`).
- Four presets (`Enhance Voice`, `Broadcast`, `Clean & Natural`, `Denoise Only`), strength slider (`0–100%`), and independent polish/loudness toggles.
- Overlaid before/after waveform viewer with click-and-drag scrubbing and instantaneous glitch-free A/B preview (`Tab`).
- Lossless video remuxing (`-c:v copy`) for MP4, MOV, MKV, WEBM, and M4V, plus standalone audio export (WAV, FLAC, MP3, M4A, Opus) with atomic file replacement.
- Headless CLI (`crisp clean`, `crisp inspect`, `crisp doctor`) with batch directory output and `--json` support.
- English, Danish, and Arabic (RTL) translation catalogs plus unit, offscreen UI, i18n, and headless CLI tests.
