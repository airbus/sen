# === check_package_archive.py =========================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that the archive built by CPack is complete.

The release workflow attaches this archive to the GitHub release and the
installer script unpacks it, so its layout is a contract. Without this check a
dropped install rule ships a healthy-looking archive, and a changed archive
name silently leaves the release with no artifacts at all.
"""

import argparse
import hashlib
import json
import re
import sys
import tarfile
import zipfile
from pathlib import Path

# What the archive must hold, as paths under its top-level directory. Keep the
# lists short: one representative of each thing an install rule ships. Files and
# directories are separate, so a directory cannot stand in for a missing file.
REQUIRED_FILES = (
    "LICENSE.txt",
    # sen.exe on Windows; either spelling satisfies this entry.
    "bin/sen",
    "lib/cmake/sen/sen_targets.cmake",
    "lib/cmake/sen/sen-config-version.cmake",
    "lib/cmake/sen/util/sen_utils.cmake",
)

REQUIRED_DIRECTORIES = (
    "libs/core/include/sen/core",
    "resources/syntax_highlighting",
)

# Named without prefix or extension because those differ by platform: libcore.so,
# libcore.dylib, core.dll. Nothing above covers a shared library, so an archive shipping none
# satisfied every entry.
#
# core is linked by the sen executable. term is a component, and a missing component is the
# silent case: components are opened by name only when a config asks for one. term ships in
# basic and full; a barebones package has none.
#
# spdlog is the third-party library a consumer links. Without it the find module falls back to
# header-only, so a consumer compiles its own registry and the kernel's logger configuration never
# reaches it. That is a configure warning and nothing afterwards, so the archive is where it is
# caught.
REQUIRED_LIBRARIES = ("core", "term", "spdlog")

# LGPL-2.1-only, shipped shared so a recipient can replace it. Only Linux links it.
LINUX_ONLY_LIBRARIES = ("dwarf",)

# What a build with the C# bindings adds: the runtime for each framework, and the C library it loads.
CSHARP_FILES = tuple(
    f"lib/dotnet/{framework}/{assembly}.dll"
    for framework in ("net8.0", "netstandard2.0")
    for assembly in ("Sen", "Sen.Util", "Sen.Hla")
)
CSHARP_LIBRARY = "sen_c"

# Defines the installed cmake export has to carry, read out of the file rather than inferred from
# its name. SPDLOG_SHARED_LIB selects which ABI mode spdlog's headers compile against, and on the
# conan path the kernel's exported interface is the only thing that carries it: the find module
# declares it on its vendored branch, which a conan consumer does not reach.
REQUIRED_EXPORT_DEFINES = ("SPDLOG_SHARED_LIB",)

# The export file the defines live in, matched by its tail so that both install layouts answer:
# lib/cmake/sen on main, cmake/sen on release/0.7.x.
EXPORT_FILE = "sen_targets.cmake"

# The document the release publishes beside each archive, and the properties BSI asks of its
# primary component. `sbom.py` writes them; this is the other end of that contract.
SBOM_SUFFIX = ".cdx.json"
# The rendering of that document, for a reader. BSI section 4 asks for JSON or XML, so the PDF
# accompanies the document and does not replace it.
SBOM_RENDERED_SUFFIX = ".pdf"
BSI_PROPERTY_NAMES = (
    "bsi:component:filename",
    "bsi:component:executable",
    "bsi:component:archive",
    "bsi:component:structured",
)

# The kernel links Crashpad's handler library and forks itself to run it, so no separate
# handler program is installed. A test pins that in the build tree; the archive is assembled
# separately, so one could ship the program with every check we own still green.
FORBIDDEN_FILES = ("crashpad_handler",)

# sen-<version>-<processor>-<system>-<compiler>-<version>-<build type>, lower case, with symbols
# in the build type's place for the archive of split debug information. One segment per field:
# install.sh counts them. The version is a tag or "latest", and a tag may carry an -rc suffix, then -csharp.
NAME_PATTERN = re.compile(
    r"^sen-[^-]+(?:-rc\d+(?:-csharp)?)?-[^-]+-[^-]+-[^-]+-[^-]+-(release|debug|relwithdebinfo|symbols)$"
)


def list_entries(archive: Path) -> list[str]:
    """Lists the files in the archive, without their common top-level directory.

    Only directory members are dropped, so an install rule that produces an
    empty directory cannot satisfy a required file. Symlinks count: the sen
    executable and the versioned libraries ship as links.
    """
    if archive.suffixes[-2:] == [".tar", ".gz"]:
        with tarfile.open(archive) as tar:
            names = [member.name for member in tar.getmembers() if not member.isdir()]
    elif archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as zip_file:
            names = [name for name in zip_file.namelist() if not name.endswith("/")]
    else:
        raise SystemExit(f"Error: unsupported archive type: {archive.name}")

    if not names:
        raise SystemExit(f"Error: the archive holds no entries: {archive.name}")

    roots = {name.split("/", 1)[0] for name in names}
    if len(roots) != 1:
        raise SystemExit(f"Error: expected one top-level directory, found {sorted(roots)}")

    return [name.split("/", 1)[1] for name in names if "/" in name]


def read_member(archive: Path, entry: str) -> str | None:
    """One member's text, addressed the way `list_entries` reports it, without the top directory."""
    if archive.suffixes[-2:] == [".tar", ".gz"]:
        with tarfile.open(archive) as tar:
            for member in tar.getmembers():
                if member.isfile() and member.name.split("/", 1)[-1] == entry:
                    handle = tar.extractfile(member)
                    return handle.read().decode("utf-8", "replace") if handle else None
    elif archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as zip_file:
            for name in zip_file.namelist():
                if name.split("/", 1)[-1] == entry:
                    return zip_file.read(name).decode("utf-8", "replace")
    return None


