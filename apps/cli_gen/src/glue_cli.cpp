// === glue_cli.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// app
#include "cli_input.h"
#include "io.h"

// lib
#include "sen/gen/glue.h"

// sen
#include "sen/core/lang/fom_parser.h"
#include "sen/core/lang/stl_resolver.h"

// cli11
#include <CLI/App.hpp>
// NOLINTNEXTLINE (misc-include-cleaner): cli11 needs all headers to correctly link required vtables
#include <CLI/CLI.hpp>

// std
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{

// What each written file is printed after.
constexpr std::string_view outputTag = "stl|glue";

}  // namespace

namespace sen::cli_gen
{

// The glue reads the settings file as the C++ generator does: a backend that skips it describes a
// different class than the one the package compiles. With --package it also writes the package's own file,
// whose contract token covers every input of this one run, so a package is generated in one run.
void setupGlueCli(CLI::App& app)
{
  auto glue = app.add_subcommand("glue", "Generate the model glue that connects a binding to a package");
  glue->require_subcommand();

  auto outDir = std::make_shared<std::string>(".");
  auto packageName = std::make_shared<std::string>();
  auto relativeTo = std::make_shared<std::string>();
  glue->add_option("-o, --out-dir", *outDir, "Output directory for the generated glue sources");
  glue->add_option("-p, --package", *packageName, "The package the glue is compiled beside, as its library exports it");
  glue->add_option("--relative-to",
                   *relativeTo,
                   "STL input: each file's glue is written under, and includes its header from, the file's own "
                   "directory relative to this one, in place of the base path");

  auto stl =
    setupStlInput(*glue,
                  [outDir, packageName, relativeTo](auto args)
                  {
                    sen::gen::GlueGenerator generator;
                    sen::gen::GlueOptions opts;
                    opts.basePath = args->basePath;
                    opts.packageName = *packageName;

                    const auto settings = readTypeSettings(args->codegenOptionsFile);

                    // The context owns the sets, so it outlives the package's file.
                    sen::lang::TypeSetContext context;
                    std::vector<const sen::lang::TypeSet*> sets;
                    std::vector<std::filesystem::path> outputs;
                    for (const auto& fileName: args->inputs)
                    {
                      const auto* typeSet = sen::lang::readTypesFile(fileName, args->includePaths, context, settings);
                      // As the C++ generator is run for each file, with its own directory.
                      std::filesystem::path directory;
                      if (!relativeTo->empty())
                      {
                        directory = std::filesystem::absolute(fileName).parent_path().lexically_relative(
                          std::filesystem::absolute(*relativeTo));
                        if (directory == ".")
                        {
                          directory.clear();
                        }
                        opts.basePath = directory.empty() ? std::string() : directory.generic_string() + "/";
                      }
                      const auto written = writeOutputs(
                        std::filesystem::path(*outDir) / directory, generator.generate(*typeSet, opts), outputTag);
                      outputs.insert(outputs.end(), written.begin(), written.end());
                      sets.push_back(typeSet);
                    }
                    if (!opts.packageName.empty())
                    {
                      const auto written = writeOutputs(*outDir, generator.generatePackage(sets, opts), outputTag);
                      outputs.insert(outputs.end(), written.begin(), written.end());
                    }

                    if (!args->depFile.empty())
                    {
                      writeDepFile(args->depFile, depFileTargetOr(args->depFileTarget, outputs), context.readFiles());
                    }
                  });

  auto fom = setupFomInput(*glue,
                           [outDir, packageName](auto args)
                           {
                             sen::gen::GlueGenerator generator;
                             sen::gen::GlueOptions opts;
                             opts.packageName = *packageName;

                             const auto settings = readTypeSettings(args->codegenOptionsFile);
                             const auto typeSets = sen::lang::parseFomDocuments(
                               args->paths, args->extensions, args->mappingFiles, settings);

                             std::vector<const sen::lang::TypeSet*> sets;
                             for (const auto& set: typeSets)
                             {
                               writeOutputs(*outDir, generator.generate(set, opts), outputTag);
                               sets.push_back(&set);
                             }
                             if (!opts.packageName.empty())
                             {
                               writeOutputs(*outDir, generator.generatePackage(sets, opts), outputTag);
                             }
                           });

  stl->excludes(fom);
  // So the options may follow the input subcommand as well as precede it.
  stl->fallthrough();
  fom->fallthrough();
}

}  // namespace sen::cli_gen
