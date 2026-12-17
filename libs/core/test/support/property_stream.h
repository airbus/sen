// === property_stream.h ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_LIBS_CORE_TEST_SUPPORT_PROPERTY_STREAM_H
#define SEN_LIBS_CORE_TEST_SUPPORT_PROPERTY_STREAM_H

// sen
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/obj/detail/proxy_object.h"
#include "sen/core/obj/object.h"

// std
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace sen::test
{

/// One block of a property stream: the property id and the value's bytes.
using PropertyBlock = std::pair<uint32_t, std::vector<uint8_t>>;

/// The blocks of a property stream, in order.
[[nodiscard]] inline std::vector<PropertyBlock> blocksOf(const std::vector<uint8_t>& bytes)
{
  std::vector<PropertyBlock> blocks;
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

/// The property ids of the blocks, in order.
[[nodiscard]] inline std::vector<uint32_t> idsOf(const std::vector<PropertyBlock>& blocks)
{
  std::vector<uint32_t> ids;
  ids.reserve(blocks.size());
  for (const auto& block: blocks)
  {
    ids.push_back(block.first);
  }
  return ids;
}

/// The blocks that writeChangedPropertiesToStream writes for the proxy.
[[nodiscard]] inline std::vector<PropertyBlock> changedBlocks(const impl::ProxyObject& proxy)
{
  std::vector<uint8_t> bytes;
  ResizableBufferWriter writer(bytes);
  OutputStream out(writer);
  impl::writeChangedPropertiesToStream(&proxy, out);
  return blocksOf(bytes);
}

/// The blocks that writeAllPropertiesToStream writes for the object.
[[nodiscard]] inline std::vector<PropertyBlock> allBlocks(const Object& object)
{
  std::vector<uint8_t> bytes;
  ResizableBufferWriter writer(bytes);
  OutputStream out(writer);
  impl::writeAllPropertiesToStream(&object, out);
  return blocksOf(bytes);
}

}  // namespace sen::test

#endif  // SEN_LIBS_CORE_TEST_SUPPORT_PROPERTY_STREAM_H
