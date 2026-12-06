#!/usr/bin/env python3
"""Headless CLI tests for crisp (runs with no display)."""

import json
import os
import stat
import subprocess
import sys
import tempfile
from pathlib import Path


def make_fake_deep_filter(directory: Path) -> Path:
    script = directory / "deep-filter"
    script.write_text(
        "#!/bin/bash\n"
        "set -e\n"
        "out='out'\n"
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
        "done\n",
        encoding="utf-8",
    )
    script.chmod(script.stat().st_mode | stat.S_IXUSR)
    return script


def run_crisp(binary: str, args: list[str], env: dict[str, str]) -> subprocess.CompletedProcess:
    return subprocess.run(
        [binary, *args],
        env=env,
        capture_output=True,
        text=True,
        timeout=30,
    )


def main() -> int:
    binary = sys.argv[1]

    # Strip display variables to prove CLI commands need no Wayland/X11 server.
    base_env = os.environ.copy()
    for var in ("DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM"):
        base_env.pop(var, None)

    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = Path(tmp)
        fake_df = make_fake_deep_filter(tmp_dir)
        env = base_env.copy()
        env["CRISP_DEEP_FILTER"] = str(fake_df)

        # --help and --version
        res = run_crisp(binary, ["--help"], env)
        assert res.returncode == 0, res.stderr
        assert "crisp clean" in res.stdout

        res = run_crisp(binary, ["--version"], env)
        assert res.returncode == 0, res.stderr
        assert "crisp " in res.stdout

        # doctor --json (ok with fake deep-filter, fails when missing)
        res = run_crisp(binary, ["doctor", "--json"], env)
        assert res.returncode == 0, res.stderr
        doc = json.loads(res.stdout)
        assert doc["ok"] is True
        assert doc["deep_filter"] == str(fake_df)

        missing_env = base_env.copy()
        missing_env["CRISP_DEEP_FILTER"] = str(tmp_dir / "nope")
        res = run_crisp(binary, ["doctor", "--json"], missing_env)
        assert res.returncode == 1
        doc = json.loads(res.stdout)
        assert doc["ok"] is False
        assert "deepfilternet-cli" in doc["install_hint"]

        # Create synthetic video + audio samples
        sample_mp4 = tmp_dir / "clip.mp4"
        subprocess.run(
            [
                "ffmpeg", "-y", "-v", "error",
                "-f", "lavfi", "-i", "color=c=black:s=160x90:r=15:d=0.5",
                "-f", "lavfi", "-i", "sine=frequency=350:duration=0.5:sample_rate=48000",
                "-c:v", "mpeg4", "-c:a", "aac", "-b:a", "96k", str(sample_mp4),
            ],
            check=True,
        )

        sample_wav = tmp_dir / "note.wav"
        subprocess.run(
            [
                "ffmpeg", "-y", "-v", "error",
                "-f", "lavfi", "-i", "sine=frequency=260:duration=0.5:sample_rate=48000",
                "-acodec", "pcm_s16le", str(sample_wav),
            ],
            check=True,
        )

        # inspect --json
        res = run_crisp(binary, ["inspect", str(sample_mp4), "--json"], env)
        assert res.returncode == 0, res.stderr
        inspected = json.loads(res.stdout)
        assert inspected["ok"] is True
        assert inspected["has_video"] is True
        assert inspected["has_audio"] is True

        # clean single video (lossless video remux)
        res = run_crisp(binary, ["clean", str(sample_mp4), "--json"], env)
        assert res.returncode == 0, res.stderr
        cleaned = json.loads(res.stdout)
        assert cleaned["ok"] is True
        out_mp4 = Path(cleaned["files"][0]["output"])
        assert out_mp4.name == "clip_clean.mp4"
        assert out_mp4.exists()
        assert cleaned["files"][0]["remuxed_video"] is True

        # Second run without --overwrite must refuse to clobber existing output
        res = run_crisp(binary, ["clean", str(sample_mp4), "--json"], env)
        assert res.returncode == 1
        assert "overwrite" in res.stdout.lower()

        # With --overwrite it succeeds
        res = run_crisp(binary, ["clean", str(sample_mp4), "--overwrite", "--preset", "broadcast", "--json"], env)
        assert res.returncode == 0, res.stderr

        # Batch clean into output directory with --audio-only
        out_dir = tmp_dir / "batch_out"
        res = run_crisp(
            binary,
            ["clean", str(sample_mp4), str(sample_wav), "-o", str(out_dir), "--audio-only", "--json"],
            env,
        )
        assert res.returncode == 0, res.stderr
        batch = json.loads(res.stdout)
        assert batch["ok"] is True
        assert len(batch["files"]) == 2
        assert (out_dir / "clip_clean.wav").exists()
        assert (out_dir / "note_clean.wav").exists()

    return 0


if __name__ == "__main__":
    sys.exit(main())
