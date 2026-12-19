// === contract_token.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_COMMON_CONTRACT_TOKEN_H
#define SEN_LIBS_GEN_SRC_COMMON_CONTRACT_TOKEN_H

// sen
#include "sen/core/lang/stl_resolver.h"

// std
#include <cstdint>
#include <vector>

namespace sen::gen::detail
{

/// One number over the shape of what a binding and a package's glue exchange: every class's member ids,
/// property categories and checking, method constness and deferredness, and each member type's byte layout. The glue
/// embeds it and its link refuses a caller that passes another, so two sides generated from different models do not
/// link. It does not depend on the order of the type sets or on the host.
[[nodiscard]] uint64_t contractToken(const std::vector<const sen::lang::TypeSet*>& typeSets);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_COMMON_CONTRACT_TOKEN_H
