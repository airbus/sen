// === generic_remote_object_test.cpp ==================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// kernel
#include "bus/generic_remote_object.h"

// sen
#include "sen/core/base/result.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/detail/remote_object.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/object.h"

// generated code
#include "test_kernel/stl/my_class.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace sen::kernel::impl
{

namespace
{

/// The bus's update entry, protected in RemoteObject: a pointer to it taken in a class derived from RemoteObject
/// reaches it on the generic object, which is final.
struct UpdateEntry: ::sen::impl::RemoteObject
{
  static void deliver(::sen::impl::RemoteObject& object, const Span<const uint8_t>& properties, TimeStamp commitTime)
  {
    (object.*(&UpdateEntry::propertyUpdatesReceived))(properties, commitTime);
  }
};

::sen::impl::RemoteObjectInfo infoFor(::sen::impl::WorkQueue* queue)
{
  return ::sen::impl::RemoteObjectInfo {test::MyClassInterface::meta(),
                                        "generic",
                                        ObjectId {5U},
                                        queue,
                                        [](auto...) -> Result<::sen::impl::CallId, ::sen::impl::SendCallError>
                                        { return Ok(::sen::impl::CallId {1U}); },
                                        "localGeneric",
                                        nullptr,
                                        ObjectOwnerId {1U},
                                        {},
                                        std::nullopt};
}

/// One block of a property stream: the id and the value's bytes.
using Block = std::pair<uint32_t, std::vector<uint8_t>>;

std::vector<Block> blocksOf(const std::vector<uint8_t>& bytes)
{
  std::vector<Block> blocks;
  std::size_t at = 0U;
  while (at + 8U <= bytes.size())
  {
    uint32_t id = 0U;
    uint32_t size = 0U;
    std::memcpy(&id, &bytes[at], 4U);
    std::memcpy(&size, &bytes[at + 4U], 4U);
    blocks.emplace_back(id,
                        std::vector<uint8_t>(bytes.begin() + static_cast<std::ptrdiff_t>(at + 8U),
                                             bytes.begin() + static_cast<std::ptrdiff_t>(at + 8U + size)));
    at += 8U + size;
  }
  return blocks;
}

std::vector<Block> changedBlocks(const ::sen::impl::ProxyObject& proxy)
{
  std::vector<uint8_t> bytes;
  ResizableBufferWriter writer(bytes);
  OutputStream out(writer);
  ::sen::impl::writeChangedPropertiesToStream(&proxy, out);
  return blocksOf(bytes);
}

std::vector<Block> allBlocks(const Object& object)
{
  std::vector<uint8_t> bytes;
  ResizableBufferWriter writer(bytes);
  OutputStream out(writer);
  ::sen::impl::writeAllPropertiesToStream(&object, out);
  return blocksOf(bytes);
}

/// A stream carrying one i32 property block.
std::vector<uint8_t> oneI32Block(uint32_t id, int32_t value)
{
  std::vector<uint8_t> payload;
  ResizableBufferWriter writer(payload);
  OutputStream out(writer);
  out.writeUInt32(id);
  out.writeUInt32(4U);
  out.writeInt32(value);
  return payload;
}

}  // namespace

/// @test
/// The changed-properties writer of an object with no generated code carries the properties an update reached since
/// the previous drain: nothing once the initial state is drained, one block after one update, and nothing after a
/// drain that received nothing. After the initial state and after the update, the all-properties writer carries every
/// property.
/// @requirements(SEN-351)
TEST(GenericRemoteObject, TheChangedPropertiesWriterCarriesWhatTheLastDrainFound)
{
  ::sen::impl::WorkQueue queue(50, false);
  const auto obj = std::make_shared<GenericRemoteObject>(infoFor(&queue));
  ::sen::impl::ProxyObject& proxy = *obj;
  const uint32_t prop = test::MyClassInterface::meta().type()->searchPropertyByName("prop")->getId().get();

  obj->initializeState(makeConstSpan(oneI32Block(prop, 1)), TimeStamp {100});
  proxy.drainInputs();
  EXPECT_TRUE(changedBlocks(proxy).empty());
  EXPECT_EQ(allBlocks(*obj).size(), 1U);

  UpdateEntry::deliver(*obj, makeConstSpan(oneI32Block(prop, 7)), TimeStamp {200});
  proxy.drainInputs();
  const auto changed = changedBlocks(proxy);
  ASSERT_EQ(changed.size(), 1U);
  EXPECT_EQ(changed[0].first, prop);
  ASSERT_EQ(changed[0].second.size(), 4U);
  int32_t value = 0;
  std::memcpy(&value, changed[0].second.data(), 4U);
  EXPECT_EQ(value, 7);
  EXPECT_EQ(allBlocks(*obj).size(), 1U);

  proxy.drainInputs();
  EXPECT_TRUE(changedBlocks(proxy).empty());
}

}  // namespace sen::kernel::impl
