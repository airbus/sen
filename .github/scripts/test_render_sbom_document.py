# === test_render_sbom_document.py =====================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks on the reader's half of the artifact: what the cover identifies and what the notices say.

The typst source is checked rather than a compiled PDF: typst lives in the CI image and these run
anywhere, and what could go wrong here is the document saying something untrue, not the typesetting.
"""

import hashlib
import json

import pytest
from render_sbom_document import (
    built_from,
    facts_rows,
    licence_texts,
    linkage_of,
    notice_for,
    render,
)


def component(name, licence, version="1.0", linkage="shared", site="https://example.invalid/x"):
    """A dependency as the published document carries one."""
    return {
        "bom-ref": f"pkg:conan/{name}@{version}?rref=0123456789abcdef",
        "name": name,
        "version": version,
        "purl": f"pkg:conan/{name}@{version}",
        "type": "library",
        "licenses": [{"expression": licence, "acknowledgement": "concluded"}],
        "manufacturer": {"url": [site]},
        "externalReferences": [{"type": "website", "url": site}],
        "properties": [{"name": "sen:component:linkage", "value": linkage}],
    }


def document(components, archive="sen-0.7.2-x86_64-linux-gnu-12.3.0-release.tar.gz"):
    """A published document, shaped as sbom.py writes one."""
    return {
        "specVersion": "1.6",
        "serialNumber": "urn:uuid:8bb74744-f152-418f-bdd8-7f84b92c9144",
        "metadata": {
            "timestamp": "2026-12-03T13:29:34Z",
            "manufacturer": {"name": "Airbus", "url": ["https://github.com/airbus/sen"]},
            "component": {
                "bom-ref": "pkg:conan/sen@0.7.2",
                "name": "sen",
                "version": "0.7.2",
                "licenses": [{"expression": "Apache-2.0"}],
                "properties": [{"name": "bsi:component:filename", "value": archive}],
                "components": [],
            },
        },
        "components": components,
        "dependencies": [{"ref": "pkg:conan/sen@0.7.2", "dependsOn": [c["bom-ref"] for c in components]}],
        "compositions": [{"aggregate": "incomplete", "dependencies": []}],
    }


@pytest.fixture
def sbom(tmp_path):
    """The document on disk, which is what the cover hashes."""
    path = tmp_path / "sen-0.7.2-x86_64-linux-gnu-12.3.0-release.cdx.json"
    path.write_text(json.dumps(document([component("spdlog", "MIT")])), encoding="utf-8")
    return path


def test_the_cover_identifies_the_document_it_renders(sbom):
    """A reader holding a PDF has to be able to tell which document it is a rendering of."""
    rows = dict(facts_rows(json.loads(sbom.read_text(encoding="utf-8")), sbom))

    assert rows["Serial number"] == "urn:uuid:8bb74744-f152-418f-bdd8-7f84b92c9144"
    assert hashlib.sha256(sbom.read_bytes()).hexdigest() in rows["Rendered from"]
    assert sbom.name in rows["Rendered from"]


def test_the_cover_states_the_toolchain_from_the_archive_name():
    """The name already carries it, so the document is not asked to repeat it."""
    assert built_from("sen-0.7.2-x86_64-linux-gnu-12.3.0-release.tar.gz") == ("gnu 12.3.0 release, for x86_64 linux")
    assert built_from("sen-0.7.2-amd64-windows-msvc-19.44.35230.0-release.zip") == (
        "msvc 19.44.35230.0 release, for amd64 windows"
    )


def test_a_name_that_carries_no_toolchain_says_nothing():
    """Better an empty row than a row assembled out of whatever the name happened to hold."""
    assert not built_from("sen-0.7.2.tar.gz")


@pytest.mark.parametrize(
    ("stated", "printed"),
    [("shared", "dynamic"), ("static", "static"), ("header-only", "headers"), ("", "")],
)
def test_the_linkage_is_read_from_what_the_document_states(stated, printed):
    """sbom.py writes these three words, and a fourth would print nothing rather than guess."""
    assert linkage_of(component("x", "MIT", linkage=stated)) == printed


def test_a_system_library_is_marked_as_the_platform_s():
    """It is linked dynamically and it is not in the archive, which a reader needs to know."""
    assert linkage_of(component("opengl", "MIT", version="system")) == "dynamic (system)"


def test_a_notice_comes_from_the_tree_the_build_harvested(tmp_path):
    """Every file of it: a package can ship two notices and quoting one is half the attribution."""
    harvested = tmp_path / "libdwarf" / "licenses"
    harvested.mkdir(parents=True)
    (harvested / "COPYING").write_text("the LGPL applies", encoding="utf-8")
    (harvested / "COPYING-libdwarf").write_text("the FreeBSD terms too", encoding="utf-8")
    (harvested / "LICENSES").mkdir()  # a REUSE pool is a directory, and says nothing about what ships

    notice = notice_for(component("libdwarf", "LGPL-2.1-only"), tmp_path)

    assert "the LGPL applies" in notice
    assert "the FreeBSD terms too" in notice


def test_a_system_library_does_not_claim_its_notice_ships(tmp_path):
    """Nothing of it is in the archive, so pointing a reader at foss_licenses/ would be false."""
    rendered = licence_texts(document([component("opengl", "MIT", version="system")]), tmp_path)

    assert "The platform provides this library" in rendered
    assert "ships in the archive" not in rendered


def test_a_licence_text_cannot_become_typesetting(tmp_path):
    """A notice is third-party data: one holding typst markup must reach the page as text."""
    harvested = tmp_path / "trouble" / "licenses"
    harvested.mkdir(parents=True)
    (harvested / "LICENSE").write_text('#set page(paper: "a6") $sum$ `raw`', encoding="utf-8")

    rendered = licence_texts(document([component("trouble", "MIT")]), tmp_path)

    assert "\\#set page" not in rendered  # not escaped by accident into a different construct
    assert 'raw("#set page(paper: \\"a6\\") $sum$ `raw`", block: true)' in rendered


def test_the_document_renders_without_a_mark(sbom):
    """The logo is optional: a run without it produces the same document minus the mark."""
    source = render(json.loads(sbom.read_text(encoding="utf-8")), sbom, None)

    assert "Software Bill of Materials" in source
    assert "image(" not in source


def test_a_bundled_package_s_notice_comes_from_the_baked_tree(tmp_path):
    """The npm notices sit under the section they were baked for, with a scoped name flattened.

    They are not in the tree conan writes, so a renderer given only that one prints 32 packages
    with no notice at all.
    """
    section = tmp_path / "Web Explorer (npm)" / "@dnd-kit-core"
    section.mkdir(parents=True)
    (section / "LICENSE").write_text("the dnd-kit terms", encoding="utf-8")
    bundled = component("core", "MIT")
    bundled.update(group="@dnd-kit", purl="pkg:npm/%40dnd-kit/core@6.1.0")

    assert "the dnd-kit terms" in notice_for(bundled, tmp_path / "nothing-here", tmp_path)
