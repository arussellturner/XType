"""The characters XType can show and type, shared by fontgen.py and layoutgen.py.

fontgen.py draws every one of these that a font file has. layoutgen.py lets a
keyboard layout type only those that every font file has, so that a key never
types a character one of the typefaces would show as an empty box.
"""
from pathlib import Path

import freetype

FONT_DIR = Path(__file__).resolve().parent / "fonts"

CODEPOINTS = sorted(set(
    list(range(0x20, 0x7F))            # ASCII
    + list(range(0xA0, 0x100))         # Latin-1: Western European letters and signs
    + list(range(0x100, 0x180))        # Latin Extended-A: Central and Eastern European letters
    + [0x218, 0x219, 0x21A, 0x21B]     # Romanian S and T with comma below
    # Accents on their own, which a dead key types when no letter takes the accent.
    + [0x2C6, 0x2C7, 0x2D8, 0x2D9, 0x2DA, 0x2DB, 0x2DC, 0x2DD]
    + [0x2013, 0x2014, 0x2018, 0x2019, 0x201A, 0x201C, 0x201D, 0x201E, 0x2022, 0x2026, 0x2039, 0x203A,
       0x20AC, 0x2192, 0x2122]
))

# The text faces a note can be shown in (the monospace face is for code only).
TEXT_FONT_FILES = [
    "Literata.ttf", "Literata-Italic.ttf",
    "AtkinsonHyperlegible-Regular.ttf", "AtkinsonHyperlegible-Bold.ttf",
    "AtkinsonHyperlegible-Italic.ttf", "AtkinsonHyperlegible-BoldItalic.ttf",
    "JetBrainsMono.ttf",
]


# Letters drawn from the parts of other letters where a font file has no shape
# of its own for them: {letter: (the capital it stands on, the letter whose dot
# it takes, that letter without its dot)}. The Turkish capital I with a dot is
# one: the sans-serif face has every other Turkish letter, and not this.
COMPOSED = {0x0130: (0x49, 0x69, 0x131)}


def has(face, cp):
    """Whether a font file can show a character: its own shape, or one made of parts it has."""
    if face.get_char_index(cp) != 0:
        return True
    return cp in COMPOSED and all(face.get_char_index(p) != 0 for p in COMPOSED[cp])


def typeable():
    """The code points every font file has: what a keyboard layout may type."""
    ok = set(CODEPOINTS)
    for name in TEXT_FONT_FILES:
        face = freetype.Face(str(FONT_DIR / name))
        ok = {cp for cp in ok if has(face, cp)}
    return ok
