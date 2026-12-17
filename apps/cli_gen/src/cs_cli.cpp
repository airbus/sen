// === cs_cli.cpp ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// app
#include "cli_input.h"
#include "io.h"

// lib
#include "sen/gen/cs.h"

// sen
#include "sen/core/lang/fom_parser.h"
#include "sen/core/lang/stl_resolver.h"

// cli11
#include <CLI/App.hpp>
// NOLINTNEXTLINE (misc-include-cleaner): cli11 needs all headers to correctly link required vtables
#include <CLI/CLI.hpp>

// std
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{

// What each written file is printed after.
constexpr std::string_view outputTag = "stl|cs";

struct CsExtraArgs
{
  std::string outDir = ".";
  std::vector<std::string> namespaces;
  std::string packageName;
  std::string packageNamespace;
  std::vector<std::string> provided;
  std::string only;
  std::string relativeTo;
};

// A package another assembly carries is not written here, and with --only, one package is all that is.
bool written(const sen::lang::TypeSet& set, const CsExtraArgs& args)
{
  std::string package;
  for (const auto& part: set.package)
  {
    package += (package.empty() ? "" : ".") + part;
  }
  if (!args.only.empty())
  {
    return package == args.only;
  }
  return std::find(args.provided.begin(), args.provided.end(), package) == args.provided.end();
}

// Each mapping is `package.prefix=CSharp.Namespace`.
sen::gen::CsOptions makeOptions(const CsExtraArgs& args)
{
  sen::gen::CsOptions opts;
  for (const auto& mapping: args.namespaces)
  {
    const auto eq = mapping.find('=');
    if (eq == std::string::npos || eq == 0U || eq + 1U == mapping.size())
    {
      throw CLI::ValidationError("--namespace", "expected package.prefix=CSharp.Namespace, got " + mapping);
    }
    opts.namespaces.emplace_back(mapping.substr(0U, eq), mapping.substr(eq + 1U));
  }
  opts.packageName = args.packageName;
  opts.packageNamespace = args.packageNamespace;
  opts.providedPackages = args.provided;
  opts.relativeTo = args.relativeTo;
  return opts;
}

// Checks the inputs together, reports the names that read badly, and writes each input's C# and, with a package, the
// Package class. Returns the paths written.
std::vector<std::filesystem::path> writeAssembly(const std::vector<const sen::lang::TypeSet*>& sets,
                                                 const sen::gen::CsOptions& opts,
                                                 const CsExtraArgs& extra)
{
  sen::gen::CsGenerator generator;
  sen::gen::CsGenerator::checkAssembly(sets, opts);
  for (const auto& warning: sen::gen::CsGenerator::namingWarnings(sets, opts))
  {
    std::cerr << "warning: " << warning << '\n';
  }
  std::vector<std::filesystem::path> outputs;
  for (const auto* set: sets)
  {
    if (written(*set, extra))
    {
      const auto files = writeOutputs(extra.outDir, generator.generate(*set, opts), outputTag);
      outputs.insert(outputs.end(), files.begin(), files.end());
    }
  }
  // The glue computes its token over the same inputs in the same order.
  if (!opts.packageName.empty())
  {
    const auto files = writeOutputs(extra.outDir, generator.generatePackage(sets, opts), outputTag);
    outputs.insert(outputs.end(), files.begin(), files.end());
  }
  return outputs;
}

}  // namespace

namespace sen::cli_gen
{

// The C# backend reads the settings file as the C++ generator does: a backend that skips it
// describes a different class than the one the package compiles.
void setupCsCli(CLI::App& app)
{
  auto extra = std::make_shared<CsExtraArgs>();

  auto cs = app.add_subcommand("cs", "Generate the C# sources of a package's assembly");
  cs->require_subcommand();
  cs->add_option("-o, --out-dir", extra->outDir, "Output directory for the generated C# sources");
  cs->add_option(
    "-n, --namespace", extra->namespaces, "A package prefix and the namespace it goes in: sen.kernel=Sen.Kernel.Types");
  cs->add_option(
    "-p, --package", extra->packageName, "The package, as its library exports it; also writes the Package class");
  cs->add_option("--package-namespace", extra->packageNamespace, "The namespace of the package's Package class");
  cs->add_option(
    "--provided", extra->provided, "A package another assembly carries, whose files are not written: hla, for Sen.Hla");
  cs->add_option("--only", extra->only, "Write only this package's files, as Sen.Hla is written from hla");
  cs->add_option("--relative-to",
                 extra->relativeTo,
                 "STL input: each file's C# is written under the file's own directory relative to this one");

  auto stl =
    setupStlInput(*cs,
                  [extra](auto args)
                  {
                    const auto opts = makeOptions(*extra);
                    const auto settings = readTypeSettings(args->codegenOptionsFile);

                    sen::lang::TypeSetContext context;
                    std::vector<const sen::lang::TypeSet*> sets;
                    for (const auto& fileName: args->inputs)
                    {
                      auto typeSet = sen::lang::readTypesFile(fileName, args->includePaths, context, settings);
                      sets.push_back(typeSet);
                    }
                    const auto outputs = writeAssembly(sets, opts, *extra);

                    if (!args->depFile.empty())
                    {
                      // An --only or --provided that leaves every input out writes nothing to name.
                      if (outputs.empty() && args->depFileTarget.empty())
                      {
                        throw CLI::ValidationError("--depfile", "nothing was written; pass --depfile-target");
                      }
                      writeDepFile(args->depFile, depFileTargetOr(args->depFileTarget, outputs), context.readFiles());
                    }
                  });

  auto fom = setupFomInput(*cs,
                           [extra](auto args)
                           {
                             const auto opts = makeOptions(*extra);
                             const auto settings = readTypeSettings(args->codegenOptionsFile);
                             const auto typeSets = sen::lang::parseFomDocuments(
                               args->paths, args->extensions, args->mappingFiles, settings);

                             std::vector<const sen::lang::TypeSet*> sets;
                             for (const auto& set: typeSets)
                             {
                               sets.push_back(&set);
                             }
                             writeAssembly(sets, opts, *extra);
                           });

  stl->excludes(fom);
  // So --out-dir and --namespace may follow the input subcommand as well as precede it.
  stl->fallthrough();
  fom->fallthrough();
}

}  // namespace sen::cli_gen
