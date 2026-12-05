#!/usr/bin/env python3
"""Finish the Open MPC layout with Recorder's one-page Bench skin."""

from functools import lru_cache
import json
import os
from pathlib import Path
from random import Random
import sys
from xml.etree import ElementTree as ET

from PIL import Image, ImageColor, ImageDraw, ImageFont


HERE = Path(__file__).resolve().parent
SIZE = (1280, 628)
SCALE = 2
FOCUS_MARGIN = 4
SELECTOR = (47, 501, 632, 97)
FORMAT = (923, 453, 310, 46)
ARM_FLAG = (59, 114, 35, 211)
INK = "#283229"
DIM_INK = "#505548"


@lru_cache(maxsize=None)
def font(size):
    # Open MPC's build_port.sh mounts its pinned checkout at /mv.
    checkout = os.environ.get("MPC_VST") or os.environ.get("OPEN_MPC")
    for root in (Path("/mv"), Path(checkout) if checkout else HERE.parents[1] / "open-mpc"):
        path = root / "tools/html_art/fonts/TitilliumWeb-Bold.ttf"
        if path.is_file():
            return ImageFont.truetype(path, size * SCALE)
    raise SystemExit("Set MPC_VST to the Open MPC checkout containing the Titillium Web fonts")


def px(coords):
    return tuple(round(value * SCALE) for value in coords)


def grain(size, paint, strength, seed):
    """Predictable, fine matte grain, drawn at the final pixel pitch."""
    sample = Image.frombytes("L", size, Random(seed).randbytes(size[0] * size[1]))
    steps = [round((value - 127.5) * strength / 127.5) for value in range(256)]
    channels = [sample.point([max(0, min(255, ch + step)) for step in steps])
                for ch in ImageColor.getrgb(paint)]
    return Image.merge("RGB", channels).resize(px(size), Image.Resampling.NEAREST)


class Art:
    def __init__(self, size, fill=(0, 0, 0, 0)):
        self.size = size
        self.image = Image.new("RGBA", px(size), fill)
        self.draw = ImageDraw.Draw(self.image)

    def box(self, rect, fill=None, edge=None, radius=0):
        self.draw.rounded_rectangle(px(rect), radius * SCALE, fill, edge, width=SCALE)

    def line(self, points, fill, stroke=1):
        self.draw.line([px(point) for point in points], fill, stroke * SCALE)

    def polygon(self, points, fill):
        self.draw.polygon([px(point) for point in points], fill)

    def label(self, text, x, cy, size, fill, *, track=0, align="left"):
        face = font(size)
        _, top, _, bottom = face.getbbox("H0", anchor="ls")
        baseline = cy * SCALE - (top + bottom) / 2
        parts = list(text) if track else [text]
        advances = [face.getlength(part) for part in parts]
        width = sum(advances) + track * SCALE * (len(parts) - 1)
        left = x * SCALE
        if align == "center":
            left -= width / 2
        elif align == "right":
            left -= width
        for part, advance in zip(parts, advances):
            self.draw.text((round(left), round(baseline)), part, font=face, fill=fill, anchor="ls")
            left += advance + track * SCALE

    def render(self):
        return self.image.resize(self.size, Image.Resampling.LANCZOS)


