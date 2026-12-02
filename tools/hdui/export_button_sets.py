#!/usr/bin/env python3
"""export_button_sets.py: packages for redrawing the port's button icons as PlayStation and Nintendo 64 buttons.

    tools/hdui/export_button_sets.py                  -> build/art-export/AidynButtonsPlayStation(.zip), ...Nintendo64(.zip)
    tools/hdui/export_button_sets.py check <set> DIR  -> checks a folder of finished icons (size, transparency,
                                                         centring, how they read at game size) and writes DIR/check.png

The Xbox set (art/buttons, 15 icons) is the style reference: each package carries it, what every new icon stands for
in the game, a generation prompt per icon and the rules, so that Codex can draw the set in the same hand-painted
fashion. A finished set goes to art/buttons/playstation/ or art/buttons/nintendo64/ (see tools/hdui/buttons.py).
Nothing here comes from the ROM.
"""
import json
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import export_prompts  # noqa: E402  (BUTTONS: what each Xbox icon does in the game)

OUT = PROJECT / "build/art-export"
BRANDING = PROJECT / "build/branding"
XBOX = PROJECT / "art/buttons"
SIDE = 256

STYLE = """Style (identical for every icon, matching the reference icons in reference/ exactly):
- hand-painted fantasy RPG interface button, seen straight on, centred, no perspective, nothing outside the button;
- a thin bronze-gold metallic rim with small warm highlights; inside it a painted surface with a soft brushed,
  slightly mottled texture and gentle inner shading (dark slate grey unless the icon says a colour);
- glyphs, letters and symbols bold and clean, in parchment cream (#f4ecd2) unless the icon says otherwise;
- transparent background (PNG, RGBA), no drop shadow, no glow, no text other than what is asked;
- the button fills the square the way the reference does: round buttons about 250 px across in 256, wide ones
  (shoulder buttons) full width and about half as tall, centred;
- readable at 40 px: bold shapes, strong contrast, no fine detail."""

