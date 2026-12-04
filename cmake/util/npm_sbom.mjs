#!/usr/bin/env node
// === npm_sbom.mjs =====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// ======================================================================================================================
//
// Usage: npm_sbom.mjs <pkg-source-dir> <out-file> --parent=<sen element> --section=<licence heading>
//                      --npm-exec=<path to npm> [--esbuild-metafile=<path>]
//
// Writes the npm half of the bill of materials for one bundle, which
// .github/scripts/sbom.py merges into the published document. `npm sbom` enumerates the
// dependency tree and npm_bundled.mjs narrows it to what this bundle contains.

import { execFileSync } from "node:child_process";
import { existsSync, mkdirSync, writeFileSync } from "node:fs";
import { dirname, resolve as resolvePath } from "node:path";

import { bundledPackages } from "./npm_bundled.mjs";

const positional = [];
let esbuildMetafile = null;
let parent = null;
let section = null;
let npmExec = null;
let packageLockOnly = false;
for (const arg of process.argv.slice(2)) {
  if (arg.startsWith("--npm-exec=")) {
    npmExec = resolvePath(arg.slice("--npm-exec=".length));
  } else if (arg.startsWith("--esbuild-metafile=")) {
    esbuildMetafile = resolvePath(arg.slice("--esbuild-metafile=".length));
  } else if (arg.startsWith("--parent=")) {
    parent = arg.slice("--parent=".length);
  } else if (arg.startsWith("--section=")) {
    // The heading bake_npm_licenses.mjs files these packages' notices under.
    section = arg.slice("--section=".length);
  } else if (arg === "--package-lock-only") {
    // Without an installed tree npm reads the lockfile, which has the versions but not each
    // package's own metadata. Enough to check the plumbing, not what a release ships.
    packageLockOnly = true;
  } else {
    positional.push(arg);
  }
}
const [pkgDirArg, outFileArg] = positional;
if (!pkgDirArg || !outFileArg || !parent || !npmExec) {
  console.error("Usage: npm_sbom.mjs <pkg-source-dir> <out-file> --parent=<name> --npm-exec=<path>");
  process.exit(2);
}

// npm is a .cmd on Windows, which node cannot spawn without a shell, so its own entry point runs
// under the node already running this script. The two layouts put that file in different places.
const npmCli = [
  resolvePath(dirname(npmExec), "node_modules/npm/bin/npm-cli.js"),
  resolvePath(dirname(npmExec), "../lib/node_modules/npm/bin/npm-cli.js"),
].find((candidate) => existsSync(candidate));
if (!npmCli) {
  console.error(`npm_sbom: found no npm-cli.js beside ${npmExec}, so npm cannot be run.`);
  process.exit(1);
}

const pkgDir = resolvePath(pkgDirArg);
const outFile = resolvePath(outFileArg);

// The same answer as the licence bake, from the same module, so the two halves of one package
// cannot disagree about what ships.
const bundledNames = bundledPackages(pkgDir, esbuildMetafile);

const args = ["sbom", "--sbom-format", "cyclonedx", "--omit", "dev"];
if (packageLockOnly) args.push("--package-lock-only");

// npm refuses to describe a tree it cannot resolve and names the missing packages on stderr, so
// that message is printed and the step stops. An incomplete tree would produce a document
// missing whatever npm could not see.
let document;
try {
  const run = execFileSync(process.execPath, [npmCli, ...args], {
    cwd: pkgDir,
    encoding: "utf8",
    maxBuffer: 64 * 1024 * 1024,
  });
  document = JSON.parse(run);
} catch (error) {
  console.error(`npm_sbom: \`npm ${args.join(" ")}\` failed in ${pkgDir}`);
  console.error(error.stderr?.toString().trim() ?? error.message);
  process.exit(1);
}

const root = document.metadata?.component?.["bom-ref"];
const nameOf = (component) => (component.group ? `${component.group}/${component.name}` : component.name);

// The root is the bundle itself, which the merge replaces with the Sen element that builds it.
const kept = new Map();
for (const component of document.components ?? []) {
  if (component["bom-ref"] === root) continue;
  if (bundledNames !== null && !bundledNames.has(nameOf(component))) continue;
  kept.set(component["bom-ref"], component);
}

const edges = [];
for (const entry of document.dependencies ?? []) {
  if (entry.ref !== root && !kept.has(entry.ref)) continue;
  const dependsOn = (entry.dependsOn ?? []).filter((ref) => kept.has(ref));
  edges.push({ ref: entry.ref, dependsOn });
}

mkdirSync(dirname(outFile), { recursive: true });
writeFileSync(
  outFile,
  JSON.stringify(
    {
      schema: 1,
      parent,
      section,
      narrowed: bundledNames !== null,
      bundle: document.metadata?.component?.name ?? parent,
      root,
      components: [...kept.values()],
      dependencies: edges,
    },
    null,
    2,
  ) + "\n",
);

const dropped = (document.components?.length ?? 0) - kept.size - 1;
const note = bundledNames !== null ? ` (${dropped} not in the bundle)` : " (no metafile: every production dependency)";
console.log(`npm_sbom: ${kept.size} packages for ${parent}${note} -> ${outFile}`);
