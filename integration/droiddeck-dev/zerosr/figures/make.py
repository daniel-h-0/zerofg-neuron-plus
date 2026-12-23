#!/usr/bin/env python3
"""Draw the figures of ../TEMPORAL.md and the overview in ../README.md.

  make.py                 the drawings and charts (SVG), from the numbers below and in the shaders
  make.py pictures ROOT   the crops, the sample maps and the animation (PNG, GIF) from the bench's
                          own scenes: ROOT/seq from temporal_bench/render.cpp, ROOT/bin/CHAIN (CHAIN=chain)
                          from temporal_bench/build_chain.sh. No game picture is used. town_p480 and
                          forest_p120 are render.cpp's pan with fps=480 and fps=120.

What the shaders say is read from them, so a changed constant changes its chart. What was
measured stands here with its date.
"""
import math
import os
import re
import subprocess
import sys
import tempfile
from html import escape
from pathlib import Path

HERE = Path(__file__).resolve().parent
COMP = HERE.parent / 'compositor'

# --- measured ------------------------------------------------------------------------------
# One pixel of the aerial on the F/A-18F's back (Ace Combat 7, level flight, 2026-12-22), luma of
# 255 in 16 frames in a row: as the game drew it, as shown before the repeat test, as shown with it.
AERIAL = {'In the game\'s frame': [88, 146, 139, 130, 82, 143, 138, 128, 88, 146, 139, 130, 82, 143, 138, 128],
          'Shown before': [90, 132, 138, 112, 84, 133, 138, 118, 90, 132, 138, 112, 84, 133, 138, 118],
          'Shown now': [116, 118, 118, 118, 117, 118, 118, 118, 116, 118, 118, 118, 117, 118, 118, 118]}
# Thor (Adreno 740 at 615 MHz), 1280 x 720 to 1920 x 1080, grid=off, medians in microseconds, 2026-12-22.
COST = [('Pyramid', '640 × 360 down to 80 × 45', 'Shrinks this frame, for the search', 112 + 23 + 11 + 7),
        ('Search', 'per 16 × 16 pixels', 'Finds each tile\'s motion, whole texels', 108 + 23 + 29),
        ('Fit', 'per 16 × 16 pixels', 'Two least-squares steps, then a vote', 57 + 19 + 55 + 21),
        ('Phase', '7 texels', 'Which jitter phase is really shown?', 12 + 25),
        ('Smooth', 'per 16 × 16 pixels', 'Neighbouring tiles settle on a motion', 20),
        ('Half', 'per 2 × 2 pixels', 'Motion, trust and colour range', 253),
        ('Accumulate', '1920 × 1080', 'Adds the samples, writes the picture', 449)]
# temporal_bench/score.py, mean of the nine made sequences, 2026-12-22: error and flicker, 0 to 255, by content.
SCORES = {'All': ((7.8, 6.2), (8.0, 7.7), (7.3, 5.6)), 'Foliage': ((13.0, 10.4), (13.0, 12.4), (12.1, 9.1)),
          'Wires': ((14.8, 11.8), (15.7, 17.8), (12.4, 11.8)), 'People': ((4.4, 4.6), (4.7, 5.0), (4.7, 4.5)),
          'Held items': ((3.9, 1.2), (3.8, 4.1), (2.9, 2.3)), 'HUD': ((7.4, 6.3), (9.8, 12.4), (8.4, 9.2))}
# Thor, resident worker alone, 1080p, x2, mode 70, corner 1, 4 workers: recordings of Skyrim at 40 fps, 2026-12-23. Milliseconds a pair,
# median and longest of 39, with the worker of Zero 08 and with the present one. The held-weapon kernel at the picture's edge is not in yet.
PANS = [('Slow pan', '40 % stick', (6.8, 7.5), (6.9, 7.6)), ('Medium pan', '55 % stick', (14.5, 17.8), (7.2, 7.7)),
        ('Fast pan', '85 % stick', (20.7, 23.1), (9.2, 11.3)), ('Fastest pan', 'full stick', (24.1, 28.9), (12.2, 16.1)),
        ('Flick', 'from rest to full', (22.6, 29.1), (10.9, 16.8)), ('Diagonal', 'both axes', (20.8, 22.4), (9.1, 11.1)),
        ('Looking up', '', (21.2, 21.9), (11.2, 11.9)), ('Walk and turn', '', (21.2, 22.2), (11.2, 11.7))]
ARMS = ('Spatial only', 'Older: two stages', 'Accumulator')
# --------------------------------------------------------------------------------------------

