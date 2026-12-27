#!/usr/bin/env python3
"""Makes the Home Menu banner's sound (meta/banner.wav): a few bubbles, then a soft chord.

    python3 tools/make_banner_sound.py meta/banner.wav

The Home Menu allows at most 3 seconds.
"""
import math
import struct
import sys
import wave

RATE = 32000
LENGTH = 2.6


def main():
    n = int(RATE * LENGTH)
    left, right = [0.0] * n, [0.0] * n

    def add(start, length, level, pan, wave_at):
        first = int(start * RATE)
        for i in range(min(int(length * RATE), n - first)):
            v = wave_at(i / RATE) * level * min(1.0, i / (0.004 * RATE))
            left[first + i] += v * (1.0 - pan)
            right[first + i] += v * (1.0 + pan)

    # A bubble: a short tone sliding up.
    for start, pitch, pan in ((0.00, 420, -0.4), (0.11, 560, 0.3), (0.20, 480, -0.1), (0.31, 700, 0.5)):
        add(start, 0.12, 0.26, pan, lambda t, p=pitch: math.sin(2 * math.pi * (p * t + p * 4 * t * t)) * math.exp(-t * 30))
    # The chord, a note after the other: D, F sharp, A, C sharp, E.
    for k, pitch in enumerate((293.66, 369.99, 440.0, 554.37, 659.26)):
        add(0.42 + k * 0.085, 2.1, 0.13, (k - 2) * 0.22,
            lambda t, p=pitch: (math.sin(2 * math.pi * p * t) + 0.35 * math.sin(4 * math.pi * p * t) * math.exp(-t * 5)
                                + 0.12 * math.sin(6 * math.pi * p * t) * math.exp(-t * 9)) * math.exp(-t * 2.4))
    data = bytearray()
    for i in range(n):
        fade = min(1.0, (n - i) / (0.35 * RATE))
        for side in (left, right):
            data += struct.pack("<h", int(max(-1.0, min(1.0, side[i] * fade)) * 32000))
    with wave.open(sys.argv[1], "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(bytes(data))
    print("loudest", round(max(map(abs, left + right)), 2))


if __name__ == "__main__":
    main()