def faceplate(detents):
    p = Art(SIZE)
    p.image.paste(grain(SIZE, "#b6a98e", 6, 31))
    cut = [(16, 25), (27, 14), (1263, 14), (1263, 601), (1249, 615), (16, 615)]
    mask = Image.new("L", px(SIZE))
    ImageDraw.Draw(mask).polygon([px(point) for point in cut], fill=255)
    p.image.paste(grain(SIZE, "#e5d9bf", 8, 29), mask=mask)
    p.line(cut + cut[:1], "#887d65")
    p.line([(29, 16), (1260, 16)], "#f9f0db")
    p.line([(18, 611), (1246, 611)], "#cfbfa0")

    p.label("RECORDER", 46, 42, 43, INK, track=3.5)
    p.label("MASTER BUS  /  STEREO WAV", 1233, 42, 22, DIM_INK, track=1.4, align="right")
    p.line([(47, 75), (1233, 75)], "#a46242", 2)
    p.line([(47, 80), (1233, 80)], "#b2a487")

    # The bevels and gasket frame the readouts. Their fields stay smooth.
    p.box((47, 101, 1233, 337), "#48493e", "#7a7058", radius=5)
    p.box((51, 106, 1229, 331), "#303a2f", "#262f26", radius=3)
    p.line([(54, 334), (1226, 334)], "#8c846b")
    p.label("STATE", 112, 140, 22, "#e6dfc7", track=1.4)
    p.line([(112, 163), (403, 163)], "#77816b")
    p.label("INPUT", 112, 306, 18, "#e6dfc7", track=1.1)

    p.box((424, 110, 1224, 326), "#171e15", "#77806a", radius=5)
    p.box((429, 116, 1219, 321), "#bfc89c", "#adb989", radius=3)
    p.line([(433, 118), (1215, 118)], "#acb582", 2)
    p.line([(433, 318), (1215, 318)], "#d1d9ae")
    p.label("ELAPSED", 458, 140, 22, "#394331", track=1.4)
    p.label("TIME LEFT", 891, 140, 22, "#394331", track=1.4)
    p.line([(453, 162), (1198, 162)], "#7f8f68")
    p.line([(865, 128), (865, 306)], "#7f8f68")

    p.box((47, 364, 1233, 432), "#f1e6cc", "#91886f", radius=3)
    p.box((47, 366, 51, 430), "#a46242")
    p.label("STATUS", 67, 398, 22, DIM_INK, track=1.4)

    p.line([(47, 449), (1233, 449)], "#91886f")
    p.label("MAX LENGTH", 47, 476, 22, INK, track=1.4)
    p.label("MINUTES / HOURS", 678, 476, 22, DIM_INK, track=1.4, align="right")
    x, y, w, h = SELECTOR
    p.box((x, y, x + w, y + h), "#aca185", "#817864", radius=4)
    p.box((53, 514, 673, 591), "#908770", "#786f5b", radius=3)
    p.line([(53, 593), (673, 593)], "#d2c2a1")
    p.line([(59, 509), (667, 509)], "#90846c")
    for x, _, w, _ in detents:
        tick = x + w // 2
        p.line([(tick, 505), (tick, 514)], "#5c5d4c", 2)
        p.line([(tick + 2, 505), (tick + 2, 514)], "#cfbe9c")
    p.label("WAV FORMAT", 700, 476, 22, INK, track=1.4)
    x, y, w, h = FORMAT
    p.box((x, y, x + w, y + h), "#aca185", "#817864", radius=4)
    return p.render().convert("RGB")


def molded_key(size, face, seed, inset):
    w, h = size
    p = Art(size)
    p.box((inset, 3, w - inset - 1, h - 1), "#7d715a", radius=5)
    x, y, right, bottom = inset + 2, 3, w - inset - 3, h - 5
    material = grain((right - x, bottom - y), face, 5, seed)
    mask = Image.new("L", material.size)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, material.width - 1, material.height - 1),
                                           radius=4 * SCALE, fill=255)
    p.image.paste(material, px((x, y)), mask)
    highlight = ImageColor.getrgb(face)
    lip = tuple(min(255, channel + 25) for channel in highlight)
    heel = tuple(max(0, channel - 28) for channel in highlight)
    p.line([(x + 5, y + 2), (right - 5, y + 2)], lip)
    p.line([(x + 5, bottom - 3), (right - 5, bottom - 3)], heel, 2)
    return p


def choice_key(size, label, selected, text_size):
    p = molded_key(size, "#323c2d" if selected else "#f0e5cb", 19, inset=4)
    w, h = size
    p.label(label, w / 2, (h - 6) / 2, text_size, "#f9eece" if selected else INK, align="center")
    if selected:
        p.line([(16, h - 11), (w - 16, h - 11)], "#e0b271", 3)
    return p.render()


def transport_key(size, label, active):
    on_colors = {"ARM": "#dbaf73", "RECORD": "#a5362e", "STOP": "#495646"}
    face = on_colors[label] if active else "#f0e5cb"
    ink = "#fdf2d4" if active and label != "ARM" else INK
    p = molded_key(size, face, 57, inset=0)
    cy = size[1] / 2 - 1
    if label == "ARM":
        diamond = [(32, cy - 10), (42, cy), (32, cy + 10), (22, cy)]
        if active:
            p.polygon(diamond, ink)
        else:
            p.line(diamond + diamond[:1], ink, 2)
    elif label == "RECORD":
        p.draw.ellipse(px((23, cy - 9, 41, cy + 9)), ink if active else "#a43a31")
    else:
        p.box((24, cy - 8, 40, cy + 8), ink)
    p.label(label, 54, cy, 28, ink, track=1)
    return p.render()


