// === silent_listener.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_ETHER_TEST_SILENT_LISTENER_H
#define SEN_COMPONENTS_ETHER_TEST_SILENT_LISTENER_H

// sen
#include "sen/core/base/span.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"

// std
#include <cstdint>
#include <string>

namespace sen::components::ether
{

/// Gives the connections of a transport their buffers, and hears about nobody.
class SilentListener final: public kernel::TransportListener
{
public:
  [[nodiscard]] ByteBufferManager& getBufferManager() override { return buffers_; }
  void remoteProcessLost(kernel::ProcessId /*who*/) override {}
  void remoteParticipantJoinedBus(kernel::ParticipantAddr /*addr*/,
                                  const kernel::ProcessInfo& /*processInfo*/,
                                  kernel::BusId /*bus*/,
                                  std::string /*busName*/) override
  {
  }
  void remoteParticipantLeftBus(kernel::ParticipantAddr /*addr*/,
                                kernel::BusId /*bus*/,
                                std::string /*busName*/) override
  {
  }
  void remoteBroadcastMessageReceived(kernel::BusId /*busId*/,
                                      Span<const uint8_t> /*msg*/,
                                      ByteBufferHandle /*buffer*/) override
  {
  }
  void remoteMessageReceived(ObjectOwnerId /*to*/,
                             kernel::BusId /*busId*/,
                             Span<const uint8_t> /*msg*/,
                             ByteBufferHandle /*buffer*/,
                             bool /*ensureNotDropped*/) override
  {
  }

private:
  ByteBufferManager buffers_;
};

}  // namespace sen::components::ether

#endif  // SEN_COMPONENTS_ETHER_TEST_SILENT_LISTENER_H
