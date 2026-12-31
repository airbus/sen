// === energy.cpp ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// A library with the name of one of Windows's own.

// sen
#include "sen/core/base/compiler_macros.h"

extern "C" SEN_EXPORT int storedEnergy(int used) { return 10 - used; }
