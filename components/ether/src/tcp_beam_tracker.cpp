// === tcp_beam_tracker.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "tcp_beam_tracker.h"

// component
#include "beam_tracker.h"
#include "beamer.h"
#include "util.h"

// sen
#include "sen/kernel/component_api.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/discovery.stl.h"

// asio
#include <asio/buffer.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/read.hpp>
#include <asio/socket_base.hpp>

// spdlog
#include <spdlog/common.h>

// std
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace sen::components::ether
{

//--------------------------------------------------------------------------------------------------------------
// Constants
//--------------------------------------------------------------------------------------------------------------

namespace
{

constexpr auto reconnectTimeout = std::chrono::milliseconds(2000);

}

//--------------------------------------------------------------------------------------------------------------
// TcpBeamTracker
//--------------------------------------------------------------------------------------------------------------

TcpBeamTracker::TcpBeamTracker(asio::io_context& io,
                               Configuration config,
                               FoundCallback&& onFound,
                               LostCallback&& onLost)
  : BeamTrackerBase(io,
                    std::move(onFound),
                    std::move(onLost),
                    std::get<TcpDiscovery>(config.discovery).beamExpirationTime)
  , io_(io)
  , config_(std::move(config))
  , socket_(io_)
  , timer_(io)
{
  asio::ip::tcp::resolver resolver(io);
  openSocket();

  const auto& tcpDiscoveryConfig = std::get<TcpDiscovery>(config_.discovery);

  bool found = false;
  const auto results =
    resolver.resolve(tcpDiscoveryConfig.hubAddress.host, std::to_string(tcpDiscoveryConfig.hubAddress.port));

  for (const auto& entry: results)
  {
    if (auto endpoint = entry.endpoint(); endpoint.address().is_v4())
    {
      endpoint_ = std::move(endpoint);
      found = true;
      break;
    }
  }

  if (!found)
  {
    std::string err;
    err.append("did not find any valid IPv4 endpoint for ");
    err.append(tcpDiscoveryConfig.hubAddress.host);
    err.append(":");
    err.append(std::to_string(tcpDiscoveryConfig.hubAddress.port));
    throw std::runtime_error(err);
  }

  buffer_.resize(BeamerBase::maxBeamSize);
}

TcpBeamTracker::~TcpBeamTracker()
{
  try
  {
    asio::error_code ec;

    // Currently, we don't handle the returned asio::error_code
    socket_.shutdown(asio::socket_base::shutdown_both, ec);  // NOLINT(bugprone-unused-return-value)
    socket_.close(ec);                                       // NOLINT(bugprone-unused-return-value)
  }
  catch (...)
  {
    // swallow error
  }
}

void TcpBeamTracker::onConnected(std::function<void()>&& func) { onConnected_ = std::move(func); }

void TcpBeamTracker::onDisconnected(std::function<void()>&& func) { onDisconnected_ = std::move(func); }

void TcpBeamTracker::start(kernel::RunApi& api)
{
  if (api.stopRequested())
  {
    return;
  }

  api_ = &api;
  connect();
}

asio::ip::tcp::socket& TcpBeamTracker::getSocket() { return socket_; }

void TcpBeamTracker::connect()
{
  auto callback = [us = shared_from_this()](const auto& err)
  {
    if (err)
    {
      getLogger()->info("could not connect to discovery hub {}:{} : {} ({})",
                        us->endpoint_.address().to_string(),
                        us->endpoint_.port(),
                        err.message(),
                        err.value());

      // A socket whose connect failed cannot be connected again: the next attempt returns
      // ECONNABORTED on linux and EINVAL on macos, whatever the peer is doing by then. Closing it
      // here is what makes the retry below a retry -- connect() opens a fresh one.
      asio::error_code closeError;
      us->socket_.close(closeError);  // NOLINT(bugprone-unused-return-value)

      us->connectLater();
    }
    else
    {
      getLogger()->info("connected to discovery hub {}:{}", us->endpoint_.address().to_string(), us->endpoint_.port());

      if (us->onConnected_)
      {
        us->onConnected_();
      }

      us->receive();
    }
  };

  if (!socket_.is_open())
  {
    try
    {
      openSocket();
      isFailing_ = false;
    }
    catch (const std::exception& error)
    {
      // An exception would leave asio's run loop through a handler. It is said once until a connection is prepared
      // again.
      getLogger()->log(std::exchange(isFailing_, true) ? spdlog::level::debug : spdlog::level::warn,
                       "could not prepare the connection to discovery hub {}:{} : {}",
                       endpoint_.address().to_string(),
                       endpoint_.port(),
                       error.what());

      asio::error_code closeError;
      socket_.close(closeError);  // NOLINT(bugprone-unused-return-value)

      connectLater();
      return;
    }
  }

  getLogger()->info("will start connection to discovery hub {}:{}", endpoint_.address().to_string(), endpoint_.port());
  socket_.async_connect(endpoint_, std::move(callback));
}

void TcpBeamTracker::connectLater()
{
  timer_.cancel();
  timer_.expires_after(reconnectTimeout);
  timer_.async_wait(
    [us = shared_from_this()](std::error_code ec)
    {
      if (!ec)
      {
        us->connect();
      }
    });
}

void TcpBeamTracker::openSocket()
{
  socket_.open(asio::ip::tcp::v4());
  configureTcpSocket(socket_, config_);
}

void TcpBeamTracker::receive()
{
  auto receive = [us = shared_from_this()](std::error_code ec, std::size_t /*length*/)
  {
    if (ec)
    {
      us->handleLostConnection(ec.message() + " (" + std::to_string(ec.value()) + ")");
    }
    else
    {
      const auto beamLength = decodeBeamHeader(us->header_);
      if (beamLength == 0U || beamLength > BeamerBase::maxBeamSize)
      {
        // Zero, or larger than a beam can be, means the stream is out of step. Reading on would
        // take the rest of it as payload.
        us->handleLostConnection("it announced a beam of " + std::to_string(beamLength) + " bytes");
        return;
      }

      us->receiveBeam(beamLength);
    }
  };

  // Header first, then exactly the beam it announces. See beamHeaderSize in util.h.
  asio::async_read(socket_, asio::buffer(header_), std::move(receive));
}

void TcpBeamTracker::handleLostConnection(const std::string& reason)
{
  asio::error_code closeError;
  socket_.close(closeError);  // NOLINT(bugprone-unused-return-value)
  getLogger()->info(
    "lost connection to discovery hub {}:{} : {}", endpoint_.address().to_string(), endpoint_.port(), reason);

  if (onDisconnected_)
  {
    try
    {
      onDisconnected_();
    }
    catch (const std::exception& error)
    {
      getLogger()->error("discovery hub disconnect callback failed: {}", error.what());
      throw;
    }
    catch (...)
    {
      getLogger()->error("discovery hub disconnect callback failed");
      throw;
    }
  }

  connect();
}

void TcpBeamTracker::receiveBeam(std::size_t length)
{
  auto onBeam = [us = shared_from_this(), length](std::error_code ec, std::size_t /*received*/)
  {
    if (ec)
    {
      us->handleLostConnection("reading a beam: " + ec.message() + " (" + std::to_string(ec.value()) + ")");
      return;
    }

    try
    {
      const std::vector<uint8_t> beamData(us->buffer_.begin(),
                                          us->buffer_.begin() + static_cast<std::ptrdiff_t>(length));
      us->beamReceived(*us->api_, readFromBuffer<SessionPresenceBeam>(beamData), std::nullopt);
    }
    catch (const std::exception& error)
    {
      // Logged and swallowed: one unreadable beam is not a reason to take the component down, and
      // throwing here leaves asio's run loop through a handler.
      getLogger()->error("could not process discovery beam from hub: {}", error.what());
    }
    catch (...)
    {
      getLogger()->error("could not process discovery beam from hub");
    }

    us->receive();
  };

  asio::async_read(socket_, asio::buffer(buffer_.data(), length), std::move(onBeam));
}

}  // namespace sen::components::ether
