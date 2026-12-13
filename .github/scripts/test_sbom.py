# === test_sbom.py =====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks on the release document's licence rulings and its hashes.

The expressions asserted here are written out literally rather than read from `RULINGS`: a fixture
built from the table under test cannot fail when the table is wrong.
"""

import hashlib
import io
import json
import re
import sys
import tarfile
import zipfile

import pytest
import sbom
from check_package_archive import check_archive, sbom_path
from sbom import collected_licences, drop_unshipped, enrich, linkage_problems, needs_ruling


def raw_document(components):
    """A document shaped like the one conan's generator writes."""
    return {
        "specVersion": "1.6",
        "metadata": {
            "component": {
                "bom-ref": "root-uuid",
                "name": "sen/0.0.0-dev",
                "type": "library",
                "authors": [{"name": "Someone (someone@example.com)"}],
            },
            "timestamp": "2026-11-27T00:00:00Z",
            # Conan 2.26 puts the recipe's author on the component; a metadata-level `authors` is
            # here too, because the field is optional there and the document must drop both.
            "authors": [{"name": "Someone (someone@example.com)"}],
        },
        "components": components,
        "dependencies": [{"ref": "root-uuid", "dependsOn": []}],
    }


def component(name, licences):
    """A dependency as conan emits it: one `licenses` entry per declared licence."""
    return {
        "bom-ref": f"pkg:conan/{name}@1.0",
        "name": name,
        "version": "1.0",
        "purl": f"pkg:conan/{name}@1.0",
        "type": "library",
        "licenses": [{"license": {"id": identifier}} for identifier in licences],
    }


@pytest.fixture
def archive(tmp_path):
    """A release archive holding a single executable."""
    payload = tmp_path / "sen-0.7.2" / "bin" / "sen"
    payload.parent.mkdir(parents=True)
    payload.write_bytes(b"not really a binary")
    payload.chmod(0o755)
    path = tmp_path / "sen-0.7.2.tar.gz"
    with tarfile.open(path, "w:gz") as tar:
        tar.add(payload, arcname="sen-0.7.2/bin/sen")
    return path


def write_tar(path, members):
    """A tar release, each member given the mode asked for."""
    with tarfile.open(path, "w:gz") as tar:
        for name, content, mode in members:
            info = tarfile.TarInfo(name)
            info.size = len(content)
            info.mode = mode
            tar.addfile(info, io.BytesIO(content))
    return path


def write_zip(path, members):
    """A zip release, each member given the Unix mode asked for."""
    with zipfile.ZipFile(path, "w") as zip_file:
        for name, content, mode in members:
            info = zipfile.ZipInfo(name)
            info.external_attr = mode << 16
            zip_file.writestr(info, content)
    return path


@pytest.fixture
def windows_archive(tmp_path):
    """A zip release as the Windows leg builds it: a program and a text file beside it."""
    return write_zip(
        tmp_path / "sen-0.7.2.zip",
        [("sen-0.7.2/bin/sen.exe", b"not really a program", 0o644), ("sen-0.7.2/LICENSE.txt", b"Apache-2.0", 0o644)],
    )


def executable_property(component):
    """What the document states about this file component being a program."""
    return {p["name"]: p["value"] for p in component["properties"]}["bsi:component:executable"]


def test_a_choice_of_licences_becomes_a_single_expression(archive):
    """Several `licenses` entries mean every one applies, so a choice must be one expression.

    concurrentqueue carries both operators: a choice of BSD or Boost for the library, and the
    zlib term for the semaphore its blocking queue embeds, which holds either way.
    """
    bom, unruled = enrich(
        raw_document([component("concurrentqueue", ["BSD-2-Clause", "BSL-1.0"])]), str(archive), "0.7.2", {}
    )
    assert unruled == []
    assert bom["components"][0]["licenses"] == [
        {"expression": "(BSD-2-Clause OR BSL-1.0) AND Zlib", "acknowledgement": "concluded"}
    ]


