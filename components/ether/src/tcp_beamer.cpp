// === tcp_beamer.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "tcp_beamer.h"

#include "util.h"

// component
#include "beamer.h"

// sen
#include "sen/core/base/duration.h"

// asio
#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/write.hpp>

// std
#include <array>
#include <cstdint>
#include <memory>
#include <system_error>
#include <vector>

namespace sen::components::ether
{

namespace
{

/// What one write to the hub sends.
struct BeamMessage
{
  std::array<uint8_t, beamHeaderSize> header;
  std::vector<uint8_t> beam;
};

}  // namespace

TcpBeamer::TcpBeamer(asio::io_context& io, asio::ip::tcp::socket& socket, ::sen::Duration beamPeriod)
  : BeamerBase(io, beamPeriod), socket_(socket)
{
}

TcpBeamer::~TcpBeamer() = default;

void TcpBeamer::setConnected(bool connected) { connected_ = connected; }

void TcpBeamer::sendBeam(const std::vector<uint8_t>& beam)
{
  if (connected_)
  {
    // Length first; see beamHeaderSize in util.h. The handler keeps a copy of both until the write
    // completes, because another thread may stop this beam while the hub is slow to read it.
    auto message = std::make_shared<BeamMessage>(BeamMessage {encodeBeamHeader(beam.size()), beam});
    const std::array<asio::const_buffer, 2U> framed {asio::buffer(message->header), asio::buffer(message->beam)};

    asio::async_write(socket_,
                      framed,
                      [message](std::error_code ec, auto /* unused */)
                      {
                        if (ec)
                        {
                          getLogger()->info("could not send discovery beam to hub: {} ({})", ec.message(), ec.value());
                        }
                      });
  }
}

}  // namespace sen::components::ether
