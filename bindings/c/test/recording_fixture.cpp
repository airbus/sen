// === recording_fixture.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "recording_fixture.h"

// generated
#include "stl/sen/db/basic_types.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"
#include "stl/sen_c_recorded.stl.h"

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/native_types.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/variant_type.h"
#include "sen/db/output.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/test_kernel.h"

// std
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

namespace sen::c::test
{

namespace
{

class RecordedImpl final: public sen_c_recorded::RecordedBase
{
public:
  SEN_NOCOPY_NOMOVE(RecordedImpl)
  using RecordedBase::RecordedBase;
  ~RecordedImpl() override = default;
};

class RecordedChildImpl final: public sen_c_recorded::RecordedChildBase<>
{
public:
  SEN_NOCOPY_NOMOVE(RecordedChildImpl)
  using RecordedChildBase::RecordedChildBase;
  ~RecordedChildImpl() override = default;
};

[[nodiscard]] sen::TimeStamp at(int64_t secondsAfterStart)
{
  return sen::TimeStamp(std::chrono::seconds(recordingStart + secondsAfterStart));
}

[[nodiscard]] sen_c_recorded::Point point(float64_t x, float64_t y)
{
  sen_c_recorded::Point value {};
  value.x = x;
  value.y = y;
  return value;
}

template <typename Write>
[[nodiscard]] ::sen::kernel::Buffer bytes(Write&& write)
{
  ::sen::kernel::Buffer buffer;
  sen::ResizableBufferWriter writer(buffer);
  sen::OutputStream out(writer);
  write(out);
  return buffer;
}

}  // namespace

void writeRecording(const std::filesystem::path& folder)
{
  auto alpha = std::make_shared<RecordedImpl>("alpha");
  auto beta = std::make_shared<RecordedChildImpl>("beta");

  sen::kernel::TestComponent component;
  component.onInit(
    [&alpha, &beta](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
    {
      auto source = api.getSource("local.recorded");
      source->add(alpha);
      source->add(beta);
      return sen::kernel::done();
    });
  component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });
  sen::kernel::TestKernel kernel(&component);
  kernel.step();

  // alpha: a value of every kind, its optional empty and its u64 above the largest i64.
  sen_c_recorded::Samples samples;
  samples.push_back(3U);
  samples.push_back(5U);
  samples.push_back(8U);
  alpha->setNextMode(sen_c_recorded::Mode::busy);
  alpha->setNextWhere(point(1.5, -2.0));
  alpha->setNextReading(sen_c_recorded::Reading {std::in_place_index<1>, std::string("hot")});
  alpha->setNextSamples(samples);
  alpha->setNextNote(sen_c_recorded::MaybeNote {});
  alpha->setNextHeight(sen_c_recorded::Height(12.5F));
  alpha->setNextArmed(true);
  alpha->setNextTilt(static_cast<int16_t>(-7));
  alpha->setNextSerial(18000000000000000000ULL);
  alpha->setNextLabel("alpha");
  alpha->setNextStamp(at(42));
  alpha->setNextElapsed(sen::Duration(std::chrono::milliseconds(1250)));

  // beta: the other alternative of the variant, a note, no samples, and its own property.
  beta->setNextMode(sen_c_recorded::Mode::idle);
  beta->setNextWhere(point(0.0, 0.0));
  beta->setNextReading(sen_c_recorded::Reading {std::in_place_index<0>, 2.5});
  beta->setNextNote(sen_c_recorded::MaybeNote {std::string("spare")});
  beta->setNextLabel("beta");
  beta->setNextStamp(at(0));
  beta->setNextExtra(77U);
  kernel.step();

  const auto* labelProperty = alpha->getClass()->searchPropertyByName("label");
  const auto* movedEvent = alpha->getClass()->searchEventByName("moved");
  if (labelProperty == nullptr || movedEvent == nullptr)
  {
    sen::throwRuntimeError("the fixture's class lacks the label property or the moved event");
  }

  sen::db::OutSettings settings;
  settings.name = std::string(recordingName);
  settings.folder = folder.string();
  settings.indexKeyframes = true;

  const sen::db::ObjectInfo alphaInfo {alpha.get(), "local", "recorded"};
  const sen::db::ObjectInfo betaInfo {beta.get(), "local", "recorded"};

  // The writer flushes its files when it goes out of scope.
  sen::db::Output output(std::move(settings), []() {});
  output.creation(at(0), alphaInfo, true);
  output.creation(at(0), betaInfo, true);
  output.keyframe(at(1), {alphaInfo, betaInfo});

  output.propertyChange(at(2),
                        alpha->getId(),
                        labelProperty->getId(),
                        bytes([](sen::OutputStream& out) { out.writeString("relabelled"); }));
  output.annotation(
    at(2), sen::Float64Type::get().type(), bytes([](sen::OutputStream& out) { out.writeFloat64(0.5); }));

  output.event(at(3),
               alpha->getId(),
               movedEvent->getId(),
               bytes(
                 [](sen::OutputStream& out)
                 {
                   sen::SerializationTraits<sen_c_recorded::Point>::write(out, point(3.0, 4.0));
                   out.writeString("north");
                 }));
  output.annotation(at(3),
                    sen::MetaTypeTrait<sen_c_recorded::Point>::meta().type(),
                    bytes([](sen::OutputStream& out)
                          { sen::SerializationTraits<sen_c_recorded::Point>::write(out, point(7.0, 8.0)); }));

  output.deletion(at(4), beta->getId());

  // Values no setter makes: an enum value with no enumerator inside a variant, and a quantity above its maximum.
  const auto choice = sen::MetaTypeTrait<sen_c_recorded::Choice>::meta();
  const uint32_t modeKey = choice->getFields()[0].key;
  output.annotation(at(4),
                    choice.type(),
                    bytes(
                      [modeKey](sen::OutputStream& out)
                      {
                        out.writeUInt32(modeKey);
                        out.writeUInt8(7U);
                      }));
  output.annotation(at(4),
                    sen::MetaTypeTrait<sen_c_recorded::Height>::meta().type(),
                    bytes([](sen::OutputStream& out) { out.writeFloat32(500.0F); }));

  alpha->setNextLabel("relabelled");
  kernel.step();
  output.keyframe(at(5), {alphaInfo});
}

}  // namespace sen::c::test
