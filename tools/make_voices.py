#!/usr/bin/env python3
# Hush Money - pay off the witness before they tell the guards, in Skyrim Special Edition.
# Copyright (C) 2026 evodube. GPL-3.0 (LICENSE.txt).

"""Writes a silent voice file for every Hush Money line (tools/voice_lines.txt, from make_esp.py) in every people voice
type of Skyrim.esm (tools/voicetypes.txt): Sound\\Voice\\HushMoney.esp\\<voice type>\\<line>.wav. A line with no voice
file is skipped in a blink; a silent one as long as the line keeps its subtitle up long enough to read.

Usage: python3 tools/make_voices.py <Data folder to write into>   (the CI's package does this)
"""
import os, struct, sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
RATE = 8000   # (silence: the lowest common rate keeps the 700 files small)


def wav(seconds):
    data = b"\0" * (int(RATE * seconds) * 2)
    return (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVEfmt " +
            struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16) + b"data" + struct.pack("<I", len(data)) + data)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    types = [l.strip() for l in open(os.path.join(TOOLS, "voicetypes.txt")) if l.strip() and not l.startswith("#")]
    lines = [l.split() for l in open(os.path.join(TOOLS, "voice_lines.txt")) if l.strip()]
    root = os.path.join(sys.argv[1], "Sound", "Voice", "HushMoney.esp")
    for t in types:
        os.makedirs(os.path.join(root, t), exist_ok=True)
        for name, secs in lines:
            open(os.path.join(root, t, name), "wb").write(wav(float(secs)))
    print(f"{len(lines)} silent lines in {len(types)} voice types")


if __name__ == "__main__":
    main()