def test_a_ruling_is_marked_concluded_and_names_nobody(archive):
    """A ruling is a reading of the files, which CycloneDX calls `concluded`.

    Who made it is in the pull request that records it and in `git blame`, not in the document: a
    release asset is public and permanent, so it carries no person's name and no address.
    """
    bom, _ = enrich(
        raw_document([component("fast_float", ["Apache-2.0", "MIT", "BSL-1.0"])]), str(archive), "0.7.2", {}
    )
    assert bom["components"][0]["licenses"] == [
        {"expression": "Apache-2.0 OR MIT OR BSL-1.0", "acknowledgement": "concluded"}
    ]
    text = json.dumps(bom)
    # A purl carries an `@` before the version, so an address is what is searched for, not the sign.
    assert re.search(r"[\w.+-]+@[\w-]+\.[a-z]{2,}", text) is None
    assert not any(word in text for word in ("Parodi", "Spalazzi", "confirmed-by"))


def test_a_proposed_expression_is_not_a_ruling(archive, monkeypatch):
    """An expression written here but not yet accepted in review must fail, not publish."""
    monkeypatch.setitem(sbom.RULINGS, "mystery", ("MIT OR Apache-2.0", sbom.PROPOSED))
    bom, unruled = enrich(raw_document([component("mystery", ["MIT", "Apache-2.0"])]), str(archive), "0.7.2", {})
    assert unruled == ["mystery"]
    assert bom["components"][0]["licenses"] == [{"expression": "NOASSERTION", "acknowledgement": "concluded"}]


def test_an_unknown_multi_licence_component_fails(archive):
    """A dependency nobody has looked at cannot publish a guess."""
    _, unruled = enrich(raw_document([component("newcomer", ["MIT", "GPL-3.0-only"])]), str(archive), "0.7.2", {})
    assert unruled == ["newcomer"]


def test_a_component_shipping_more_licences_than_it_declares_needs_a_ruling():
    """Libdwarf declares the LGPL alone and ships the FreeBSD terms beside it."""
    assert needs_ruling(component("libdwarf", ["LGPL-2.1-only"]), {"libdwarf": 2})


def test_a_component_whose_licences_agree_with_its_recipe_needs_no_ruling():
    """One declared licence and one shipped file leave nothing to decide."""
    assert not needs_ruling(component("asio", ["BSL-1.0"]), {"asio": 1})


def test_a_reuse_pool_is_not_a_licence_of_the_package(tmp_path):
    """`licenses/LICENSES` holds every licence the upstream repository uses, not what ships."""
    root = tmp_path / "licences"
    (root / "nlohmann_json" / "licenses" / "LICENSES").mkdir(parents=True)
    (root / "nlohmann_json" / "licenses" / "LICENSE.MIT").write_text("MIT")
    (root / "nlohmann_json" / "licenses" / "LICENSES" / "GPL-3.0-only.txt").write_text("GPL")
    assert collected_licences(str(root)) == {"nlohmann_json": 1}


def test_the_primary_component_states_the_archive_hash(archive):
    """The document sits beside the archive, so it has to identify it."""
    bom, _ = enrich(raw_document([]), str(archive), "0.7.2", {})
    stated = bom["metadata"]["component"]["externalReferences"][0]["hashes"][0]["content"]
    assert stated == hashlib.sha512(archive.read_bytes()).hexdigest()


def test_the_recipe_author_does_not_reach_the_document(archive):
    """The recipe's author names a person and their address; a release asset is public."""
    bom, _ = enrich(raw_document([]), str(archive), "0.7.2", {})
    assert "authors" not in bom["metadata"]
    assert "authors" not in bom["metadata"]["component"]
    assert bom["metadata"]["component"]["manufacturer"]["name"] == "Airbus"
    assert "example.com" not in json.dumps(bom)


def test_the_primary_component_is_the_release_not_the_build(archive):
    """The raw document names the build's git-describe version, not the tag."""
    bom, _ = enrich(raw_document([]), str(archive), "0.7.2", {})
    assert bom["metadata"]["component"]["name"] == "sen"
    assert bom["metadata"]["component"]["version"] == "0.7.2"
    assert bom["metadata"]["component"]["purl"] == "pkg:conan/sen@0.7.2"
    assert bom["dependencies"][0]["ref"] == "pkg:conan/sen@0.7.2"


def test_every_shipped_file_is_hashed(archive):
    """BSI 3.2.2 asks for a filename and a hash for each file delivered."""
    bom, _ = enrich(raw_document([]), str(archive), "0.7.2", {})
    shipped = bom["metadata"]["component"]["components"]
    assert [c["name"] for c in shipped] == ["sen-0.7.2/bin/sen"]
    with tarfile.open(archive) as tar:
        content = tar.extractfile("sen-0.7.2/bin/sen").read()
    assert shipped[0]["externalReferences"][0]["hashes"][0]["content"] == hashlib.sha512(content).hexdigest()


