# === test_sen_document.py =============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that the image carries every face the generated documents set their type in.

F-298: the test report names a monospace face the image does not install, typst substitutes it
silently, and the document still compiles. The check that was there tested one of the two faces the
document asked for, which is why this one reads the declarations instead of a list of its own.
"""

import re
from pathlib import Path

import sen_document

ROOT = Path(__file__).resolve().parents[2]
IMAGE = ROOT / ".github" / "workflows" / "ci-image.yaml"


def test_every_declared_face_is_checked_for_in_the_image():
    """A face the documents name and the image lacks substitutes, and nothing says so."""
    recipe = IMAGE.read_text(encoding="utf-8")

    for face in sorted(set(sen_document.FONTS.values())):
        filename = sen_document.FONT_FILES[face]
        assert filename in recipe, f"ci-image.yaml does not check for {face} ({filename}.ttf)"


def test_every_declared_face_has_a_file_to_check_for():
    """The check is by file, so a face with no filename recorded cannot be checked at all."""
    missing = sorted(set(sen_document.FONTS.values()) - set(sen_document.FONT_FILES))

    assert missing == [], f"no filename recorded for {missing}, so the image check cannot cover them"


def test_the_preamble_sets_type_only_in_declared_faces():
    """A face named inline instead of through a constant escapes both checks above.

    That is how a face the image lacks reached the documents before: declared once, used
    everywhere, and checked nowhere.
    """
    preamble = sen_document.preamble("Title", "Subject")
    declared = set(sen_document.FONTS.values())

    for face in re.findall(r'font:\s*"([^"]+)"', preamble):
        assert face in declared, f"{face} is set directly and is not declared in FONTS"

    for name, face in sen_document.FONTS.items():
        assert f'#let {name} = "{face}"' in preamble, f"{name} is declared and the preamble does not use it"
