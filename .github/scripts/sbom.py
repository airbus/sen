# === sbom.py ==========================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Turn conan's raw CycloneDX document into the published release artifact.

Conan writes the raw document during `conan install` (`conanfile.py`, `generate()`). This resolves
what conan cannot state, hashes what the archive ships, and writes the document that goes beside
the archive as a release asset.

The licence work is the reason this step exists. Conan emits a recipe's several licences as several
`licenses` entries, and in CycloneDX that means every one of them applies. Where the upstream
project offers a choice, that is a false statement about the obligations, and only a single
`expression` entry can say "or". So each such component needs a ruling made by a person.

`geist` is not here: it is an npm dependency of the web explorer's frontend, and the npm half of the
document is generated separately.
"""

import argparse
import hashlib
import json
import sys
import tarfile
import zipfile
from pathlib import Path

from check_package_archive import sbom_path

VENDOR = {"name": "Airbus", "url": ["https://github.com/airbus/sen"]}
# A ruling is accepted once it has been through review on the pull request that records it; the
# person who made it is in `git blame`, not in a published asset. A proposal written here but not
# yet accepted stays PROPOSED, and the gate refuses to publish a document that carries one.
ACCEPTED = "accepted"
PROPOSED = "proposed"

# A ruling says what a recipe's licence list means. The evidence for each is in the licence files
# the build collects under `foss_licenses/`; `--licences` checks them against the recipe and
# refuses a component whose ruling is missing or still a proposal.
RULINGS = {
    # LICENSE.md offers Boost "as an alternative to the Simplified BSD license", so a choice, and
    # excepts Jeff Preshing's semaphore, "used in the blocking queue", under zlib. Sen uses that
    # queue, so the zlib term applies whichever of the two a recipient takes.
    "concurrentqueue": ("(BSD-2-Clause OR BSL-1.0) AND Zlib", ACCEPTED),
    # Ships LICENSE-APACHE, LICENSE-BOOST and LICENSE-MIT side by side.
    "fast_float": ("Apache-2.0 OR MIT OR BSL-1.0", ACCEPTED),
    # Ships one licence, MIT. The LGPL in its recipe is libdwarf's, a component of its own.
    "cpptrace": ("MIT", ACCEPTED),
    # tree.h from FreeBSD and the inet_pton and inet_ntop implementations carry their own terms,
    # named only in LICENSE-extra. LICENSE-docs covers documentation the archive does not carry.
    "libuv": ("MIT AND BSD-2-Clause AND ISC", ACCEPTED),
    # Two notice files, one licence. The BSD and GPL terms they mention cover dwarfgen and
    # dwarfdump, which `with_dwarfgen=False` and `with_dwarfdump=False` leave unbuilt.
    "libdwarf": ("LGPL-2.1-only", ACCEPTED),
    # LICENSE-BOOST.txt: "src/c4/ext/sg14/inplace_function.h is distributed under the following
    # terms", and that header ships. Both apply; BSL-1.0 asks nothing of object code.
    "c4core": ("MIT AND BSL-1.0", ACCEPTED),
    # package.json says "SIL OPEN FONT LICENSE", which is the licence's name and not an
    # identifier, and section 6.1 asks for one. The Geist family ships under the Open Font
    # Licence 1.1.
    "geist": ("OFL-1.1", ACCEPTED),
}

BSI_PROPERTIES = ("filename", "executable", "archive", "structured")

# What a Windows user can run or load. A zip is the Windows release, Windows has no execute bit,
# and the Unix mode a zip carries is whatever its writer synthesised, so the suffix decides there.
PROGRAM_SUFFIXES = (".exe", ".dll")

# CycloneDX types a shared library `library` and BSI 8.1.4 counts it executable. The mode cannot
# decide: a release installs libraries read-only and programs executable.
LIBRARY_SUFFIXES = (".dll", ".so", ".dylib")

# BSI 8.1.4 counts interpreted code executable too. The gateway ships as a bundle node runs,
# read-only and with no suffix a loader knows.
INTERPRETED_SUFFIXES = (".cjs", ".mjs", ".js", ".py", ".sh")

# What the document says when a half is missing: without the bundled packages it describes the
# libraries Sen links and nothing the web explorer or the gateway carries.
AGGREGATE = "incomplete"

# What a conan package type means for someone who received the archive. Code linked statically or
# compiled from headers is part of our binaries; a shared library stays replaceable. A copyleft
# obligation turns on that difference, so the document states it rather than assuming it.
LINKAGE = {
    "header-library": "header-only",
    "shared-library": "shared",
    "static-library": "static",
}


def sha512_of(data):
    """The hex digest of these bytes."""
    return hashlib.sha512(data).hexdigest()


def collected_licences(root):
    """How many licence files the build collected for each dependency."""
    if root is None:
        return {}
    counts = {}
    for directory in Path(root).iterdir():
        if not directory.is_dir():
            continue
        # A `LICENSES` subdirectory is the REUSE pool: every licence used anywhere in the upstream
        # repository, including by material the package does not install. It says nothing about
        # what ships, so counting it would demand a ruling for every REUSE project.
        files = [f for f in directory.rglob("*") if f.is_file() and "LICENSES" not in f.relative_to(directory).parts]
        # The copy must keep its layout for that exclusion to mean anything; a flattened one puts
        # a pool entry beside a real licence and every REUSE project then demands a ruling.
        counts[directory.name] = len(files)
    return counts


def needs_ruling(component, licence_counts):
    """Whether this component's licence must be ruled on rather than taken from what it declares.

    More than one declared licence cannot say whether it is a choice, and none at all states
    nothing where 5.2.2 requires a distribution licence: npm emits the Geist font with no
    `licenses` at all. A count that disagrees with the files the component ships means the recipe
    under-declares, which the old rule could not see. And free text is not an identifier, which
    section 6.1 asks for, so "SIL OPEN FONT LICENSE" arrives as a name rather than OFL-1.1.
    """
    entries = component.get("licenses", [])
    if len(entries) != 1:
        return True
    if any(entry.get("license", {}).get("name") for entry in entries):
        return True
    shipped = licence_counts.get(component["name"])
    return shipped is not None and shipped != len(entries)


def bsi_properties(filename, executable, is_archive, structured):
    """The four properties BSI TR-03183-2 asks of a component."""
    values = (
        filename,
        "executable" if executable else "non-executable",
        "archive" if is_archive else "no archive",
        "structured" if structured else "unstructured",
    )
    return [
        {"name": f"bsi:component:{name}", "value": value} for name, value in zip(BSI_PROPERTIES, values, strict=True)
    ]


def zip_files(path):
    """Each file a zip release ships, as a name, whether it is a program, and its bytes."""
    with zipfile.ZipFile(path) as zip_file:
        for info in zip_file.infolist():
            if info.is_dir():
                continue
            executable = Path(info.filename).suffix.lower() in PROGRAM_SUFFIXES
            yield info.filename, executable, zip_file.read(info)


def tar_files(path):
    """The same, for the tar release. A member with no readable content is not a file it ships."""
    with tarfile.open(path) as tar:
        for member in tar.getmembers():
            if not member.isfile():
                continue
            handle = tar.extractfile(member)
            if handle is None:
                continue
            yield member.name, bool(member.mode & 0o111), handle.read()


def archive_files(archive):
    """Each file the archive ships, whichever of the two formats a release built it in."""
    path = Path(archive)
    if path.suffix == ".zip":
        return zip_files(path)
    if path.suffixes[-2:] == [".tar", ".gz"]:
        return tar_files(path)
    raise SystemExit(f"Error: unsupported archive type: {path.name}")


def is_shared_library(name):
    """Whether this member is a shared library, by the spelling the loader looks for."""
    base = Path(name).name.lower()
    return base.endswith(LIBRARY_SUFFIXES) or ".so." in base


def is_npm(component):
    """Whether this component came from the npm half, which is bundled rather than linked."""
    return str(component.get("purl", "")).startswith("pkg:npm/")


def npm_halves(root):
    """What each bundle's own document states, and whether any of them is unnarrowed.

    One file per Sen element that ships a bundle, written by `npm_sbom.mjs` from the same tree and
    the same esbuild metafile as the licence bake.
    """
    if root is None or not Path(root).is_dir():
        return [], []
    halves = [json.loads(path.read_text(encoding="utf-8")) for path in sorted(Path(root).glob("*.json"))]
    # Without the metafile npm lists every production dependency, platform binaries for other
    # operating systems among them, so an unnarrowed half would name packages that never ship.
    return halves, [half["parent"] for half in halves if not half.get("narrowed")]


def merge_npm(bom, halves, purl):
    """Adds the bundled packages as components of the release, hung off the archive.

    BSI 3.2.7 counts a component contained in another as a dependency of it, which is what a
    bundle does: the packages are inside one JavaScript file rather than linked beside it.
    """
    for half in halves:
        for component in half.get("components", []):
            component.setdefault("properties", []).extend(
                [
                    {"name": "sen:bundle:parent", "value": half["parent"]},
                    {"name": "sen:bundle:narrowed", "value": "true"},
                ]
            )
            bom.setdefault("components", []).append(component)
        for entry in half.get("dependencies", []):
            ref = purl if entry["ref"] == half.get("root") else entry["ref"]
            bom.setdefault("dependencies", []).append({"ref": ref, "dependsOn": entry.get("dependsOn", [])})


def is_interpreted(name):
    """Whether this member is code a runtime executes rather than the processor."""
    return Path(name).name.lower().endswith(INTERPRETED_SUFFIXES)


def owner_of(name, origins):
    """The dependency a shipped file came from, by the file list conan recorded for each.

    By recorded name and not by resemblance: the recipe is `libdwarf` where the file is
    `libdwarf.so.2` on Linux and `dwarf.dll` on Windows, so no stripping rule gets both right.
    """
    basename = Path(name).name
    for component, recorded in origins.items():
        if basename in recorded.get("files", []):
            return component, recorded.get("version")
    return None, None


def file_components(archive, purl, version, origins, facts):
    """The components for the files the archive ships, and the owners whose licence is unstated.

    BSI 3.2.1 makes an archive and each executable file components, and leaves any other file
    optional. An executable file is a program, a shared library or interpreted code, by 8.1.4. The
    headers, the cmake files and the resources are left out: each would carry the ten required
    fields of 3.2.2 and they bury the dependencies anyone reads the document for.

    A file conan recorded against a dependency the document does not describe has no licence to
    take, and ours is the one answer it must not be given, so its owner is reported instead.
    """
    components = []
    unstated = []
    for name, runnable, content in archive_files(archive):
        library = is_shared_library(name)
        interpreted = is_interpreted(name)
        if not runnable and not library and not interpreted:
            continue
        # 8.1.4: a shared library and a script are executable files beside a compiled binary.
        executable = runnable or library or interpreted
        owner, owner_version = owner_of(name, origins)
        # A file from a dependency takes that dependency's licence and creator. Where the
        # component names no creator, the field is omitted instead of filled with ours.
        stated = facts.get(owner, {}) if owner else {}
        if owner and not stated.get("licenses"):
            unstated.append(owner)
        entry = {
            "bom-ref": f"{purl}#{name}",
            "name": name,
            "version": stated.get("version") or owner_version or version,
            "type": "library" if library else "application",
            "licenses": stated.get("licenses") or [{"expression": "Apache-2.0"}],
            "properties": bsi_properties(Path(name).name, executable, False, False),
            "externalReferences": [
                {
                    "type": "distribution",
                    "url": f"./{Path(archive).name}",
                    "hashes": [{"alg": "SHA-512", "content": sha512_of(content)}],
                }
            ],
        }
        creator = stated.get("manufacturer") if owner else VENDOR
        if creator:
            entry["manufacturer"] = creator
        components.append(entry)
    return components, unstated


def declared(entries):
    """The recipe's own licences, marked as what the supplier states rather than what we read."""
    marked = []
    for entry in entries:
        if "license" in entry:
            marked.append({"license": dict(entry["license"], acknowledgement="declared")})
        else:
            marked.append(entry)
    return marked