def linkage_of(bom, name):
    """The linkage this document states for a component, or None when it states none."""
    component = next(c for c in bom["components"] if c["name"] == name)
    properties = {p["name"]: p["value"] for p in component.get("properties", [])}
    return properties.get("sen:component:linkage")


def test_the_linkage_comes_from_the_graph_not_a_default(archive):
    """A dynamically linked dependency is not reported as part of our binaries."""
    components = [component("spdlog", ["MIT"]), component("libdwarf", ["LGPL-2.1-only"])]
    recorded = {"spdlog": "shared-library", "libdwarf": "static-library"}
    bom, _ = enrich(raw_document(components), str(archive), "0.7.2", {}, recorded)
    assert linkage_of(bom, "spdlog") == "shared"
    assert linkage_of(bom, "libdwarf") == "static"


def test_a_header_only_dependency_is_not_called_static(archive):
    """It ships no library at all, and the document says so rather than guessing."""
    bom, _ = enrich(
        raw_document([component("asio", ["BSL-1.0"])]), str(archive), "0.7.2", {}, {"asio": "header-library"}
    )
    assert linkage_of(bom, "asio") == "header-only"


def test_a_component_with_no_recorded_package_type_is_refused(archive):
    """The release job wiring can omit a component; the document must not then invent its linkage."""
    bom, _ = enrich(raw_document([component("spdlog", ["MIT"])]), str(archive), "0.7.2", {}, {})
    assert linkage_of(bom, "spdlog") is None
    assert linkage_problems(bom, {}) == ["spdlog: no package type recorded"]


def test_an_unrecognised_package_type_is_refused(archive):
    """A type this script has no word for stops the release rather than passing through."""
    recorded = {"pybind11": "python-require"}
    bom, _ = enrich(raw_document([component("pybind11", ["BSD-3-Clause"])]), str(archive), "0.7.2", {}, recorded)
    assert linkage_of(bom, "pybind11") is None
    assert linkage_problems(bom, recorded) == ["pybind11: unknown package type 'python-require'"]


def test_libdwarf_is_not_offered_as_a_choice(archive):
    """Its permissive and GPL parts are tools the build excludes, so the library is LGPL alone.

    An `OR` here would tell a consumer that the copyleft terms are one option among several, and a
    scanner resolving the expression would pick the other one.
    """
    counts = {"libdwarf": 2}  # COPYING and COPYING-libdwarf, against one declared licence
    bom, unruled = enrich(
        raw_document([component("libdwarf", ["LGPL-2.1-only"])]),
        str(archive),
        "0.7.2",
        counts,
        {"libdwarf": "static-library"},
    )
    assert unruled == []
    licences = next(c for c in bom["components"] if c["name"] == "libdwarf")["licenses"]
    assert licences == [{"expression": "LGPL-2.1-only", "acknowledgement": "concluded"}]


def test_a_zip_release_is_read_rather_than_crashing(windows_archive):
    """Windows releases are zips, and the Windows legs are half the matrix."""
    bom, _ = enrich(raw_document([]), str(windows_archive), "0.7.2", {})
    shipped = bom["metadata"]["component"]["components"]
    assert [c["name"] for c in shipped] == ["sen-0.7.2/bin/sen.exe"]
    with zipfile.ZipFile(windows_archive) as zip_file:
        content = zip_file.read("sen-0.7.2/bin/sen.exe")
    assert shipped[0]["externalReferences"][0]["hashes"][0]["content"] == hashlib.sha512(content).hexdigest()


def test_a_windows_program_is_executable_whatever_mode_the_zip_carries(windows_archive):
    """Windows has no execute bit, and both members here carry the same synthesised mode."""
    bom, _ = enrich(raw_document([]), str(windows_archive), "0.7.2", {})
    shipped = bom["metadata"]["component"]["components"]
    assert [c["name"] for c in shipped] == ["sen-0.7.2/bin/sen.exe"]
    assert (shipped[0]["type"], executable_property(shipped[0])) == ("application", "executable")


def test_a_mode_in_the_zip_does_not_decide_it(tmp_path):
    """An archive writer may store any mode it likes, and libarchive on Windows stores one.

    The tar half is the other way round: its modes come from the install tree, so they are read.
    """
    path = write_zip(tmp_path / "sen-0.7.2.zip", [("sen-0.7.2/LICENSE.txt", b"Apache-2.0", 0o755)])
    bom, _ = enrich(raw_document([]), str(path), "0.7.2", {})
    assert bom["metadata"]["component"]["components"] == []