def missing_export_defines(archive: Path, entries: list[str]) -> list[str]:
    """Returns the required defines the cmake export does not carry.

    An absent export file is already reported as a missing entry, so this says nothing about it
    rather than reporting the same gap twice.
    """
    exports = [entry for entry in entries if entry.rsplit("/", 1)[-1] == EXPORT_FILE]
    if not exports:
        return []
    text = read_member(archive, exports[0]) or ""
    return [define for define in REQUIRED_EXPORT_DEFINES if define not in text]


def archive_stem(archive: Path) -> str:
    """Returns the archive name without its extension."""
    name = archive.name
    for suffix in (".tar.gz", ".zip"):
        if name.endswith(suffix):
            return name[: -len(suffix)]

    raise SystemExit(f"Error: unsupported archive type: {name}")


def missing_entries(entries: list[str], stem: str = "") -> list[str]:
    """Returns the required files and directories the archive does not hold."""
    if stem.endswith("-symbols"):
        return _missing_symbols(entries)

    present = set(entries)
    missing = [name for name in REQUIRED_FILES if name not in present and f"{name}.exe" not in present]
    missing += [name for name in REQUIRED_DIRECTORIES if not any(entry.startswith(f"{name}/") for entry in entries)]
    libraries = REQUIRED_LIBRARIES + (LINUX_ONLY_LIBRARIES if "-linux-" in stem else ())
    missing += [
        f"{name} (shared library)"
        for name in libraries
        if not any(_is_shared_library(entry, name) for entry in entries)
    ]
    # MSVC keeps debug information outside the binary, so a Windows archive built for it and
    # shipping no .pdb has nothing to debug with while satisfying every entry above.
    if "relwithdebinfo" in stem and "-windows-" in stem:
        if not any(entry.lower().endswith(".pdb") for entry in entries):
            missing.append("a .pdb (debug information for Windows)")
    return missing


def missing_csharp(entries: list[str]) -> list[str]:
    """Returns what an archive built with the C# bindings does not hold of them."""
    present = set(entries)
    missing = [name for name in CSHARP_FILES if name not in present]
    if not any(_is_shared_library(entry, CSHARP_LIBRARY) for entry in entries):
        missing.append(f"{CSHARP_LIBRARY} (shared library)")
    return missing