# Each icon: file name, the Xbox icon it replaces (what it does in the game comes from export_prompts.BUTTONS), the
# prompt for its drawing.
PLAYSTATION = [
    ("Cross", "A", "A round button, face-button size and rim as the reference A. Dark slate surface. One bold cross symbol (a X shape made of two crossing bars, PlayStation's Cross) in bright sky blue (#4f9bff), filling about 55% of the disc."),
    ("Circle", "B", "A round button as the reference B. Dark slate surface. One bold ring symbol (PlayStation's Circle: a thick open ring, not a filled disc) in bright red (#ff5a55), filling about 55% of the disc."),
    ("Square", "X", "A round button as the reference X. Dark slate surface. One bold square outline (PlayStation's Square: a thick open square with softly rounded corners, not filled) in bright pink (#f08ad0), filling about 50% of the disc."),
    ("Triangle", "Y", "A round button as the reference Y. Dark slate surface. One bold triangle outline (PlayStation's Triangle: a thick open upward triangle with softly rounded corners, not filled) in bright green (#46d98a), filling about 55% of the disc."),
    ("L1", "LB", "A wide shoulder button, same shape and size as the reference LB. Dark slate surface. The letters L1 in cream."),
    ("R1", "RB", "A wide shoulder button, same shape and size as the reference RB. Dark slate surface. The letters R1 in cream."),
    ("L2", "LT", "A trigger button, same rounded-square shape and size as the reference LT. Dark slate surface. The letters L2 in cream."),
    ("R2", "RT", "A trigger button, same rounded-square shape and size as the reference RT. Dark slate surface. The letters R2 in cream."),
    ("Create", "View", "A small round button as the reference View. Dark slate surface. One bold share symbol in cream: an open box with an arrow leaving it upward (the DualSense Create button's symbol), no text."),
    ("Options", "Menu", "A small round button as the reference Menu. Dark slate surface. Three bold horizontal bars of equal length in cream (the PlayStation Options button), no text."),
    ("DPad", "DPad", "A D-pad cross, same shape as the reference DPad: four arms, dark slate surface, bronze-gold rim. A small cream dot in the centre."),
    ("LS", "LS", "An analogue stick seen from above, as the reference LS: a dark slate round base with the bronze rim and a lighter grey round cap inside it. The letter L in cream on the cap."),
    ("RS", "RS", "An analogue stick seen from above, as the reference RS: a dark slate round base with the bronze rim and a lighter grey round cap inside it. The letter R in cream on the cap."),
    ("L3", "L3", "As the reference L3: the stick as LS, with the letters L3 in cream on the cap."),
    ("R3", "R3", "As the reference R3: the stick as RS, with the letters R3 in cream on the cap."),
]
NINTENDO64 = [
    ("A", "A", "A round button as the reference A, in the Nintendo 64 pad's blue: a deep royal blue painted surface (#2a52c9). One bold letter A in cream."),
    ("B", "B", "A round button as the reference B, in the Nintendo 64 pad's green: a deep green painted surface (#2f9a3e). One bold letter B in cream."),
    ("CUp", "Y", "A round button as the reference Y, in the Nintendo 64's C-button yellow: a warm golden-yellow painted surface (#f0bd2c). One bold upward-pointing triangle in dark brown-black (#3a2a14), no letter."),
    ("CDown", "X", "A round button as the reference X, in the Nintendo 64's C-button yellow: a warm golden-yellow painted surface (#f0bd2c). One bold downward-pointing triangle in dark brown-black (#3a2a14), no letter."),
    ("CLeft", "View", "A round button as the reference View, in the Nintendo 64's C-button yellow: a warm golden-yellow painted surface (#f0bd2c). One bold left-pointing triangle in dark brown-black (#3a2a14), no letter."),
    ("CRight", "RT", "A round button as the reference Y, in the Nintendo 64's C-button yellow: a warm golden-yellow painted surface (#f0bd2c). One bold right-pointing triangle in dark brown-black (#3a2a14), no letter. (Round, like the other three C buttons, not a trigger shape.)"),
    ("Z", "LT", "A trigger button, same rounded-square shape and size as the reference LT. Dark slate surface. One bold letter Z in cream."),
    ("L", "LB", "A wide shoulder button, same shape and size as the reference LB. Mid slate-grey surface (a touch lighter than the dark ones, as the N64's grey shoulders). One bold letter L in cream."),
    ("R", "RB", "A wide shoulder button, same shape and size as the reference RB. Mid slate-grey surface (a touch lighter than the dark ones, as the N64's grey shoulders). One bold letter R in cream."),
    ("Start", "Menu", "A round button as the reference Menu, in the Nintendo 64's Start red: a deep red painted surface (#c8372c). The word START in small bold cream capitals across the middle, large enough to read at 40 px (letters about 16% of the button's height)."),
    ("DPad", "DPad", "A D-pad cross, same shape as the reference DPad: four arms, dark slate surface, bronze-gold rim. A small cream dot in the centre."),
    ("Stick", "LS", "The Nintendo 64's analogue stick seen from above: a dark slate round base with the bronze rim and a lighter grey round dome inside it (a little smaller than the reference LS's cap), with a few fine concentric ring lines on the dome for grip. No letter."),
]
# Home and Capture, the Switch Online N64 pad's two extra buttons (fast-forward and camera recentre in the port): drawn after the rest of the set.
NINTENDO64_EXTRA = [
    ("Home", "L3", "A small round button as the reference View (round, dark slate surface, bronze-gold rim), the same size as the other round buttons of the Nintendo 64 set in reference-n64/. One bold house symbol in cream (#f4ecd2): a simple pitched roof over a body with a small door cut out (the Nintendo Switch's Home button symbol), filling about 55% of the disc, no text."),
    ("Capture", "R3", "A small round button as the reference View (round, dark slate surface, bronze-gold rim), the same size as the other round buttons of the Nintendo 64 set in reference-n64/. One bold capture symbol in cream (#f4ecd2): a square outline with softly rounded corners and a solid circle in its centre (the Nintendo Switch's Capture button symbol), filling about 55% of the disc, no text."),
]
SHAPE = {"CRight": "Y"}  # icons whose shape is another Xbox icon's (the C-right button is round, RT is a trigger)
SETS = {
    "playstation": dict(title="PlayStation", pack="AidynButtonsPlayStation", folder="playstation", icons=PLAYSTATION,
                        about="DualSense names and symbols (Create and Options). Each face button takes the place of the Xbox button in the same position: Cross is the bottom button (Xbox A), Circle right (B), Square left (X), Triangle top (Y)."),
    "nintendo64": dict(title="Nintendo 64", pack="AidynButtonsNintendo64", folder="nintendo64", icons=NINTENDO64,
                       about="The Nintendo 64 pad's own buttons, as the game itself names them. It has no right stick, so there is no RS, L3 or R3: the game's camera is R held with the stick. The icons are the N64 buttons the port already maps the Xbox ones to."),
    "nintendo64-extra": dict(title="Nintendo 64 (Home and Capture)", pack="AidynButtonsNintendo64Extra", folder="nintendo64", icons=NINTENDO64_EXTRA,
                             also=("reference-n64", "nintendo64"),
                             about="Two more buttons for the Nintendo 64 set that is already drawn (reference-n64/ holds its 12 icons: match them exactly: the same rim, surface, size and hand). Home and Capture are the Switch Online N64 pad's extra buttons; the Xbox icons L3 and R3 stand for them in the reference/ folder (the thumbstick-click discs), only for the size and position."),
}

