#!/usr/bin/env python3
"""Draw the Recorder concept PNGs, separate from the shipping skin generator.

Requires Pillow and the Titillium Web fonts in the pinned Open MPC checkout.
From the Recorder repo, run `python3 design/recorder_mockups.py`.
Use --fonts for a different font directory and --out for a different destination.
"""

from argparse import ArgumentParser
from dataclasses import dataclass, replace
from functools import lru_cache
from math import cos, radians, sin
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


ROOT = Path(__file__).resolve().parents[1]
WIDTH, HEIGHT = 1280, 628
SCALE = 2
DESTINATION = "/media/EOS_DIGITAL/Recorder"
LENGTHS = (5, 10, 20, 30, 60)


@dataclass(frozen=True)
class Screen:
    word: str = "READY"
    elapsed: str = "00:00"
    left: str = "10:00"
    message: str = DESTINATION
    length: int = 10
    armed: bool = False
    focus: str = ""


READY = Screen()
ARMED = replace(READY, word="ARMED", armed=True)
RECORDING = replace(ARMED, word="REC", elapsed="03:42", left="16:18", length=20)
SAVED = replace(RECORDING, word="SAVED", left="00:00", armed=False,
                message="Recorder_20261203-103420.wav")
ERROR = replace(ARMED, word="ERROR", message="Need 216 MB, 128 MB free")

RECORDING_VIEW = ("rec", "REC · 20 min cap", RECORDING)
STATE_VIEWS = (
    ("ready", "READY · 10 min default", READY),
    ("armed", "ARMED", ARMED),
    RECORDING_VIEW,
    ("saved", "SAVED", SAVED),
    ("error", "ERROR · free-space refusal", ERROR),
    ("slow-disk", "SAVED · early stop", replace(SAVED, message="Disk too slow")),
)
FOCUS_VIEWS = (
    ("focus-length", "Max Length focused · 30 min",
     replace(READY, length=30, left="30:00", focus="Length")),
    ("focus-arm", "Arm focused", replace(ARMED, focus="Arm")),
    ("focus-record", "Record focused", replace(ARMED, focus="Record")),
    ("focus-stop", "Stop focused", replace(RECORDING, focus="Stop")),
)


@lru_cache(maxsize=None)
def font(directory, size, weight):
    return ImageFont.truetype(directory / f"TitilliumWeb-{weight}.ttf", size * SCALE)


def px(coords):
    return tuple(round(value * SCALE) for value in coords)


