// === cs_class_data.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_GEN_SRC_CS_CS_CLASS_DATA_H
#define SEN_LIBS_GEN_SRC_CS_CS_CLASS_DATA_H

#include "sen/gen/cs.h"

// sen
#include "sen/core/meta/class_type.h"

// inja
#include <inja/json.hpp>

namespace sen::gen::detail
{

/// What the class template reads beside the shared data: the members of the class's own type, its Select, Row and
/// Subscription, its calls, requests, registrations and change watches, and its Base.
[[nodiscard]] inja::json classData(const sen::ClassType& type, const CsOptions& opts);

/// What the generated Base of a class declares: its parent's Base, the constructor's values, its own properties,
/// checked hooks, method bodies and local methods, and the kind of every body slot of the class, parents' first, as
/// the C library numbers them.
[[nodiscard]] inja::json baseData(const sen::ClassType& type, const CsOptions& opts);

/// Every event a consumer registers for on an object, parents' first; the events the class declares, which its
/// generated type gives an Args and a Handler and its Base a raise; and the change watch of every dynamic property.
/// Refuses an event that C# would declare with a change watch's signature where C++ declares only one.
[[nodiscard]] inja::json eventData(const sen::ClassType& type, const CsOptions& opts);

/// The parent whose generated Base a class's Base derives from, or none.
[[nodiscard]] const sen::ClassType* parentClassOf(const sen::ClassType& type);

}  // namespace sen::gen::detail

#endif  // SEN_LIBS_GEN_SRC_CS_CS_CLASS_DATA_H
