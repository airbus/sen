# === render_sbom_document.py ==========================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Renders the bill of materials as a typst document, for a person to read.

BSI TR-03183-2 section 4 asks for JSON or XML, so this accompanies that document and does not
replace it. Its cover carries the document's serial number and hash, so a reader can tell which
one this renders. It shares its page and type with the test report through sen_document.py.

It writes the .typ only, so a runner without typst still produces something a later step compiles.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from collections import Counter
from pathlib import Path

from sen_document import cover, listing, place_logo, preamble, prose, typst_string

TITLE = "Software Bill of Materials"
# What the tables call the product when it is the thing requiring a library. One definition: the
# column that prints it and the column that classifies it were comparing different spellings.
SELF = "Sen"
STANDARDS = "CycloneDX 1.6 (ECMA-424) and BSI TR-03183-2 v2.1.0"


# How a C++ library's code reaches a user, as `sbom.py` states it. Static and header-only both end
# up inside Sen's own binaries; dynamic ships as a file of its own, which is what gives it a
# filename and a hash. Not applied to the npm half, where every package is bundled into one file.
LINKAGE = {
    "static": "static",
    "shared": "dynamic",
    "header-only": "headers",
}

# conan's spelling for a library the platform provides rather than one Sen ships. It is linked
# dynamically and it is not in the archive, which a reader looking for the file needs to know.
SYSTEM_VERSION = "system"


def display_name(component: dict) -> str:
    """The name a reader would type: scoped for npm, bare for conan."""
    group = component.get("group")
    return f"{group}/{component['name']}" if group and group != "sen" else component["name"]


def ecosystem_of(component: dict) -> str:
    """Which half of the build a library comes from, read off its purl."""
    return "npm" if str(component.get("purl", "")).startswith("pkg:npm/") else "conan"


def licence_of(component: dict) -> str:
    """The licence as the document states it, identifier or expression."""
    entries = [entry.get("expression") or entry.get("license", {}).get("id", "") for entry in component["licenses"]]
    return " / ".join(entry for entry in entries if entry)


def website_of(component: dict) -> str:
    """The component's project page, without the scheme or the `github.com/` prefix."""
    for reference in component.get("externalReferences", []):
        if reference.get("type") == "website":
            url = reference["url"].replace("https://", "").replace("http://", "").removeprefix("www.")
            return url.removeprefix("github.com/").rstrip("/")
    return ""


def property_of(component: dict, name: str) -> str:
    """One `sen:` property, or empty."""
    for entry in component.get("properties", []):
        if entry["name"] == name:
            return entry["value"]
    return ""


def linkage_of(component: dict) -> str:
    """Static, dynamic, or neither, and whether a dynamic one ships."""
    linkage = LINKAGE.get(property_of(component, "sen:component:linkage"), "")
    if linkage == "dynamic" and str(component.get("version")) == SYSTEM_VERSION:
        return "dynamic (system)"
    return linkage


def libraries(document: dict) -> list[dict]:
    """The third-party components, which are the ones outside Sen's own group."""
    return sorted(
        (c for c in document["components"] if c.get("group") != "sen"),
        key=lambda c: (ecosystem_of(c), display_name(c).lower()),
    )


def parts(document: dict) -> list[dict]:
    """Sen's own components."""
    return sorted((c for c in document["components"] if c.get("group") == "sen"), key=lambda c: c["name"])


def edges(document: dict) -> dict[str, list[str]]:
    """The dependency graph, by bom-ref."""
    return {entry["ref"]: entry.get("dependsOn", []) for entry in document["dependencies"]}


def dependents_of(document: dict) -> dict[str, list[str]]:
    """What requires each library directly, by name.

    The immediate dependent only, so a reader follows the chain one step at a time. `Sen` appears
    where Sen's own code requires the library.
    """
    label = {c["bom-ref"]: display_name(c) for c in document["components"]}
    root = document["metadata"]["component"]["bom-ref"]
    label[root] = SELF

    dependents: dict[str, set[str]] = {}
    for entry in document["dependencies"]:
        for target in entry.get("dependsOn", []):
            dependents.setdefault(target, set()).add(label.get(entry["ref"], entry["ref"]))
    return {ref: sorted(found) for ref, found in dependents.items()}


def arrival_of(dependents: list[str], own: set[str]) -> str:
    """Whether Sen asks for a library itself, gets it through another, or both.

    "Needed by" shows this only to a reader who knows which names are Sen's, so it is stated.
    """
    direct = any(name in own for name in dependents)
    indirect = any(name not in own for name in dependents)
    if direct and indirect:
        return "direct and transitive"
    return "direct" if direct else "transitive"