def resolve_dependency(component, licence_counts, linkage):
    """Settles one dependency's licence, creator and linkage, and names it if it is unruled."""
    if component.get("description") is None:
        component.pop("description", None)
    site = next((r["url"] for r in component.get("externalReferences", []) if r.get("type") == "website"), None)
    if site:  # BSI's component creator takes an address or a url, not both.
        component["manufacturer"] = {"url": [site]}
    stated = LINKAGE.get(linkage.get(component["name"]))
    if stated:
        component.setdefault("properties", []).append({"name": "sen:component:linkage", "value": stated})
    if not needs_ruling(component, licence_counts):
        component["licenses"] = declared(component.get("licenses", []))
        return None
    expression, status = RULINGS.get(component["name"], (None, None))
    if not expression or status != ACCEPTED:
        component["licenses"] = [{"expression": "NOASSERTION", "acknowledgement": "concluded"}]
        return component["name"]
    # `concluded` is CycloneDX's word for a licence read off the files. It replaces the declared
    # list because 1.6 takes either named licences or one expression, not both.
    component["licenses"] = [{"expression": expression, "acknowledgement": "concluded"}]
    return None


def enrich(bom, archive, version, licence_counts, linkage=None, origins=None, halves=()):
    """The published document, and the names of any components left unruled."""
    purl = f"pkg:conan/sen@{version}"
    root_ref = bom["metadata"]["component"]["bom-ref"]

    # Before the licences are resolved, so a bundled package is ruled by the same table and the
    # same gate as a linked library.
    merge_npm(bom, halves, purl)

    unruled = []
    facts = {}
    for component in bom.get("components", []):
        missing = resolve_dependency(component, licence_counts, linkage or {})
        if missing:
            unruled.append(missing)
        facts[component["name"]] = {
            "licenses": component["licenses"],
            "manufacturer": component.get("manufacturer"),
            "version": component.get("version"),
        }

    # The primary component is the archive. The recipe's `author` names a person and their address,
    # which does not belong in a published asset; BSI asks for the creator, which is the vendor.
    files, unstated = file_components(archive, purl, version, origins or {}, facts)
    unruled += sorted(set(unstated))
    bom["metadata"]["component"] = {
        "bom-ref": purl,
        "type": "application",
        "name": "sen",
        "version": version,
        "purl": purl,
        "manufacturer": VENDOR,
        "licenses": [{"expression": "Apache-2.0"}],
        "properties": bsi_properties(Path(archive).name, False, True, True),
        "components": files,
        "externalReferences": [
            {
                "type": "distribution",
                "url": f"./{Path(archive).name}",
                "hashes": [{"alg": "SHA-512", "content": sha512_of(Path(archive).read_bytes())}],
            }
        ],
    }
    bom["metadata"]["manufacturer"] = VENDOR
    bom["metadata"].pop("authors", None)

    # Every component states its dependencies, and one the generator left out of the graph gets an
    # empty entry: BSI's mapping table reads an absent entry as nothing stated. An empty one under
    # an `incomplete` aggregate reads as not fully enumerated, which is what the composition says.
    graph = bom.setdefault("dependencies", [])
    for dependency in graph:
        if dependency.get("ref") == root_ref:
            dependency["ref"] = purl
    present = {dependency.get("ref") for dependency in graph}
    for component in bom.get("components", []) + files:
        if component["bom-ref"] not in present:
            graph.append({"ref": component["bom-ref"], "dependsOn": []})

    file_refs = [component["bom-ref"] for component in files]
    refs = [purl] + [component["bom-ref"] for component in bom.get("components", [])] + file_refs
    # `assemblies` is where the completeness of what the archive contains belongs; `dependencies`
    # covers the graph. Complete only once the bundled packages are here too: until then the
    # document is missing everything inside the web explorer and the gateway.
    bom["compositions"] = [
        {
            "bom-ref": "sen-graph",
            "aggregate": "complete" if halves else AGGREGATE,
            "assemblies": [purl] + file_refs,
            "dependencies": refs,
        }
    ]
    return bom, unruled