def _missing_symbols(entries: list[str]) -> list[str]:
    """What a symbols archive has to hold, which is nothing the other archives hold.

    It ships debug information and no program, so the checks above would reject every
    valid one. What makes it valid instead is carrying debug information at all: an
    archive that packaged an empty symbols directory would otherwise pass every check
    while being useless, which is the failure this whole change exists to remove.
    """
    if any(entry.endswith(".debug") for entry in entries):
        return []
    if any(entry.lower().endswith(".pdb") for entry in entries):
        return []
    return ["debug information (no .debug or .pdb entry)"]


def _is_shared_library(entry: str, name: str) -> bool:
    """Whether an archive entry is the shared library `name`, where the loader looks for it.

    The directory follows from the spelling rather than the platform: a DLL is a runtime
    artefact and ships beside the executables, while .so and .dylib ship in the library
    directory. A versioned suffix counts, since libcore.so is a symlink to libcore.so.0.0.0.
    """
    directory, _, stem = entry.rpartition("/")
    if stem == f"{name}.dll":
        return directory == "bin"

    if stem == f"lib{name}.dylib" or stem.startswith(f"lib{name}.so"):
        return directory == "lib"

    return False


def check_archive(archive: Path, expect_sbom: bool = False, expect_csharp: bool = False) -> list[str]:
    """Returns the problems found in the archive, empty when it is complete."""
    problems = []
    stem = archive_stem(archive)
    if not NAME_PATTERN.match(stem):
        problems.append(f"name does not match the expected pattern: {archive.name}")

    entries = list_entries(archive)
    problems.extend(f"missing entry: {entry}" for entry in missing_entries(entries, stem))
    if expect_csharp and not stem.endswith("-symbols"):
        problems.extend(f"missing entry: {entry}" for entry in missing_csharp(entries))
    problems.extend(f"must not ship: {entry}" for entry in forbidden_entries(entries, stem))
    problems.extend(f"cmake export does not carry {define}" for define in missing_export_defines(archive, entries))
    # A symbols archive is debug information for the release beside it rather than a delivery of
    # its own, so nothing publishes a document for it. One found beside it is still checked.
    if (expect_sbom and not stem.endswith("-symbols")) or sbom_path(archive).is_file():
        problems.extend(sbom_problems(archive))
        rendered = sbom_rendered_path(archive)
        if not rendered.is_file():
            problems.append(f"no rendered document beside the archive: {rendered.name}")
    return problems


def sbom_path(archive: Path) -> Path:
    """The document that belongs beside this archive."""
    return archive.with_name(archive_stem(archive) + SBOM_SUFFIX)


def sbom_rendered_path(archive: Path) -> Path:
    """The rendering of that document, which belongs beside it."""
    return archive.with_name(archive_stem(archive) + SBOM_RENDERED_SUFFIX)


def licence_problems(components: list[dict]) -> list[str]:
    """What these components' licences fail to say.

    BSI 5.2.2 asks a distribution licence of every component, so an absent one is a gap rather
    than a silence, and several entries read as a conjunction where one expression says what the
    recipe meant.
    """
    problems = []
    for component in components:
        licences = component.get("licenses") or []
        name = component.get("name", "an unnamed component")
        if not licences:
            problems.append(f"sbom states no licence for {name}")
        if any(licence.get("expression") == "NOASSERTION" for licence in licences):
            problems.append(f"sbom leaves the licence of {name} unruled")
        if len(licences) > 1:
            problems.append(f"sbom gives {name} several licences where one expression says what they mean")
    return problems