class Panel:
    def __init__(self, fonts, background, width=WIDTH, height=HEIGHT):
        self.fonts = fonts
        self.image = Image.new("RGB", (width * SCALE, height * SCALE), background)
        self.draw = ImageDraw.Draw(self.image)

    def rect(self, bounds, fill=None, outline=None, stroke=1, radius=0):
        if radius:
            self.draw.rounded_rectangle(px(bounds), radius * SCALE, fill, outline, stroke * SCALE)
        else:
            self.draw.rectangle(px(bounds), fill, outline, stroke * SCALE)

    def line(self, points, fill, stroke=1):
        self.draw.line([px(point) for point in points], fill, stroke * SCALE, joint="curve")

    def polygon(self, points, fill, outline=None):
        self.draw.polygon([px(point) for point in points], fill, outline, width=SCALE)

    def circle(self, x, y, radius, fill=None, outline=None, stroke=1):
        self.draw.ellipse(px((x - radius, y - radius, x + radius, y + radius)),
                          fill, outline, width=stroke * SCALE)

    def arc(self, x, y, radius, start, end, fill, stroke=1):
        self.draw.arc(px((x - radius, y - radius, x + radius, y + radius)),
                      start, end, fill, width=stroke * SCALE)

    def text(self, text, x, cy, size, fill, *, weight="SemiBold", align="left", tracking=0):
        face = font(self.fonts, size, weight)
        _, top, _, bottom = face.getbbox("H0", anchor="ls")
        baseline = cy * SCALE - (top + bottom) / 2
        parts = list(text) if tracking else [text]
        advances = [face.getlength(part) for part in parts]
        gap = tracking * SCALE
        width = sum(advances) + gap * (len(parts) - 1)
        left = x * SCALE
        if align == "right":
            left -= width
        elif align == "center":
            left -= width / 2
        for part, advance in zip(parts, advances):
            self.draw.text((round(left), round(baseline)), part, fill=fill, font=face, anchor="ls")
            left += advance + gap

    def focus(self, bounds, color):
        x, y, right, bottom = bounds
        self.rect((x - 4, y - 4, right + 4, bottom + 4), outline=color, stroke=3)

    def render(self):
        return self.image.resize((self.image.width // SCALE, self.image.height // SCALE),
                                 Image.Resampling.LANCZOS)


def legend(panel, label, x, y, color, align="left"):
    panel.text(label, x, y, 22, color, weight="Bold", tracking=1.4, align=align)


def display_well(panel, bounds, *, lip, edge, face):
    x, y, right, bottom = bounds
    panel.rect(bounds, lip, edge, radius=5)
    panel.rect((x + 5, y + 6, right - 5, bottom - 5), face, radius=3)
    panel.line([(x + 7, bottom - 2), (right - 7, bottom - 2)], edge)


def keycap(panel, bounds, fill, edge, radius):
    x, y, right, bottom = bounds
    panel.rect(bounds, fill, edge, radius=radius)
    panel.line([(x + 6, y + 4), (right - 6, y + 4)], edge)
    panel.line([(x + 6, bottom - 5), (right - 6, bottom - 5)], edge, 2)


def arrow(panel, x, y, direction, color):
    panel.line([(x - 5 * direction, y - 8), (x + 4 * direction, y),
                (x - 5 * direction, y + 8)], color, 3)


def length_stepper(panel, screen, bounds, *, fill, edge, ink, muted, focus, radius=0):
    x, y, right, bottom = bounds
    cy = (y + bottom) / 2
    keycap(panel, bounds, fill, edge, radius)
    for arrow_x, direction in ((x + 27, -1), (right - 27, 1)):
        arrow(panel, arrow_x, cy, direction, ink)
    for rule_x in (x + 55, right - 55):
        panel.line([(rule_x, y + 10), (rule_x, bottom - 10)], edge)
    legend(panel, "MAX LENGTH", x + 73, cy - 15, muted)
    panel.text(f"{screen.length} min", x + 73, cy + 14, 36, ink)
    if screen.focus == "Length":
        panel.focus(bounds, focus)


def transport_key(panel, screen, label, bounds, *, fill, edge, ink, signal, focus, radius=0):
    x, y, _, bottom = bounds
    cy = (y + bottom) / 2
    keycap(panel, bounds, fill, edge, radius)
    icon_x = x + 32
    if label == "Arm":
        points = [(icon_x, cy - 10), (icon_x + 10, cy), (icon_x, cy + 10), (icon_x - 10, cy)]
        if screen.armed:
            panel.polygon(points, signal)
        else:
            panel.line(points + points[:1], signal, 2)
    elif label == "Record":
        panel.circle(icon_x, cy, 8.5, signal)
    else:
        panel.rect((icon_x - 8, cy - 8, icon_x + 8, cy + 8), signal)
    panel.text(label.upper(), x + 54, cy, 29, ink, weight="Bold", tracking=1)
    if screen.focus == label:
        panel.focus(bounds, focus)


def reel(panel, cx, cy, phase, tape, ring):
    panel.circle(cx, cy, 87, "#192c28", ring, 2)
    panel.circle(cx, cy, 78, outline=ring)
    panel.circle(cx, cy, 67, outline="#29453d", stroke=2)
    panel.circle(cx, cy, 21, "#101e1b", ring, 2)
    panel.circle(cx, cy, 7, tape)
    for angle in (phase, phase + 120, phase + 240):
        panel.arc(cx, cy, 56, angle - 23, angle + 23, tape, 6)
        direction = radians(angle)
        point = (cx + 38 * cos(direction), cy + 38 * sin(direction))
        panel.circle(*point, 3, ring)


def studio(fonts, screen):
    p = Panel(fonts, "#252c2b")
    ink, muted, edge = "#eeefe3", "#b6c3b5", "#59645a"
    phosphor = "#c3e8c8"
    focus = "#a4ece0"
    p.rect((0, 0, WIDTH, 74), "#2c3331")
    p.text("Recorder", 47, 36, 51, ink, weight="Bold", tracking=0.6)
    legend(p, "MASTER BUS  /  24-BIT STEREO WAV", 1233, 38, muted, "right")
    p.line([(47, 73), (1233, 73)], edge, 2)
    p.line([(47, 73), (263, 73)], "#c18560", 2)
    display_well(p, (47, 92, 1233, 426), lip="#0b100f", edge=edge, face="#111c18")

    # The tape path has two arm-driven colours. The word is a separate readout.
    tape = "#e3a46e" if screen.armed else "#84a796"
    rim = "#88664c" if screen.armed else "#526f63"
    p.polygon([(81, 139), (101, 115), (562, 115), (581, 139), (581, 300),
               (562, 324), (101, 324), (81, 300)], "#172520", "#40584b")
    p.line([(188, 123), (474, 123)], rim, 2)
    p.line([(188, 297), (218, 325), (444, 325), (474, 297)], tape, 3)
    reel(p, 188, 210, 12, tape, rim)
    reel(p, 474, 210, 48, tape, rim)
    for roller in (218, 444):
        p.circle(roller, 325, 8, "#12201e", tape, 2)
    p.line([(82, 381), (192, 381)], "#40584b")
    p.line([(470, 381), (580, 381)], "#40584b")
    p.text(screen.word, 331, 381, 75, phosphor, weight="Bold", align="center", tracking=2)

    p.line([(621, 111), (621, 403)], "#40584b")
    legend(p, "ELAPSED", 651, 126, muted)
    p.text(screen.elapsed, 646, 213, 162, phosphor, tracking=3)
    p.line([(651, 296), (1207, 296)], "#40584b")
    legend(p, "TIME LEFT", 651, 354, muted)
    p.text(screen.left, 1207, 354, 84, phosphor, align="right", tracking=2)

    p.rect((47, 441, 1233, 490), "#1a2420", edge, radius=3)
    p.rect((47, 444, 51, 487), "#819780")
    legend(p, "STATUS", 64, 465, muted)
    p.text(screen.message, 169, 465, 28, ink, weight="Regular")

    length_stepper(p, screen, (47, 522, 460, 596), fill="#303a33", edge=edge,
                   ink=ink, muted=muted, focus=focus, radius=4)
    for label, x, right in (("Arm", 479, 687), ("Record", 706, 979), ("Stop", 998, 1233)):
        fill, signal = "#303a33", muted
        if label == "Arm" and screen.armed:
            fill, signal = "#614735", "#f3be82"
        elif label == "Record":
            fill, signal = "#49332e", "#f48170"
        transport_key(p, screen, label, (x, 522, right, 596), fill=fill, edge=edge,
                      ink=ink, signal=signal, focus=focus, radius=4)
    return p.render()


# Seven-segment polygons for the broadcast drawing. The VST clock is MM:SS text.
SEGMENT_PATHS = (
    ((12, 0), (64, 0), (71, 7), (64, 14), (12, 14), (5, 7)),
    ((65, 15), (72, 8), (79, 15), (79, 58), (72, 65), (65, 58)),
    ((65, 74), (72, 67), (79, 74), (79, 117), (72, 124), (65, 117)),
    ((12, 118), (64, 118), (71, 125), (64, 132), (12, 132), (5, 125)),
    ((0, 74), (7, 67), (14, 74), (14, 117), (7, 124), (0, 117)),
    ((0, 15), (7, 8), (14, 15), (14, 58), (7, 65), (0, 58)),
    ((12, 59), (64, 59), (71, 66), (64, 73), (12, 73), (5, 66)),
)
DIGIT_SEGMENTS = ("012345", "12", "01346", "01236", "1256", "02356", "023456",
                  "012", "0123456", "012356")


def segmented_clock(panel, value, x, y, height, color):
    scale = height / 132
    for char in value:
        if char == ":":
            for dot_y in (46, 85):
                panel.rect((x + 4 * scale, y + dot_y * scale,
                            x + 17 * scale, y + (dot_y + 13) * scale), color)
            x += 35 * scale
            continue
        active = DIGIT_SEGMENTS[int(char)]
        for index, shape in enumerate(SEGMENT_PATHS):
            points = [(x + dx * scale, y + dy * scale) for dx, dy in shape]
            panel.polygon(points, color if str(index) in active else "#2c251a")
        x += 96 * scale


def progress_rail(panel, screen, x, right, y, muted):
    minutes, seconds = (int(part) for part in screen.elapsed.split(":"))
    elapsed_fraction = (minutes * 60 + seconds) / (screen.length * 60)
    fill = "#f26651" if screen.word == "REC" else "#b8cbae"
    cell_width = (right - x) / 32
    legend(panel, "TAKE PROGRESS", x, y - 22, muted)
    legend(panel, "CAP", right, y - 22, muted, "right")
    for cell in range(32):
        start = x + cell_width * cell
        end = start + cell_width - 4
        panel.rect((start, y, end, y + 17), "#383932")
        covered = min(end, x + elapsed_fraction * (right - x))
        if covered > start:
            panel.rect((start, y, covered, y + 17), fill)
    panel.rect((right - 2, y - 6, right, y + 23), muted)


def broadcast(fonts, screen):
    p = Panel(fonts, "#2e3336")
    ink, muted, edge = "#f5eee0", "#d2cdc1", "#676c69"
    focus = "#96d8f3"
    p.rect((0, 0, WIDTH, 75), "#373e40")
    p.text("RECORDER", 42, 37, 40, ink, weight="Bold", tracking=4)
    legend(p, "MASTER BUS  /  24-BIT STEREO WAV", 1238, 37, muted, "right")
    p.line([(0, 74), (WIDTH, 74)], "#161b1c", 3)

    # State-specific field colours and fractional progress are preview art.
    field = {"READY": "#354349", "ARMED": "#674827", "REC": "#b7302b",
             "SAVED": "#3a5045", "ERROR": "#63414c"}[screen.word]
    display_well(p, (42, 91, 410, 326), lip="#161b1c", edge=edge, face=field)
    legend(p, "STATE", 66, 132, ink)
    for x in (336, 351, 366):
        p.polygon([(x, 140), (x + 9, 124), (x + 16, 124), (x + 7, 140)], "#f2debf")
    p.line([(66, 156), (385, 156)], "#e8cfaf")
    p.text(screen.word, 65, 235, 92, ink, weight="Bold", tracking=1.5)

    display_well(p, (425, 91, 1238, 326), lip="#161b1c", edge=edge, face="#121513")
    p.line([(899, 108), (899, 307)], "#474942")
    legend(p, "ELAPSED", 446, 129, muted)
    legend(p, "TIME LEFT", 930, 129, muted)
    segmented_clock(p, screen.elapsed, 446, 162, 132, "#ffc575")
    segmented_clock(p, screen.left, 930, 208, 86, "#f6daac")
    p.rect((38, 372, 1242, 403), "#1a1e1d", edge, radius=2)
    progress_rail(p, screen, 42, 1238, 379, muted)

    p.line([(42, 425), (1238, 425)], edge)
    p.line([(42, 489), (1238, 489)], edge)
    p.rect((156, 435, 1238, 479), "#222928", "#575d58", radius=2)
    legend(p, "STATUS", 42, 456, muted)
    p.text(screen.message, 168, 456, 28, ink, weight="Regular")

    length_stepper(p, screen, (42, 521, 401, 596), fill="#383d3a", edge=edge,
                   ink=ink, muted=muted, focus=focus)
    for label, x, right in (("Arm", 418, 647), ("Record", 664, 983), ("Stop", 1000, 1238)):
        fill, signal = "#383d3a", muted
        if label == "Arm" and screen.armed:
            fill, signal = "#59452f", "#f6c98c"
        elif label == "Record":
            fill, signal = "#503331", "#fa8a70"
        transport_key(p, screen, label, (x, 521, right, 596), fill=fill, edge=edge,
                      ink=ink, signal=signal, focus=focus)
    return p.render()


def bench_selector(panel, screen, focus):
    bounds = (47, 501, 678, 597)
    panel.rect(bounds, "#b3ac93", "#7c7968", radius=4)
    panel.line([(56, 513), (668, 513)], "#918b75")
    legend(panel, "MAX LENGTH", 47, 476, "#2e362d")
    legend(panel, "MINUTES", 678, 476, "#4e5345", "right")
    for index, length in enumerate(LENGTHS):
        x = 57 + index * 124
        selected = length == screen.length
        keycap(panel, (x, 517, x + 113, 586), "#323c2d" if selected else "#eee3c9",
               "#797b63" if selected else "#9d937c", radius=3)
        panel.rect((x + 54, 508, x + 59, 516), "#323b32" if selected else "#817c6b")
        panel.text(str(length), x + 56.5, 552, 35, "#f9eece" if selected else "#273126",
                   weight="Bold", align="center")
        if selected:
            panel.rect((x + 9, 578, x + 104, 581), "#dfb775")
    if screen.focus == "Length":
        panel.focus(bounds, focus)


def bench(fonts, screen):
    p = Panel(fonts, "#bcb096")
    ink, muted, edge = "#283229", "#505548", "#91886f"
    focus = "#15594a"
    p.polygon([(16, 14), (1264, 14), (1264, 602), (1251, 615), (16, 615)],
              "#e5d9bf", "#887d65")
    p.line([(18, 15), (1262, 15)], "#f9f1de")
    p.text("RECORDER", 46, 42, 43, ink, weight="Bold", tracking=3.5)
    legend(p, "MASTER BUS  /  24-BIT STEREO WAV", 1233, 42, muted, "right")
    p.line([(47, 75), (1233, 75)], "#a46242", 2)
    p.line([(47, 80), (1233, 80)], "#b2a487")

    # The angled strip is an arm flag, independent of the state word.
    display_well(p, (47, 101, 1233, 337), lip="#46483d", edge="#786f55", face="#303a2f")
    p.polygon([(61, 128), (76, 115), (92, 115), (92, 309), (78, 323), (61, 323)],
              "#dfaa62" if screen.armed else "#737d64")
    for y in range(133, 313, 22):
        p.line([(66, y + 8), (87, y)], "#614934" if screen.armed else "#454d3e", 2)
    legend(p, "STATE", 112, 140, "#e6dfc7")
    p.line([(112, 163), (403, 163)], "#77816b")
    p.text(screen.word, 105, 233, 83, "#f5edd0", weight="Bold", tracking=1)

    display_well(p, (424, 110, 1224, 326), lip="#171e15", edge="#77806a", face="#bfc89c")
    legend(p, "ELAPSED", 458, 140, "#394331")
    legend(p, "TIME LEFT", 891, 140, "#394331")
    p.line([(453, 162), (1198, 162)], "#7f8f68")
    p.line([(865, 128), (865, 306)], "#7f8f68")
    p.text(screen.elapsed, 454, 237, 140, "#253220", weight="Bold", tracking=1)
    p.text(screen.left, 887, 237, 114, "#253220", tracking=1)

    p.rect((47, 364, 1233, 432), "#f1e6cc", edge, radius=3)
    p.rect((47, 366, 51, 430), "#a46242")
    legend(p, "STATUS", 67, 398, muted)
    p.text(screen.message, 178, 398, 28, ink, weight="Regular")

    p.line([(47, 449), (1233, 449)], edge)
    bench_selector(p, screen, focus)
    for label, x, right in (("Arm", 700, 855), ("Record", 872, 1066), ("Stop", 1083, 1233)):
        fill, signal = "#eee3c9", ink
        if label == "Arm" and screen.armed:
            fill = "#dfb47a"
        elif label == "Record":
            signal = "#a43a31"
        p.rect((x, 514, right, 598), "#a69a7f", radius=4)
        transport_key(p, screen, label, (x, 509, right, 593), fill=fill, edge="#9c9175",
                      ink=ink, signal=signal, focus=focus, radius=4)
    return p.render()


CONCEPTS = (
    ("studio", "1  Studio tape deck", studio),
    ("broadcast", "2  Broadcast recorder", broadcast),
    ("bench", "3  Bench instrument", bench),
)


def comparison(fonts, out, name, views):
    margin, gap, header, caption, row_gap = 24, 16, 58, 38, 20
    pitch = HEIGHT + caption + row_gap
    width = len(CONCEPTS) * WIDTH + 2 * margin + (len(CONCEPTS) - 1) * gap
    height = header + pitch * len(views)
    sheet = Image.new("RGB", (width, height), "#222529")
    draw = ImageDraw.Draw(sheet)
    title_font = ImageFont.truetype(fonts / "TitilliumWeb-Bold.ttf", 30)
    row_font = ImageFont.truetype(fonts / "TitilliumWeb-SemiBold.ttf", 24)
    for col, (directory, label, _) in enumerate(CONCEPTS):
        x = margin + col * (WIDTH + gap)
        draw.text((x, 30), label, "#f4f1e9", font=title_font, anchor="lm")
        for row, (slug, caption_text, _) in enumerate(views):
            y = header + row * pitch
            draw.text((x, y + 15), caption_text, "#cbd0d1", font=row_font, anchor="lm")
            with Image.open(out / directory / f"{slug}.png") as screen:
                sheet.paste(screen, (x, y + caption))
    sheet.save(out / f"{name}.png")


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("--fonts", type=Path, default=ROOT.parent / "open-mpc/tools/html_art/fonts")
    parser.add_argument("--out", type=Path, default=ROOT / "vst/build/mockups/vintage")
    args = parser.parse_args()
    for key, _, draw in CONCEPTS:
        directory = args.out / key
        directory.mkdir(parents=True, exist_ok=True)
        for slug, _, values in STATE_VIEWS + FOCUS_VIEWS:
            draw(args.fonts, values).save(directory / f"{slug}.png")
    comparison(args.fonts, args.out, "rec-comparison", (RECORDING_VIEW,))
    comparison(args.fonts, args.out, "all-states", STATE_VIEWS)
    comparison(args.fonts, args.out, "control-focus", FOCUS_VIEWS)


if __name__ == "__main__":
    main()
