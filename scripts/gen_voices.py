#!/usr/bin/env python3
"""Synthesise the game's spoken dialogue (assets/voice/lines.txt -> assets/audio/voice/<clip>.wav).

Uses Kokoro-82M (Apache-2.0) through kokoro-onnx, entirely offline. The clips are committed, so neither the
game nor a player needs this script, the model or Python. Run it when a line changes:

    scripts/gen_voices.sh            # sets up the tools on first use, then renders every line
    scripts/gen_voices.sh vance_hq   # only clips whose name starts with this

Needs: .cache/tts/model/kokoro-v1.0.onnx and voices-v1.0.bin (see scripts/gen_voices.sh for the download).
"""
import os
import sys
import wave

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODEL = os.path.join(ROOT, ".cache/tts/model/kokoro-v1.0.onnx")
VOICES = os.path.join(ROOT, ".cache/tts/model/voices-v1.0.bin")
LINES = os.path.join(ROOT, "assets/voice/lines.txt")
OUT = os.path.join(ROOT, "assets/audio/voice")

SR = 24000          # Kokoro's native rate; the game resamples on load
MAX_SPEEDUP = 1.18  # never rush a line faster than this to fit its window
PEAK = 0.89         # about -1 dBFS

# speaker -> (Kokoro voice, speed, lang, description)
SPEAKERS = {
    # Operations Manager Maya Vance: American, calm and authoritative.
    "vance": ("af_heart", 1.0, "en-us"),
}


def parse_lines():
    clips = []
    with open(LINES, encoding="utf-8") as f:
        for n, raw in enumerate(f, 1):
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            parts = [p.strip() for p in line.split("|")]
            if len(parts) not in (4, 5):
                sys.exit(f"{LINES}:{n}: expected 4 or 5 '|'-separated fields, got {len(parts)}")
            clip, speaker, subtitle, spoken = parts[:4]
            limit = float(parts[4]) if len(parts) == 5 else None
            if speaker not in SPEAKERS:
                sys.exit(f"{LINES}:{n}: unknown speaker '{speaker}'")
            clips.append((clip, speaker, subtitle, spoken, limit))
    return clips


def trim(samples, floor=0.004, pad=int(0.06 * SR)):
    loud = np.flatnonzero(np.abs(samples) > floor)
    if loud.size == 0:
        return samples
    a = max(0, loud[0] - pad)
    b = min(len(samples), loud[-1] + pad)
    return samples[a:b]


def finish(samples):
    """Trim silence, tidy the ends and bring the peak to a steady level."""
    s = trim(samples.astype(np.float32))
    # remove DC and rumble below 70 Hz (a one-pole high-pass), which speech does not need
    a = np.exp(-2.0 * np.pi * 70.0 / SR)
    out = np.empty_like(s)
    prev_x = prev_y = 0.0
    for i, x in enumerate(s):
        prev_y = a * (prev_y + x - prev_x)
        prev_x = x
        out[i] = prev_y
    s = out
    fade = int(0.012 * SR)
    s[:fade] *= np.linspace(0.0, 1.0, fade)
    s[-fade:] *= np.linspace(1.0, 0.0, fade)
    peak = float(np.max(np.abs(s))) or 1.0
    return s * (PEAK / peak)


def write_wav(path, samples):
    pcm = (np.clip(samples, -1.0, 1.0) * 32767.0).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(pcm.tobytes())


def main():
    from kokoro_onnx import Kokoro

    prefix = sys.argv[1] if len(sys.argv) > 1 else ""
    os.makedirs(OUT, exist_ok=True)
    kokoro = Kokoro(MODEL, VOICES)
    failed = False
    for clip, speaker, subtitle, spoken, limit in parse_lines():
        if not clip.startswith(prefix):
            continue
        voice, speed, lang = SPEAKERS[speaker]
        samples, rate = kokoro.create(spoken, voice=voice, speed=speed, lang=lang)
        assert rate == SR, rate
        out = finish(samples)
        dur = len(out) / SR
        note = ""
        if limit is not None and dur > limit:
            need = speed * dur / limit
            if need > speed * MAX_SPEEDUP:
                note = f"  ** TOO LONG for {limit:.1f}s even at {MAX_SPEEDUP}x (would need {need / speed:.2f}x)"
                failed = True
            else:
                samples, _ = kokoro.create(spoken, voice=voice, speed=need * 1.01, lang=lang)
                out = finish(samples)
                dur = len(out) / SR
                note = f"  (sped up {need / speed:.2f}x to fit {limit:.1f}s)"
        write_wav(os.path.join(OUT, clip + ".wav"), out)
        print(f"{clip:28s} {dur:5.2f}s  window {limit if limit is not None else '-'}{note}")
    if failed:
        sys.exit("some lines do not fit their window: shorten the text or lengthen the window")


if __name__ == "__main__":
    main()