def test_an_archive_in_neither_format_is_refused(tmp_path):
    """An unreadable name must stop the release, not write a document stating no files at all."""
    path = tmp_path / "sen-0.7.2.tar.bz2"
    path.write_bytes(b"whatever")
    with pytest.raises(SystemExit):
        enrich(raw_document([]), str(path), "0.7.2", {})


def test_the_document_does_not_claim_to_be_complete(archive):
    """A tool acts on that word, and the npm half of the inventory is generated elsewhere."""
    bom, _ = enrich(raw_document([]), str(archive), "0.7.2", {})
    assert bom["compositions"][0]["aggregate"] == "incomplete"


def test_a_tar_member_is_a_program_by_its_mode(tmp_path):
    """The Linux install tree carries real modes, and bin/sen has no suffix to read."""
    path = write_tar(
        tmp_path / "sen-0.7.2.tar.gz",
        [("sen-0.7.2/bin/sen", b"a program", 0o755), ("sen-0.7.2/LICENSE.txt", b"Apache-2.0", 0o644)],
    )
    bom, _ = enrich(raw_document([]), str(path), "0.7.2", {})
    shipped = bom["metadata"]["component"]["components"]
    assert [c["name"] for c in shipped] == ["sen-0.7.2/bin/sen"]
    assert (shipped[0]["type"], executable_property(shipped[0])) == ("application", "executable")


def test_the_document_lands_where_the_check_looks(archive, tmp_path, monkeypatch):
    """One definition of the convention: the writer asks the check where the document belongs."""
    raw = tmp_path / "raw.cdx.json"
    raw.write_text(json.dumps(raw_document([])), encoding="utf-8")
    linkage = tmp_path / "linkage.json"
    linkage.write_text("{}", encoding="utf-8")
    origins = tmp_path / "origins.json"
    origins.write_text(json.dumps({"spdlog": {"version": "1.15.3", "files": ["libspdlog.so.1.15"]}}), encoding="utf-8")
    argv = ["sbom", "--raw", str(raw), "--linkage", str(linkage), "--origins", str(origins)]
    argv += ["--archive", str(archive), "--version", "0.7.2"]
    monkeypatch.setattr(sys, "argv", argv)
    assert sbom.main() == 0
    assert sbom_path(archive).is_file()
    assert not any(p.startswith("no sbom") for p in check_archive(archive, expect_sbom=True))


# What conan records for each dependency: the version, and the files its package installs.
ORIGINS = {
    "libdwarf": {"version": "0.11.1", "files": ["libdwarf.so", "libdwarf.so.2", "dwarf.dll"]},
    "spdlog": {"version": "1.15.3", "files": ["libspdlog.so.1.15"]},
}


@pytest.fixture
def install_archive(tmp_path):
    """A release archive laid out as the install tree does: programs, libraries, and the rest."""
    return write_tar(
        tmp_path / "sen-0.7.2.tar.gz",
        [
            ("sen-0.7.2/bin/sen", b"our program", 0o755),
            # 0644, as a release installs a library: the mode cannot be what makes it a component.
            ("sen-0.7.2/lib/libcore.so.0.0.0", b"our library", 0o644),
            ("sen-0.7.2/lib/libdwarf.so.2", b"not ours", 0o644),
            # The gateway ships as a bundle node runs, read-only and beside its own wrapper.
            ("sen-0.7.2/bin/sen-mcp-gateway.cjs", b"// bundled javascript", 0o644),
            ("sen-0.7.2/bin/sen-mcp-gateway.cjs.map", b"{}", 0o644),
            ("sen-0.7.2/libs/core/include/sen/core/base/hash32.h", b"a header", 0o644),
            ("sen-0.7.2/lib/cmake/sen/sen_targets.cmake", b"an export", 0o644),
            ("sen-0.7.2/LICENSE.txt", b"Apache-2.0", 0o644),
        ],
    )


def with_dwarf(archive, **kwargs):
    """The document for an archive shipping libdwarf, ruled and with its origin recorded."""
    graph = raw_document([component("libdwarf", ["LGPL-2.1-only"])])
    graph["components"][0]["externalReferences"] = [{"type": "website", "url": "https://www.prevanders.net"}]
    return enrich(graph, str(archive), "0.7.2", {"libdwarf": 2}, {"libdwarf": "shared-library"}, ORIGINS, **kwargs)