def built_from(filename: str) -> str:
    """The toolchain and configuration, out of the archive name.

    `sen-<version>-<processor>-<system>-<compiler>-<compiler version>-<build type>`, which
    `check_package_archive.py` pins with a pattern. Read here so the document holds no second copy.
    """
    fields = filename.removesuffix(".tar.gz").removesuffix(".zip").split("-")
    if len(fields) < 5:
        return ""
    processor, system, compiler, version, build_type = fields[-5:]
    return f"{compiler} {version} {build_type}, for {processor} {system}"


def facts_rows(document: dict, sbom: Path) -> list[tuple[str, str]]:
    """What identifies this document: the release, the archive, and the file it renders."""
    primary = document["metadata"]["component"]
    properties = {entry["name"]: entry["value"] for entry in primary.get("properties", [])}
    archive = properties.get("bsi:component:filename", "not an archive build")
    return [
        ("Product", f"{primary['name']} {primary['version']}"),
        ("Licence", licence_of(primary)),
        ("Archive", archive),
        ("Built", built_from(archive)),
        ("Created", document["metadata"]["timestamp"]),
        ("Serial number", document["serialNumber"]),
        ("Rendered from", f"{sbom.name}, SHA-256 {hashlib.sha256(sbom.read_bytes()).hexdigest()}"),
    ]


def information(document: dict) -> str:
    """Who issued the document and how it is identified."""
    primary = document["metadata"]["component"]
    return prose(
        "= Document information",
        "*Identification.* This document is identified by its title, the serial number of the"
        f" bill of materials it renders ({document['serialNumber']}), and the cover timestamp.",
        f"*Issuing organization.* {document['metadata']['manufacturer']['name']}.",
        "*Change history.* None. Each release writes a new document rather than revising an"
        " earlier one, and BSI TR-03183-2 asks for a separate bill of materials per software"
        f" version; this one belongs to {primary['name']} {primary['version']}.",
    )


def scope(document: dict) -> str:
    """What the document covers, and what it deliberately leaves out."""
    aggregates = {entry["aggregate"] for entry in document.get("compositions", [])}
    completeness = (
        "The C++ dependency graph is complete: every library below is pinned by the lockfile the"
        " release was built from. The product itself is recorded as incomplete, because the npm"
        " dependencies bundled into the web explorer and the MCP gateway are not described here yet."
        if "incomplete" in aggregates
        else "Every component of the product is described here."
    )
    return prose(
        "= Purpose and scope",
        "This document lists the third-party software in the release named on the cover: what it"
        " is, which version, under which licence, and which part of Sen needs it. It renders the"
        " machine-readable bill of materials that ships beside the archive and carries the same"
        " facts.",
        completeness,
        "It holds no vulnerability information, and BSI TR-03183-2 requires that it does not. A"
        " bill of materials is fixed for a given release while what is known about a vulnerability"
        " changes, so a document holding both would carry stale data.",
    )


def references(sbom: Path) -> str:
    """What this document rests on."""
    return listing(
        "= References",
        "This document rests on:",
        [
            f"The bill of materials it renders: `{sbom.name}`, which ships beside the archive.",
            "The lockfile the release resolved from, `.conan/conan.lock`, which pins every library"
            " below to a recipe revision.",
            "The licence files the build harvested, which ship in the archive under"
            " `foss_licenses/` and are reproduced in the last part of this document.",
            f"{STANDARDS}, whose data fields this document and its machine-readable form follow.",
        ],
    )


def glossary() -> str:
    """The words this document uses in a particular way."""
    return listing(
        "= Glossary",
        "Terms this document uses in a particular sense:",
        [
            "*Library.* A third-party package Sen depends on, resolved by conan for C++ and by npm"
            " for what the web explorer and the gateway bundle.",
            "*Direct and transitive.* A library is direct when a part of Sen asks for it by name,"
            " and transitive when another library brings it in. Both ship, and both are listed.",
            "*Recipe revision.* The conan identifier that pins a library's version and the packaging that produced it.",
            "*SPDX identifier.* The standard name of a licence. Where a library offers a choice,"
            " the entry is an SPDX expression using `OR`, and where several apply at once it uses"
            " `AND`.",
            "*Linked in, headers, shared library.* How a library reaches a user: compiled into"
            " Sen's binaries, used only while compiling, or shipped as a file of its own.",
        ],
    )


def revision_of(component: dict) -> str:
    """The recipe revision out of the bom-ref, which is where it is recorded."""
    _, _, qualifiers = component["bom-ref"].partition("?")
    for qualifier in qualifiers.split("&"):
        if qualifier.startswith("rref="):
            return qualifier.removeprefix("rref=")
    return ""


