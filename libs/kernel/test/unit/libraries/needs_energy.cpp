// === needs_energy.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// A library that needs the one beside it.

// sen
#include "sen/core/base/compiler_macros.h"

extern "C" int storedEnergy(int used);

extern "C" SEN_EXPORT int neededEnergy() { return storedEnergy(2) - 1; }
