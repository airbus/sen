// === glue.h ==========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_INCLUDE_SEN_GEN_GLUE_H
#define SEN_LIBS_GEN_INCLUDE_SEN_GEN_GLUE_H

#include "sen/core/base/compiler_macros.h"
#include "sen/core/lang/stl_resolver.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sen::gen
{

/// Options controlling how `GlueGenerator::generate` renders one type set. \ingroup gen
struct GlueOptions
{
  /// Base path embedded into the rendered `#include` of the package's generated header, as the
  /// C++ generator embeds it into its implementation file.
  std::string basePath;

  /// The package the glue is compiled beside, as its library exports it: it names the link entry and the
  /// type getter the link calls.
  std::string packageName;
};

/// Renders the model glue out of sen type sets: the C++ compiled beside a package that connects a
/// binding to the package's classes through Sen's C library. Stateful (caches the loaded inja
/// templates), so prefer reusing one instance across calls when possible. \ingroup gen
class GlueGenerator
{
  SEN_NOCOPY_NOMOVE(GlueGenerator)

public:
  GlueGenerator();
  ~GlueGenerator();

  /// Map of relative output path -> rendered file contents. One `<stl>.glue.cpp` per type set.
  using FileContents = std::map<std::filesystem::path, std::string>;

  /// Renders the glue source for the supplied type set: per class that can be built, the hosted class that
  /// forwards its bodies, checks and hooks to the binding, with its maker, stager and read-back; per class,
  /// its caller and registrars; and the table the package's link hands the C library.
  [[nodiscard]] FileContents generate(const sen::lang::TypeSet& typeSet, const GlueOptions& opts = {});

  /// Renders the package's own file, `<package>.glue_package.cpp`: the link entry, the contract token
  /// computed over every type set given, and the class hashes. One per glue library.
  [[nodiscard]] FileContents generatePackage(const std::vector<const sen::lang::TypeSet*>& typeSets,
                                             const GlueOptions& opts);

private:
  class Impl;
  std::unique_ptr<Impl> pimpl_;
};

}  // namespace sen::gen

#endif  // SEN_LIBS_GEN_INCLUDE_SEN_GEN_GLUE_H