BACK, INK, SOFT, LINE, PANEL = '#0d1929', '#f2f7ff', '#bdd0e5', '#405673', '#16263c'
BLUE, ORANGE, GREEN = '#3987e5', '#d95926', '#199e70'       # validated together on BACK
PHASE = [(-2, -6), (6, -2), (-6, 2), (2, 6)]                 # RGSS 4, sixteenths of a pixel (jitter_trial_layer.c)


def constant(shader, name):
    text = (COMP / shader).read_text(encoding='utf-8')
    return float(re.search(rf'\b{name} = ([0-9.]+)', text).group(1))


class Svg:
    def __init__(self, w, h, title, desc):
        self.w, self.h, self.out = w, h, []
        self.head = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}" role="img" aria-labelledby="title desc">\n'
                     f'  <title id="title">{escape(title)}</title>\n  <desc id="desc">{escape(desc)}</desc>\n'
                     f'  <defs><marker id="tip" viewBox="0 0 8 8" refX="7" refY="4" markerWidth="7" markerHeight="7" orient="auto-start-reverse"><path d="M0 0L8 4L0 8Z" fill="{SOFT}"/></marker></defs>\n'
                     f'  <rect width="{w}" height="{h}" rx="16" fill="{BACK}"/>\n  <g font-family="Arial, Helvetica, sans-serif" fill="{INK}">\n')

    def add(self, s):
        self.out.append('    ' + s)

    def text(self, x, y, s, size=20, fill=INK, anchor='start', bold=False, extra=''):
        self.add(f'<text x="{x:g}" y="{y:g}" font-size="{size}" fill="{fill}"' + (f' text-anchor="{anchor}"' if anchor != 'start' else '') +
                 (' font-weight="bold"' if bold else '') + extra + f'>{escape(s)}</text>')

    def top(self, title, sub):
        self.text(42, 57, title, 32, bold=True)
        self.text(42, 94, sub, 20, SOFT)

    def rect(self, x, y, w, h, fill=PANEL, rx=4, stroke=None, sw=1.5, extra=''):
        self.add(f'<rect x="{x:g}" y="{y:g}" width="{w:g}" height="{h:g}" rx="{rx}" fill="{fill}"' + (f' stroke="{stroke}" stroke-width="{sw}"' if stroke else '') + extra + '/>')

    def path(self, d, stroke=SOFT, sw=2, fill='none', extra=''):
        self.add(f'<path d="{d}" stroke="{stroke}" stroke-width="{sw}" fill="{fill}"{extra}/>')

    def arrow(self, d, sw=2, dash=False):
        self.path(d, SOFT, sw, extra=' marker-end="url(#tip)"' + (' stroke-dasharray="6 6"' if dash else ''))

    def dot(self, x, y, r, fill, ring=BACK):
        self.add(f'<circle cx="{x:g}" cy="{y:g}" r="{r:g}" fill="{fill}" stroke="{ring}" stroke-width="2"/>')

    def box(self, x, y, w, h, head, *lines, accent=None):
        self.rect(x, y, w, h, PANEL, 8, accent or LINE, 2)
        self.text(x + 16, y + 30, head, 20, bold=True)
        for i, s in enumerate(lines):
            self.text(x + 16, y + 56 + 23 * i, s, 17, SOFT)

    def save(self, name):
        (HERE / name).write_text(self.head + '\n'.join(self.out) + '\n  </g>\n</svg>\n', encoding='utf-8')
        print(name)


def overview():
    s = Svg(1080, 620, 'The stages of ZeroSR, and Neuron+ after them', 'Three lanes: the game, the GPU in the compositor, the NPU. The jitter layer shifts each frame in the game. The compositor '
            'upscales it with a correction from a small network on the NPU, adds it to the frames before in the accumulator and sharpens the picture shown. Two finished pictures go to '
            'Neuron+ on the NPU, which makes the ones between. All of them go to the panel in order.')
    s.top('The four stages of ZeroSR, and Neuron+ after them', 'Orange runs in the game, blue on the GPU in the compositor, green on the NPU.')
    for y, name in ((128, 'Game'), (276, 'GPU'), (462, 'NPU')):
        s.rect(24, y, 1032, 132 if name != 'GPU' else 170, '#101f33', 10)
        s.text(44, y + 28, name, 17, SOFT, bold=True)
    s.box(108, 146, 190, 96, '1 · Jitter', 'shifts the 3D scene', 'by part of a pixel', accent=ORANGE)
    s.box(108, 312, 190, 96, '2 · Spatial', 'upscales this frame', '1280 × 720 to 1080p', accent=BLUE)
    s.box(348, 312, 190, 96, '3 · Temporal', 'adds it to the', 'frames before', accent=BLUE)
    s.box(588, 312, 170, 96, '4 · Sharpen', 'only what', 'is shown', accent=BLUE)
    s.box(866, 312, 172, 96, 'Pacing', 'real and generated', 'frames in order', accent=BLUE)
    s.box(108, 480, 190, 96, 'Small network', 'corrects each', 'pixel\'s brightness', accent=GREEN)
    s.box(666, 480, 262, 96, 'Neuron+', 'motion and new pictures', 'from two finished ones', accent=GREEN)
    s.arrow('M180 242V308')
    s.text(168, 268, 'frame', 16, SOFT, 'end')
    s.arrow('M298 194H429C441 194 443 200 443 210V308')
    s.text(455, 268, 'which shift it was drawn with', 16, SOFT)
    s.arrow('M170 408V476')
    s.arrow('M236 476V412')
    s.arrow('M298 360H344')
    s.arrow('M538 360H584')
    s.arrow('M758 360H862')
    s.arrow('M700 408V476')
    s.text(688, 456, 'two finished pictures', 16, SOFT, 'end')
    s.arrow('M900 476V412')
    s.text(888, 456, 'generated', 16, SOFT, 'end')
    s.save('overview.svg')