README = """# Aidyn ReChronicled: {title} button icons

The game shows button prompts ("DETAILS [X]", the controls cards, the arrows beside the pause pages). Today they are the
15 Xbox icons in `reference/`. This package asks for the same set drawn as **{title}** buttons, in the same
hand-painted fashion, so a {title} pad shows its own buttons.

{about}

## What to draw

{count} icons. `manifest.json` and `prompts.txt` list each one: its file name, the Xbox icon it takes the place of
(the reference to copy the shape, size and rim from), what it does in the game, and the drawing prompt.

## Rules

1. **File names exactly as listed**, in `redone/` ({names}).
2. **Square, transparent background**, PNG 8-bit RGBA, 256x256 or larger, the button centred. Round buttons about 250 px
   across in 256; wide ones (shoulder buttons) full width, about half as tall; a trigger button about 240 x 215.
   Match the Xbox reference's size and position for the icon it replaces.
3. **Same hand as the reference**: bronze-gold rim, brushed painted surface, cream glyphs. The set must look like one
   set, and like the Xbox one.
4. **Readable small.** In the game an icon is 7 to 10 texels across: about 30 to 45 pixels on a 1080p screen. Bold
   shapes, strong contrast, no fine detail. `reference-small.png` shows the references at that size.
5. **Meanings recognisable** by shape and colour, as on the real controller (see each prompt).

{style}

## Putting them back

Bring `redone/` back to the PC. The files go into the project's `art/buttons/{folder}/`; `tools/hdui/export_button_sets.py
check {key} <folder>` checks them first. Nothing else changes until the game is told to use them.
"""


def magick(*args):
    return subprocess.run(["magick", *map(str, args)], check=True, capture_output=True, text=True).stdout


def build(key):
    spec = SETS[key]
    root = OUT / spec["pack"]
    shutil.rmtree(root, ignore_errors=True)
    for d in ("reference", "redone", "in-game-xbox"):
        (root / d).mkdir(parents=True)
    xbox_names = list(export_prompts.BUTTONS)
    for n in xbox_names:
        shutil.copyfile(XBOX / f"{n}.png", root / "reference" / f"{n}.png")
    magick("montage", "-label", "%t", *[root / "reference" / f"{n}.png" for n in xbox_names], "-tile", "5x",
           "-geometry", "200x200+8+8", "-background", "#c8b48e", "-pointsize", "16", root / "reference-sheet.png")
    # The references at the size the game draws them (about 40 px), on the pause menu's parchment colour.
    magick("montage", *[root / "reference" / f"{n}.png" for n in xbox_names], "-resize", "40x40", "-tile", "15x",
           "-geometry", "+6+6", "-background", "#c8b48e", root / "reference-small.png")
    for pattern in ("ctl_walk@8x", "ctl_talk@8x", "ctl_magic@8x", "ctl_camera@8x", "prompt_lb@8x", "prompt_rb@8x",
                    "version_x@8x", "version_y@8x"):
        p = BRANDING / f"{pattern}.png"
        if p.exists():
            shutil.copyfile(p, root / "in-game-xbox" / p.name.replace("@8x", ""))
    if "also" in spec:  # another folder of finished icons as a style reference
        folder, art = spec["also"]
        (root / folder).mkdir()
        names = sorted(f.stem for f in (PROJECT / "art/buttons" / art).glob("*.png"))
        for n in names:
            shutil.copyfile(PROJECT / "art/buttons" / art / f"{n}.png", root / folder / f"{n}.png")
        magick("montage", "-label", "%t", *[root / folder / f"{n}.png" for n in names], "-tile", "6x", "-geometry", "200x200+8+8",
               "-background", "#c8b48e", "-pointsize", "16", root / f"{folder}-sheet.png")
    entries, prompts = [], []
    for name, replaces, prompt in spec["icons"]:
        n64, does = export_prompts.BUTTONS[replaces]
        entries.append({"name": name, "file": f"{name}.png", "replaces_xbox": f"{replaces}.png", "n64_button": n64,
                        "does": does, "size": [SIDE, SIDE], "prompt": prompt})
        prompts.append(f"{name}.png  (takes the place of {replaces}.png: {does})\n{prompt}\n")
    (root / "prompts.txt").write_text(STYLE + "\n\n" + "\n".join(prompts))
    (root / "manifest.json").write_text(json.dumps({
        "what": f"Aidyn ReChronicled's button icons, to be drawn as {spec['title']} buttons; no game data",
        "style": STYLE, "reference": "reference/ (the Xbox set, 256x256)", "buttons": entries}, indent=1) + "\n")
    names = ", ".join(f"`{n}.png`" for n, _, _ in spec["icons"])
    (root / "README.md").write_text(README.format(title=spec["title"], about=spec["about"], count=len(entries),
                                                  names=names, style=STYLE, folder=spec["folder"], key=key))
    zip_path = OUT / f"{spec['pack']}.zip"
    zip_path.unlink(missing_ok=True)
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for f in sorted(root.rglob("*")):
            z.write(f, f.relative_to(OUT))
    print(f"export_button_sets.py: {spec['title']}: {len(entries)} icons -> {zip_path} ({zip_path.stat().st_size // 1024} KB)")