def flag_strip():
    _, _, w, h = ARM_FLAG
    strip = Image.new("RGBA", (w, h * 2))
    for index, (face, groove, lip) in enumerate((("#737d64", "#454d3e", "#929b81"),
                                                  ("#dfaa62", "#7d532d", "#f1c079"))):
        p = Art((w, h))
        p.polygon([(2, 14), (17, 1), (33, 1), (33, 195), (19, 209), (2, 209)], face)
        for y in range(19, 192, 22):
            p.line([(6, y + 9), (29, y)], groove, 2)
            p.line([(6, y + 11), (29, y + 2)], lip)
        strip.paste(p.render(), (0, index * h))
    return strip


def meter_strip(size, frames):
    w, h = size
    segments = 16
    pitch = (w - 10) / segments
    strip = Image.new("RGBA", (w, h * frames))
    for frame in range(frames):
        p = Art(size)
        p.box((0, 0, w - 1, h - 1), "#222b22", "#77816b", radius=3)
        lit = round(frame * segments / (frames - 1))
        for i in range(segments):
            x = 5 + i * pitch
            color = "#b7c884" if i < 12 else "#dfb272" if i < 14 else "#ce7053"
            p.box((x, 5, x + pitch - 3, h - 6), color if i < lit else "#4d5947", radius=1)
        strip.paste(p.render(), (0, frame * h))
    return strip


def rect(component):
    return tuple(map(int, component["bounds"]["bounds"].split()))


def set_rect(component, bounds):
    component["bounds"]["bounds"] = " ".join(map(str, bounds))


def bounds_with_margin(rectangle):
    x, y, w, h = rectangle
    m = FOCUS_MARGIN
    return x - m, y - m, w + 2 * m, h + 2 * m


def entry(name, kind, data, rectangle, visible="Always"):
    # Match the SDK's v2 absolute-bounds components used by shadow_skin.
    component = {
        "version": 2, "componentData": {"version": 1, "name": name, "type": kind, "data": data},
        "handle remapping": {"version": 1, "map": []},
        "bounds": {"version": 2, "acceptsHWFocus": "No", "showWhenDataModelInvalid": "Show",
                   "whenVisible": visible, "boundsType": "Absolute", "bounds": "",
                   "additionalInvalidatingHandles": []},
    }
    set_rect(component, rectangle)
    return component


def focus(w, h):
    return entry("Focus", "Focus", {"version": 1, "backgroundColour": "00000000",
                                    "outlineColour": "ff15594a", "backgroundInset": 2.0,
                                    "outlineThickness": 3.0}, (0, 0, w, h), "WhenFocussed")


