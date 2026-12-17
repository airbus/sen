// === publishing_support.cpp ==========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "publishing_support.h"

// generated code
#include "netn/netn-physical.xml.h"
#include "stl/airfield.stl.h"
#include "stl/hosting.stl.h"
#include "stl/moorings/buoy.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"
#include "stl/shadows.stl.h"

// the C library
#include "handles.h"
#include "sen/c/sen.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type_traits.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::bindings::publishing
{

using namespace std::chrono_literals;

void linkTheGlue()
{
  ASSERT_EQ(sen_airfield_fom_link(sen_airfield_fom_contract_token()), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_airfield_link(sen_airfield_contract_token()), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_hosting_link(sen_hosting_contract_token()), SEN_OK) << sen_last_error();
}

bool eventually(const std::function<bool()>& holds)
{
  const auto deadline = std::chrono::steady_clock::now() + patience;
  while (std::chrono::steady_clock::now() < deadline)
  {
    if (holds())
    {
      return true;
    }
    // NOLINTNEXTLINE(misc-include-cleaner): <chrono> gives the literal, not libstdc++'s private header
    std::this_thread::sleep_for(2ms);
  }
  return holds();
}

sen_counts readCounts()
{
  sen_counts counts {};
  counts.size = static_cast<uint32_t>(sizeof(sen_counts));
  std::ignore = sen_counts_read(&counts);
  return counts;
}

void addCppComponent(sen_config config, sen::kernel::Component& component, const char* name, uint32_t group)
{
  sen::kernel::ComponentConfig settings {};
  settings.priority = sen::kernel::Priority::nominalMin;
  settings.group = group;
  settings.inQueue = {sen::kernel::QueueEvictionPolicy::dropNewest, 0U};
  settings.outQueue = settings.inQueue;
  settings.sleepPolicy = sen::kernel::SystemSleep {};
  sen::kernel::KernelConfig::ComponentToLoad entry;
  entry.component.instance = &component;
  entry.component.info.name = name;
  entry.component.config = settings;
  entry.config = settings;
  sen::c::impl::toConfigRecord(config)->config.addToLoad(std::move(entry));
}

const sen::ClassType& drone() { return *airfield::DroneInterface::meta(); }
const sen::ClassType& netnAircraft() { return *netn::NETNAircraftInterface::meta(); }
const sen::ClassType& ship() { return *hosting::ShipInterface::meta(); }
const sen::ClassType& buoy() { return *hosting::BuoyInterface::meta(); }
const sen::ClassType& loudSiren() { return *hosting::LoudSirenInterface::meta(); }
const sen::ClassType& tunedDial() { return *hosting::TunedDialInterface::meta(); }

uint32_t propertyId(const sen::ClassType& type, const char* name)
{
  const auto* property = type.searchPropertyByName(name);
  return property == nullptr ? 0U : property->getId().get();
}

uint32_t methodId(const sen::ClassType& type, const char* name)
{
  const auto* method = type.searchMethodByName(name);
  return method == nullptr ? 0U : method->getId().get();
}

uint32_t eventId(const sen::ClassType& type, const char* name)
{
  const auto* event = type.searchEventByName(name);
  return event == nullptr ? 0U : event->getId().get();
}

void Bodies::onHookThread() noexcept
{
  if (std::this_thread::get_id() != runner)
  {
    offRunner = true;
  }
}

extern "C"
{

void countDelivery(void* user, sen_object obj, const uint8_t* bytes, size_t len, sen_timestamp_ns at)
{
  std::ignore = obj;
  std::ignore = bytes;
  std::ignore = len;
  std::ignore = at;
  ++*static_cast<std::atomic<int>*>(user);
}

// describe(prefix, fixed): the prefix and where the body ran.
static sen_status describeBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_sink result)
{
  std::ignore = self;
  recordOf<Bodies>(user).onHookThread();
  sen::InputStream in(sen::Span<const uint8_t>(args, len));
  std::string prefix;
  bool fixed = false;
  sen::SerializationTraits<std::string>::read(in, prefix);
  sen::SerializationTraits<bool>::read(in, fixed);
  const auto answer = encode(prefix + (fixed ? "fixed " : "") + "(binding)");
  return sen_sink_write(result, answer.data(), answer.size());
}

// takeOff(at): fails, with its own text.
static sen_status takeOffBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_sink result)
{
  std::ignore = self;
  std::ignore = args;
  std::ignore = len;
  std::ignore = result;
  recordOf<Bodies>(user).onHookThread();
  sen_set_last_error("no runway in this test");
  return SEN_E_REFUSED;
}

// dock(berth): a parent's method, true, with one byte too many when the record asks.
static sen_status dockBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_sink result)
{
  std::ignore = self;
  std::ignore = args;
  std::ignore = len;
  auto& record = recordOf<Bodies>(user);
  record.onHookThread();
  const auto answer = record.dockLeavesAByte ? encode(true, uint8_t {0U}) : encode(true);
  return sen_sink_write(result, answer.data(), answer.size());
}

