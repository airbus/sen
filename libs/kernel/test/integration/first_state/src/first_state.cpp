// === first_state.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "stl/first_state.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component_api.h"

// std
#include <chrono>
#include <cstdint>
#include <future>
#include <iostream>
#include <memory>
#include <mutex>

namespace first_state
{

/// How long the writer waits for a reader; the reader may start after it.
constexpr auto longestWait = std::chrono::seconds(8);

/// The cycle in which the later value is written: by then the reader has the object.
constexpr int cycleOfLaterValue = 120;

/// The values that another program must see in the end.
constexpr int32_t written = 7;

class EarlyWriterImpl final: public EarlyWriterBase
{
public:
  SEN_NOCOPY_NOMOVE(EarlyWriterImpl)

public:
  using EarlyWriterBase::EarlyWriterBase;
  ~EarlyWriterImpl() override = default;

public:
  void update(sen::kernel::RunApi& /*api*/) override
  {
    if (cycle_ == 0)
    {
      const bool wasRead = stateRead_.get_future().wait_for(longestWait) == std::future_status::ready;
      std::cout << "WRITER state read: " << wasRead << std::endl;
      setNextConfirmedValue(written);
      setNextBestEffortValue(written);
    }
    if (cycle_ == cycleOfLaterValue)
    {
      setNextLaterValue(written);
    }
    ++cycle_;
  }

protected:
  /// The kernel calls this when another program asks for the state, on a thread of the transport.
  void senImplWriteDynamicPropertiesToStream(sen::OutputStream& out) const override
  {
    EarlyWriterBase::senImplWriteDynamicPropertiesToStream(out);
    std::call_once(readOnce_, [this]() { stateRead_.set_value(); });
  }

private:
  int cycle_ = 0;
  mutable std::once_flag readOnce_;
  mutable std::promise<void> stateRead_;
};

SEN_EXPORT_CLASS(EarlyWriterImpl)

class EarlyReaderImpl final: public EarlyReaderBase
{
public:
  SEN_NOCOPY_NOMOVE(EarlyReaderImpl)

public:
  using EarlyReaderBase::EarlyReaderBase;
  ~EarlyReaderImpl() override = default;

public:
  void registered(sen::kernel::RegistrationApi& api) override
  {
    writers_ = api.selectAllFrom<EarlyWriterInterface>(
      "session.bus",
      [this](const auto& added)
      {
        for (auto* writer: added)
        {
          writer_ = writer;
          firstConfirmed_ = writer->getConfirmedValue();
          firstBestEffort_ = writer->getBestEffortValue();
          writer->onConfirmedValueChanged({this, [this]() { ++confirmedChanges_; }}).keep();
          writer->onBestEffortValueChanged({this, [this]() { ++bestEffortChanges_; }}).keep();
        }
      });
  }

  void update(sen::kernel::RunApi& /*api*/) override
  {
    if (writer_ == nullptr || writer_->getLaterValue() != written || hasSaid_)
    {
      return;
    }
    hasSaid_ = true;
    std::cout << "READER confirmed " << firstConfirmed_ << " then " << writer_->getConfirmedValue() << ", changes "
              << confirmedChanges_ << "; best effort " << firstBestEffort_ << " then " << writer_->getBestEffortValue()
              << ", changes " << bestEffortChanges_ << std::endl;
  }

private:
  std::shared_ptr<sen::Subscription<EarlyWriterInterface>> writers_;
  EarlyWriterInterface* writer_ = nullptr;
  int32_t firstConfirmed_ = 0;
  int32_t firstBestEffort_ = 0;
  int confirmedChanges_ = 0;
  int bestEffortChanges_ = 0;
  bool hasSaid_ = false;
};

SEN_EXPORT_CLASS(EarlyReaderImpl)

}  // namespace first_state