def drop_unshipped(bom, linkage):
    """Removes the components whose code the archive does not carry, with their graph entries.

    `linkage` holds the dependencies conan materialised; one absent from it shipped no file, so a
    licence stated for it would describe code the recipient never received.
    """
    if not linkage:
        return []  # A broken generate(), which linkage_problems reports.
    kept, dropped, names = [], set(), []
    for component in bom.get("components", []):
        if is_npm(component) or component["name"] in linkage:
            kept.append(component)
        else:
            dropped.add(component["bom-ref"])
            names.append(component["name"])
    if not dropped:
        return []
    bom["components"] = kept
    graph = [entry for entry in bom.get("dependencies", []) if entry.get("ref") not in dropped]
    for entry in graph:
        if "dependsOn" in entry:
            entry["dependsOn"] = [ref for ref in entry["dependsOn"] if ref not in dropped]
    bom["dependencies"] = graph
    return sorted(names)


def linkage_problems(bom, linkage):
    """Components whose linkage the document cannot state.

    Whether a component is part of our binaries or stays replaceable is what a copyleft obligation
    turns on, so a missing or unrecognised package type refuses the document instead of defaulting.
    """
    problems = []
    for component in bom.get("components", []):
        if is_npm(component):
            continue  # Bundled into one JavaScript file, so there is no linkage to state.
        package_type = linkage.get(component["name"])
        if package_type is None:
            problems.append(f"{component['name']}: no package type recorded")
        elif package_type not in LINKAGE:
            problems.append(f"{component['name']}: unknown package type {package_type!r}")
    return problems


