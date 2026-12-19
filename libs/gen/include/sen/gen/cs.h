// === cs.h ============================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_INCLUDE_SEN_GEN_CS_H
#define SEN_LIBS_GEN_INCLUDE_SEN_GEN_CS_H

#include "sen/core/base/compiler_macros.h"
#include "sen/core/lang/stl_resolver.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace sen::gen
{

/// Options of the C# generator. \ingroup gen
struct CsOptions
{
  /// Package prefixes placed under another namespace: {"sen.kernel", "Sen.KernelTypes"} puts `sen.kernel` in
  /// `Sen.KernelTypes` and `sen.kernel.log` in `Sen.KernelTypes.Log`. A package no prefix names takes its own.
  std::vector<std::pair<std::string, std::string>> namespaces;

  /// The package the model's glue is compiled beside, as its library exports it, and the namespace its Package class
  /// goes in; empty for an assembly with no glue.
  std::string packageName;
  std::string packageNamespace;

  /// Packages another assembly carries: their classes get no exporter on this assembly's Package class.
  std::vector<std::string> providedPackages;

  /// STL input: each file's C# is written under the file's own directory relative to this one, so two files of one
  /// name in different directories stay apart, and a file outside it is refused. Empty writes every file at the top.
  std::filesystem::path relativeTo;
};

/// Renders the C# assembly's sources out of sen type sets: what a C# author writes against for a
/// package. Stateful (caches the loaded inja templates), so prefer reusing one instance across
/// calls when possible. \ingroup gen
class CsGenerator
{
  SEN_NOCOPY_NOMOVE(CsGenerator)

public:
  CsGenerator();
  ~CsGenerator();

  /// Map of relative output path -> rendered file contents. One `<stl>.cs` per type set, under its directory.
  using FileContents = std::map<std::filesystem::path, std::string>;

  /// Renders the C# source for the supplied type set: a type per data type, each with its wire decoder, and per
  /// class the row, handle, selection and subscription a reader works with.
  [[nodiscard]] FileContents generate(const sen::lang::TypeSet& typeSet, const CsOptions& opts = {});

  /// Throws on what an assembly's inputs clash on only together: a type whose C# name is a namespace another input
  /// declares. Called with every input before any is generated.
  static void checkAssembly(const std::vector<const sen::lang::TypeSet*>& typeSets, const CsOptions& opts);

  /// Names that compile but read badly, one line each, reported and not refused: a type named like its own namespace,
  /// as `timer.Timer` in `Timer`, which C# that uses the namespace must write `Timer.Timer`.
  [[nodiscard]] static std::vector<std::string> namingWarnings(const std::vector<const sen::lang::TypeSet*>& typeSets,
                                                               const CsOptions& opts);

  /// Renders the package's Package class, carrying the contract token computed over every input of this run, which
  /// the glue computes over the same inputs, and an exporter per class that can be built.
  [[nodiscard]] FileContents generatePackage(const std::vector<const sen::lang::TypeSet*>& typeSets,
                                             const CsOptions& opts);

private:
  class Impl;
  std::unique_ptr<Impl> pimpl_;
};

}  // namespace sen::gen

#endif  // SEN_LIBS_GEN_INCLUDE_SEN_GEN_CS_H
