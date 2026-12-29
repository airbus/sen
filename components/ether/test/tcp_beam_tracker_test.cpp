// === tcp_beam_tracker_test.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "discovery.h"
#include "log_lines.h"
#include "tcp_beam_tracker.h"
#include "util.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// google test
#include <gtest/gtest.h>

// asio
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/tcp.hpp>

// std
#include <array>
#include <chrono>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <tuple>
#include <utility>

#ifdef __linux__
#  include <linux/capability.h>
#  include <net/if.h>
#  include <sys/socket.h>
#  include <sys/syscall.h>
#  include <unistd.h>
#endif

namespace sen::components::ether
{

/// Changes the network card of a tracker that runs, as when the card goes away.
class TcpBeamTrackerTestAccess
{
public:
  static void setCard(TcpBeamTracker& tracker, const decltype(Configuration::networkDevice)& card)
  {
    tracker.config_.networkDevice = card;
  }
};

namespace
{

/// The discovery hub as the tracker sees it: something that accepts its connection.
class Hub
{
public:
  explicit Hub(asio::io_context& io): io_(io), acceptor_(io, {asio::ip::address_v4::loopback(), 0}) { accept(); }

  /// The configuration of a program that finds the others through this hub.
  [[nodiscard]] Configuration makeConfig() const
  {
    TcpDiscovery discovery {};
    discovery.hubAddress.host = "127.0.0.1";
    discovery.hubAddress.port = acceptor_.local_endpoint().port();

    Configuration config {};
    config.discovery = discovery;
    return config;
  }

  /// Runs the connections until the tracker has connected this many times.
  [[nodiscard]] bool waitForConnections(std::size_t count)
  {
    return runUntil([this, count]() { return accepted_ >= count; });
  }

  [[nodiscard]] bool runUntil(const std::function<bool()>& condition)
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!condition() && std::chrono::steady_clock::now() < end)
    {
      io_.restart();
      io_.run_one_for(std::chrono::milliseconds(100));
    }
    return condition();
  }

  void dropConnection() { connection_.close(); }

private:
  void accept()
  {
    acceptor_.async_accept(
      [this](const asio::error_code& error, asio::ip::tcp::socket socket)
      {
        if (!error)
        {
          connection_ = std::move(socket);
          ++accepted_;
          accept();
        }
      });
  }

private:
  asio::io_context& io_;
  asio::ip::tcp::acceptor acceptor_;
  asio::ip::tcp::socket connection_ {io_};
  std::size_t accepted_ = 0U;
};

std::shared_ptr<TcpBeamTracker> makeTracker(asio::io_context& io, const Configuration& config)
{
  return std::make_shared<TcpBeamTracker>(
    io, config, [](const BeamInfo& /*beam*/) {}, [](const kernel::ProcessInfo& /*process*/) {});
}

/// Runs the test on the thread of a component, which is where a tracker is started.
void runInComponent(const std::function<void(kernel::RunApi&)>& test)
{
  std::promise<void> done;
  kernel::TestComponent component;
  component.onRun(
    [&](kernel::RunApi& api)
    {
      EXPECT_NO_THROW(test(api));
      done.set_value();
      return api.execLoop(std::chrono::seconds(1), []() {});
    });

  const kernel::TestKernel kernel(&component);
  done.get_future().wait();
}

[[nodiscard]] bool sendsWithoutDelay(const asio::ip::tcp::socket& socket)
{
  asio::ip::tcp::no_delay option;
  socket.get_option(option);
  return option.value();
}

/// @test
/// The connection to the hub sends a small beam at once, and so does the one that replaces it.
TEST(TcpBeamTracker, EveryConnectionToTheHubSendsWithoutDelay)
{
  runInComponent(
    [](kernel::RunApi& api)
    {
      asio::io_context io;
      Hub hub(io);
      const auto tracker = makeTracker(io, hub.makeConfig());
      tracker->start(api);

      ASSERT_TRUE(hub.waitForConnections(1U));
      EXPECT_TRUE(sendsWithoutDelay(tracker->getSocket()));

      hub.dropConnection();
      ASSERT_TRUE(hub.waitForConnections(2U));
      EXPECT_TRUE(sendsWithoutDelay(tracker->getSocket()));
    });
}

#ifdef __linux__

constexpr auto* loopbackCard = "lo";