def frame():
    s = Svg(1080, 620, 'From the game to the panel', 'The layer shifts what the game draws by a part of a pixel and writes down by how much. The compositor checks that and adds the '
            'frame to its accumulated picture on the GPU. The network on the NPU corrects the spatial picture, and Neuron+ on the NPU makes the frames between.')
    s.top('One frame, from the game to the panel', 'Orange runs in the game, blue on the GPU in the compositor, green on the NPU.')
    s.box(42, 296, 270, 100, 'Game', 'draws at 1280 × 720,', 'one sample a pixel', accent=ORANGE)
    s.box(430, 296, 270, 100, 'Accumulator', 'adds the frame\'s samples', 'to the picture so far', accent=BLUE)
    s.box(810, 296, 228, 100, 'Neuron+', 'makes frames between', 'two finished ones', accent=GREEN)
    s.box(236, 130, 270, 100, 'Spatial network', 'a correction for each', 'output pixel', accent=GREEN)
    s.box(42, 470, 270, 100, 'Jitter layer', 'shifts the 3D scene by up to', '⅜ of a pixel, 4 ways in turn', accent=ORANGE)
    s.box(376, 470, 270, 100, 'Phase ledger', 'shared memory: which shift', 'each frame was drawn with', accent=ORANGE)
    s.box(710, 470, 328, 100, 'Label check', 'does the picture really move', 'as the ledger says?', accent=BLUE)
    s.arrow('M312 346H426')
    s.text(369, 334, 'frame', 16, SOFT, 'middle')
    s.arrow('M700 346H806')
    s.text(752, 334, 'finished', 16, SOFT, 'middle')
    s.arrow('M120 296V200C120 186 128 180 142 180H232')
    s.arrow('M506 180H546C560 180 566 186 566 200V292')
    s.arrow('M177 470V400')
    s.arrow('M312 520H372')
    s.arrow('M646 520H706')
    s.arrow('M780 470V446C780 434 774 430 762 430H584C572 430 566 424 566 412V400')
    s.arrow('M924 296V240')
    s.text(924, 208, 'panel', 22, INK, 'middle', True)
    s.save('frame.svg')


