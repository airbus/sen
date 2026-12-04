# === sen_document.py ==================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""The shape Sen's generated documents share: the page, the type, the cover and the front matter.

`render_test_document.py` holds its own copy of this design; the two should be one definition.
The faces named here are the ones the CI image installs. A face it lacks substitutes silently
and repaginates the document, so the image is checked for each one.
"""

from __future__ import annotations

import shutil
from pathlib import Path

# Declared here as well as in the preamble so a check can read them: the image has to carry every
# face a document names, and a list kept by hand goes stale.
FONTS = {
    "DISPLAY": "Liberation Sans",
    "BODY": "Liberation Sans",
    "MONO": "Liberation Mono",
}

# The file each face lives in, which is what a container check can test for: there is no
# fontconfig in the image to ask.
FONT_FILES = {
    "Liberation Sans": "LiberationSans-Regular.ttf",
    "Liberation Mono": "LiberationMono-Regular.ttf",
}

PREAMBLE = """
#set page(
  paper: "a4",
  margin: (top: 2.2cm, rest: 2cm),
  numbering: "1 / 1",
  header: context {
    if here().page() > 2 {
      set text(size: 8pt, fill: rgb("#4a5058"))
      grid(
        columns: (1fr, auto),
        align: (left, right),
        text[DOCUMENT-TITLE],
        text[DOCUMENT-SUBJECT],
      )
      v(-6pt)
      line(length: 100%, stroke: 0.4pt + rgb("#dcdfe3"))
    }
  },
)

#let DISPLAY = "DISPLAY-FACE"
#let BODY = "BODY-FACE"
#let MONO = "MONO-FACE"

#let INK = rgb("#1a1d21")
#let SLATE = rgb("#4a5058")
#let RULE = rgb("#dcdfe3")
#let BAND = rgb("#f4f5f7")
#let ACCENT = rgb("#2d4a63")

// Figures line up in columns, so the digits are the same width.
#set text(font: BODY, size: 9pt, fill: INK, number-width: "tabular")
#set par(leading: 0.68em, spacing: 1.15em, justify: true)
// Prose only: justification stretches a wrapped heading across its column.
#show table: set par(justify: false)
#show grid: set par(justify: false)
// Justified text breaks between the two plus signs. One rule covers every mention.
#show "C++": box[C++]
#show raw: set text(font: MONO)

#let NUMBERED-DEPTH = 2
#set heading(numbering: (..levels) => {
  if levels.pos().len() <= NUMBERED-DEPTH { numbering("1.1", ..levels) }
})
#let heading-number(it) = if it.numbering != none and it.level <= NUMBERED-DEPTH {
  [#counter(heading).display(it.numbering)#h(0.6em)]
}

// A level-one heading opens a page, except the front matter, where a page apiece would leave
// three in a row three-quarters empty. The break is weak, so one already at the top adds none.
#let runs-on = ([Purpose and scope], [References], [Glossary])
#show heading.where(level: 1): it => {
  if not runs-on.contains(it.body) {
    pagebreak(weak: true)
  }
  block(above: 0.4em, below: 0.95em, width: 100%)[
    #text(font: DISPLAY, size: 17pt, weight: "bold", fill: INK)[#heading-number(it)#it.body]
    #v(5pt, weak: true)
    #line(length: 100%, stroke: 1.8pt + INK)
  ]
}
#show heading.where(level: 2): it => block(above: 1.6em, below: 0.75em)[
  #text(font: DISPLAY, size: 14pt, weight: "bold", fill: INK)[#heading-number(it)#it.body]
]
#show heading.where(level: 3): it => block(above: 1.5em, below: 0.6em)[
  #text(font: DISPLAY, size: 12pt, weight: "bold", fill: INK)[#heading-number(it)#it.body]
]

#let label-text(name) = text(size: 6.5pt, fill: SLATE, weight: "bold", tracking: 0.09em)[#upper(name)]
#let banded = (x, y) => if calc.odd(y) { BAND } else { none }
"""


LOGO_NAME = "sen-logo.svg"


def place_logo(source: Path | None, beside: Path) -> str:
    """Copies the mark beside the document and returns the typst that draws it.

    typst resolves an image path relative to the document, which is written into the build tree
    while the mark lives in the sources.
    """
    if source is None or not source.is_file():
        if source is not None:
            print(f"no logo at {source}; the cover carries the title alone")
        return ""

    shutil.copyfile(source, beside.parent / LOGO_NAME)
    # With the comma: the mark is one item of a stack's argument list, and typst rejects two
    # expressions juxtaposed without one. Leaving it off is F-300, where the construct compiles
    # only for as long as the logo is never found.
    return f'image("{LOGO_NAME}", height: 3.6cm),'


def typst_string(value: str) -> str:
    """Quotes a value as a typst string literal.

    A component name and a licence text come from a third-party package, so they reach the
    typesetter as data: one holding #, $, a bracket or a backtick changes nothing.
    """
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    escaped = escaped.replace("\n", "\\n").replace("\r", "").replace("\t", "  ")
    return f'"{escaped}"'


def preamble(title: str, subject: str) -> str:
    """The shared preamble, with the running header and the declared faces filled in."""
    filled = PREAMBLE.replace("DOCUMENT-TITLE", title).replace("DOCUMENT-SUBJECT", subject)
    for name, face in FONTS.items():
        filled = filled.replace(f"{name}-FACE", face)
    return filled


def prose(heading: str, *paragraphs: str) -> str:
    """A section of plain prose."""
    body = "\n\n".join(f"  {paragraph}" for paragraph in paragraphs)
    return f"""{heading}

#block(below: 1.4em, text(size: 8.5pt, fill: SLATE)[
{body}
])
"""


def listing(heading: str, lead: str, items: list[str]) -> str:
    """A section whose body is a list, with a sentence introducing it."""
    listed = "\n".join(f"  - {item}" for item in items)
    return f"""{heading}

#block(below: 1.4em, text(size: 8.5pt, fill: SLATE)[
  {lead}

{listed}
])
"""


def cover(title: str, meta: list[tuple[str, str]], note: str, mark: str = "") -> str:
    """The title page, then the contents.

    The meta grid is the document's identity: what it describes and which run produced it.
    """
    # Flat cells, not pairs: a grid takes its cells as arguments and rejects an array. And the
    # value is an argument rather than a content block, where a quoted string typesets its quotes.
    rows = "\n".join(
        f"      label-text({typst_string(name)}), text(font: MONO, size: 8pt, fill: SLATE, {typst_string(value)}),"
        for name, value in meta
    )
    return f"""#v(3.2cm)

#align(center)[
  // A stack rather than paragraph spacing, which does not hold the mark and the name apart.
  #stack(
    spacing: 0.25cm,
    {mark}align(center, text(font: DISPLAY, size: 34pt, weight: "bold", fill: INK,
      top-edge: "cap-height", bottom-edge: "baseline")[Sen]),
  )
  #v(1.83cm)
  #text(font: DISPLAY, size: 26pt, weight: "bold", fill: INK)[{title}]
  #v(1.6cm)
  #block[
    #grid(
      columns: (auto, auto),
      row-gutter: 4pt,
      column-gutter: 16pt,
      align: (right, left),
{rows}
    )
  ]
  #v(1.4cm)
  #text(size: 8pt, fill: SLATE, style: "italic")[
    {note}
  ]
]

#pagebreak()

#heading(level: 1, outlined: false, numbering: none)[Contents]

#outline(title: none, depth: 2, indent: 1em)

#pagebreak()
"""
