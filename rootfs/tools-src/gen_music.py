#!/usr/bin/env python3
# Original chiptune/piano-ish loop synthesized for SL-7500C. No copyrighted material.
# Chord progression Am - F - C - G, arpeggio + melody + bass, 44100 Hz mono 16-bit.
import math, struct, wave

SR = 44100
BPM = 112
BEAT = 60.0 / BPM
BARS = 8  # 8 bars of 4/4 -> ~17.1s, played twice with variation = ~34s

def freq(midi):
    return 440.0 * 2 ** ((midi - 69) / 12.0)

# chords: (bass root midi, chord tones midi)
CHORDS = [
    (45, [57, 60, 64]),  # Am
    (41, [53, 57, 60]),  # F
    (48, [55, 60, 64]),  # C
    (43, [55, 59, 62]),  # G
]
# melody per bar (midi, beats); 0 = rest. Original tune.
MELODY = [
    [(69,1),(72,1),(76,1.5),(74,0.5)],
    [(72,1),(69,1),(65,2)],
    [(67,1),(72,1),(76,1),(79,1)],
    [(74,1.5),(71,0.5),(67,2)],
    [(69,1),(72,1),(76,1),(81,1)],
    [(79,1),(76,1),(72,1),(69,1)],
    [(72,1),(74,1),(76,1),(74,1)],
    [(71,1),(67,1),(64,2)],
]

def render(second_pass=False):
    total_beats = BARS * 4
    n = int(total_beats * BEAT * SR)
    buf = [0.0] * n

    def note(midi, start_beat, dur_beats, amp, decay=2.2, harmonics=(1.0,0.45,0.18,0.07)):
        f = freq(midi)
        s0 = int(start_beat * BEAT * SR)
        length = int(dur_beats * BEAT * SR)
        for i in range(length):
            idx = s0 + i
            if idx >= n:
                break
            t = i / SR
            env = math.exp(-decay * t) * min(1.0, t / 0.005)
            v = 0.0
            for h, ha in enumerate(harmonics, 1):
                v += ha * math.sin(2 * math.pi * f * h * t)
            buf[idx] += amp * env * v

    for bar in range(BARS):
        bass, tones = CHORDS[bar % 4]
        base = bar * 4
        # bass on 1 and 3
        note(bass, base, 1.8, 0.42, decay=1.4, harmonics=(1.0,0.3,0.1))
        note(bass + 7, base + 2, 1.8, 0.30, decay=1.4, harmonics=(1.0,0.3,0.1))
        # arpeggio eighth notes
        arp = tones + [tones[1] + 12, tones[2], tones[1], tones[0] + 12]
        for step in range(8):
            m = arp[step % len(arp)] + (12 if second_pass and step % 2 else 0)
            note(m, base + step * 0.5, 0.55, 0.16, decay=3.0)
        # melody
        pos = base
        for midi, dur in MELODY[bar]:
            if midi:
                note(midi + (12 if second_pass and bar >= 4 else 0), pos, dur * 0.95, 0.38, decay=1.6)
            pos += dur
    return buf

samples = render(False) + render(True)
# gentle fade out at very end
fade = SR // 2
for i in range(fade):
    samples[-1 - i] *= i / fade
peak = max(abs(s) for s in samples) or 1.0
scale = 0.85 * 32767 / peak
frames = b''.join(struct.pack('<h', max(-32768, min(32767, int(s * scale)))) for s in samples)

import sys
out = sys.argv[1] if len(sys.argv) > 1 else 'zaurus-loop.wav'
with wave.open(out, 'wb') as w:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(SR)
    w.writeframes(frames)
print(out, len(samples) / SR, 'seconds', len(frames) + 44, 'bytes')