def npm_basis(document: dict) -> str:
    """Whether the npm list is what the bundler packed, or everything it could have packed.

    An unnarrowed list counts packages that never ship, such as binaries for other operating
    systems, and the names do not say which is which.
    """
    values = {property_of(c, "sen:bundle:narrowed") for c in libraries(document) if ecosystem_of(c) == "npm"}
    if values == {"true"}:
        return "This list is what the bundler actually packed, taken from its own record of the files it read."
    return (
        "*This list is every production dependency, not only the packages the bundler packed.* "
        "It was produced without the bundler's record, so it counts packages that never reach "
        "the shipped JavaScript, platform binaries for other operating systems among them."
    )


def libraries_section(document: dict) -> str:
    """What the libraries are, and separately what Sen does with them.

    Two tables, because identity and usage answer different questions and one table is too wide.
    """
    identity: dict[str, list[str]] = {"conan": [], "npm": []}
    usage: dict[str, list[str]] = {"conan": [], "npm": []}
    dependents = dependents_of(document)
    # The names that are Sen's own, which is what makes a requirement direct rather than inherited.
    sen_names = {part["name"] for part in parts(document)} | {SELF}
    for component in libraries(document):
        identity[ecosystem_of(component)].append(
            "  ("
            + ", ".join(
                typst_string(cell)
                for cell in (
                    display_name(component),
                    str(component["version"]),
                    revision_of(component)[:8],
                    component.get("description", ""),
                    licence_of(component),
                )
            )
            + "),"
        )
        reached_by = dependents.get(component["bom-ref"], [])
        cells = [display_name(component), ", ".join(reached_by), arrival_of(reached_by, sen_names)]
        # The C++ table carries the linkage; on the npm one every row would say the same word.
        if ecosystem_of(component) == "conan":
            cells.append(linkage_of(component))
        usage[ecosystem_of(component)].append("  (" + ", ".join(typst_string(cell) for cell in cells) + "),")

    counted = Counter(licence_of(component) for component in libraries(document))
    tally = "\n".join(
        f"  ({typst_string(licence)}, {typst_string(str(count))}),"
        for licence, count in sorted(counted.items(), key=lambda item: (-item[1], item[0]))
    )

    basis = npm_basis(document)
    npm_note = (
        ""
        if not identity["npm"]
        else f"""

== JavaScript packages

#block(below: 1.3em, text(size: 8.5pt, fill: SLATE)[
  Bundled into the web explorer and the MCP gateway by esbuild, so they ship inside those
  JavaScript files rather than as packages of their own. npm records no recipe revision; the
  version and the integrity hash in the lockfile are what pin these.

  {basis}
])

#table(
  columns: (auto, auto, 1fr, 4.4cm),
  stroke: (x: none, y: 0.4pt + RULE),
  inset: (x: 5pt, y: 6pt),
  align: (left, left, left, left),
  fill: banded,
  table.header(
    label-text("Package"), label-text("Version"), label-text("What it is"), label-text("Licence"),
  ),
  ..NPM_IDENTITY.map(row => (
    raw(row.at(0)),
    raw(row.at(1)),
    text(size: 8pt)[#row.at(3)],
    raw(row.at(4)),
  )).flatten(),
)

== How Sen uses the JavaScript packages

#table(
  columns: (auto, 5.2cm, auto),
  stroke: (x: none, y: 0.4pt + RULE),
  inset: (x: 5pt, y: 6pt),
  align: (left, left, left, left),
  fill: banded,
  table.header(
    label-text("Package"), label-text("Needed by"), label-text("Required"),
  ),
  ..NPM_USAGE.map(row => (
    raw(row.at(0)),
    text(size: 8pt)[#row.at(1)],
    text(size: 8pt, fill: SLATE)[#row.at(2)],
  )).flatten(),
)
"""
    )

    return f"""= The libraries

#let IDENTITY = (
{chr(10).join(identity["conan"])}
)
#let USAGE = (
{chr(10).join(usage["conan"])}
)
#let NPM_IDENTITY = (
{chr(10).join(identity["npm"])}
)
#let NPM_USAGE = (
{chr(10).join(usage["npm"])}
)
#let TALLY = (
{tally}
)

== C++ libraries

// The description takes the flex and the licence a fixed width: left to size itself, one
// 44-character expression sets the column for all the rows and squeezes the prose to five lines.
#table(
  columns: (auto, auto, auto, 1fr, 4.4cm),
  stroke: (x: none, y: 0.4pt + RULE),
  inset: (x: 5pt, y: 6pt),
  align: (left, left, left, left, left),
  fill: banded,
  table.header(
    label-text("Library"), label-text("Version"), label-text("Recipe"),
    label-text("What it is"), label-text("Licence"),
  ),
  ..IDENTITY.map(row => (
    raw(row.at(0)),
    raw(row.at(1)),
    text(font: MONO, size: 7pt, fill: SLATE)[#row.at(2)],
    text(size: 8pt)[#row.at(3)],
    raw(row.at(4)),
  )).flatten(),
)

#block(above: 1.1em, below: 1.3em, text(size: 8.5pt, fill: SLATE)[
  "Recipe" is the first eight characters of the conan recipe revision, which pins the packaging
  that produced the library and not only its version. The machine-readable document carries it in
  full, and so does each library's licence entry in the last part, with its project page.
])

== How Sen uses the C++ libraries

// No 1fr anywhere: with one the table stretches to the page and leaves most of "needed by"
// empty, because only one row is a list. A fixed width there wraps that row instead.
#table(
  columns: (auto, 5.2cm, auto, auto),
  stroke: (x: none, y: 0.4pt + RULE),
  inset: (x: 5pt, y: 6pt),
  align: (left, left, left, left),
  fill: banded,
  table.header(
    label-text("Library"), label-text("Needed by"), label-text("Required"), label-text("Linking"),
  ),
  ..USAGE.map(row => (
    raw(row.at(0)),
    text(size: 8pt)[#row.at(1)],
    text(size: 8pt, fill: SLATE)[#row.at(2)],
    text(size: 8pt, fill: SLATE)[#row.at(3)],
  )).flatten(),
)

#block(above: 1.1em, below: 1.3em, text(size: 8.5pt, fill: SLATE)[
  "Needed by" names what requires a library directly: Sen's own code, or another library. Follow
  it twice to walk the chain.

  "Required" says whether Sen asks for the library itself or inherits it. *Direct* means a part
  of Sen names it; *transitive* means another library brought it in and Sen never asked; *direct
  and transitive* means both. All of them ship either way.

  "Linking" is how the code reaches a user, and it decides what else this document can say about
  a library. *Static* and *headers* end up inside Sen's own binaries, so there is no file to name
  and no hash to take; *dynamic* ships as its own shared library, which is why it carries both;
  and *dynamic (system)* is provided by the platform and is not in the archive at all.
]){npm_note}

== By licence

#table(
  columns: (1fr, auto),
  stroke: (x: none, y: 0.4pt + RULE),
  inset: (x: 5pt, y: 5pt),
  align: (left, right),
  table.header(label-text("Licence"), label-text("Libraries")),
  ..TALLY.map(pair => (raw(pair.at(0)), pair.at(1))).flatten(),
)

#block(above: 1.1em, below: 1.3em, text(size: 8.5pt, fill: SLATE)[
  The identifiers are SPDX. `OR` is a choice the licence offers; `AND` means every one of them
  applies. Each is reproduced in full in the last part of this document.
])
"""


