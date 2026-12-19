// === cs_templates.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "cs/cs_templates.h"

// generated code
#include "cs_templates/class_cs.h"
#include "cs_templates/enum_cs.h"
#include "cs_templates/equality_operators_cs.h"
#include "cs_templates/file_cs.h"
#include "cs_templates/optional_cs.h"
#include "cs_templates/package_cs.h"
#include "cs_templates/quantity_cs.h"
#include "cs_templates/sequence_cs.h"
#include "cs_templates/struct_cs.h"
#include "cs_templates/variant_cs.h"

// inja
#include <inja/environment.hpp>

// sen
#include "sen/core/base/hash32.h"

namespace sen::gen::detail
{

CsTemplateSet makeCsTemplates(inja::Environment& env)
{
  CsTemplateSet result;
  result.structType = env.parse(sen::decompressSymbolToString(struct_cs, struct_csSize));
  result.enumType = env.parse(sen::decompressSymbolToString(enum_cs, enum_csSize));
  result.variantType = env.parse(sen::decompressSymbolToString(variant_cs, variant_csSize));
  result.sequenceType = env.parse(sen::decompressSymbolToString(sequence_cs, sequence_csSize));
  result.optionalType = env.parse(sen::decompressSymbolToString(optional_cs, optional_csSize));
  result.quantityType = env.parse(sen::decompressSymbolToString(quantity_cs, quantity_csSize));
  result.classType = env.parse(sen::decompressSymbolToString(class_cs, class_csSize));
  result.equalityOperators = env.parse(sen::decompressSymbolToString(equality_operators_cs, equality_operators_csSize));
  return result;
}

inja::Template makeCsFileTemplate(inja::Environment& env)
{
  return env.parse(sen::decompressSymbolToString(file_cs, file_csSize));
}

inja::Template makeCsPackageTemplate(inja::Environment& env)
{
  return env.parse(sen::decompressSymbolToString(package_cs, package_csSize));
}

}  // namespace sen::gen::detail
