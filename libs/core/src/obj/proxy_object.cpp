// === proxy_object.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/core/obj/detail/proxy_object.h"

// sen
#include "sen/core/io/output_stream.h"

// std
#include <mutex>

namespace sen::impl
{

void writeChangedPropertiesToStream(const ProxyObject* instance, OutputStream& out)
{
  // The receiving thread changes a proxy's state under its lock, so a reader on any other thread takes it too.
  const std::lock_guard lock(*instance);
  instance->senImplWriteChangedPropertiesToStream(out);
}

void ProxyObject::senImplWriteChangedPropertiesToStream(OutputStream& out) const
{
  senImplWriteAllPropertiesToStream(out);
}

}  // namespace sen::impl
