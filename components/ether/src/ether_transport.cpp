// === ether_transport.cpp =============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "ether_transport.h"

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
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/hash32.h"
#include "sen/core/obj/object_provider.h"
#include "sen/kernel/tracer.h"
#include "sen/kernel/transport.h"
#include "sen/kernel/util.h"

// generated code
#include "stl/configuration.stl.h"
#include "stl/discovery.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// asio
#include <asio/error.hpp>
#include <asio/error_code.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/basic_endpoint.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace sen::components::ether
{

//--------------------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------------------

namespace
{

void populateLocalEndpoints(EnpointList& endpoints, uint16_t port, const Configuration& config)
{
  const auto interfaces = getLocalInterfaces(config);
  for (const auto& elem: interfaces)
  {
    if (endpoints.full())
    {
      return;
    }
    endpoints.push_back({elem.address.to_v4().to_uint(), port});
  }
}

[[nodiscard]] std::string listAddresses(const EnpointList& endpoints)
{
  std::string result;
  for (const auto& elem: endpoints)
  {
    result.append(result.empty() ? "" : ", ").append(getAsioTcpEndpoint(elem).address().to_string());
  }
  return result;
}

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// Acceptor
//--------------------------------------------------------------------------------------------------------------

class Acceptor final: public std::enable_shared_from_this<Acceptor>
{
  SEN_NOCOPY_NOMOVE(Acceptor)

public:
  Acceptor(EtherTransport* transport, asio::io_context& io): acceptor_(io), transport_(transport)
  {
    asio::ip::tcp::endpoint endpoint(asio::ip::tcp::v4(), 0);
    acceptor_.open(endpoint.protocol());
    acceptor_.set_option(asio::ip::tcp::acceptor::reuse_address(true));
    bindConfiguredPort(transport_->config_,
                       transport_->exclusions_.ports,
                       PortKind::tcpAcceptor,
                       [this](uint16_t port)
                       {
                         asio::error_code error;
                         std::ignore = acceptor_.bind(asio::ip::tcp::endpoint(asio::ip::tcp::v4(), port), error);
                         return error;
                       });

    getLogger()->debug("EtherTransport: accepting connections on {}", acceptor_.local_endpoint().port());
    acceptor_.listen();
  }

  ~Acceptor() { stop(); }

public:
  [[nodiscard]] asio::ip::tcp::endpoint getEndpoint() const { return acceptor_.local_endpoint(); }

  void start() { doAccept(); }

  void stop() noexcept
  {
    stopped_ = true;
    asio::error_code error;
    std::ignore = acceptor_.cancel(error);
    std::ignore = acceptor_.close(error);
  }

private:
  void doAccept()
  {
    if (stopped_)
    {
      return;
    }

    acceptor_.async_accept(
      [self = shared_from_this()](std::error_code ec, asio::ip::tcp::socket socket)
      {
        if (!ec)
        {
          self->transport_->processConnected(std::move(socket));
        }
        else if (!self->stopped_)
        {
          getLogger()->debug("EtherTransport: error accepting connection: {}", ec.message());
        }
        self->doAccept();
      });
  }

private:
  asio::ip::tcp::acceptor acceptor_;
  EtherTransport* transport_;
  std::atomic<bool> stopped_ = false;
};

//--------------------------------------------------------------------------------------------------------------
// EtherTransport
//--------------------------------------------------------------------------------------------------------------

EtherTransport::EtherTransport(const Configuration& config,
                               std::string_view sessionName,
                               std::string_view appName,
                               std::shared_ptr<DiscoverySystem> discovery,
                               std::unique_ptr<sen::kernel::Tracer> tracer,
                               const NetworkExclusions& exclusions,
                               std::shared_ptr<RuntimeNetworkFootprintState> runtimeFootprintState,
                               std::chrono::steady_clock::duration connectionPatience)
  : kernel::Transport(sessionName)
  , config_(config)
  , sessionId_(crc32(sessionName))
  , ownInfo_(sen::kernel::getOwnProcessInfo(sessionName))
  , discovery_(std::move(discovery))
  , runtimeFootprintState_(std::move(runtimeFootprintState))
  , connectionPatience_(connectionPatience)
  , logger_(getLogger())
  , tracer_(std::move(tracer))
  , exclusions_(exclusions)
{
  ownInfo_.appName = appName;
  runtimeFootprintTransportId_ = runtimeFootprintState_->addTransport(ownInfo_.sessionName, sessionId_);
}

EtherTransport::~EtherTransport()
{
  stop();
  runtimeFootprintState_->removeTransport(runtimeFootprintTransportId_);
  logger_->debug("transport: deleted");
}

void EtherTransport::stop() noexcept
{
  logger_->debug("transport: stop started");

  // Outside procMutex_: discovery notifies its listeners under its own lock and those callbacks
  // come back here for procMutex_, so holding it across these two inverts the order.
  discovery_->removeListener(this, false);
  discovery_->stopBeaming(ownInfo_, std::exchange(endpoints_, {}));  // a second stop takes none

  {
    Lock procLock(procMutex_);

    // signal the i/o to stop accepting new requests
    std::shared_ptr<asio::io_context> io;
    {
      std::lock_guard ioLock(ioMutex_);
      io = io_;
    }
    if (io)
    {
      logger_->debug("transport: stopping i/o");
      io->stop();  // stop all requests
    }
  }

  // io_->stop() only asks: a handler already running carries on. So join before closing any socket
  // below, or the reactor state an operation is reading is freed under it. Outside procMutex_,
  // which an i/o handler may be waiting for.
  if (std::this_thread::get_id() != executor_.get_id() && executor_.joinable())
  {
    logger_->debug("transport: waiting for thread");
    executor_.join();
  }

  {
    Lock procLock(procMutex_);

    // stop bus activity
    logger_->debug("transport: stopping bus handlers");
    for (const auto& [busId, bus]: localBuses_)
    {
      if (bus.multicastHandler)
      {
        bus.multicastHandler->stop();
        runtimeFootprintState_->removeBus(runtimeFootprintTransportId_, busId.get());
      }
    }

    // stop process activity
    logger_->debug("transport: stopping process handlers");
    for (const auto& elem: processes_)
    {
      elem->stop();
    }

    // do not accept incoming connections
    if (acceptor_)
    {
      acceptor_->stop();
      acceptor_.reset();
    }
    removeRuntimePort(acceptorPortId_);

    // clear our state
    {
      logger_->debug("transport: clearing state");
      readyProcesses_.clear();
      awaitedProcesses_.clear();
      processes_.clear();
      localBuses_.clear();
    }
  }

  {
    // Timer construction takes the same pair. It therefore either finishes before
    // this teardown and is cleared here, or observes an empty io_ afterwards.
    std::scoped_lock stateLock(timersMutex_, ioMutex_);
    timers_.clear();
    io_ = {};  // free all i/o resources
  }

  runtimeFootprintState_->removeTransport(runtimeFootprintTransportId_);
  runtimeFootprintTransportId_ = invalidRuntimeFootprintTransportId;

  logger_->debug("transport: stop finished");
}

kernel::TransportStats EtherTransport::fetchStats() const
{
  kernel::TransportStats result;
  result.udpSentBytes = counters_.udpSentBytes;
  result.udpReceivedBytes = counters_.udpReceivedBytes;
  result.tcpSentBytes = counters_.tcpSentBytes;
  result.tcpReceivedBytes = counters_.tcpReceivedBytes;
  return result;
}

void EtherTransport::start(kernel::TransportListener* listener)
{
  std::shared_ptr<asio::io_context> io;
  {
    std::lock_guard lock(ioMutex_);
    io_ = std::make_shared<asio::io_context>();
    io = io_;
  }
  acceptor_ = std::make_shared<Acceptor>(this, *io);
  acceptor_->start();
  acceptorPortId_ = addRuntimePort(PortKind::tcpAcceptor, acceptor_->getEndpoint().port());
  listener_ = listener;
  discovery_->addListener(this);

  EnpointList endpoints;
  populateLocalEndpoints(endpoints, acceptor_->getEndpoint().port(), config_);

  if (endpoints.empty())
  {
    const std::string err =
      "No available interfaces. If working in a container, mind that virtual interfaces (NO_CARRIER) are discarded "
      "by default; set the allowVirtualInterfaces to true to change it.";
    getLogger()->error(err);
    throw std::runtime_error(err);
  }

  endpoints_ = endpoints;
  discovery_->startBeaming(ownInfo_.sessionName, endpoints);
  auto logger = logger_;
  executor_ = std::thread(
    [io = std::move(io), logger = std::move(logger)]()
    {
      try
      {
        io->run();
      }
      catch (const asio::error_code& ec)
      {
        logger->error("transport: i/o thread error: {}", ec.message());
      }
      catch (...)
      {
        logger->error("transport: unknown i/o thread error");
      }
    });
}

const Configuration& EtherTransport::getConfig() const noexcept { return config_; }

const PortExclusionSources& EtherTransport::getPortExclusions() const noexcept { return exclusions_.ports; }

const kernel::ProcessInfo& EtherTransport::getOwnInfo() const noexcept { return ownInfo_; }

RuntimeFootprintPortId EtherTransport::addRuntimePort(PortKind kind, uint16_t port)
{
  return runtimeFootprintState_->addPort(runtimeFootprintTransportId_, kind, port);
}

void EtherTransport::removeRuntimePort(RuntimeFootprintPortId& portId)
{
  runtimeFootprintState_->removePort(runtimeFootprintTransportId_, portId);
  portId = invalidRuntimeFootprintPortId;
}

TimerId EtherTransport::startTimer(std::chrono::steady_clock::duration timeout, std::function<void()>&& timeoutCallback)
{
  std::scoped_lock stateLock(timersMutex_, ioMutex_);

  if (!io_)
  {
    return 0ULL;
  }

  const auto id = nextTimerId_++;

  const auto [itr, done] = timers_.emplace(id, TimerData {*io_, std::move(timeoutCallback)});

  auto& data = itr->second;
  data.timer.expires_after(timeout);

  // handler to be executed when the timeout is reached
  data.timer.async_wait(
    [this, id](const asio::error_code& ec) mutable
    {
      std::function<void()> timeoutCb;
      {
        std::scoped_lock lock(timersMutex_);

        // timer was canceled, timer data erasing handled in
        // the cancelTimer method
        if (ec == asio::error::operation_aborted)
        {
          return;
        }

        const auto itr = timers_.find(id);
        if (itr == timers_.end())
        {
          return;
        }
        timeoutCb = std::move(itr->second.timeoutCallback);
        timers_.erase(itr);
      }

      if (ec)
      {
        logger_->error("Error in asynchronous timer: {}", ec.message());
        return;
      }

      // timeout was reached, execute the handler
      timeoutCb();
    });

  return id;
}

bool EtherTransport::cancelTimer(TimerId id)
{
  std::scoped_lock timersLock(timersMutex_);
  if (const auto it = timers_.find(id.get()); it != timers_.end())
  {
    // If cancel() > 0, the handler will be called with operation_aborted.
    // If cancel() == 0, the handler is already executing or queued with success.
    if (it->second.timer.cancel() > 0)
    {
      timers_.erase(it);
      return true;  // We successfully stopped it before it ran
    }
  }
  return false;  // It was too late or didn't exist
}

void EtherTransport::beamFound(const BeamInfo& info)
{
  if (info.process.hostId == ownInfo_.hostId && info.process.processId == ownInfo_.processId)
  {
    // detected ourselves
  }
  else if (info.process.sessionId == ownInfo_.sessionId)
  {
    detectedNewProcess(info);
  }
  else
  {
    getLogger()->debug("detected session '{}' from host {} (process {})",
                       info.process.sessionName,
                       info.process.hostId,
                       info.process.processId);
  }
}

void EtherTransport::beamLost(const kernel::ProcessInfo& processInfo)
{
  if (processInfo != ownInfo_ && processInfo.sessionId == ownInfo_.sessionId)
  {
    lostExistingProcess(processInfo);
  }
}

void EtherTransport::connectTo(const kernel::ProcessInfo& process, std::vector<asio::ip::tcp::endpoint> endpoints)
{
  // create the process handler and make it start the connection
  const auto handler = ProcessHandler::make(this, listener_, *io_, *tracer_);
  {
    Lock procLock(procMutex_);
    processes_.push_back(handler);
  }
  handler->startConnection(process, std::move(endpoints));
}

void EtherTransport::detectedNewProcess(const BeamInfo& beam)
{
  if (beam.endpoints.empty())
  {
    getLogger()->warn("EtherTransport: a beam from host {} pid {} names no address, so it is ignored",
                      beam.process.hostId,
                      beam.process.processId);
    return;
  }

  // NOTE: in case the process ID matches, the host ID determines who starts the connection
  if (ownInfo_.processId > beam.process.processId ||
      (ownInfo_.processId == beam.process.processId && ownInfo_.hostId > beam.process.hostId))
  {
    // the system is asked for its cards without the lock, which the sending needs
    auto endpoints = orderEndpoints(beam, ownInfo_.hostId, getLocalInterfaces(config_));
    Lock procLock(procMutex_);

    getLogger()->debug("EtherTransport: detectedNewProcess in session {}  host {} pid {}. Will start connection",
                       beam.process.sessionName,
                       beam.process.hostId,
                       beam.process.processId);

    connectTo(beam.process, std::move(endpoints));
  }
  else
  {
    getLogger()->debug("EtherTransport: detectedNewProcess in session {}  host {} pid {}. Will wait for connection",
                       beam.process.sessionName,
                       beam.process.hostId,
                       beam.process.processId);
    awaitConnection(beam);
  }
}

void EtherTransport::awaitConnection(const BeamInfo& beam)
{
  Lock procLock(procMutex_);

  const auto [itr, isNew] = awaitedProcesses_.try_emplace(kernel::ProcessId {beam.process.processId});
  if (isNew)
  {
    // the other side has to see a beam of this one first, and beams can be rare
    constexpr int beamsToWait = 5;
    const auto beamPeriod = std::visit([](const auto& discovery) { return discovery.beamPeriod; }, config_.discovery);
    const auto patience = std::max<std::chrono::nanoseconds>(connectionPatience_, beamPeriod.toChrono() * beamsToWait);
    itr->second.timer = startTimer(patience, [this, beam, patience]() { warnAboutMissingConnection(beam, patience); });
  }
}

void EtherTransport::warnAboutMissingConnection(const BeamInfo& beam, std::chrono::nanoseconds waited)
{
  Lock procLock(procMutex_);

  const auto itr = awaitedProcesses_.find(kernel::ProcessId {beam.process.processId});
  if (itr == awaitedProcesses_.end() || itr->second.state != ConnectionWait::pending)
  {
    return;
  }

  // its beam can be lost for a while without the connection
  const auto isAwaited = [&beam](const auto& process)
  { return process->getInfo().processId == beam.process.processId; };
  if (std::any_of(processes_.begin(), processes_.end(), isAwaited))
  {
    itr->second.state = ConnectionWait::over;
    return;
  }
  itr->second.state = ConnectionWait::reported;

  logger_->warn(
    "{} on {} ({}) is in session {} and has to connect to this program, but has not done so within {} s. It may still "
    "try addresses of this computer that it cannot reach, or a firewall on this computer stands in the way: that one "
    "has to let in TCP connections to port {}, and UDP for best-effort data. When it does and they still do not "
    "connect, one of the two programs has to be started again.",
    beam.process.appName,
    beam.process.hostName,
    listAddresses(beam.endpoints),
    beam.process.sessionName,
    std::chrono::duration_cast<std::chrono::seconds>(waited).count(),
    acceptor_->getEndpoint().port());
}

void EtherTransport::processIntroduced(const kernel::ProcessInfo& info)
{
  Lock procLock(procMutex_);

  auto& awaited = awaitedProcesses_[kernel::ProcessId {info.processId}];
  if (awaited.state == ConnectionWait::pending)
  {
    std::ignore = cancelTimer(awaited.timer);
  }
  else if (awaited.state == ConnectionWait::reported)
  {
    logger_->info("{} on {} has connected to this program after all", info.appName, info.hostName);
  }
  awaited.state = ConnectionWait::over;
}

void EtherTransport::processConnected(asio::ip::tcp::socket socket)
{
  Lock procLock(procMutex_);

  getLogger()->debug("EtherTransport: process connected");

  // create the process handler, and make it wait until ready before doing anything else
  try
  {
    processes_.push_back(ProcessHandler::make(this, listener_, std::move(socket), *io_, *tracer_));
  }
  catch (const std::exception& error)
  {
    // an exception would leave asio's run loop through a handler
    getLogger()->warn("closed a connection from another program, which could not be prepared: {}", error.what());
    return;
  }
  processes_.back()->startHandlingIncomingConnection();
}

void EtherTransport::processDisconnected(ProcessHandler* process)
{
  const auto& id = process->getId();

  {
    Lock procLock(procMutex_);
    readyProcesses_.erase(id);
  }

  listener_->remoteProcessLost(id);  // needs to be called without holding procMutex_

  {
    Lock procLock(procMutex_);
    auto isSame = [process](const auto& other) { return other.get() == process; };
    processes_.erase(std::remove_if(processes_.begin(), processes_.end(), std::move(isSame)), processes_.end());
  }
}

kernel::ProcessId EtherTransport::processReady(ProcessHandler* process)
{
  Lock procLock(procMutex_);
  auto id = process->getInfo().processId;
  readyProcesses_.insert({id, process});

  // notify the process about the existing local participants
  // in all the open buses
  for (const auto& [busId, bus]: localBuses_)
  {
    for (const auto& local: bus.participants)
    {
      process->localParticipantJoinedBus(local, busId, bus.name);
    }
  }
  return id;
}

void EtherTransport::lostExistingProcess(const kernel::ProcessInfo& info)
{
  std::vector<std::shared_ptr<ProcessHandler>> list;

  {
    Lock procLock(procMutex_);
    list = processes_;

    // a reported one stays, so that it is reported once however often its beam comes and goes
    const auto awaited = awaitedProcesses_.find(kernel::ProcessId {info.processId});
    if (awaited != awaitedProcesses_.end() && awaited->second.state != ConnectionWait::reported)
    {
      std::ignore = cancelTimer(awaited->second.timer);
      awaitedProcesses_.erase(awaited);
    }
  }

  for (const auto& process: list)
  {
    process->lostBeam(info);
  }
}

void EtherTransport::localParticipantJoinedBus(ObjectOwnerId participant, kernel::BusId bus, const std::string& busName)
{
  Lock procLock(procMutex_);

  auto busItr = localBuses_.find(bus);
  if (busItr == localBuses_.end())
  {
    std::shared_ptr<BusHandler> multicastHandler;
    if (!config_.busConfig.multicastDisabled)
    {
      multicastHandler = BusHandler::make(sessionId_,
                                          bus,
                                          busName,
                                          ownInfo_.processId,
                                          listener_,
                                          getBusDiscoveryPort(config_),
                                          *io_,
                                          config_,
                                          *tracer_,
                                          counters_,
                                          exclusions_.multicast);
      multicastHandler->startReading();
    }

    LocalBusState busState {busName, {}, std::move(multicastHandler)};
    busItr = localBuses_.try_emplace(bus, std::move(busState)).first;
    if (busItr->second.multicastHandler)
    {
      runtimeFootprintState_->addBus(
        runtimeFootprintTransportId_, bus.get(), busName, busItr->second.multicastHandler->getGroupAddress());
    }
  }

  busItr->second.participants.push_back(participant);

  // notify other processes about this local localParticipantId
  for (const auto& [first, second]: readyProcesses_)
  {
    second->localParticipantJoinedBus(participant, bus, busName);
  }
}

void EtherTransport::localParticipantLeftBus(ObjectOwnerId participant, kernel::BusId bus, const std::string& busName)
{
  Lock procLock(procMutex_);

  for (const auto& [first, second]: readyProcesses_)
  {
    second->localParticipantLeftBus(participant, bus, busName);
  }

  auto busItr = localBuses_.find(bus);
  if (busItr != localBuses_.end())
  {
    auto& participants = busItr->second.participants;
    if (auto participantItr = std::find(participants.begin(), participants.end(), participant);
        participantItr != participants.end())
    {
      participants.erase(participantItr);
    }

    if (participants.empty())
    {
      if (busItr->second.multicastHandler)
      {
        runtimeFootprintState_->removeBus(runtimeFootprintTransportId_, bus.get());

        // The pending read keeps the handler, and with it the socket, alive. The socket is closed on
        // the transport's own thread, which runs every other operation on it.
        asio::post(*io_, [handler = std::move(busItr->second.multicastHandler)]() { handler->stop(); });
      }
      localBuses_.erase(busItr);
    }
  }
}

}  // namespace sen::components::ether