def shipped_by_member(bom):
    """The file components of a document, keyed by their path inside the archive."""
    return {c["name"].split("/", 1)[1]: c for c in bom["metadata"]["component"]["components"]}


def test_a_shipped_third_party_library_takes_the_licence_of_its_component(install_archive):
    """The defect this closes: every file claimed Apache-2.0, an LGPL library among them."""
    bom, unruled = with_dwarf(install_archive)
    assert unruled == []
    assert shipped_by_member(bom)["lib/libdwarf.so.2"]["licenses"] == [
        {"expression": "LGPL-2.1-only", "acknowledgement": "concluded"}
    ]


def test_a_shipped_third_party_library_is_not_attributed_to_us(install_archive):
    """Its creator and its version are the component's, not the release's."""
    shipped = shipped_by_member(with_dwarf(install_archive)[0])["lib/libdwarf.so.2"]
    assert shipped["version"] == "1.0"  # the version the document states for libdwarf
    assert shipped["version"] != "0.7.2"
    assert shipped["manufacturer"] == {"url": ["https://www.prevanders.net"]}


def test_a_file_from_a_component_the_document_omits_is_refused(install_archive):
    """Conan can install a runtime file for a dependency its own document does not carry.

    There is no licence to take from a component that is not there, and ours is the one answer
    that file must not be given, so the release stops instead of guessing.
    """
    bom, unruled = enrich(raw_document([]), str(install_archive), "0.7.2", {}, {}, ORIGINS)
    assert unruled == ["libdwarf"]
    shipped = shipped_by_member(bom)["lib/libdwarf.so.2"]
    assert shipped["version"] == "0.11.1"


def test_what_we_built_stays_ours(install_archive):
    """A file no dependency installed is ours, under our licence and at the release version."""
    shipped = shipped_by_member(with_dwarf(install_archive)[0])
    for member in ("bin/sen", "lib/libcore.so.0.0.0"):
        assert shipped[member]["licenses"] == [{"expression": "Apache-2.0"}]
        assert shipped[member]["manufacturer"]["name"] == "Airbus"
        assert shipped[member]["version"] == "0.7.2"


def test_only_the_executable_files_are_components(install_archive):
    """BSI 3.2.1 compels an archive and its executable files; any other file is optional."""
    assert sorted(shipped_by_member(with_dwarf(install_archive)[0])) == [
        "bin/sen",
        "bin/sen-mcp-gateway.cjs",
        "lib/libcore.so.0.0.0",
        "lib/libdwarf.so.2",
    ]


def test_a_bundle_a_runtime_executes_is_a_component(install_archive):
    """BSI 8.1.4 counts interpreted code an executable file, so the gateway's bundle is compelled.

    It ships read-only with no suffix a loader knows, and the source map beside it is data.
    """
    shipped = shipped_by_member(with_dwarf(install_archive)[0])
    assert executable_property(shipped["bin/sen-mcp-gateway.cjs"]) == "executable"
    assert shipped["bin/sen-mcp-gateway.cjs"]["type"] == "application"
    assert "bin/sen-mcp-gateway.cjs.map" not in shipped


def test_a_shared_library_is_a_library_and_the_program_an_application(install_archive):
    """CycloneDX types them differently, and a .so is executable code without being a program."""
    shipped = shipped_by_member(with_dwarf(install_archive)[0])
    assert shipped["bin/sen"]["type"] == "application"
    assert shipped["lib/libdwarf.so.2"]["type"] == "library"


def test_every_file_component_states_its_dependencies(install_archive):
    """A component with none says so with an empty entry rather than by being absent."""
    bom, _ = with_dwarf(install_archive)
    graph = {entry["ref"]: entry for entry in bom["dependencies"]}
    for component in bom["metadata"]["component"]["components"]:
        assert graph[component["bom-ref"]]["dependsOn"] == []


def test_the_completeness_of_what_the_archive_contains_is_stated(install_archive):
    """`assemblies` is where that belongs; `dependencies` covers the graph."""
    bom, _ = with_dwarf(install_archive)
    composition = bom["compositions"][0]
    refs = [c["bom-ref"] for c in bom["metadata"]["component"]["components"]]
    assert composition["assemblies"] == ["pkg:conan/sen@0.7.2"] + refs
    assert set(refs) <= set(composition["dependencies"])


