// === process_handler.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "process_handler.h"

// component
#include "ether_transport.h"
#include "port_binding.h"
#include "send_task.h"
#include "shared_buffer_sequence.h"
#include "util.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/memory_block.h"
#include "sen/core/base/span.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"

// generated code
#include "stl/runtime.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// asio
#include <asio/buffer.hpp>
#include <asio/error.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/address_v4.hpp>
#include <asio/ip/basic_endpoint.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/ip/udp.hpp>
#include <asio/post.hpp>
#include <asio/read.hpp>  // NOLINT(unused-includes): used by async_read
#include <asio/socket_base.hpp>
#include <asio/system_error.hpp>
#include <asio/write.hpp>

// std
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace sen::components::ether
{
namespace
{
//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

enum class MessageCategory : uint8_t
{
  busMessage = 0U,
  controlMessage = 1U,
};
}  // namespace

//--------------------------------------------------------------------------------------------------------------
// ProcessHandler
//--------------------------------------------------------------------------------------------------------------

ProcessHandler::ProcessHandler(EtherTransport* transport,
                               kernel::TransportListener* transportListener,
                               asio::ip::tcp::socket socket,
                               asio::io_context& io,
                               sen::kernel::Tracer& tracer)
  : transport_(transport)
  , transportListener_(transportListener)
  , transportListenerBufferManager_(&transportListener->getBufferManager())
  , tcpSocket_(std::move(socket))
  , udpSocket_(io)
  , io_(io)
  , busHeaderPool_(BusHeaderPool::make())
  , controlHeaderPool_(ControlHeaderPool::make())
  , confirmedHeaderPool_(ConfirmedHeaderPool::make())
  , logger_(getLogger())
  , tcpOutQueue_(transport->getConfig().processTcpOutQueue)
  , udpOutQueue_(transport->getConfig().processUdpOutQueue)
  , tracer_(tracer)
{
  configureTcpSocket(tcpSocket_, transport->getConfig());
}

ProcessHandler::ProcessHandler(EtherTransport* transport,
                               kernel::TransportListener* transportListener,
                               asio::io_context& io,
                               sen::kernel::Tracer& tracer)
  : transport_(transport)
  , transportListener_(transportListener)
  , transportListenerBufferManager_(&transportListener->getBufferManager())
  , tcpSocket_(io)
  , udpSocket_(io)
  , io_(io)
  , busHeaderPool_(BusHeaderPool::make())
  , controlHeaderPool_(ControlHeaderPool::make())
  , confirmedHeaderPool_(ConfirmedHeaderPool::make())
  , logger_(getLogger())
  , tcpOutQueue_(transport->getConfig().processTcpOutQueue)
  , udpOutQueue_(transport->getConfig().processUdpOutQueue)
  , tracer_(tracer)
{
}

void ProcessHandler::startHandlingIncomingConnection()
{
  onConnected();  // we have just been connected
}

void ProcessHandler::startConnection(const kernel::ProcessInfo& process, std::vector<asio::ip::tcp::endpoint> endpoints)
{
  wanted_ = process;
  if (!tcpSocket_.is_open())
  {
    try
    {
      prepareTcpSourceSocket();
    }
    catch (const std::exception& error)
    {
      logger_->error("could not prepare TCP source socket: {}", error.what());
      // we may be on the discovery thread, and the transport may hold its lock
      asio::post(io_, [us = shared_from_this()]() { us->onDisconnected(asio::error::operation_aborted); });
      return;
    }
  }

  const auto endpoint = endpoints.front();
  endpoints.erase(endpoints.begin());
  untriedEndpoints_ = std::move(endpoints);

  auto callback = [us = shared_from_this()](const auto& err)
  {
    if (err)
    {
      if (us->untriedEndpoints_.empty())
      {
        us->logger_->error("could not connect to any of the available endpoints: {}", err.message());
        us->onDisconnected(err);
      }
      else
      {
        us->closeTcpSocket();
        us->startConnection(kernel::ProcessInfo {*us->wanted_}, std::move(us->untriedEndpoints_));
      }
    }
    else
    {
      us->onConnected();
    }
  };

  getLogger()->debug("Will start connection to {} at port {}", endpoint.address().to_string(), endpoint.port());
  tcpSocket_.async_connect(endpoint, std::move(callback));
}

void ProcessHandler::tryNextEndpoint(const std::string& reason)
{
  const auto keepAlive = shared_from_this();
  onDisconnected(asio::error::operation_aborted);
  if (untriedEndpoints_.empty())
  {
    logger_->error("could not connect to any of the available endpoints: {}", reason);
    return;
  }
  transport_->connectTo(*wanted_, std::move(untriedEndpoints_));
}

void ProcessHandler::onFailed(const asio::error_code& err)
{
  // both the reading and the writing fail, and only the first of them finds the socket open. When this side has ended
  // the connection, nobody is looked for any more
  if (wanted_ && tcpSocket_.is_open() && err != asio::error::operation_aborted)
  {
    tryNextEndpoint(err.message());
    return;
  }
  onDisconnected(err);
}

ProcessHandler::~ProcessHandler()
{
  unregisterRuntimePorts();
  logger_->debug("process handler: deleted");
}

void ProcessHandler::stop() noexcept
{
  try
  {
    logger_->debug("process handler: shutting down sockets");
    shutdownSockets();
    logger_->debug("process handler: shutting down sockets -> done");
  }
  catch (const std::exception& err)
  {
    logger_->warn("process handler: error shutting down sockets: {}", err.what());
  }
  catch (...)
  {
    logger_->warn("process handler: unknown error shutting down sockets");
  }
}

//--------------------------------------------------------------------------------------------------------------
// Interface towards transport
//--------------------------------------------------------------------------------------------------------------

void ProcessHandler::lostBeam(const kernel::ProcessInfo& info)
{
  // on the network thread, which owns the sockets and the peer's info
  asio::post(io_,
             [us = shared_from_this(), info]()
             {
               if (us->info_ == info)
               {
                 us->onDisconnected({});
               }
             });
}

void ProcessHandler::shutdownSockets()
{
  asio::error_code ec;
  std::ignore = udpSocket_.cancel(ec);
  std::ignore = tcpSocket_.cancel(ec);

  std::ignore = udpSocket_.shutdown(asio::socket_base::shutdown_both, ec);
  std::ignore = tcpSocket_.shutdown(asio::socket_base::shutdown_both, ec);

  closeTcpSocket();
  std::ignore = udpSocket_.close(ec);
  unregisterRuntimePorts();
}

void ProcessHandler::localParticipantJoinedBus(ObjectOwnerId participantId,
                                               kernel::BusId busId,
                                               std::string_view busName)
{
  BusJoined msg {};
  msg.participantId = participantId.get();
  msg.busId = busId.get();
  msg.busName = busName;

  tcpSendControlMessage(std::move(msg));
}

void ProcessHandler::localParticipantLeftBus(ObjectOwnerId participantId, kernel::BusId busId, std::string_view busName)
{
  BusLeft msg {};
  msg.participantId = participantId.get();
  msg.busId = busId.get();
  msg.busName = busName;

  tcpSendControlMessage(std::move(msg));
}

//--------------------------------------------------------------------------------------------------------------
// ControlMessage reception
//--------------------------------------------------------------------------------------------------------------

void ProcessHandler::operator()(Hello&& msg)
{
  // two computers can have the same address, that of a container bridge for one, and then another program answers there
  if (wanted_ && (msg.info.hostId != wanted_->hostId || msg.info.processId != wanted_->processId))
  {
    getLogger()->info("{} on {} has answered in place of {} on {}, so the next address is tried",
                      msg.info.appName,
                      msg.info.hostName,
                      wanted_->appName,
                      wanted_->hostName);
    tryNextEndpoint("another program has answered");
    return;
  }

  // check if the other was mistakenly connecting to another session
  if (msg.info.sessionId != transport_->getOwnInfo().sessionId)
  {
    onDisconnected(asio::error::operation_aborted);
    return;
  }
  transport_->processIntroduced(msg.info);

  // The kernel protocol is not retro-compatible, so any difference ends the connection. Both
  // sides run this check, which is what makes an older peer report the mismatch as well.
  if (msg.version.kernel != kernel::getKernelProtocolVersion())
  {
    getLogger()->error(
      "Other Sen instance (host: {}, app: {}, pid: {}) is using version {} of the kernel protocol. We are using "
      "version {}, which is not retro-compatible. Aborting communication.",
      msg.info.hostName,
      msg.info.appName,
      msg.info.processId,
      msg.version.kernel,
      kernel::getKernelProtocolVersion());

    onDisconnected(asio::error::operation_aborted);
    return;
  }

  // the ether protocol 2 is not retro-compatible
  if (msg.version.ether < 2)
  {
    getLogger()->warn(
      "Other Sen instance (host: {}, app: {}, pid: {}) is using ether protocol version {}. We are "
      "using version {}, which is not retro-compatible. Aborting communication.",
      msg.info.hostName,
      msg.info.appName,
      msg.info.processId,
      msg.version.ether,
      etherProtocolVersion);

    onDisconnected(asio::error::operation_aborted);
    return;
  }

  // handle differences in ether protocol version
  if (msg.version.ether != etherProtocolVersion)
  {
    getLogger()->warn(
      "Other Sen instance (host: {}, app: {}, pid: {}) is using ether protocol version {}. We are "
      "using version {}. Will try to adapt.",
      msg.info.hostName,
      msg.info.appName,
      msg.info.processId,
      msg.version.ether,
      etherProtocolVersion);
  }

  info_ = std::move(msg.info);
  wanted_.reset();

  // configure tracing
  tcpOutQueue_.configureTracing(info_.hostName + "." + info_.appName + ".tcp.out", &tracer_);
  udpOutQueue_.configureTracing(info_.hostName + "." + info_.appName + ".udp.out", &tracer_);

  // store the udp endpoint for non-reliable comms
  asio::error_code error;
  const auto peer = tcpSocket_.remote_endpoint(error);
  if (error)  // it left right after its hello
  {
    onDisconnected(error);
    return;
  }
  udpEndpoint_.address(peer.address());
  udpEndpoint_.port(msg.udpPort);

  logger_->debug("{} → hello → {}", getInfo().appName, transport_->getOwnInfo().appName);

  tcpSendControlMessage(Ready {});
}

void ProcessHandler::operator()(Ready&& msg)
{
  std::ignore = msg;

  // notify the session we are ready, get the ptr
  logger_->debug("{} → ready → {}", getInfo().appName, transport_->getOwnInfo().appName);

  procId_ = transport_->processReady(this);
}

void ProcessHandler::operator()(BusJoined&& msg)
{
  kernel::ParticipantAddr addr;
  addr.proc = procId_;
  addr.id = msg.participantId;

  logger_->debug("{} → participant {} joined bus {} → {}",
                 getInfo().appName,
                 msg.participantId,
                 msg.busName,
                 transport_->getOwnInfo().appName);

  transportListener_->remoteParticipantJoinedBus(addr, info_, kernel::BusId(msg.busId), msg.busName);
}

void ProcessHandler::operator()(BusLeft&& msg)
{
  kernel::ParticipantAddr addr;
  addr.proc = procId_;
  addr.id = msg.participantId;

  logger_->debug("{} → participant {} left bus {} → {}",
                 getInfo().appName,
                 msg.participantId,
                 msg.busName,
                 transport_->getOwnInfo().appName);

  transportListener_->remoteParticipantLeftBus(addr, kernel::BusId(msg.busId), msg.busName);
}

void ProcessHandler::busMessageReceived(Span<const uint8_t> receivedData,
                                        kernel::TransportListener::ByteBufferHandle buffer,
                                        bool ensureNotDropped)
{
  InputStream in(receivedData);

  uint32_t to = 0;
  uint32_t bus = 0;

  in.readUInt32(to);
  in.readUInt32(bus);

  const auto payloadSize = receivedData.size() - busHeaderSize;

  auto span = makeConstSpan(in.advance(payloadSize), payloadSize);
  transportListener_->remoteMessageReceived(to, bus, span, std::move(buffer), ensureNotDropped);
}

//--------------------------------------------------------------------------------------------------------------
// Connection management
//--------------------------------------------------------------------------------------------------------------

void ProcessHandler::prepareTcpSourceSocket()
{
  tcpSocket_.open(asio::ip::tcp::v4());
  configureTcpSocket(tcpSocket_, transport_->getConfig());

  // One socket per peer, so a pinned source port is bound once per peer. TCP demultiplexes on the
  // whole four-tuple, so several connections may share a local port as long as the remote ends
  // differ, which is the case here; without this the second peer fails to bind and is dropped.
  asio::error_code reuseError;
  std::ignore = tcpSocket_.set_option(asio::ip::tcp::socket::reuse_address(true), reuseError);
  if (reuseError)
  {
    logger_->warn("could not set reuse_address on the TCP source socket: {}", reuseError.message());
  }

  bindConfiguredPort(transport_->getConfig(),
                     transport_->getPortExclusions(),
                     PortKind::tcpSource,
                     [this](uint16_t port)
                     {
                       asio::error_code error;
                       std::ignore = tcpSocket_.bind(asio::ip::tcp::endpoint(asio::ip::tcp::v4(), port), error);
                       return error;
                     });
  const auto port = tcpSocket_.local_endpoint().port();
  std::scoped_lock lock(runtimePortsMutex_);
  tcpSourcePortId_ = transport_->addRuntimePort(PortKind::tcpSource, port);
}

void ProcessHandler::closeTcpSocket()
{
  asio::error_code error;
  std::ignore = tcpSocket_.close(error);
  std::scoped_lock lock(runtimePortsMutex_);
  transport_->removeRuntimePort(tcpSourcePortId_);
}

void ProcessHandler::onConnected()
{
  logger_->debug("ProcessHandler: onConnected()");

  uint16_t udpPort = 0;
  try
  {
    udpSocket_.open(asio::ip::udp::v4());
    askForSocketRoom(udpSocket_, logger_.get());
    ignoreRefusedDatagrams(udpSocket_);
    bindConfiguredPort(transport_->getConfig(),
                       transport_->getPortExclusions(),
                       PortKind::udpUnicast,
                       [this](uint16_t port)
                       {
                         asio::error_code error;
                         std::ignore =
                           udpSocket_.bind(asio::ip::udp::endpoint(asio::ip::address_v4::any(), port), error);
                         return error;
                       });
    udpPort = udpSocket_.local_endpoint().port();
    std::scoped_lock lock(runtimePortsMutex_);
    udpUnicastPortId_ = transport_->addRuntimePort(PortKind::udpUnicast, udpPort);
  }
  catch (const std::exception& error)
  {
    logger_->error("could not prepare UDP unicast socket: {}", error.what());
    // the transport may hold its lock
    asio::post(io_, [us = shared_from_this()]() { us->onDisconnected(asio::error::operation_aborted); });
    return;
  }

  Hello hello {};
  hello.info = transport_->getOwnInfo();
  hello.udpPort = udpPort;
  hello.version.kernel = kernel::getKernelProtocolVersion();
  hello.version.ether = etherProtocolVersion;

  tcpSendControlMessage(std::move(hello));
  readTcpHeader();

  // start receiving udp messages
  readUdpMessage();
}

void ProcessHandler::onDisconnected(const asio::error_code& err)
{
  if (disconnected_.exchange(true))
  {
    return;  // already reported
  }

  logger_->debug("ProcessHandler: onDisconnected() {}", err.message());

  std::ignore = err;
  shutdownSockets();
  transport_->processDisconnected(this);  // this will delete us
}

void ProcessHandler::unregisterRuntimePorts()
{
  std::scoped_lock lock(runtimePortsMutex_);
  transport_->removeRuntimePort(tcpSourcePortId_);
  transport_->removeRuntimePort(udpUnicastPortId_);
}

//--------------------------------------------------------------------------------------------------------------
// Emission
//--------------------------------------------------------------------------------------------------------------

void ProcessHandler::sendBusMessageUnicast(const kernel::ParticipantAddr& to, kernel::BusId busId, MemBlockPtr data)
{
  if (const auto dataSpan = data->getConstSpan(); dataSpan.size() > kernel::maxBestEffortMessageSize)
  {
    throwRuntimeError("ProcessHandler: cannot fit data into a best-effort bus message");
  }

  udpOutQueue_.push(SharedBufferSequence(makeBestEffortBusMessageHeader(to, busId), std::move(data)));

  udpSendTask_.post(io_, [us = shared_from_this()]() { us->maybeSendUdp(); });
}

void ProcessHandler::sendBusMessageUnicast(const kernel::ParticipantAddr& to,
                                           kernel::BusId busId,
                                           MemBlockPtr data1,
                                           MemBlockPtr data2)
{
  const auto data1Span = data1->getConstSpan();
  const auto data2Span = data2->getConstSpan();

  if (data1Span.size() + data2Span.size() > kernel::maxBestEffortMessageSize)
  {
    throwRuntimeError("ProcessHandler: cannot fit data into a best-effort bus message");
  }

  udpOutQueue_.push(
    SharedBufferSequence(makeBestEffortBusMessageHeader(to, busId), std::move(data1), std::move(data2)));

  udpSendTask_.post(io_, [us = shared_from_this()]() { us->maybeSendUdp(); });
}

void ProcessHandler::sendBusMessageConfirmed(const kernel::ParticipantAddr& to, kernel::BusId busId, MemBlockPtr data)
{
  auto span = data->getConstSpan();
  auto hdr = makeConfirmedBusMessageHeader(to, busId, static_cast<uint32_t>(span.size()));

  tcpOutQueue_.push(SharedBufferSequence(std::move(hdr), std::move(data)));

  tcpSendTask_.post(io_, [us = shared_from_this()]() { us->maybeSendTcp(); });
}

void ProcessHandler::sendBusMessageConfirmed(const kernel::ParticipantAddr& to,
                                             kernel::BusId busId,
                                             MemBlockPtr data1,
                                             MemBlockPtr data2)
{
  auto span1 = data1->getConstSpan();
  auto span2 = data2->getConstSpan();
  auto hdr = makeConfirmedBusMessageHeader(to, busId, static_cast<uint32_t>(span1.size() + span2.size()));

  tcpOutQueue_.push(SharedBufferSequence(std::move(hdr), std::move(data1), std::move(data2)));
  tcpSendTask_.post(io_, [us = shared_from_this()]() { us->maybeSendTcp(); });
}

template <typename T>
void ProcessHandler::tcpSendControlMessage(T&& message)
{
  ControlMessage ctrl(std::forward<T>(message));

  const auto ctrlSize = SerializationTraits<ControlMessage>::serializedSize(ctrl);

  auto data = std::make_shared<ResizableHeapBlock>();
  {
    data->resize(ctrlSize);
    BufferWriter writer(*data);
    OutputStream out(writer);
    SerializationTraits<ControlMessage>::write(out, ctrl);
  }

  auto hdr = makeControlMessageHeader(ctrlSize);

  tcpOutQueue_.push(SharedBufferSequence(std::move(hdr), std::move(data)));
  tcpSendTask_.post(io_, [us = shared_from_this()]() { us->maybeSendTcp(); });
}

void ProcessHandler::maybeSendUdp()
{
  auto count = udpOutQueue_.dequeueBulk(udpBulkBuffer_.begin(), udpBulkBuffer_.size());
  if (count != 0U)
  {
    for (std::size_t i = 0; i < count; ++i)
    {
      auto& bufferSeq = udpBulkBuffer_[i];  // NOLINT(cppcoreguidelines-pro-bounds-constant-array-index)
      for (const auto& block: bufferSeq)
      {
        transport_->getCounters().udpSentBytes.fetch_add(block.size());
      }

      try
      {
        udpSocket_.send_to(bufferSeq, udpEndpoint_);
      }
      catch (const asio::system_error& err)
      {
        logger_->trace("error sending udp packet to {} in {}: {}", info_.appName, info_.hostName, err.what());
      }
    }

    udpSendTask_.post(io_, [us = shared_from_this()]() { us->maybeSendUdp(); });
  }
}

void ProcessHandler::maybeSendTcp()
{
  // wait if there's an ongoing tcp transfer.
  // once finished, the transfer will call this function anyway.
  if (sendingTcp_)
  {
    return;
  }

  if (!tcpSocket_.is_open())
  {
    return;
  }

  auto count = tcpOutQueue_.dequeueBulk(tcpBulkBuffer_.begin(), tcpBulkBuffer_.size());

  if (count == 0U)
  {
    return;
  }

  // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-pointer-arithmetic)
  sendTcp(tcpBulkBuffer_.begin(), tcpBulkBuffer_.begin() + count);
}

void ProcessHandler::sendTcp(TcpBufferItr begin, TcpBufferItr end)
{
  sendingTcp_ = true;

  if (begin == end)
  {
    sendingTcp_ = false;
    maybeSendTcp();
    return;
  }

  try
  {
    asio::async_write(tcpSocket_,
                      *begin,
                      [us = shared_from_this(), begin, end](std::error_code ec, std::size_t length) mutable
                      {
                        if (!ec)
                        {
                          us->transport_->getCounters().tcpSentBytes.fetch_add(length);
                          us->sendTcp(std::next(begin), end);
                        }
                        else
                        {
                          us->onFailed(ec);
                        }
                      });
  }
  catch (const asio::system_error& err)
  {
    onFailed(err.code());
  }
}

//--------------------------------------------------------------------------------------------------------------
// Async I/O
//--------------------------------------------------------------------------------------------------------------

void ProcessHandler::readTcpHeader()
{
  auto cb = [us = shared_from_this()](const auto& err, auto bytesReceived) mutable
  {
    // a read that had already succeeded still comes here after the peer was reported lost
    if (err || us->disconnected_)
    {
      us->onFailed(err);
      return;
    }

    uint8_t category = 0;
    uint32_t size = 0;

    InputStream in(us->tcpHeaderBuffer_);
    in.readUInt8(category);
    in.readUInt32(size);

    std::ignore = bytesReceived;
    us->transport_->getCounters().tcpReceivedBytes.fetch_add(5);

    us->readTcpPayload(category, size);
  };

  asio::async_read(tcpSocket_, asio::buffer(tcpHeaderBuffer_.data(), tcpHeaderBuffer_.size()), std::move(cb));
}

void ProcessHandler::readTcpPayload(uint8_t category, uint32_t payloadSize)
{
  auto buffer = transportListenerBufferManager_->getBuffer(payloadSize);
  auto rawBufferData = buffer->data();
  auto rawBufferSize = buffer->size();

  auto cb = [us = shared_from_this(), category, buffer = std::move(buffer)](const auto& err, auto bytesReceived) mutable
  {
    std::ignore = bytesReceived;

    // a read that had already succeeded still comes here after the peer was reported lost
    if (err || us->disconnected_)
    {
      us->onFailed(err);
      return;
    }

    us->transport_->getCounters().tcpReceivedBytes.fetch_add(buffer->size());

    if (category == static_cast<uint8_t>(MessageCategory::controlMessage))
    {
      std::visit(*us, readFromBuffer<ControlMessage>(*buffer));
    }
    else
    {
      Span<const uint8_t> span(*buffer);
      us->busMessageReceived(span, std::move(buffer), /*ensureNotDropped=*/true);
    }

    us->readTcpHeader();
  };

  asio::async_read(tcpSocket_, asio::buffer(rawBufferData, rawBufferSize), std::move(cb));
}

void ProcessHandler::takeUdpDatagram(kernel::TransportListener::ByteBufferHandle buffer, std::size_t bytesReceived)
{
  if (bytesReceived != 0)
  {
    transport_->getCounters().udpReceivedBytes.fetch_add(bytesReceived);

    auto span = makeConstSpan(buffer->data(), bytesReceived);
    busMessageReceived(span, std::move(buffer), /*ensureNotDropped=*/false);
  }
}

void ProcessHandler::readUdpMessage()
{
  auto buffer = transportListenerBufferManager_->getBuffer(kernel::maxBestEffortMessageSize);
  auto rawBufferData = buffer->data();
  auto rawBufferSize = buffer->size();

  auto cb = [us = shared_from_this(), buffer = std::move(buffer)](const auto& err, auto bytesReceived) mutable
  {
    if (us->disconnected_)
    {
      return;
    }

    if (err)
    {
      if (err != asio::error::operation_aborted)
      {
        us->logger_->error("transport error on UDP read: {}", err.message());
      }
      return;
    }

    us->takeUdpDatagram(std::move(buffer), bytesReceived);
    readWaitingDatagrams(us->udpSocket_,
                         *us->transportListenerBufferManager_,
                         *us->logger_,
                         [&us](auto waiting, std::size_t size) { us->takeUdpDatagram(std::move(waiting), size); });
    us->readUdpMessage();
  };

  udpSocket_.async_receive(asio::buffer(rawBufferData, rawBufferSize), 0, std::move(cb));
}

MemBlockPtr ProcessHandler::makeBestEffortBusMessageHeader(const kernel::ParticipantAddr& to, kernel::BusId busId) const
{
  auto block = busHeaderPool_->getBlockPtr();

  ResizableBufferWriter writer(*block);
  OutputStream out(writer);

  out.writeUInt32(to.id.get());  // to
  out.writeUInt32(busId.get());  // bus

  return block;
}

MemBlockPtr ProcessHandler::makeConfirmedBusMessageHeader(const kernel::ParticipantAddr& to,
                                                          kernel::BusId busId,
                                                          uint32_t payloadSize) const
{
  auto block = confirmedHeaderPool_->getBlockPtr();
  ResizableBufferWriter writer(*block);
  OutputStream out(writer);

  out.writeUInt8(static_cast<uint8_t>(MessageCategory::busMessage));  // category
  out.writeUInt32(busHeaderSize + payloadSize);                       // size
  out.writeUInt32(to.id.get());                                       // to
  out.writeUInt32(busId.get());                                       // bus

  return block;
}

MemBlockPtr ProcessHandler::makeControlMessageHeader(uint32_t payloadSize) const
{
  auto block = controlHeaderPool_->getBlockPtr();
  ResizableBufferWriter writer(*block);
  OutputStream out(writer);

  out.writeUInt8(static_cast<uint8_t>(MessageCategory::controlMessage));  // category
  out.writeUInt32(payloadSize);                                           // size
  return block;
}

}  // namespace sen::components::ether