def finish_skin(folder):
    skin = folder / "Plugin Skins"
    tui_path = skin / "TUI.json"
    tui = json.loads(tui_path.read_text(encoding="utf-8"))
    page = tui["pageData"]
    definitions = page["componentDefinitions"]["localComponentDefinitions"]
    by_type = {definition["key"]: definition["value"] for definition in definitions}
    deck = by_type[page["tabs"][0]["componentName"]]["componentsData"]
    params = json.loads((HERE / "params.json").read_text(encoding="utf-8"))["params"]
    index = {param["key"]: i for i, param in enumerate(params)}

    def controls(key):
        binding = {"key": "Data", "value": f"Parameter {index[key]}"}
        return [c for c in deck if binding in c["handle remapping"]["map"]]

    background = deck[0]["componentData"]["data"]["image"]
    faceplate([rect(tile) for tile in controls("len")]).save(skin / background)

    # Keep the radio buttons and their bindings. Each selector takes one focus stop.
    page["replacementStrings"] = []
    for key, name, plate, text_size in (("len", "Max Length", SELECTOR, 35),
                                        ("bits", "WAV Format", FORMAT, 23)):
        options = params[index[key]]["options"]
        tiles = controls(key)
        gx, gy, gw, gh = bounds_with_margin(plate)
        first_type = tiles[0]["componentData"]["type"]
        selector = by_type[first_type].copy()
        selector["componentsData"] = [focus(gw, gh)]
        obsolete = set()
        for tile, option in zip(tiles, options, strict=True):
            x, y, w, h = rect(tile)
            kind = tile["componentData"]["type"]
            obsolete.add(kind)
            button, = by_type[kind]["componentsData"]
            data = button["componentData"]["data"]
            label = option.removesuffix(" min").upper()
            for field, selected in (("offImage", False), ("onImage", True)):
                choice_key((w, h), label, selected, text_size).save(skin / data[field])
            set_rect(button, (x - gx, y - gy, w, h))
            selector["componentsData"].append(button)
        selector_name = f"Recorder {name}"
        definitions[:] = [d for d in definitions if d["key"] not in obsolete]
        definitions.insert(0, {"key": selector_name, "value": selector})
        deck[:] = [c for c in deck if c not in tiles[1:]]
        tiles[0]["componentData"].update(name=name, type=selector_name)
        set_rect(tiles[0], (gx, gy, gw, gh))
        page["replacementStrings"].append({"key": f"Parameter {index[key]}", "value": options})

    meter, = controls("meter")
    meter_type = meter["componentData"]["type"]
    meter_definition = next(d for d in definitions if d["key"] == meter_type)
    meter_definition["key"] = meter["componentData"]["type"] = "Recorder Input Meter"
    w, h = rect(meter)[2:]
    strip_file = "recorder-input-meter.png"
    frames = 32
    # Use Open MPC's display-only meter component. The Bench renderer has no
    # image input for layout meters, so supply its filmstrip at this stage.
    meter_definition["value"]["componentsData"] = [
        entry("Meter", "Knob", {"version": 5, "knobType": "FilmStrip", "filmStrip": strip_file,
                                "numFrames": frames, "invert": False, "dragOrientation": "Vertical",
                                "handleName": "Data"}, (0, 0, w, h))
    ]
    meter_strip((w, h), frames).save(skin / strip_file)

    for key in ("arm", "rec", "stop"):
        control, = controls(key)
        rectangle = rect(control)
        _, _, w, h = rectangle
        part = control["componentData"]
        widget = by_type[part["type"]]
        button = widget["componentsData"][-1]
        data = button["componentData"]["data"]
        for field, active in (("offImage", False), ("onImage", True)):
            transport_key((w, h), part["name"], active).save(skin / data[field])
        outer = bounds_with_margin(rectangle)
        set_rect(control, outer)
        set_rect(button, (FOCUS_MARGIN, FOCUS_MARGIN, w, h))
        widget["componentsData"] = [focus(*outer[2:]), button]
        if key == "arm":
            # The native button handles the latching touch. Enter retains Toggle Switch.
            widget["actions"][0]["handler"] = "Q-Link"

    flag_file = "recorder-arm-flag.png"
    flag_strip().save(skin / flag_file)
    deck.insert(1, entry("Arm flag", "Image", {"version": 2, "imageType": "FilmStrip",
                                              "colour": "0", "image": flag_file, "numFrames": 2,
                                              "handleName": f"Parameter {index['arm']}"}, ARM_FLAG))
    # Keep the documented page key order for the MPC's parser.
    tui["pageData"] = {key: page[key] for key in
                       ("version", "componentDefinitions", "replacementStrings", "info", "tabs")}
    tui_path.write_text(json.dumps(tui, indent=4) + "\n", encoding="utf-8")

    version_path = folder / "version.xml"
    version = ET.parse(version_path)
    ui_version = version.getroot().find("uiversion")
    if ui_version is None:
        ui_version = ET.SubElement(version.getroot(), "uiversion")
    ui_version.text = "0.1.0.0"
    ET.indent(version, space="\t")
    version.write(version_path, encoding="utf-8", xml_declaration=True)

    # Open MPC's generated list entry uses a fixed version. Match the skin's
    # major and minor for the manual registration path in the release zips.
    list_path = folder.parents[1] / "pluginlist-entry.xml"
    plugin = ET.parse(list_path).getroot()
    release_version = version.getroot().findtext("version")
    plugin.set("version", ".".join(release_version.split(".")[:2]))
    list_path.write_text(ET.tostring(plugin, encoding="unicode") + "\n", encoding="utf-8")


if __name__ == "__main__":
    finish_skin(Path(sys.argv[1]))