def project_line(component: dict) -> str:
    """Where the library comes from and which packaging of it, for its licence section.

    The full recipe revision, where the table above shortens it.
    """
    site = website_of(component)
    revision = revision_of(component)
    published = f"Published at `{site}`." if site else ""
    packaged = f" Recipe revision `{revision}`." if revision else ""
    return f"{published}{packaged}".strip()


def baked_notice(component: dict, baked: Path | None) -> str:
    """The notice from the tree the build bakes for the docs page.

    One directory per package under the section its half belongs to, with a scoped npm name
    flattened the way the bake writes it: `@babel/runtime` becomes `@babel-runtime`.
    """
    if baked is None or not baked.is_dir():
        return ""
    wanted = display_name(component).replace("/", "-")
    for section in sorted(entry for entry in baked.iterdir() if entry.is_dir()):
        harvested = section / wanted
        if harvested.is_dir():
            notices = [entry for entry in sorted(harvested.rglob("*")) if entry.is_file()]
            if notices:
                return "\n\n".join(entry.read_text(encoding="utf-8", errors="replace") for entry in notices)
    return ""


def notice_for(component: dict, tree: Path | None, baked: Path | None = None) -> str:
    """The licence text, from what the bill of materials carries or from the harvested tree."""
    for entry in component["licenses"]:
        attachment = entry.get("license", {}).get("text")
        if attachment:
            return attachment["content"]
    if tree is None:
        return ""
    for reference in component.get("externalReferences", []):
        if reference.get("type") == "license":
            inside = Path(reference["url"].replace("%20", " ")).relative_to("foss_licenses")
            path = tree / inside
            if path.is_file():
                return path.read_text(encoding="utf-8", errors="replace")
    # What `generate()` collects: one directory per dependency, keeping the package's layout.
    # Every file in it, because a package can ship two notices. A REUSE project's `LICENSES` pool
    # is a directory, so iterating files leaves it out.
    harvested = tree / component["name"] / "licenses"
    if harvested.is_dir():
        notices = [entry for entry in sorted(harvested.iterdir()) if entry.is_file()]
        if notices:
            return "\n\n".join(entry.read_text(encoding="utf-8", errors="replace") for entry in notices)
    return baked_notice(component, baked)