def main():
    """Write the enriched document, or refuse while a licence or a linkage is unstated."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--raw", required=True, help="the document conan's generate() wrote")
    parser.add_argument("--archive", required=True, help="the release archive this describes")
    parser.add_argument("--version", required=True, help="the release tag")
    parser.add_argument("--licences", help="the collected foss_licenses/C++ (Conan) directory")
    parser.add_argument("--linkage", required=True, help="the package types generate() recorded")
    parser.add_argument("--origins", required=True, help="the files each dependency installs, from generate()")
    parser.add_argument("--npm", help="the directory npm_sbom.mjs wrote a document into per bundle")
    parser.add_argument("--out", help="where to write it; by default beside the archive, where the check looks")
    args = parser.parse_args()
    out = Path(args.out) if args.out else sbom_path(Path(args.archive))

    with open(args.raw, encoding="utf-8") as handle:
        bom = json.load(handle)
    with open(args.linkage, encoding="utf-8") as handle:
        linkage = json.load(handle)
    with open(args.origins, encoding="utf-8") as handle:
        origins = json.load(handle)
    if not origins:
        sys.stderr.write(f"No dependency files recorded in {args.origins}\n")
        sys.stderr.write("Every shipped file would then read as ours, which is what this states.\n")
        return 1
    halves, unnarrowed = npm_halves(args.npm)
    if unnarrowed:
        sys.stderr.write(f"The npm half of {', '.join(sorted(unnarrowed))} was taken without the bundler's record.\n")
        sys.stderr.write("It would name packages that never reach the bundle, so the document is refused.\n")
        return 1
    unshipped = drop_unshipped(bom, linkage)
    if unshipped:
        print(f"not in the archive, so not components of it: {', '.join(unshipped)}")
    bom, unruled = enrich(bom, args.archive, args.version, collected_licences(args.licences), linkage, origins, halves)
    if unruled:
        sys.stderr.write(f"No licence ruling for: {', '.join(sorted(unruled))}\n")
        sys.stderr.write("Add one to RULINGS in this script, accepted on the pull request that records it.\n")
        return 1
    problems = linkage_problems(bom, linkage)
    if problems:
        sys.stderr.write("The document cannot state the linkage of every component:\n")
        for problem in sorted(problems):
            sys.stderr.write(f"  {problem}\n")
        return 1
    out.write_text(json.dumps(bom, indent=2, sort_keys=True), encoding="utf-8")
    print(f"wrote {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