def sbom_problems(archive: Path) -> list[str]:
    """Returns the problems in the document beside the archive, empty when it is sound.

    The document states the archive's hash, so it cannot live inside the archive: putting it there
    would change the hash it states. Beside it is also where a consumer looks.

    Schema validation is not here. It needs the three CycloneDX schema files, and this repository
    vendors no third-party data yet, so that is a decision rather than an omission.
    """
    document = sbom_path(archive)
    if not document.is_file():
        return [f"no sbom beside the archive: {document.name}"]
    try:
        bom = json.loads(document.read_text(encoding="utf-8"))
    except (OSError, ValueError) as problem:
        return [f"sbom is not readable json: {problem}"]

    problems = []
    primary = bom.get("metadata", {}).get("component") or {}
    stated = [
        digest.get("content")
        for reference in primary.get("externalReferences", [])
        for digest in reference.get("hashes", [])
        if digest.get("alg") == "SHA-512"
    ]
    if hashlib.sha512(archive.read_bytes()).hexdigest() not in stated:
        problems.append(f"sbom does not state the SHA-512 of {archive.name}")

    carried = {prop.get("name") for prop in primary.get("properties", [])}
    problems.extend(f"sbom primary component lacks {name}" for name in BSI_PROPERTY_NAMES if name not in carried)

    shipped = primary.get("components", [])
    problems.extend(licence_problems(bom.get("components", []) + shipped))

    # BSI asks every component to state its dependencies and how complete that list is. An
    # absent entry states nothing; the completeness of an archive's contents goes in a composition.
    graph = {dependency.get("ref") for dependency in bom.get("dependencies", [])}
    covered = {
        reference
        for composition in bom.get("compositions", [])
        for reference in composition.get("assemblies", []) + composition.get("dependencies", [])
    }
    for component in shipped:
        name = component.get("name", "an unnamed component")
        if component.get("bom-ref") not in graph:
            problems.append(f"sbom does not state the dependencies of {name}")
        if component.get("bom-ref") not in covered:
            problems.append(f"sbom does not state the completeness of {name}")
    return problems


def forbidden_entries(entries: list[str], stem: str = "") -> list[str]:
    """Returns the entries that ship something the package is supposed not to contain.

    Absence is the claim here, which is why it needs checking where the claim is made: a
    file that should not exist leaves no trace in any check looking for files that should.
    """
    found = []
    for entry in entries:
        name = entry.rsplit("/", 1)[-1]
        bare = name[: -len(".exe")] if name.lower().endswith(".exe") else name
        if bare in FORBIDDEN_FILES:
            found.append(entry)
    # Windows links none of it, so an archive carrying it would ship a copyleft library unused.
    if "-windows-" in stem:
        found += [entry for entry in entries if _is_shared_library(entry, "dwarf")]
    return found


def main() -> int:
    """Checks the archives found in the given build directory."""
    parser = argparse.ArgumentParser(
        prog="check_package_archive",
        description="Checks that the archive built by CPack is complete.",
    )
    parser.add_argument("build_dir", help="Build directory holding the archive that CPack wrote.")
    parser.add_argument(
        "--expect-symbols",
        action="store_true",
        help="Require a symbols archive. Without it the checker validates whatever it finds, so a short set passes.",
    )
    parser.add_argument(
        "--expect-sbom",
        action="store_true",
        help="Require the document beside each archive. Without it one is checked only where it is found.",
    )
    parser.add_argument(
        "--expect-csharp",
        action="store_true",
        help="Require the C# runtime and the C library it loads, for a build that turned the C# bindings on.",
    )
    args = parser.parse_args()

    archives = sorted(Path(args.build_dir).glob("sen-*.tar.gz")) + sorted(Path(args.build_dir).glob("sen-*.zip"))
    if not archives:
        raise SystemExit(f"Error: no archive found in {args.build_dir}")

    problems = [
        problem for archive in archives for problem in check_archive(archive, args.expect_sbom, args.expect_csharp)
    ]
    if args.expect_symbols and not any(archive_stem(archive).endswith("-symbols") for archive in archives):
        problems.append(
            "no symbols archive: the build was asked for debug information and produced "
            f"only {', '.join(archive.name for archive in archives)}"
        )
    for problem in problems:
        print(problem)

    if problems:
        return 1

    print(f"checked {', '.join(archive.name for archive in archives)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
