// === ether_transport.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_ETHER_SRC_ETHER_TRANSPORT_H
#define SEN_COMPONENTS_ETHER_SRC_ETHER_TRANSPORT_H

// component
#include "bus_handler.h"
#include "discovery.h"
#include "network_exclusion.h"
#include "network_footprint.h"
#include "port_binding.h"
#include "process_handler.h"
#include "stats.h"
#include "util.h"

// sen
#include "sen/core/base/memory_block.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/configuration.stl.h"

// asio
#include <asio/ip/tcp.hpp>

// std
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace sen::components::ether
{

class EtherTransport final: public kernel::Transport, public DiscoveryEventListener
{
  SEN_NOCOPY_NOMOVE(EtherTransport)

public:
  EtherTransport(const Configuration& config,
                 std::string_view sessionName,
                 std::string_view appName,
                 std::shared_ptr<DiscoverySystem> discovery,
                 std::unique_ptr<sen::kernel::Tracer> tracer,
                 const NetworkExclusions& exclusions,
                 std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprintState,
                 std::chrono::steady_clock::duration connectionPatience = std::chrono::seconds(10));
  ~EtherTransport() override;

public:
  [[nodiscard]] const Configuration& getConfig() const noexcept;
  [[nodiscard]] const PortExclusionSources& getPortExclusions() const noexcept;

public:  // implements Transport
  [[nodiscard]] const kernel::ProcessInfo& getOwnInfo() const noexcept override;
  void start(kernel::TransportListener* listener) override;
  void localParticipantJoinedBus(ObjectOwnerId participant, kernel::BusId bus, const std::string& busName) override;
  void localParticipantLeftBus(ObjectOwnerId participant, kernel::BusId bus, const std::string& busName) override;
  void sendTo(kernel::ParticipantAddr& to, kernel::BusId& busId, TransportMode mode, MemBlockPtr data) override;
  void sendTo(kernel::ParticipantAddr& to,
              kernel::BusId& busId,
              TransportMode mode,
              MemBlockPtr data1,
              MemBlockPtr data2) override;
  void stop() noexcept override;
  kernel::TransportStats fetchStats() const override;

  /// Per-instance traffic counters, accessed by handlers.
  [[nodiscard]] TransportCounters& getCounters() noexcept { return counters_; }

  [[nodiscard]] TimerId startTimer(std::chrono::steady_clock::duration timeout,
                                   std::function<void()>&& timeoutCallback) override;
  [[nodiscard]] bool cancelTimer(TimerId id) override;

public:  // implements DiscoveryEventListener
  void beamFound(const BeamInfo& info) override;
  void beamLost(const kernel::ProcessInfo& processInfo) override;

private:
  friend class ProcessHandler;
  friend class Acceptor;
  void processConnected(asio::ip::tcp::socket socket);
  void processDisconnected(ProcessHandler* process);
  void detectedNewProcess(const BeamInfo& beam);

  /// Tries these endpoints one after the other until that process answers at one.
  void connectTo(const kernel::ProcessInfo& process, std::vector<asio::ip::tcp::endpoint> endpoints);

  /// Gives a process that has to connect to this one some time to do it, and logs a warning if it does not.
  void awaitConnection(const BeamInfo& beam);
  void warnAboutMissingConnection(const BeamInfo& beam, std::chrono::nanoseconds waited);

  /// The first message of a process has arrived, so nothing stands between it and this one.
  void processIntroduced(const kernel::ProcessInfo& info);

  void lostExistingProcess(const kernel::ProcessInfo& info);
  kernel::ProcessId processReady(ProcessHandler* process);
  [[nodiscard]] BusHandler* getHandler(kernel::BusId& busId);
  [[nodiscard]] ProcessHandler* getHandler(kernel::ParticipantAddr& participantAddr);
  [[nodiscard]] RuntimeFootprintPortId addRuntimePort(PortKind kind, uint16_t port);
  void removeRuntimePort(RuntimeFootprintPortId& portId);

private:
  using Lock = std::scoped_lock<std::recursive_mutex>;

  void stopIO() noexcept override
  {
    std::lock_guard lock(ioMutex_);
    if (io_)
    {
      io_->stop();
    }
  }

private:
  struct LocalBusState
  {
    std::string name;
    std::vector<ObjectOwnerId> participants;
    std::shared_ptr<BusHandler> multicastHandler;
  };

  /// What came of the wait for another process to connect to this one.
  enum class ConnectionWait : uint8_t
  {
    pending,
    over,
    reported,
  };

  struct AwaitedProcess
  {
    ConnectionWait state = ConnectionWait::pending;
    TimerId timer {0ULL};
  };

private:  // timers
  /// Stores an asynchronous steady timer and its expiration callback
  struct TimerData
  {
    // NOLINTBEGIN(readability-identifier-naming)
    explicit TimerData(asio::io_context& _ioContext, std::function<void()>&& _timeoutCallback)
      : timer(_ioContext), timeoutCallback(std::move(_timeoutCallback))
    {
    }
    // NOLINTEND(readability-identifier-naming)

    asio::steady_timer timer;               // NOLINT(misc-non-private-member-variables-in-classes)
    std::function<void()> timeoutCallback;  // NOLINT(misc-non-private-member-variables-in-classes)
  };

private:
  const Configuration& config_;
  uint32_t sessionId_;
  kernel::ProcessInfo ownInfo_ {};
  std::shared_ptr<DiscoverySystem> discovery_;
  kernel::TransportListener* listener_ = nullptr;
  std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprintState_;
  RuntimeFootprintTransportId runtimeFootprintTransportId_ = invalidRuntimeFootprintTransportId;
  RuntimeFootprintPortId acceptorPortId_ = invalidRuntimeFootprintPortId;
  std::vector<std::shared_ptr<ProcessHandler>> processes_;
  std::unordered_map<kernel::ProcessId, ProcessHandler*> readyProcesses_;
  std::unordered_map<kernel::ProcessId, AwaitedProcess> awaitedProcesses_;
  std::chrono::steady_clock::duration connectionPatience_;
  std::unordered_map<kernel::BusId, LocalBusState> localBuses_;
  std::recursive_mutex procMutex_;
  // The executor keeps a copy while run() is active. This prevents shutdown on the
  // executor thread from destroying the scheduler underneath asio::io_context::run().
  std::shared_ptr<asio::io_context> io_;
  std::thread executor_;
  std::shared_ptr<Acceptor> acceptor_;
  EnpointList endpoints_;  // the ones this transport beams
  std::shared_ptr<spdlog::logger> logger_;
  std::unique_ptr<sen::kernel::Tracer> tracer_;
  std::mutex ioMutex_;
  TransportCounters counters_;
  const NetworkExclusions& exclusions_;

  // timers
  std::unordered_map<TimerId, TimerData> timers_;
  TimerId nextTimerId_ = 1ULL;
  std::mutex timersMutex_;
};

//----------------------------------------------------------------------------------------------------------------------
// Inline implementation
//----------------------------------------------------------------------------------------------------------------------

inline BusHandler* EtherTransport::getHandler(kernel::BusId& busId)
{
  BusHandler* handler;
  if (SEN_UNLIKELY(busId.userData == nullptr))
  {
    handler = localBuses_.find(busId)->second.multicastHandler.get();
    busId.userData = handler;
  }
  else
  {
    handler = static_cast<BusHandler*>(busId.userData);
  }

  return handler;
}

inline ProcessHandler* EtherTransport::getHandler(kernel::ParticipantAddr& participantAddr)
{
  ProcessHandler* handler = nullptr;
  if (SEN_UNLIKELY(participantAddr.userData == nullptr))
  {
    if (auto itr = readyProcesses_.find(participantAddr.proc); itr != readyProcesses_.end())
    {
      handler = itr->second;
      participantAddr.userData = handler;
    }
  }
  else
  {
    handler = static_cast<ProcessHandler*>(participantAddr.userData);
  }

  return handler;
}

inline void EtherTransport::sendTo(kernel::ParticipantAddr& to,
                                   kernel::BusId& busId,
                                   TransportMode mode,
                                   MemBlockPtr data)
{
  Lock procLock(procMutex_);

  switch (mode)
  {
    case TransportMode::multicast:
    {
      if (config_.busConfig.multicastDisabled)
      {
        // Every peer needs its own handle: the callee takes the block by value, so moving into the
        // first call would hand each later peer an empty pointer that it dereferences.
        for (auto& [id, procHandler]: readyProcesses_)
        {
          procHandler->sendBusMessageConfirmed(to, busId, data);
        }
      }
      else
      {
        getHandler(busId)->broadcast(std::move(data));
      }
    }
    break;

    case TransportMode::unicast:
    {
      if (auto* handler = getHandler(to); handler != nullptr)
      {
        handler->sendBusMessageUnicast(to, busId, std::move(data));
      }
    }
    break;

    case TransportMode::confirmed:
    {
      if (auto* handler = getHandler(to); handler != nullptr)
      {
        handler->sendBusMessageConfirmed(to, busId, std::move(data));
      }
    }
    break;

    default:
      SEN_UNREACHABLE();
      throw std::logic_error("invalid transport mode");
  }
}

inline void EtherTransport::sendTo(kernel::ParticipantAddr& to,
                                   kernel::BusId& busId,
                                   TransportMode mode,
                                   MemBlockPtr data1,
                                   MemBlockPtr data2)
{
  // A best-effort message comes in a pooled block as large as the largest datagram, and it may wait in a queue for
  // long. The queue keeps a copy of its own bytes, so that a waiting message holds no more than it sends.
  if (mode != TransportMode::confirmed)
  {
    auto message = std::make_shared<ResizableHeapBlock>();
    message->resize(data1->size() + data2->size());
    const auto bytes = message->getSpan();
    std::copy(data1->getConstSpan().begin(), data1->getConstSpan().end(), bytes.begin());
    std::copy(data2->getConstSpan().begin(), data2->getConstSpan().end(), bytes.subspan(data1->size()).begin());
    sendTo(to, busId, mode, std::move(message));
    return;
  }

  Lock procLock(procMutex_);

  switch (mode)
  {
    case TransportMode::multicast:
    {
      if (config_.busConfig.multicastDisabled)
      {
        // Same as the single-buffer overload above: a copy per peer, not a move.
        for (auto& [id, procHandler]: readyProcesses_)
        {
          procHandler->sendBusMessageConfirmed(to, busId, data1, data2);
        }
      }
      else
      {
        getHandler(busId)->broadcast(std::move(data1), std::move(data2));
      }
    }
    break;

    case TransportMode::unicast:
    {
      if (auto* handler = getHandler(to); handler != nullptr)
      {
        handler->sendBusMessageUnicast(to, busId, std::move(data1), std::move(data2));
      }
    }
    break;

    case TransportMode::confirmed:
    {
      if (auto* handler = getHandler(to); handler != nullptr)
      {
        handler->sendBusMessageConfirmed(to, busId, std::move(data1), std::move(data2));
      }
    }
    break;

    default:
      SEN_UNREACHABLE();
      throw std::logic_error("invalid transport mode");
  }
}

}  // namespace sen::components::ether

#endif  // SEN_COMPONENTS_ETHER_SRC_ETHER_TRANSPORT_H