def check(key, folder):
    """Finished icons: present, square 256+, RGBA with transparent corners, centred, similar size to the Xbox one
    they replace. Writes check.png: each at 40 px on parchment, over the Xbox references."""
    spec, folder = SETS[key], Path(folder)
    problems = 0
    shown = []
    for name, replaces, _ in spec["icons"]:
        path = folder / f"{name}.png"
        if not path.exists():
            print(f"  MISSING  {name}.png")
            problems += 1
            continue
        w, h, alpha = (magick("identify", "-format", "%w %h %A", path).split() + [""])[:3]
        w, h = int(w), int(h)
        notes = []
        if w != h or w < SIDE:
            notes.append(f"{w}x{h}: must be square, 256 or more")
        if alpha.lower() not in ("blend", "true"):
            notes.append("no alpha channel")
        else:
            corner = float(magick(path, "-format", "%[fx:p{0,0}.a]", "info:") or 1)
            if corner > 0.05:
                notes.append("background is not transparent")
        # Size and centring against the reference, both scaled to 256.
        def box(p):
            g = magick(p, "-resize", f"{SIDE}x{SIDE}", "-background", "none", "-gravity", "center", "-extent",
                       f"{SIDE}x{SIDE}", "-format", "%@", "info:").strip()
            return tuple(int(v) for v in re.match(r"(\d+)x(\d+)\+(\d+)\+(\d+)", g).groups())
        try:
            gw, gh, gx, gy = box(path)
            rw, rh, rx, ry = box(XBOX / f"{SHAPE.get(name, replaces)}.png")
            if abs(gw - rw) > 24 or abs(gh - rh) > 24:
                notes.append(f"drawn {gw}x{gh}, the Xbox one is {rw}x{rh}")
            if abs((gx + gw / 2) - 128) > 8 or abs((gy + gh / 2) - 128) > 8:
                notes.append("not centred")
        except Exception as e:  # noqa: BLE001
            notes.append(f"could not measure ({e})")
        print(f"  {'ok     ' if not notes else 'PROBLEM'}  {name}.png" + ("" if not notes else ": " + "; ".join(notes)))
        problems += bool(notes)
        shown.append(path)
    if shown:
        magick("montage", *shown, "-resize", "40x40", "-tile", "15x", "-geometry", "+6+6", "-background", "#c8b48e",
               folder / "check-small.png")
        magick("montage", "-label", "%t", *shown, "-tile", "5x", "-geometry", "200x200+8+8", "-background", "#c8b48e",
               "-pointsize", "16", folder / "check.png")
        print(f"  contact sheets: {folder / 'check.png'} (large), {folder / 'check-small.png'} (40 px, as in game)")
    print("check: " + ("all good" if not problems else f"{problems} to fix"))
    return 1 if problems else 0


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "check":
        if len(sys.argv) != 4 or sys.argv[2] not in SETS:
            sys.exit(f"usage: export_button_sets.py check {{{'|'.join(SETS)}}} <folder>")
        sys.exit(check(sys.argv[2], sys.argv[3]))
    for key in SETS:
        build(key)


if __name__ == "__main__":
    main()
