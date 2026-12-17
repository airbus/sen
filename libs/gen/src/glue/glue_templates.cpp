// === glue_templates.cpp ==============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "glue/glue_templates.h"

// generated code
#include "glue_templates/caller_class.h"
#include "glue_templates/file_glue.h"
#include "glue_templates/file_glue_package.h"
#include "glue_templates/hosted_class.h"
#include "glue_templates/registrar_class.h"

// inja
#include <inja/environment.hpp>

// sen
#include "sen/core/base/hash32.h"

namespace sen::gen::detail
{

GlueTemplateSet makeGlueTemplates(inja::Environment& env)
{
  GlueTemplateSet result;
  result.hostedClass = env.parse(sen::decompressSymbolToString(hosted_class, hosted_classSize));
  result.callerClass = env.parse(sen::decompressSymbolToString(caller_class, caller_classSize));
  result.registrarClass = env.parse(sen::decompressSymbolToString(registrar_class, registrar_classSize));
  return result;
}

inja::Template makeGlueFileTemplate(inja::Environment& env)
{
  return env.parse(sen::decompressSymbolToString(file_glue, file_glueSize));
}

inja::Template makeGluePackageTemplate(inja::Environment& env)
{
  return env.parse(sen::decompressSymbolToString(file_glue_package, file_glue_packageSize));
}

}  // namespace sen::gen::detail