def licence_texts(document: dict, tree: Path | None, baked: Path | None = None) -> str:
    """The notices in full, which an identifier does not discharge.

    MIT and the BSD licences ask a distributor to reproduce the notice, and BSI section 6.1 says a
    text is no substitute for an identifier, so the document carries identifiers and texts both.
    """
    sections = []
    for component in libraries(document):
        # The name reaches the typesetter as a string, not as markup: an npm scope starts with
        # @, which typst reads as a reference to a label, and the compile fails on it.
        title = typst_string(f"{display_name(component)} {component['version']}")
        heading = f"#heading(level: 2, outlined: false)[#{title}]"
        text = notice_for(component, tree, baked)
        if not text:
            # A system library is not in the archive, so saying its notice ships there would be
            # false rather than merely incomplete.
            whereabouts = (
                "The platform provides this library rather than the release, so the archive"
                " carries neither a copy of it nor a notice for it."
                if str(component.get("version")) == SYSTEM_VERSION
                else "The notice ships in the archive under `foss_licenses/` and was not available to this rendering."
            )
            sections.append(
                prose(heading, f"Licensed under {licence_of(component)}. {project_line(component)} {whereabouts}")
            )
            continue
        sections.append(
            f"{heading}\n\n"
            f"#block(below: 0.9em, text(size: 7.5pt, fill: SLATE)"
            f"[Licensed under {licence_of(component)}. {project_line(component)}])\n\n"
            f"#block(below: 1.6em, raw({typst_string(text)}, block: true))\n"
        )
    opening = (
        "One section per library, in the order of the table above, with the notice exactly as the"
        " library ships it. A project written as `owner/name` is a GitHub repository."
    )
    return "= Licences in full\n\n" + prose("", opening).lstrip("\n") + "\n" + "\n".join(sections)


def render(document: dict, sbom: Path, tree: Path | None, baked: Path | None = None, mark: str = "") -> str:
    """The typst source."""
    primary = document["metadata"]["component"]
    note = (
        "This document is generated from the bill of materials named above, which the build"
        " writes from the dependency graph it resolved."
        "\n    #linebreak()\n    "
        "Nothing in it is written or kept by hand, and an edited copy is no longer the record of"
        " anything."
    )
    return "\n".join(
        [
            "// Generated by .github/scripts/render_sbom_document.py. Do not edit.",
            "//",
            "// The data sits above the presentation, so a library name or a licence text cannot",
            "// reach the typesetter as markup.",
            f'#set document(title: "Sen {TITLE}", author: "Sen")',
            preamble(TITLE, f"{primary['name']} {primary['version']}"),
            cover(TITLE, facts_rows(document, sbom), note, mark),
            information(document),
            scope(document),
            references(sbom),
            glossary(),
            libraries_section(document),
            licence_texts(document, tree, baked),
        ]
    )


def main() -> int:
    """Returns 0 when the source was written."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sbom", required=True, type=Path, help="the CycloneDX document to render")
    parser.add_argument("--output", required=True, type=Path, help="the .typ to write")
    parser.add_argument("--licence-tree", type=Path, help="the harvested licences, for the notices in full")
    parser.add_argument("--notice-tree", type=Path, help="the baked foss_licenses tree, which holds the npm notices")
    parser.add_argument("--logo", type=Path, help="the mark for the cover; without it the cover carries the title")
    args = parser.parse_args()

    document = json.loads(args.sbom.read_text(encoding="utf-8"))
    if not document.get("components"):
        print(f"{args.sbom} lists no component.", file=sys.stderr)
        return 1

    mark = place_logo(args.logo, args.output)
    source = render(document, args.sbom, args.licence_tree, args.notice_tree, mark)
    args.output.write_text(source, encoding="utf-8")
    print(f"wrote {args.output} for {len(libraries(document))} libraries")
    return 0


if __name__ == "__main__":
    sys.exit(main())