def test_a_licence_taken_from_the_recipe_says_so(install_archive):
    """A component needing no ruling carries what the supplier declared, marked as declared."""
    bom, _ = enrich(
        raw_document([component("asio", ["BSL-1.0"])]), str(install_archive), "0.7.2", {"asio": 1}, {}, ORIGINS
    )
    assert bom["components"][0]["licenses"] == [{"license": {"id": "BSL-1.0", "acknowledgement": "declared"}}]


def test_without_the_recorded_files_the_document_is_refused(install_archive, tmp_path, monkeypatch, capsys):
    """An empty map would make every shipped file read as ours, which is the defect it fixes."""
    raw = tmp_path / "raw.cdx.json"
    raw.write_text(json.dumps(raw_document([])), encoding="utf-8")
    for name in ("linkage.json", "origins.json"):
        (tmp_path / name).write_text("{}", encoding="utf-8")
    argv = ["sbom", "--raw", str(raw), "--linkage", str(tmp_path / "linkage.json")]
    argv += ["--origins", str(tmp_path / "origins.json"), "--archive", str(install_archive), "--version", "0.7.2"]
    monkeypatch.setattr(sys, "argv", argv)
    assert sbom.main() == 1
    assert "No dependency files recorded" in capsys.readouterr().err


def test_a_library_ships_read_only_and_is_still_a_component(install_archive):
    """A release installs its libraries read-only, so the mode cannot decide what is described.

    Reading the mode alone covered the programs and left out every library, which is the set the
    licence work is for.
    """
    shipped = shipped_by_member(with_dwarf(install_archive)[0])
    assert executable_property(shipped["lib/libdwarf.so.2"]) == "executable"
    assert shipped["lib/libdwarf.so.2"]["type"] == "library"


@pytest.fixture
def bundle_archive(tmp_path):
    """An archive shipping only what we built: a program and the bundle node runs.

    No third-party library, so the only thing left to rule is the npm half.
    """
    return write_tar(
        tmp_path / "sen-0.7.2.tar.gz",
        [
            ("sen-0.7.2/bin/sen", b"our program", 0o755),
            ("sen-0.7.2/bin/sen-mcp-gateway.cjs", b"// bundled javascript", 0o644),
        ],
    )


def npm_half(parent="mcp_gateway", narrowed=True, licence=None):
    """What npm_sbom.mjs writes for one bundle, narrowed to what the bundler packed."""
    licence = licence or {"license": {"id": "MIT"}}
    return {
        "schema": 1,
        "parent": parent,
        "section": "MCP Gateway (npm)",
        "narrowed": narrowed,
        "bundle": "sen-mcp-gateway",
        "root": "the-bundle-itself",
        "components": [
            {
                "bom-ref": "pkg:npm/%40modelcontextprotocol/sdk@1.4.0",
                "name": "sdk",
                "group": "@modelcontextprotocol",
                "version": "1.4.0",
                "purl": "pkg:npm/%40modelcontextprotocol/sdk@1.4.0",
                "type": "library",
                "licenses": [licence],
            }
        ],
        "dependencies": [{"ref": "the-bundle-itself", "dependsOn": ["pkg:npm/%40modelcontextprotocol/sdk@1.4.0"]}],
    }


def test_a_bundled_package_becomes_a_component_of_the_release(bundle_archive):
    """BSI 3.2.7 counts a component contained in another a dependency of it, which a bundle is."""
    bom, unruled = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS, [npm_half()])

    assert unruled == []
    bundled = next(c for c in bom["components"] if c["name"] == "sdk")
    assert {p["name"]: p["value"] for p in bundled["properties"]}["sen:bundle:parent"] == "mcp_gateway"
    edge = next(e for e in bom["dependencies"] if bundled["bom-ref"] in e.get("dependsOn", []))
    assert edge["ref"] == "pkg:conan/sen@0.7.2"


def test_the_inventory_is_complete_only_once_the_bundles_are_in(bundle_archive):
    """The word is what a tool acts on, so it follows the halves rather than the intention."""
    without, _ = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS)
    with_npm, _ = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS, [npm_half()])

    assert without["compositions"][0]["aggregate"] == "incomplete"
    assert with_npm["compositions"][0]["aggregate"] == "complete"


