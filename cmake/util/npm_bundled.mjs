// === npm_bundled.mjs ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// ======================================================================================================================
//
// Which npm packages a bundle contains, for the licence bake and the bill of materials to answer
// the same way. The bundler's record misses a package reached through a CSS url, as the web
// explorer's font is, so the paths our own files hold literally are read too.

import { readFileSync, readdirSync } from "node:fs";
import { resolve as resolvePath } from "node:path";

const PACKAGE_IN_PATH = /(?:^|\/)node_modules\/((?:@[^/]+\/)?[^/]+)/;
const PACKAGE_IN_TEXT = /(?:^|[\s"'(/])node_modules\/((?:@[^/\s"')]+\/)?[^/\s"')]+)/g;
// Where such a path can appear in a source file. A stylesheet is the case that found this.
const SOURCE_SUFFIXES = /\.(css|scss|sass|less|html|ts|tsx|js|jsx|mjs|cjs)$/i;
// Directories that hold what a build produced or installed rather than what we wrote.
const NOT_OURS = new Set(["node_modules", "dist", "build", "coverage", ".vite", ".git", ".cache"]);

/** The packages named by the modules the bundler recorded reading. */
export function packagesInMetafile(metafile) {
  const meta = JSON.parse(readFileSync(metafile, "utf8"));
  const names = new Set();
  for (const inputPath of Object.keys(meta.inputs ?? {})) {
    const found = inputPath.match(PACKAGE_IN_PATH);
    if (found) names.add(found[1]);
  }
  return names;
}

/** The packages our own sources name by a node_modules path, whatever the bundler recorded. */
export function packagesInSources(root) {
  const names = new Set();
  const walk = (directory) => {
    for (const entry of readdirSync(directory, { withFileTypes: true })) {
      const path = resolvePath(directory, entry.name);
      if (entry.isDirectory()) {
        if (!NOT_OURS.has(entry.name)) walk(path);
      } else if (SOURCE_SUFFIXES.test(entry.name)) {
        for (const found of readFileSync(path, "utf8").matchAll(PACKAGE_IN_TEXT)) names.add(found[1]);
      }
    }
  };
  walk(root);
  return names;
}

/** Every package the bundle contains, or null when no record was given and nothing is narrowed. */
export function bundledPackages(pkgDir, metafile) {
  if (!metafile) {
    return null;
  }
  const names = packagesInMetafile(metafile);
  for (const name of packagesInSources(pkgDir)) {
    names.add(name);
  }
  return names;
}
