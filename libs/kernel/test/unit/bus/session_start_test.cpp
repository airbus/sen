// === session_start_test.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/hash32.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/result.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace
{

using sen::kernel::BusId;
using sen::kernel::ParticipantAddr;
using sen::kernel::ProcessId;
using sen::kernel::ProcessInfo;

/// What the transport is told to do, and what the test sees of it.
struct Record
{
  bool startFails = false;
  std::atomic<int> messagesToOther = 0;
  std::atomic<int> stops = 0;
  std::atomic<int> failedOpenings = 0;
};

/// The network of a session with another process, which is on the bus already and says so while the transport starts.
class EarlyTransport final: public sen::kernel::Transport
{
public:
  SEN_NOCOPY_NOMOVE(EarlyTransport)

public:
  EarlyTransport(const std::string& sessionName, Record& record): Transport(sessionName), record_(record) {}
  ~EarlyTransport() override = default;

public:
  void start(sen::kernel::TransportListener* listener) override
  {
    if (record_.startFails)
    {
      throw std::runtime_error("deliberate failure");
    }
    listener->remoteParticipantJoinedBus(other, ProcessInfo {}, BusId(sen::crc32("bus")), "bus");
  }

  void stop() noexcept override { ++record_.stops; }
  void localParticipantJoinedBus(sen::ObjectOwnerId /*id*/, BusId /*bus*/, const std::string& /*name*/) override {}
  void localParticipantLeftBus(sen::ObjectOwnerId /*id*/, BusId /*bus*/, const std::string& /*name*/) override {}

  void sendTo(ParticipantAddr& to, BusId& /*bus*/, sen::TransportMode /*mode*/, sen::MemBlockPtr /*data*/) override
  {
    // the id in the address is the sender's, so only the process says whom it is for
    if (to.proc == other.proc)
    {
      ++record_.messagesToOther;
    }
  }

  void sendTo(ParticipantAddr& /*to*/,
              BusId& /*bus*/,
              sen::TransportMode /*mode*/,
              sen::MemBlockPtr /*data1*/,
              sen::MemBlockPtr /*data2*/) override
  {
  }

  [[nodiscard]] const ProcessInfo& getOwnInfo() const noexcept override { return ownInfo_; }
  [[nodiscard]] sen::kernel::TransportStats fetchStats() const override { return {}; }

  TimerId startTimer(std::chrono::steady_clock::duration /*timeout*/, std::function<void()>&& /*callback*/) override
  {
    return {++lastTimer_};
  }

  bool cancelTimer(TimerId /*id*/) override { return true; }

private:
  inline static const ParticipantAddr other {ProcessId(101U), 1U};

private:
  Record& record_;
  ProcessInfo ownInfo_ {};
  std::atomic<uint64_t> lastTimer_ = 0U;
};

/// Opens a bus of a session that uses the transport above.
class Opener final: public sen::kernel::Component
{
public:
  SEN_NOCOPY_NOMOVE(Opener)

public:
  explicit Opener(Record& record): record_(record) {}
  ~Opener() override = default;

public:
  sen::kernel::FuncResult preload(sen::kernel::PreloadApi&& api) override
  {
    api.installTransportFactory([this](const std::string& sessionName, std::unique_ptr<sen::kernel::Tracer> /*tracer*/)
                                { return std::make_unique<EarlyTransport>(sessionName, record_); },
                                1U);
    return sen::Ok();
  }

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    std::shared_ptr<sen::ObjectSource> source;
    try
    {
      source = api.getSource("net.bus");
    }
    catch (const std::runtime_error&)
    {
      ++record_.failedOpenings;
    }
    return api.execLoop(std::chrono::milliseconds(10), []() {});
  }

private:
  Record& record_;
};

/// Steps the kernel until the condition holds, for five seconds at most.
template <typename Condition>
void stepUntil(sen::kernel::TestKernel& kernel, Condition condition)
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!condition() && std::chrono::steady_clock::now() < deadline)
  {
    kernel.step();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

}  // namespace

/// @test
/// A program that announces itself on a bus while the session's transport starts is taken in, and gets its first
/// message.
/// @requirements(SEN-365)
TEST(SessionStart, AnAnnouncementDuringTheStartIsKept)
{
  Record record;
  Opener opener(record);
  {
    sen::kernel::TestKernel kernel(&opener);
    stepUntil(kernel, [&record]() { return record.messagesToOther > 0; });
  }
  EXPECT_GT(record.messagesToOther, 0);
  EXPECT_EQ(record.stops, 1);
}

/// @test
/// When the transport cannot start, the component gets its exception, and a transport that never ran is not stopped.
/// @requirements(SEN-365)
TEST(SessionStart, AFailedStartReachesTheComponent)
{
  Record record;
  record.startFails = true;
  Opener opener(record);
  {
    sen::kernel::TestKernel kernel(&opener);
    stepUntil(kernel, [&record]() { return record.failedOpenings > 0; });
  }
  EXPECT_EQ(record.failedOpenings, 1);
  EXPECT_EQ(record.stops, 0);
}