def jitter():
    s = Svg(1080, 560, 'Where the samples of four frames lie', 'In one frame every source pixel is sampled at one place. The next three frames sample it at three other places, so after four '
            'frames the finer output grid has samples nearly everywhere.')
    s.top('Four frames see four places in every source pixel', 'Solid lines: 3 × 3 source pixels. Dashed: the output pixels at 1.5 ×.')
    for k, (x0, title, n) in enumerate(((150, 'One frame', 1), (590, 'Four frames', 4))):
        side, u = 340, 340 / 3
        s.rect(x0, 160, side, side, PANEL, 0)
        for i in range(1, 9):
            if i * u / 1.5 < side - 1:
                a = i * u / 1.5
                s.path(f'M{x0 + a:.1f} 160v{side}M{x0} {160 + a:.1f}h{side}', '#7d97b8', 1.4, extra=' stroke-dasharray="4 5"')
        for i in range(4):
            s.path(f'M{x0 + i * u:.1f} 160v{side}M{x0} {160 + i * u:.1f}h{side}', SOFT, 2.2)
        for p in range(n):
            for i in range(9):
                cx, cy = x0 + (i % 3 + .5 - PHASE[p][0] / 16) * u, 160 + (i // 3 + .5 - PHASE[p][1] / 16) * u
                s.dot(cx, cy, 10 if n > 1 else 9, ORANGE if p == 0 else BLUE, PANEL)
                if n > 1:
                    s.text(cx, cy + 5, str(p), 13, INK, 'middle', True)
        s.text(x0 + side / 2, 146, title, 21, INK, 'middle', True)
        s.text(x0 + side / 2, 530, ('9 samples for 20.25 output pixels', '36 samples; the number is the phase')[k], 18, SOFT, 'middle')
    s.save('jitter.svg')


def flow():
    s = Svg(1080, 720, 'What goes in and what comes out', 'The motion search compares this frame with the last one. The fit compares with the accumulated picture. The half-size pass also asks '
            'whether a cell looks as it did four frames ago. The last pass blends the frame into the history and writes the picture shown.')
    s.top('What each step compares', 'This frame goes into every step. The arrows show what it is compared with.')
    left = [(130, 'This frame', 'jittered, 1280 × 720', ORANGE), (244, 'Last frame', 'as it came', ORANGE), (358, 'Accumulated picture', '640 × 360 copy, then in full', BLUE), (472, 'Frame four back', 'drawn with the same shift', ORANGE)]
    for y, a, b, c in left:
        s.box(42, y, 290, 88, a, b, accent=c)
    right = [(130, 'Search', 'Which motion explains each tile of 16 × 16 pixels, coarse to fine?', 'Against the last frame as it came: a soft picture would fit "no motion" best.'),
             (244, 'Fit and vote', 'Settles the last fraction of a pixel against the accumulated picture,', 'and finds out which jitter phase the picture really shows.'),
             (358, 'Trust', 'For each 2 × 2 pixels: how well does the motion explain this very spot?', 'Or does it look as it did four frames ago, so that it repeats with the jitter?'),
             (472, 'Accumulate', 'Few trusted samples: this frame, scaled up with the network\'s help.', 'Many: the history, corrected by what it got wrong at this frame\'s samples.')]
    for y, a, b, c in right:
        s.box(430, y, 608, 92, a, b, c, accent=BLUE)
    for y0, y1 in ((174, 172), (288, 196), (400, 292), (402, 402), (516, 430), (410, 500)):
        s.arrow(f'M332 {y0}C375 {y0} 385 {y1} 426 {y1}')
    for y in (222, 336, 450):
        s.arrow(f'M734 {y}v18')
    s.arrow('M734 564V612')
    s.box(560, 616, 348, 72, 'Picture shown', 'kept too, but without the sharpening', accent=GREEN)
    s.path('M560 652H38C27 652 21 646 21 635V419C21 408 25 402 36 402H38', extra=' marker-end="url(#tip)" stroke-dasharray="6 6"')
    s.text(300, 640, 'for the next frame', 17, SOFT)
    s.save('flow.svg')


def search():
    s = Svg(1080, 576, 'How far the motion search looks', 'The first search covers 64 source pixels each way at a sixteenth of the size, and two rings add 12. The second covers 32 at an '
            'eighth and one ring adds 4. Then eight answers are compared and the best is fitted to a fraction of a pixel.')
    s.top('Two searches, eight candidates, one fit', 'Squares are to scale: how far a tile may have moved since the last frame, in source pixels.')
    cx, cy, k = 262, 330, 2.55
    for r, c, d in ((76, LINE, ' stroke-dasharray="6 6"'), (64, BLUE, ''), (36, LINE, ' stroke-dasharray="6 6"'), (32, GREEN, '')):
        s.rect(cx - r * k, cy - r * k, 2 * r * k, 2 * r * k, 'none', 3, c, 3, d)
    s.rect(cx - 8 * k, cy - 8 * k, 16 * k, 16 * k, ORANGE, 2)
    s.text(cx, cy + 46, 'the tile, 16 × 16', 17, INK, 'middle')
    s.text(cx, cy - 32 * k + 22, '± 32 at 1/8 size', 17, INK, 'middle')
    s.text(cx, cy - 64 * k + 24, '± 64 at 1/16 size', 17, INK, 'middle')
    s.text(cx, 550, 'Dashed: with the rings that follow, ± 36 and ± 76', 17, SOFT, 'middle')
    s.text(520, 156, 'Then each tile chooses the best of', 21, bold=True)
    for i, (a, b) in enumerate((('standing still', 'gets a head start: its misfit counts 85 %'), ('its own motion in the last frame', 'so what moves steadily is followed further than ± 76'), ('what four tiles around it did', 'so that a motion once found spreads'),
                                ('the answer of either search', 'only if it is clearly better, for it is coarser'))):
        y = 192 + 58 * i
        s.dot(530, y - 6, 6, BLUE)
        s.text(550, y, a, 20)
        if b:
            s.text(550, y + 23, b, 17, SOFT)
    s.text(520, 444, 'And settles it', 21, bold=True)
    s.text(520, 474, 'Two least-squares steps against the accumulated picture bring it', 18, SOFT)
    s.text(520, 498, 'to a fraction of a pixel. If they do not lower the misfit', 18, SOFT)
    s.text(520, 522, 'enough, they are taken half, or not at all if the tile stood still.', 18, SOFT)
    s.save('search.svg')


def chart(s, x, y, w, h, xs, ys, xl, yl, title):
    """Axes of a plot; returns the two scales. xs, ys: ticks."""
    X, Y = (lambda v: x + (v - xs[0]) / (xs[-1] - xs[0]) * w), (lambda v: y + h - (v - ys[0]) / (ys[-1] - ys[0]) * h)
    for v in ys:
        s.path(f'M{x} {Y(v):.1f}h{w}', LINE, 1)
        s.text(x - 10, Y(v) + 6, f'{v:g}', 16, SOFT, 'end')
    for v in xs:
        s.text(X(v), y + h + 25, f'{v:g}', 16, SOFT, 'middle')
    s.text(x + w / 2, y + h + 52, xl, 17, SOFT, 'middle')
    s.text(x - 40, y - 46, title, 20, bold=True)
    s.text(x - 40, y - 20, yl, 17, SOFT)
    return X, Y


def line(s, X, Y, pts, colour):
    s.path('M' + 'L'.join(f'{X(a):.1f} {Y(b):.1f}' for a, b in pts), colour, 3, extra=' stroke-linejoin="round"')


def trust():
    n_max, sample = constant('jsr_acc_half.frag', 'COUNT'), constant('jsr_acc_half.frag', 'SAMPLE')
    loss, speed = constant('jsr_acc_half.frag', 'LOSS'), constant('jsr_acc_half.frag', 'SPD')
    w0 = constant('jsr_acc.frag', 'W0')
    s = Svg(1080, 560, 'How the sample count decides', f'At rest the count grows by {sample:g} a frame up to {n_max:g}, and the share of the newest frame falls from all to about one part in {n_max / sample:.0f}. '
            'In motion each frame costs part of the count, so at 10 output pixels a frame about one sample is left.')
    s.top('The sample count decides how much history is shown', 'Computed from the constants in jsr_acc_half.frag and jsr_acc.frag.')
    share, spatial, box = [], [], 0.
    for f in range(0, 25):
        box = min((box if f else 0.) + sample, n_max)
        cnt = max(box - sample - .032, 0.)
        t = min(cnt / 3., 1.)
        w = w0 + (sample - w0) * t
        share.append((f, 100 * w / min(cnt + w, n_max)))
        spatial.append((f, 100 * (1 - t) * share[-1][1] / 100))
    X, Y = chart(s, 92, 206, 400, 250, [0, 4, 8, 12, 16, 20, 24], [0, 25, 50, 75, 100], 'frames since a cut, camera at rest', '% of the picture shown', 'After a cut the history takes over')
    line(s, X, Y, spatial, ORANGE)
    line(s, X, Y, share, BLUE)
    s.text(X(5.2), Y(33), 'from the newest frame', 17)
    s.dot(X(4.6), Y(33) - 6, 5, BLUE)
    s.text(X(5.2), Y(88), 'of that, plain spatial picture', 17)
    s.dot(X(4.6), Y(88) - 6, 5, ORANGE)

    def settled(v, frac):
        c = 0.
        for _ in range(400):
            have = min(c + sample, n_max)
            c = have / (1 + (loss * 2 * frac * (1 - frac) + speed * v) * have)
        return min(c + sample, n_max)
    X, Y = chart(s, 628, 206, 400, 250, [0, 4, 8, 12, 16, 20], [0, 4, 8, 12, 16], 'motion in output pixels a frame', 'samples behind each pixel, once settled', 'Motion costs history')
    whole, halfs = [(v / 10, settled(v / 10, 0.)) for v in range(0, 201)], [(v / 10, settled(v / 10, .5)) for v in range(7, 201)]     # half a pixel each way is .7
    line(s, X, Y, halfs, ORANGE)
    line(s, X, Y, whole, BLUE)
    s.text(X(2.6), Y(13.6), 'whole pixels: only speed costs', 17)
    s.dot(X(2.0), Y(13.6) - 6, 5, BLUE)
    s.text(X(2.6), Y(9.7), 'half pixels: each frame resamples, too', 17)
    s.dot(X(2.0), Y(9.7) - 6, 5, ORANGE)
    s.save('trust.svg')
    return whole, halfs, share


def slip():
    s = Svg(1080, 500, 'When the label is ahead of the picture', 'The ledger names the newest frame the game announced, phase 2, while the picture shown is still phase 1. The sample is then put 0.79 pixels from '
            'where it was taken, and the whole scene seems to jump by exactly that much.')
    far = math.dist(PHASE[2], PHASE[1]) / 16
    s.top('A label one frame ahead of its picture', 'The compositor sees the newest entry of the ledger, but the picture on hand can be one or two frames older.')
    for y, name, first, c in ((172, 'Ledger says', 1, ORANGE), (258, 'Picture shows', 0, BLUE)):
        s.text(42, y + 33, name, 20, bold=True)
        for i in range(5):
            s.rect(196 + 78 * i, y, 70, 52, PANEL, 6, c, 2)
            s.text(231 + 78 * i, y + 34, str((first + i) % 4), 24, INK, 'middle', True)
    s.text(42, 372, 'The scene then seems to move by the same wrong step everywhere.', 19)
    s.text(42, 400, 'Tiles that see just that step vote for the other label. Once the', 19, SOFT)
    s.text(42, 426, 'evidence is clear, the samples are put where they belong, and', 19, SOFT)
    s.text(42, 452, 'what the wrong label has misplaced is moved back.', 19, SOFT)
    x0, y0, u = 720, 150, 270
    s.rect(x0, y0, u, u, PANEL, 0, SOFT, 2.2)
    a, b = [(x0 + (.5 - PHASE[p][0] / 16) * u, y0 + (.5 - PHASE[p][1] / 16) * u) for p in (1, 2)]
    s.path(f'M{a[0]:.1f} {a[1]:.1f}L{b[0]:.1f} {b[1]:.1f}', SOFT, 2, extra=' stroke-dasharray="6 6"')
    s.dot(*a, 12, BLUE, PANEL)
    s.dot(*b, 12, ORANGE, PANEL)
    s.text(a[0] + 20, a[1] + 26, 'taken here', 18)
    s.text(b[0] - 20, b[1] - 22, 'put here', 18, anchor='end')
    s.text(x0 + u / 2, y0 + u + 32, f'one source pixel: {far:.2f} of its width off', 18, SOFT, 'middle')
    s.save('slip.svg')
    return far


def thin():
    s = Svg(1080, 510, 'One pixel of a thin aerial over sixteen frames', 'In the game\'s frames the pixel goes 88, 146, 139, 130 over and over. Before the repeat test it was shown like that. With it the pixel stays at 116 to 118.')
    s.top('Thinner than a pixel: the same four values, over and over', 'One pixel of the aerial on the jet\'s back in Ace Combat 7, luma of 255, level flight.')
    X, Y = chart(s, 92, 140, 700, 290, [0, 4, 8, 12, 15], [60, 80, 100, 120, 140, 160], 'frame', '', '')
    for (n, v), c in zip(AERIAL.items(), (ORANGE, GREEN, BLUE)):
        line(s, X, Y, list(enumerate(v)), c)
        for i, q in enumerate(v):
            s.dot(X(i), Y(q), 5, c)
    for (n, sub), y, c in ((('In the game\'s frame', 'a new part of it in each phase'), 184, ORANGE), (('Shown before', 'every frame taken for change'), 270, GREEN), (('Shown now', 'known to repeat, so averaged'), 356, BLUE)):
        s.dot(828, y - 6, 6, c)
        s.text(844, y, n, 19, bold=True)
        s.text(844, y + 24, sub, 16, SOFT)
    s.save('thin.svg')


def cost():
    s = Svg(1080, 160 + 54 * len(COST) + 60, 'GPU time by pass', 'On the Thor at 615 MHz: ' + ', '.join(f'{a} {v} microseconds' for a, _, _, v in COST) + '.')
    total = sum(v for *_, v in COST)
    s.top(f'{total / 1000:.2f} ms of GPU time a frame, by step', 'AYN Thor at 615 MHz, 1280 × 720 to 1920 × 1080, network left out. Microseconds, medians.')
    for i, (a, size, what, v) in enumerate(COST):
        y = 134 + 54 * i
        s.text(42, y + 17, a, 20, bold=True)
        s.text(42, y + 38, size, 15, SOFT)
        w = v / max(q[3] for q in COST) * 400
        s.add(f'<path d="M262 {y}h{w - 4:.1f}a4 4 0 0 1 4 4v16a4 4 0 0 1 -4 4h-{w - 4:.1f}z" fill="{BLUE}"/>')
        s.text(262 + w + 10, y + 18, str(v), 18)
        s.text(742, y + 18, what, 17, SOFT)
    s.path(f'M262 126v{54 * len(COST) - 14}', LINE, 1.5)
    s.text(42, 160 + 54 * len(COST) + 26, 'The step at the output size is over a third of it, so whatever can be decided for 2 × 2 pixels at once is decided before.', 17, SOFT)
    s.save('cost.svg')
    return total


def pans():
    s = Svg(1080, 236 + 62 * len(PANS), 'Neuron+ in camera turns', 'Milliseconds a pair, median and longest. ' + '; '.join(f'{a}: before {b[0]} and {b[1]}, now {c[0]} and {c[1]}' for a, _, b, c in PANS) + '.')
    s.top('What one pair costs Neuron+ when the camera turns', 'AYN Thor, NPU, 1920 × 1080, one generated picture. Milliseconds: bar = median, line = longest pair.')
    for i, (n, c) in enumerate((('Zero 08', ORANGE), ('Now', BLUE))):
        s.rect(42 + 130 * i, 116, 16, 16, c, 3)
        s.text(66 + 130 * i, 131, n, 18)
    x0, k, low = 232, 25.6, 168 + 62 * len(PANS)
    X = lambda v: x0 + v * k
    for v in (0, 10, 20, 30):
        s.path(f'M{X(v):g} 156V{low - 8}', LINE, 1.5 if not v else 1)
        s.text(X(v), low + 14, str(v), 15, SOFT, 'middle')
    for i, (a, what, *two) in enumerate(PANS):
        y = 166 + 62 * i
        s.text(42, y + 19, a, 19, bold=True)
        s.text(42, y + 39, what, 15, SOFT)
        for r, ((m, top), c) in enumerate(zip(two, (ORANGE, BLUE))):
            yy, w = y + 23 * r, m * k
            s.add(f'<path d="M{x0} {yy}h{w - 4:.1f}a4 4 0 0 1 4 4v12a4 4 0 0 1 -4 4h-{w - 4:.1f}z" fill="{c}"/>')
            s.path(f'M{X(m) + 2:.1f} {yy + 10}H{X(top):.1f}M{X(top):.1f} {yy + 4}v12', c, 2)
            s.text(X(top) + 9, yy + 16, f'{m:.1f}', 16, INK if r else SOFT)
    s.path(f'M{X(25):g} 150V{low - 8}', INK, 1.5, extra=' stroke-dasharray="5 5"')
    s.text(X(25), 144, 'one frame at 40 fps', 15, INK, 'middle')
    s.text(42, low + 46, 'Recordings of Skyrim, replayed without the game. In play, only Zero 08 has been timed: 18 to 21 ms from 55 % stick up.', 16, SOFT)
    s.save('pans.svg')


def scores():
    s = Svg(1080, 640, 'Error and flicker by content', 'Mean of nine made sequences. ' + '; '.join(f'{k}: ' + ', '.join(f'{ARMS[i].lower()} {v[i][0]} and {v[i][1]}' for i in range(3)) for k, v in SCORES.items()) + '.')
    s.top('Against the true picture, by kind of content', 'Mean of nine made sequences, 0 to 255, lower is better.')
    for i, (n, c) in enumerate(zip(ARMS, (GREEN, ORANGE, BLUE))):
        s.rect(42 + 230 * i, 116, 16, 16, c, 3)
        s.text(66 + 230 * i, 131, n, 18)
    for p, (title, k) in enumerate((('Error', 0), ('Flicker', 1))):
        x0 = 42 + 510 * p
        s.text(x0, 178, title, 21, bold=True)
        for r, (n, v) in enumerate(SCORES.items()):
            y = 200 + 70 * r
            s.text(x0, y + 32, n, 18)
            for a, c in enumerate((GREEN, ORANGE, BLUE)):
                w = v[a][k] / 18 * 300
                s.add(f'<path d="M{x0 + 108} {y + 18 * a}h{w - 4:.1f}a4 4 0 0 1 4 4v8a4 4 0 0 1 -4 4h-{w - 4:.1f}z" fill="{c}"/>')
                s.text(x0 + 116 + w, y + 18 * a + 14, f'{v[a][k]:.1f}', 15, INK if a == 2 else SOFT)
        s.path(f'M{x0 + 108} 194v{70 * len(SCORES) - 10}', LINE, 1.5)
    s.save('scores.svg')


def pictures(root, chain):
    import numpy as np
    from PIL import Image, ImageDraw, ImageFont
    root, run = Path(root), HERE.parent / 'temporal_bench' / 'run_chain.sh'
    font = subprocess.run(['fc-match', '-f', '%{file}', 'Arial:bold'], capture_output=True, text=True).stdout
    with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
        made = {}

        def arm(seq, name, *keys):
            if (seq, name) not in made:
                o = Path(tmp) / f'{seq}-{name}.rgba'
                src = root / 'seq' / seq
                if name == 'off':
                    src = root / 'seq' / f'{seq}_off'
                subprocess.run(['sh', run, root / 'bin' / chain, src, o, *keys], check=True, capture_output=True)
                made[seq, name] = np.memmap(o, np.uint8, 'r').reshape(-1, 1080, 1920, 4)
            return made[seq, name]

        def crop(seq, which, f, b, z):
            x, y, w, h = b
            if which == 'in':
                a = np.memmap(root / 'seq' / seq / 'in.rgba', np.uint8, 'r').reshape(-1, 720, 1280, 4)[f, ..., :3]
                x, y, w, h = (round(v / 1.5) for v in b)
            elif which == 'truth':
                a = np.memmap(root / 'seq' / seq / 'truth.rgba', np.uint8, 'r').reshape(-1, 1080, 1920, 4)[f, ..., :3]
            else:
                a = arm(seq, which, *{'spatial': ('temporal=0',), 'off': ('temporal=0',), 'map': ('mode=3',)}.get(which, ()))[f, ..., :3]
            return Image.fromarray(np.ascontiguousarray(a[y:y + h, x:x + w])).resize((b[2] * z, b[3] * z), Image.NEAREST)

        def sheet(cells, heads, gap=6, bar=34):
            w, h = cells[0][0].size
            im = Image.new('RGB', (len(cells[0]) * (w + gap) - gap, len(cells) * (h + gap) - gap + bar), BACK)
            d = ImageDraw.Draw(im)
            for c, t in enumerate(heads):
                d.text((c * (w + gap) + 6, 6), t, fill=INK, font=ImageFont.truetype(font, 19))
            for r, row in enumerate(cells):
                for c, t in enumerate(row):
                    im.paste(t, (c * (w + gap), bar + r * (h + gap)))
            return im

        four = ('in', 'off', 'full', 'truth')
        heads = ('Game\'s frame', 'Spatial only', 'Accumulator', 'True picture')
        sheet([[crop(q, a, f, b, 3) for a in four] for q, f, b in (('town_rest', 44, (1120, 690, 120, 90)), ('forest_rest', 44, (120, 40, 120, 90)))], heads).save(HERE / 'still.png', optimize=True)
        print('still.png')
        sheet([[crop(q, a, f, b, 3) for a in four] for q, f, b in (('town_p480', 39, (1130, 730, 120, 90)), ('forest_p120', 39, (1450, 380, 120, 90)), ('town_pan', 40, (780, 460, 120, 90)))], heads).save(HERE / 'moving.png', optimize=True)
        print('moving.png')
        whole = (0, 0, 1920, 1080)
        small = lambda q, f: crop(q, 'map', f, whole, 1).resize((480, 270), Image.LANCZOS)
        a = sheet([[small('forest_rest', 44), small('forest_walk', 44), small('forest_turn', 44)]], ('Standing still', 'Walking', 'Turning'))
        b = sheet([[small('forest_cut', 24), small('forest_cut', 27), small('forest_cut', 33)]], ('The frame after a cut', '3 frames later', '9 frames later'))
        im = Image.new('RGB', (a.width, a.height + b.height + 8), BACK)
        im.paste(a, (0, 0))
        im.paste(b, (0, a.height + 8))
        im.quantize(256, kmeans=2, dither=Image.Dither.NONE).save(HERE / 'map.png', optimize=True)
        print('map.png')
        f0, box = 36, (1120, 690, 120, 90)
        shots = [sheet([[crop('town_rest', a, f0 + i, box, 3) for a in ('spatial', 'full', 'truth')]], ('Jittered, not accumulated', 'Accumulated', 'True picture')) for i in range(4)]
        pal = shots[0].quantize(255)
        shots = [q.quantize(palette=pal, dither=Image.Dither.NONE) for q in shots]
        shots[0].save(HERE / 'flicker.gif', save_all=True, append_images=shots[1:], duration=200, loop=0)
        print('flicker.gif')


def main(a):
    if a[:1] == ['pictures']:
        return pictures(a[1], os.environ.get('CHAIN', 'chain'))
    for f in (overview, frame, jitter, flow, search, trust, slip, thin, cost, pans, scores):
        f()


if __name__ == '__main__':
    main(sys.argv[1:])