def test_a_bundled_package_is_not_asked_for_a_linkage(bundle_archive):
    """It is inside one JavaScript file, so there is no static or shared to state."""
    bom, _ = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS, [npm_half()])

    assert linkage_problems(bom, {}) == []


def test_a_licence_named_in_free_text_needs_a_ruling(bundle_archive):
    """Section 6.1 asks for an identifier, and npm takes whatever a package.json holds."""
    free_text = {"license": {"name": "SIL OPEN FONT LICENSE"}}
    half = npm_half(parent="webexplorer", licence=free_text)
    half["components"][0].update(name="geist", group=None, purl="pkg:npm/geist@1.7.1")

    bom, unruled = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS, [half])

    assert unruled == []
    assert next(c for c in bom["components"] if c["name"] == "geist")["licenses"] == [
        {"expression": "OFL-1.1", "acknowledgement": "concluded"}
    ]


def test_free_text_nobody_has_ruled_is_refused(bundle_archive):
    """A package whose licence is a phrase rather than an identifier cannot publish a guess."""
    half = npm_half(licence={"license": {"name": "The Unicorn Public Licence"}})
    half["components"][0]["name"] = "unicorn"

    _, unruled = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS, [half])

    assert unruled == ["unicorn"]


def test_an_unnarrowed_half_is_refused(bundle_archive, tmp_path, monkeypatch, capsys):
    """Without the bundler's record npm lists packages that never reach the bundle."""
    npm = tmp_path / "npm"
    npm.mkdir()
    (npm / "mcp_gateway.json").write_text(json.dumps(npm_half(narrowed=False)), encoding="utf-8")
    raw = tmp_path / "raw.cdx.json"
    raw.write_text(json.dumps(raw_document([])), encoding="utf-8")
    for name in ("linkage.json", "origins.json"):
        (tmp_path / name).write_text(json.dumps({} if name == "linkage.json" else ORIGINS), encoding="utf-8")
    argv = ["sbom", "--raw", str(raw), "--linkage", str(tmp_path / "linkage.json")]
    argv += ["--origins", str(tmp_path / "origins.json"), "--npm", str(npm)]
    argv += ["--archive", str(bundle_archive), "--version", "0.7.2"]
    monkeypatch.setattr(sys, "argv", argv)

    assert sbom.main() == 1
    assert "without the bundler's record" in capsys.readouterr().err


def test_a_package_npm_describes_without_a_licence_is_ruled(bundle_archive):
    """The Geist font arrives from npm with no `licenses` key at all.

    5.2.2 requires a distribution licence of every component, so an absent field cannot pass.
    """
    half = npm_half(parent="webexplorer")
    half["components"][0].update(name="geist", group=None, purl="pkg:npm/geist@1.7.1")
    del half["components"][0]["licenses"]

    bom, unruled = enrich(raw_document([]), str(bundle_archive), "0.7.2", {}, {}, ORIGINS, [half])

    assert unruled == []
    assert next(c for c in bom["components"] if c["name"] == "geist")["licenses"] == [
        {"expression": "OFL-1.1", "acknowledgement": "concluded"}
    ]


def test_a_dependency_the_archive_does_not_carry_is_not_a_component():
    """Their graph entries go too, so no `dependsOn` names a component the document omits."""
    carried = {"name": "spdlog", "bom-ref": "ref-spdlog", "licenses": [{"license": {"id": "MIT"}}]}
    absent = {"name": "zstd", "bom-ref": "ref-zstd", "licenses": [{"license": {"id": "BSD-3-Clause"}}]}
    bom = raw_document([carried, absent])
    bom["dependencies"] = [
        {"ref": "ref-spdlog", "dependsOn": ["ref-zstd"]},
        {"ref": "ref-zstd", "dependsOn": []},
    ]

    dropped = drop_unshipped(bom, {"spdlog": "shared-library"})

    assert dropped == ["zstd"]
    assert [c["name"] for c in bom["components"]] == ["spdlog"]
    assert bom["dependencies"] == [{"ref": "ref-spdlog", "dependsOn": []}]


def test_nothing_is_dropped_when_no_linkage_was_recorded_at_all():
    """Dropping everything would turn a build fault into a document that states almost nothing."""
    component = {"name": "spdlog", "bom-ref": "ref-spdlog", "licenses": [{"license": {"id": "MIT"}}]}
    bom = raw_document([component])

    assert drop_unshipped(bom, {}) == []
    assert [c["name"] for c in bom["components"]] == ["spdlog"]
