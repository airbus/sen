// === cs_templates.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_CS_CS_TEMPLATES_H
#define SEN_LIBS_GEN_SRC_CS_CS_TEMPLATES_H

// inja
#include <inja/environment.hpp>
#include <inja/template.hpp>

namespace sen::gen::detail
{

/// The per-type templates of the C# backend. An alias has none: it is its aliased type wherever it is used.
struct CsTemplateSet
{
  inja::Template structType;
  inja::Template enumType;
  inja::Template variantType;
  inja::Template sequenceType;
  inja::Template optionalType;
  inja::Template quantityType;
  inja::Template classType;
  /// The Equals(object), == and != every value type, the class's own type and its Select declare.
  inja::Template equalityOperators;
};

/// Parses the per-type templates.
CsTemplateSet makeCsTemplates(inja::Environment& env);

/// Parses the file template that wraps the rendered types.
inja::Template makeCsFileTemplate(inja::Environment& env);

/// Parses the template of the package's Package class.
inja::Template makeCsPackageTemplate(inja::Environment& env);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_CS_CS_TEMPLATES_H