/// Takes the right to use raw sockets from this thread, so that it is like any user's and not like root's.
class OrdinaryUser
{
  SEN_NOCOPY_NOMOVE(OrdinaryUser)

public:
  OrdinaryUser()
  {
    ::syscall(SYS_capget, &header_, before_.data());  // NOLINT(hicpp-vararg)
    auto less = before_;
    less.front().effective &= ~(1U << static_cast<unsigned>(CAP_NET_RAW));
    ::syscall(SYS_capset, &header_, less.data());  // NOLINT(hicpp-vararg)
  }

  ~OrdinaryUser()
  {
    ::syscall(SYS_capset, &header_, before_.data());  // NOLINT(hicpp-vararg)
  }

private:
  __user_cap_header_struct header_ {_LINUX_CAPABILITY_VERSION_3, 0};
  std::array<__user_cap_data_struct, _LINUX_CAPABILITY_U32S_3> before_ {};
};

/// Before Linux 5.7 only root could bind a socket to a card.
[[nodiscard]] bool canNameACard()
{
  asio::io_context io;
  asio::ip::tcp::socket socket(io, asio::ip::tcp::v4());
  return ::setsockopt(socket.native_handle(),
                      SOL_SOCKET,       // NOLINT(misc-include-cleaner)
                      SO_BINDTODEVICE,  // NOLINT(misc-include-cleaner)
                      loopbackCard,
                      sizeof("lo")) == 0;
}

[[nodiscard]] std::string cardOf(asio::ip::tcp::socket& socket)
{
  std::array<char, IFNAMSIZ> name {};
  auto size = static_cast<socklen_t>(name.size());
  ::getsockopt(socket.native_handle(), SOL_SOCKET, SO_BINDTODEVICE, name.data(), &size);
  return name.data();
}

/// @test
/// With a network card in the configuration, every connection to the hub goes over that card.
TEST(TcpBeamTracker, EveryConnectionToTheHubUsesTheNamedCard)
{
  runInComponent(
    [](kernel::RunApi& api)
    {
      const OrdinaryUser ordinaryUser;
      if (!canNameACard())
      {
        GTEST_SKIP() << "this system lets only root bind a socket to a network card";
      }

      asio::io_context io;
      Hub hub(io);
      auto config = hub.makeConfig();
      config.networkDevice = loopbackCard;

      std::shared_ptr<TcpBeamTracker> tracker;
      ASSERT_NO_THROW(tracker = makeTracker(io, config));
      tracker->start(api);

      ASSERT_TRUE(hub.waitForConnections(1U));
      EXPECT_EQ(cardOf(tracker->getSocket()), loopbackCard);

      hub.dropConnection();
      ASSERT_TRUE(hub.waitForConnections(2U));
      EXPECT_EQ(cardOf(tracker->getSocket()), loopbackCard);
    });
}

/// @test
/// A tracker whose card is gone when it connects again says so once and goes on trying, and connects once the card is
/// back.
TEST(TcpBeamTracker, TriesAgainWhenTheCardIsGone)
{
  runInComponent(
    [](kernel::RunApi& api)
    {
      const LogLines log;
      asio::io_context io;
      Hub hub(io);
      const auto tracker = makeTracker(io, hub.makeConfig());
      tracker->start(api);
      ASSERT_TRUE(hub.waitForConnections(1U));

      TcpBeamTrackerTestAccess::setCard(*tracker, "noSuchCard");
      hub.dropConnection();
      ASSERT_NO_THROW(std::ignore = hub.runUntil([&]() { return !tracker->getSocket().is_open(); }));
      ASSERT_FALSE(tracker->getSocket().is_open());

      // only its next try is left to run
      io.restart();
      ASSERT_EQ(io.run_one_for(std::chrono::seconds(30)), 1U);
      ASSERT_FALSE(tracker->getSocket().is_open());
      EXPECT_EQ(log.count("could not prepare the connection to discovery hub"), 1U);

      TcpBeamTrackerTestAccess::setCard(*tracker, {});
      EXPECT_TRUE(hub.waitForConnections(2U));
    });
}

/// @test
/// Discovery through a hub starts with a network card in the configuration, for a user without special rights.
TEST(TcpBeamTracker, DiscoveryStartsWithANamedCard)
{
  const OrdinaryUser ordinaryUser;
  if (!canNameACard())
  {
    GTEST_SKIP() << "this system lets only root bind a socket to a network card";
  }

  asio::io_context io;
  const Hub hub(io);
  auto config = hub.makeConfig();
  config.networkDevice = loopbackCard;

  EXPECT_NO_THROW(std::ignore = DiscoverySystem::make(config, io));
}

#endif

}  // namespace
}  // namespace sen::components::ether
