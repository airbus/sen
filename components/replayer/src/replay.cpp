// === replay.cpp ======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "replay.h"

// component
#include "replayed_object.h"
#include "replayed_object_proxy.h"
#include "util.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/class_helpers.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/obj/detail/native_object_proxy.h"
#include "sen/core/obj/native_object.h"
#include "sen/db/creation.h"
#include "sen/db/deletion.h"
#include "sen/db/event.h"
#include "sen/db/input.h"
#include "sen/db/keyframe.h"
#include "sen/db/property_change.h"
#include "sen/kernel/component_api.h"

// generated code
#include "stl/sen/components/replayer/replayer.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// std
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace sen::components::replayer
{

namespace
{

/// The latest keyframe index at or before a time, or nullptr when the archive has none there.
/// A later one holds a state the cursor cannot walk back from.
const db::KeyframeIndex* latestIndexAtOrBefore(Span<const db::KeyframeIndex> indexes, TimeStamp time)
{
  const db::KeyframeIndex* result = nullptr;
  for (const auto& index: indexes)
  {
    if (index.time > time)
    {
      break;
    }

    result = &index;
  }

  return result;
}

}  // namespace

ReplayImpl::ReplayImpl(std::string name, std::string path, std::unique_ptr<db::Input> input, kernel::RunApi& api)
  : ReplayBase(std::move(name), input->getSummary(), std::move(path))
  , input_(std::move(input))
  , api_(api)
  , cursor_(input_->begin())
{
  setNextStatus(ReplayStatus::stopped);
  setNextPlaybackTime(input_->getSummary().firstTime);
}

ReplayImpl::~ReplayImpl() { removeAllObjects(); }

void ReplayImpl::update(kernel::RunApi& runApi) { updateAt(runApi.getTime()); }

void ReplayImpl::updateAt(TimeStamp now)
{
  if (getNextStatus() == ReplayStatus::playing && lastUpdateTime_.sinceEpoch().get() != 0)
  {
    advanceCursor(now - lastUpdateTime_);
  }

  // Updated whatever the status: a stale stamp would make the next delta cover the time spent
  // stopped.
  lastUpdateTime_ = now;
}

void ReplayImpl::advanceCursor(Duration delta)
{
  // From the staged time: a seek earlier in the same cycle has already set it.
  advanceCursorTo(getNextPlaybackTime() + delta);
}

void ReplayImpl::advanceCursorTo(TimeStamp target)
{
  bool cursorMoved = false;

  while (!cursor_.atEnd() && cursor_.get().time <= target)
  {
    applyCursor();
    ++cursor_;
    cursorMoved = true;
  }

  setNextPlaybackTime(target);

  if (cursorMoved)
  {
    // flush any changes made by the cursor movement
    flushObjectsActivity();

    // pause if reached the end
    if (cursor_.atEnd())
    {
      pauseImpl();
    }
  }
}

void ReplayImpl::flushObjectsActivity() const
{
  for (const auto& [id, objectData]: objects_)
  {
    objectData.instance->flushPendingChanges(cursor_.get().time);
  }
}

void ReplayImpl::advanceImpl(Duration time)
{
  // can only advance if paused or stopped
  if (getStatus() == ReplayStatus::playing)
  {
    return;
  }

  advanceCursor(time);
}

void ReplayImpl::playImpl()
{
  // do nothing if already playing
  if (getStatus() == ReplayStatus::playing)
  {
    return;
  }

  setNextStatus(ReplayStatus::playing);
}

void ReplayImpl::pauseImpl()
{
  // do nothing if already paused
  if (getStatus() == ReplayStatus::paused)
  {
    return;
  }

  setNextStatus(ReplayStatus::paused);
}

void ReplayImpl::stopImpl() { doStop(); }

void ReplayImpl::doStop()
{
  const auto startTime = input_->getSummary().firstTime;

  // stopped at the start with no objects: nothing to take back
  if (getNextStatus() == ReplayStatus::stopped && objects_.empty() && getNextPlaybackTime() == startTime)
  {
    return;
  }

  // first, because it fails when the archive is gone: the replay then stays as it was
  auto start = input_->begin();

  // also when stopped already: an advance or a seek may have moved the replay since
  removeAllObjects();

  // move to the start
  cursor_ = std::move(start);
  setNextPlaybackTime(startTime);

  // we are now stopped
  setNextStatus(ReplayStatus::stopped);
}

void ReplayImpl::removeAllObjects()
{
  while (!objects_.empty())
  {
    removeObject(objects_.begin(), objects_);
  }
}

void ReplayImpl::seekImpl(TimeStamp time)
{
  if (time < input_->getSummary().firstTime || time > input_->getSummary().lastTime)
  {
    std::string err;
    err.append("time is not in the archive time window");
    throwRuntimeError(err);
  }

  const auto* index = latestIndexAtOrBefore(input_->getAllKeyframeIndexes(), time);
  if (index == nullptr)
  {
    std::string err;
    err.append("the archive ");
    err.append(ReplayBase::getArchivePath());
    err.append(" does not have a keyframe index to go to ");
    err.append(time.toUtcString());
    throwRuntimeError(err);
  }

  // at() leaves the cursor on the entry before the indexed one
  cursor_ = input_->at(*index);
  ++cursor_;

  // The keyframe a seek lands on rebuilds the object set, so it applies whatever the status is.
  // Keyframes crossed while playing do not: the stream carries the same changes.
  if (const auto* keyframe = std::get_if<db::Keyframe>(&cursor_.get().payload))
  {
    applyKeyframe(cursor_.get().time, *keyframe);
    ++cursor_;
  }

  advanceCursorTo(time);
  flushObjectsActivity();
}

void ReplayImpl::applyCursor()
{
  const auto& entry = cursor_.get();
  std::visit(Overloaded {[this, &entry](const auto& value) { apply(entry.time, value); }}, entry.payload);
}

void ReplayImpl::apply(TimeStamp time, std::monostate value) const
{
  std::ignore = time;
  std::ignore = value;
}

void ReplayImpl::apply(TimeStamp time, const db::End& value)
{
  std::ignore = time;
  std::ignore = value;
  pauseImpl();
}

void ReplayImpl::apply(TimeStamp time, const db::PropertyChange& value)
{
  auto itr = objects_.find(value.getObjectId());
  if (itr == objects_.end())
  {
    expectedObject(time, value.getObjectId(), {"property change ", value.getProperty()->getName()});
  }
  else
  {
    itr->second.instance->inject(time, value);
  }
}

void ReplayImpl::apply(TimeStamp time, const db::Event& value)
{
  auto itr = objects_.find(value.getObjectId());
  if (itr == objects_.end())
  {
    expectedObject(time, value.getObjectId(), {"event ", value.getEvent()->getName()});
  }
  else
  {
    itr->second.instance->inject(time, value);
  }
}

void ReplayImpl::apply(TimeStamp time, const db::Keyframe& value)
{
  // do not apply keyframes while playing
  if (getStatus() == ReplayStatus::playing)
  {
    return;
  }

  applyKeyframe(time, value);
}

void ReplayImpl::applyKeyframe(TimeStamp time, const db::Keyframe& value)
{
  decltype(objects_) nextObjects;

  for (const auto& snapshot: value.getSnapshots())
  {
    auto itr = objects_.find(snapshot.getObjectId());
    if (itr == objects_.end())
    {
      addObject(time, snapshot, nextObjects);
    }
    else
    {
      itr->second.instance->inject(time, snapshot);
      nextObjects.insert(*itr);
      objects_.erase(itr);
    }
  }

  // if objects remain here, they were not in the keyframe, so they get removed
  while (!objects_.empty())
  {
    removeObject(objects_.begin(), objects_);
  }

  // use the 'new' objects
  objects_ = std::move(nextObjects);
}

void ReplayImpl::apply(TimeStamp time, const db::Creation& value)
{
  const auto& snapshot = value.getSnapshot();
  auto itr = objects_.find(snapshot.getObjectId());
  if (itr != objects_.end())
  {
    getLogger()->warn(
      "ignoring creation object with repeated id {} at time {}", snapshot.getObjectId().get(), time.toUtcString());
  }
  else
  {
    addObject(time, snapshot, objects_);
  }
}

void ReplayImpl::apply(TimeStamp time, const db::Deletion& value)
{
  auto itr = objects_.find(value.getObjectId());
  if (itr == objects_.end())
  {
    expectedObject(time, value.getObjectId(), {"deletion"});
  }
  else
  {
    removeObject(itr, objects_);
  }
}

void ReplayImpl::expectedObject(TimeStamp time, ObjectId id, const std::vector<std::string_view>& reasons) const
{
  std::string msg;
  for (const auto& elem: reasons)
  {
    msg.append(elem);
  }

  getLogger()->warn("at time {} expected object with id {}: {}", time.toUtcString(), id.get(), msg);
}

void ReplayImpl::addObject(TimeStamp time, const db::Snapshot& snapshot, ObjectMap& map)
{
  snapshot.getType()->setLocalProxyMaker(
    [](NativeObject* instance, const std::string& name) -> std::shared_ptr<impl::NativeObjectProxy>
    {
      auto* owner = dynamic_cast<ReplayedObject*>(instance);
      return std::make_shared<ReplayedObjectProxy>(owner, name);
    });

  auto instance = std::make_shared<ReplayedObject>(snapshot, time);

  // add it to the bus
  auto bus = api_.getSource(kernel::BusAddress {snapshot.getSessionName(), snapshot.getBusName()});
  bus->add(instance);

  // save the references
  map.insert({snapshot.getObjectId(), {std::move(instance), bus}});
}

void ReplayImpl::removeObject(ObjectMap::iterator itr, ObjectMap& map) const
{
  itr->second.bus->remove(itr->second.instance);
  map.erase(itr);
}

}  // namespace sen::components::replayer
