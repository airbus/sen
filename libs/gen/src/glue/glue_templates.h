// === glue_templates.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_GLUE_GLUE_TEMPLATES_H
#define SEN_LIBS_GEN_SRC_GLUE_GLUE_TEMPLATES_H

// inja
#include <inja/environment.hpp>
#include <inja/template.hpp>

namespace sen::gen::detail
{

/// The per-type templates of the glue: only a class renders anything.
struct GlueTemplateSet
{
  inja::Template hostedClass;
  inja::Template callerClass;
  inja::Template registrarClass;
};

/// Parses the per-type templates.
GlueTemplateSet makeGlueTemplates(inja::Environment& env);

/// Parses the file template that wraps the rendered types.
inja::Template makeGlueFileTemplate(inja::Environment& env);

/// Parses the template of the package's own file.
inja::Template makeGluePackageTemplate(inja::Environment& env);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_GLUE_GLUE_TEMPLATES_H
