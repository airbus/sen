// === replayed_object_proxy.cpp =======================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "replayed_object_proxy.h"

// component
#include "replayed_object.h"

// sen
#include "sen/core/base/timestamp.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/native_object_proxy.h"
#include "sen/core/obj/object.h"

// std
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace sen::components::replayer
{

//--------------------------------------------------------------------------------------------------------------
// ReplayedObjectProxy
//--------------------------------------------------------------------------------------------------------------

ReplayedObjectProxy::ReplayedObjectProxy(ReplayedObject* owner, std::string_view localPrefix)
  : ::sen::impl::NativeObjectProxy(owner, localPrefix), guard_(owner->shared_from_this()), owner_(owner)
{
  for (const auto& prop: owner_->getAllProps())
  {
    timeCache_.try_emplace(prop->getId(), owner->getPropertyLastTime(prop.get()));
  }
  changed_.reserve(owner_->getAllProps().size());
}

ReplayedObjectProxy::~ReplayedObjectProxy() = default;

void ReplayedObjectProxy::drainInputsImpl(TimeStamp lastCommitTime)
{
  std::ignore = lastCommitTime;

  changed_.clear();
  for (const auto& prop: owner_->getAllProps())
  {
    const auto ownersPropTime = owner_->getPropertyLastTime(prop.get());
    auto timeItr = timeCache_.find(prop->getId());
    if (timeItr->second != ownersPropTime)
    {
      EventInfo info {};
      info.creationTime = ownersPropTime;

      timeItr->second = ownersPropTime;
      if (const auto category = prop->getCategory();
          category == PropertyCategory::dynamicRO || category == PropertyCategory::dynamicRW)
      {
        changed_.push_back(prop.get());
      }

      senImplEventEmitted(prop->getId(), []() { return VarList {}; }, info);
    }
  }
}

Var ReplayedObjectProxy::senImplGetPropertyImpl(MemberHash propertyId) const
{
  auto readLock = owner_->getReplayerReadLock();
  return owner_->getPropertyUntyped(owner_->getClass()->searchPropertyById(propertyId));
}

void ReplayedObjectProxy::senImplWriteAllPropertiesToStream(OutputStream& out) const
{
  writeProperties(out, true, true);
}

void ReplayedObjectProxy::senImplWriteStaticPropertiesToStream(OutputStream& out) const
{
  writeProperties(out, true, false);
}

void ReplayedObjectProxy::senImplWriteDynamicPropertiesToStream(OutputStream& out) const
{
  writeProperties(out, false, true);
}

void ReplayedObjectProxy::senImplWriteChangedPropertiesToStream(OutputStream& out) const
{
  auto readLock = owner_->getReplayerReadLock();
  for (const auto* prop: changed_)
  {
    owner_->writePropertyToStream(out, prop);
  }
}

void ReplayedObjectProxy::writeProperties(OutputStream& out, bool wantStatic, bool wantDynamic) const
{
  auto readLock = owner_->getReplayerReadLock();
  for (const auto& prop: owner_->getAllProps())
  {
    const auto category = prop->getCategory();
    const bool isStatic = category == PropertyCategory::staticRO || category == PropertyCategory::staticRW;
    if (isStatic ? wantStatic : wantDynamic)
    {
      owner_->writePropertyToStream(out, prop.get());
    }
  }
}

void ReplayedObjectProxy::senImplRemoveTypedConnection(ConnId id)
{
  std::ignore = id;
  throw std::logic_error("calling senImplRemoveTypedConnection on a ReplayedObjectProxy");
}

}  // namespace sen::components::replayer