// steer(course): returns nothing and writes nothing, and keeps its sink; a later call writes the kept one first.
static sen_status steerBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_sink result)
{
  std::ignore = self;
  std::ignore = args;
  std::ignore = len;
  auto& record = recordOf<Bodies>(user);
  record.onHookThread();
  ++record.steered;
  if (record.keptSink != nullptr)
  {
    record.keptWrite = sen_sink_write(record.keptSink, nullptr, 0U);
  }
  record.keptSink = result;
  return SEN_OK;
}

// fire(level) and setNextReading(value): count their calls, which the tests of shadowed members expect none of.
static sen_status fireBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_sink result)
{
  std::ignore = self;
  std::ignore = args;
  std::ignore = len;
  std::ignore = result;
  ++recordOf<Bodies>(user).fired;
  return SEN_OK;
}

static sen_status tuneBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_sink result)
{
  std::ignore = self;
  std::ignore = args;
  std::ignore = len;
  std::ignore = result;
  ++recordOf<Bodies>(user).tuned;
  return SEN_OK;
}

// plot(to): deferred. Answers "route <to>" inside its body, keeps its answer for the test, or fails at once.
static sen_status plotBody(void* user, sen_object self, const uint8_t* args, size_t len, sen_deferred answer)
{
  auto& record = recordOf<Bodies>(user);
  record.onHookThread();
  ++record.plotted;
  if (record.plotFailsAtOnce)
  {
    sen_set_last_error("no chart in this test");
    return SEN_E_REFUSED;
  }
  if (record.plotKeepsItsAnswer)
  {
    record.keptAnswers.emplace_back(self, answer);
    return SEN_OK;
  }
  const auto route = encode("route " + decode<std::string>(args, len));
  return sen_deferred_complete(self, answer, route.data(), route.size());
}

}  // extern "C"

Table tableWithBodies(const sen::ClassType& type, Bodies& record)
{
  // A deferred method's slot holds its body cast to sen_method_fn, as sen.h's sen_impl_table says.
  const std::map<std::string, sen_method_fn> named {{"describe", &describeBody},
                                                    {"takeOff", &takeOffBody},
                                                    {"dock", &dockBody},
                                                    {"steer", &steerBody},
                                                    {"fire", &fireBody},
                                                    {"setNextReading", &tuneBody},
                                                    {"plot", reinterpret_cast<sen_method_fn>(&plotBody)}};  // NOLINT
  Table result;
  for (const auto& method: type.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    if (method->getLocalOnly())
    {
      continue;
    }
    const auto found = named.find(std::string(method->getName()));
    result.bodies.push_back(found == named.end() ? nullptr : found->second);
  }
  result.table.size = static_cast<uint32_t>(sizeof(sen_impl_table));
  result.table.user = static_cast<Bodies*>(&record);
  result.table.methods = result.bodies.data();
  result.table.method_count = result.bodies.size();
  return result;
}

sen::kernel::FuncResult CppConsumer::run(sen::kernel::RunApi& api)
{
  drones_ = api.selectFrom<airfield::DroneInterface>(bus_, "SELECT airfield.Drone FROM " + bus_);
  aircraft_ = api.selectFrom<netn::NETNAircraftInterface>(bus_, "SELECT netn.NETNAircraft FROM " + bus_);
  ships_ = api.selectFrom<hosting::ShipInterface>(bus_, "SELECT hosting.Ship FROM " + bus_);
  std::ignore =
    api.execLoop(sen::Duration {std::chrono::nanoseconds(cycleNs)}, [this, &api] { tasks_.runAll(api, *this); });
  drones_.reset();
  aircraft_.reset();
  ships_.reset();
  return sen::Ok();
}

airfield::DroneInterface* CppConsumer::firstDrone() const
{
  const auto& objects = drones_->list.getObjects();
  return objects.empty() ? nullptr : *objects.begin();
}

airfield::DroneInterface* CppConsumer::droneNamed(const std::string& name) const
{
  for (auto* object: drones_->list.getObjects())
  {
    if (object->asObject().getName() == name)
    {
      return object;
    }
  }
  return nullptr;
}

netn::NETNAircraftInterface* CppConsumer::firstAircraft() const
{
  const auto& objects = aircraft_->list.getObjects();
  return objects.empty() ? nullptr : *objects.begin();
}

hosting::ShipInterface* CppConsumer::firstShip() const
{
  const auto& objects = ships_->list.getObjects();
  return objects.empty() ? nullptr : *objects.begin();
}

hosting::ShipInterface* CppConsumer::shipNamed(const std::string& name) const
{
  for (auto* object: ships_->list.getObjects())
  {
    if (object->asObject().getName() == name)
    {
      return object;
    }
  }
  return nullptr;
}

bool CppConsumer::seesDrone(const std::string& name)
{
  bool present = false;
  std::ignore =
    post([&](sen::kernel::RunApi&, CppConsumer& consumer) { present = consumer.droneNamed(name) != nullptr; });
  return present;
}

bool CppConsumer::seesShip(const std::string& name)
{
  bool present = false;
  std::ignore =
    post([&](sen::kernel::RunApi&, CppConsumer& consumer) { present = consumer.shipNamed(name) != nullptr; });
  return present;
}

}  // namespace sen::bindings::publishing
