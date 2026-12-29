// === memory_network.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_KERNEL_TEST_UNIT_SUPPORT_MEMORY_NETWORK_H
#define SEN_LIBS_KERNEL_TEST_UNIT_SUPPORT_MEMORY_NETWORK_H

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"

// std
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace sen::kernel::test
{

/// Connects the kernels of a test without sockets. Every kernel needs a Connector of its own. Like the network
/// thread of a real transport, one thread hands over everything in the order it was sent. Nothing is lost unless a
/// filter says so, and timers expire only when the test says so.
class MemoryNetwork
{
  class Node;

public:
  /// Takes the process id of the sender and the bytes of a message, and returns true if the message is lost.
  using Filter = std::function<bool(uint32_t, const std::vector<uint8_t>&)>;

public:
  SEN_NOCOPY_NOMOVE(MemoryNetwork)

public:
  MemoryNetwork(): thread_([this]() { handOver(); }) {}
  ~MemoryNetwork()
  {
    {
      const std::lock_guard lock(mutex_);
      done_ = true;
    }
    wakeUp_.notify_one();
    thread_.join();
  }

public:
  /// Hands these bytes to every kernel on the bus, as if another program had sent them.
  void broadcast(const std::string& busName, const std::vector<uint8_t>& bytes)
  {
    const std::lock_guard lock(mutex_);
    for (auto* node: nodes_)
    {
      for (const auto& participant: node->participants_)
      {
        if (participant.busName == busName)
        {
          post(*node, broadcast(participant.bus, bytes));
          break;
        }
      }
    }
  }

  /// Runs the callbacks of all the timers that have not been cancelled, on the calling thread.
  void expireTimers()
  {
    std::map<uint64_t, std::function<void()>> timers;
    {
      const std::lock_guard lock(mutex_);
      timers.swap(timers_);
    }
    for (const auto& [id, callback]: timers)
    {
      callback();
    }
  }

  /// Shows every message between kernels to the filter before it is handed over.
  void setFilter(Filter filter)
  {
    const std::lock_guard lock(mutex_);
    filter_ = std::move(filter);
  }

public:
  /// Gives its kernel a transport on the network.
  class Connector final: public Component
  {
  public:
    SEN_NOCOPY_NOMOVE(Connector)

  public:
    Connector(MemoryNetwork& network, uint32_t processId): network_(network), processId_(processId) {}
    ~Connector() override = default;

  public:
    FuncResult preload(PreloadApi&& api) override
    {
      api.installTransportFactory([this](const std::string& session, std::unique_ptr<Tracer> /*tracer*/)
                                  { return std::make_unique<Node>(network_, session, processId_); },
                                  getKernelProtocolVersion());
      return Ok();
    }

    /// It has no cycle of its own, so a step must not wait for it.
    [[nodiscard]] bool isRealTimeOnly() const noexcept override { return true; }

  private:
    MemoryNetwork& network_;
    uint32_t processId_;
  };

public:
  /// From now on every send of this process takes this long, so an answer can be back before its call has been sent.
  void slowDownSending(uint32_t processId, std::chrono::milliseconds duration)
  {
    const std::lock_guard lock(mutex_);
    slowProcess_ = processId;
    sendDuration_ = duration;
  }

private:
  using Call = std::function<void(TransportListener&)>;

  struct Participant
  {
    ObjectOwnerId id;
    BusId bus;
    std::string busName;
  };

  class Node final: public Transport
  {
  public:
    SEN_NOCOPY_NOMOVE(Node)

  public:
    Node(MemoryNetwork& network, const std::string& session, uint32_t processId): Transport(session), network_(network)
    {
      info_.processId = processId;
      info_.sessionName = session;
      info_.appName = "app" + std::to_string(processId);
    }
    ~Node() override = default;

  public:
    void start(TransportListener* listener) override { listener_ = listener; }

    void stop() noexcept override
    {
      const std::lock_guard lock(network_.mutex_);
      auto& nodes = network_.nodes_;
      nodes.erase(std::remove(nodes.begin(), nodes.end(), this), nodes.end());
    }

    void sendTo(ParticipantAddr& to, BusId& busId, TransportMode mode, MemBlockPtr data) override
    {
      send(to, busId, mode, {data->getConstSpan()});
      network_.finishSending(info_.processId);
    }

    void sendTo(ParticipantAddr& to, BusId& busId, TransportMode mode, MemBlockPtr data1, MemBlockPtr data2) override
    {
      send(to, busId, mode, {data1->getConstSpan(), data2->getConstSpan()});
      network_.finishSending(info_.processId);
    }

    void localParticipantJoinedBus(ObjectOwnerId participant, BusId bus, const std::string& busName) override
    {
      const std::lock_guard lock(network_.mutex_);
      connect();
      participants_.push_back({participant, bus, busName});
      forEachOther([&](Node& other) { network_.post(other, announcement(participants_.back())); });
    }

    void localParticipantLeftBus(ObjectOwnerId participant, BusId bus, const std::string& busName) override
    {
      const std::lock_guard lock(network_.mutex_);
      participants_.erase(std::remove_if(participants_.begin(),
                                         participants_.end(),
                                         [&](const auto& elem) { return elem.id == participant && elem.bus == bus; }),
                          participants_.end());
      const ParticipantAddr address {ProcessId {info_.processId}, participant};
      forEachOther(
        [&](Node& other)
        {
          network_.post(other,
                        [address, bus, busName](TransportListener& listener)
                        { listener.remoteParticipantLeftBus(address, bus, busName); });
        });
    }

    [[nodiscard]] const ProcessInfo& getOwnInfo() const noexcept override { return info_; }
    [[nodiscard]] TransportStats fetchStats() const override { return {}; }

    TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/, std::function<void()>&& callback) override
    {
      const std::lock_guard lock(network_.mutex_);
      const auto id = ++network_.lastTimer_;
      network_.timers_.try_emplace(id, std::move(callback));
      return TimerId {id};
    }
    bool cancelTimer(TimerId id) override
    {
      const std::lock_guard lock(network_.mutex_);
      return network_.timers_.erase(id.get()) != 0U;
    }

  private:
    friend class MemoryNetwork;

    /// Not done in start(), because the session takes in nothing before it is complete.
    void connect()
    {
      auto& nodes = network_.nodes_;
      if (std::find(nodes.begin(), nodes.end(), this) != nodes.end())
      {
        return;
      }
      for (const auto* other: nodes)
      {
        for (const auto& participant: other->participants_)
        {
          network_.post(*this, other->announcement(participant));
        }
      }
      nodes.push_back(this);
    }

    [[nodiscard]] Call announcement(const Participant& participant) const
    {
      return [info = info_, participant](TransportListener& listener)
      {
        listener.remoteParticipantJoinedBus(
          {ProcessId {info.processId}, participant.id}, info, participant.bus, participant.busName);
      };
    }

    template <typename F>
    void forEachOther(F&& func)
    {
      for (auto* other: network_.nodes_)
      {
        if (other != this)
        {
          func(*other);
        }
      }
    }

    void send(const ParticipantAddr& to, BusId bus, TransportMode mode, const std::vector<Span<const uint8_t>>& parts)
    {
      std::vector<uint8_t> bytes;
      for (const auto& part: parts)
      {
        bytes.insert(bytes.end(), part.begin(), part.end());
      }

      // An IPv4 datagram cannot carry a larger best-effort message behind the transport's own header.
      if (mode != TransportMode::confirmed && bytes.size() > 65499U)
      {
        throw std::runtime_error("a best-effort message cannot be this large");
      }

      const std::lock_guard lock(network_.mutex_);
      if (network_.filter_ && network_.filter_(info_.processId, bytes))
      {
        return;
      }

      forEachOther(
        [&](Node& other)
        {
          if (mode == TransportMode::multicast)
          {
            network_.post(other, broadcast(bus, bytes));
          }
          else if (other.info_.processId == to.proc.get())
          {
            network_.post(other,
                          [to = to.id, bus, bytes](TransportListener& listener)
                          {
                            auto buffer = copyOf(bytes, listener);
                            const auto message = makeConstSpan(buffer->data(), buffer->size());
                            listener.remoteMessageReceived(to, bus, message, std::move(buffer), true);
                          });
          }
        });
    }

  private:
    MemoryNetwork& network_;
    TransportListener* listener_ = nullptr;
    ProcessInfo info_ {};
    std::vector<Participant> participants_;
  };

private:
  [[nodiscard]] static TransportListener::ByteBufferHandle copyOf(const std::vector<uint8_t>& bytes,
                                                                  TransportListener& listener)
  {
    auto buffer = listener.getBufferManager().getBuffer(bytes.size());
    std::copy(bytes.begin(), bytes.end(), buffer->begin());
    return buffer;
  }

  [[nodiscard]] static Call broadcast(BusId bus, std::vector<uint8_t> bytes)
  {
    return [bus, bytes = std::move(bytes)](TransportListener& listener)
    {
      auto buffer = copyOf(bytes, listener);
      const auto message = makeConstSpan(buffer->data(), buffer->size());
      listener.remoteBroadcastMessageReceived(bus, message, std::move(buffer));
    };
  }

  /// Returns once a send of this process is over.
  void finishSending(uint32_t processId)
  {
    std::unique_lock lock(mutex_);
    const auto duration = processId == slowProcess_ ? sendDuration_ : std::chrono::milliseconds::zero();
    lock.unlock();
    std::this_thread::sleep_for(duration);
  }

  /// Needs the lock.
  void post(Node& to, Call call)
  {
    calls_.emplace_back(&to, std::move(call));
    wakeUp_.notify_one();
  }

  void handOver()
  {
    std::unique_lock lock(mutex_);
    while (true)
    {
      wakeUp_.wait(lock, [this]() { return done_ || !calls_.empty(); });
      if (done_)
      {
        return;
      }

      const auto [node, call] = std::move(calls_.front());
      calls_.pop_front();
      if (std::find(nodes_.begin(), nodes_.end(), node) != nodes_.end())
      {
        call(*node->listener_);
      }
    }
  }

private:
  std::mutex mutex_;
  std::condition_variable wakeUp_;
  uint32_t slowProcess_ = 0U;
  std::chrono::milliseconds sendDuration_ {0};
  std::vector<Node*> nodes_;
  std::deque<std::pair<Node*, Call>> calls_;
  bool done_ = false;
  Filter filter_;
  std::map<uint64_t, std::function<void()>> timers_;
  uint64_t lastTimer_ = 0U;
  std::thread thread_;
};

}  // namespace sen::kernel::test

#endif  // SEN_LIBS_KERNEL_TEST_UNIT_SUPPORT_MEMORY_NETWORK_H
