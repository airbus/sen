// === python_templates.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "python/python_templates.h"

// generated code
#include "python_templates/alias_decl.h"
#include "python_templates/class_decl.h"
#include "python_templates/enum_decl.h"
#include "python_templates/file_decl.h"
#include "python_templates/optional_decl.h"
#include "python_templates/quantity_decl.h"
#include "python_templates/sequence_decl.h"
#include "python_templates/strong_type_decl.h"
#include "python_templates/struct_decl.h"
#include "python_templates/variant_decl.h"

// inja
#include <inja/environment.hpp>

// sen
#include "sen/core/base/hash32.h"

namespace sen::gen::detail
{

PythonTemplateSet makePythonTypeTemplates(inja::Environment& env)
{
  PythonTemplateSet result;
  result.structType = env.parse(sen::decompressSymbolToString(struct_decl, struct_declSize));
  result.enumType = env.parse(sen::decompressSymbolToString(enum_decl, enum_declSize));
  result.variantType = env.parse(sen::decompressSymbolToString(variant_decl, variant_declSize));
  result.optionalType = env.parse(sen::decompressSymbolToString(optional_decl, optional_declSize));
  result.classType = env.parse(sen::decompressSymbolToString(class_decl, class_declSize));
  result.sequenceType = env.parse(sen::decompressSymbolToString(sequence_decl, sequence_declSize));
  result.aliasType = env.parse(sen::decompressSymbolToString(alias_decl, alias_declSize));
  result.strongTypeType = env.parse(sen::decompressSymbolToString(strong_type_decl, strong_type_declSize));
  result.quantityType = env.parse(sen::decompressSymbolToString(quantity_decl, quantity_declSize));
  return result;
}

}  // namespace sen::gen::detail
