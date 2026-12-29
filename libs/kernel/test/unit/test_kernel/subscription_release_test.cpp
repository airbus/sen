// === subscription_release_test.cpp ===================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/obj/interest.h"
#include "sen/core/obj/object_mux.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/kernel_config.h"
#include "sen/kernel/test_kernel.h"

// kernel
#include "local_participant.h"

// gtest
#include <gtest/gtest.h>

// std
#include <chrono>
#include <memory>
#include <string>
#include <utility>

namespace
{

/// Two components on one bus. The subscriber asks for the objects of the publisher.
class TwoParticipants
{
public:
  SEN_NOCOPY_NOMOVE(TwoParticipants)

  TwoParticipants()
  {
    sen::kernel::KernelConfig config;
    load(config, publisherComponent_, "publisher", publisher);
    load(config, subscriberComponent_, "subscriber", subscriber);
    kernel_ = std::make_unique<sen::kernel::TestKernel>(std::move(config));
    kernel_->step();
  }

  ~TwoParticipants()
  {
    publisher.reset();
    subscriber.reset();
  }

  /// True while a listener is registered to receive what the publisher publishes.
  [[nodiscard]] bool publisherHasListeners() const
  {
    auto participant = std::static_pointer_cast<sen::kernel::impl::LocalParticipant>(publisher);
    return participant->getIncomingInterestManager().hasActiveListeners();
  }

  [[nodiscard]] std::shared_ptr<sen::Interest> makeInterest() const
  {
    return sen::Interest::make("SELECT * FROM local.test", kernel_->getTypes());
  }

public:
  std::shared_ptr<sen::ObjectSource> publisher;
  std::shared_ptr<sen::ObjectSource> subscriber;

private:
  static void load(sen::kernel::KernelConfig& config,
                   sen::kernel::TestComponent& component,
                   const std::string& name,
                   std::shared_ptr<sen::ObjectSource>& source)
  {
    component.onInit(
      [&source](sen::kernel::InitApi&& api) -> sen::kernel::PassResult
      {
        source = api.getSource("local.test");
        return sen::kernel::done();
      });
    component.onRun([](auto& api) { return api.execLoop(std::chrono::seconds(1), []() {}); });

    sen::kernel::KernelConfig::ComponentToLoad toLoad;
    toLoad.component.instance = &component;
    toLoad.component.info.name = name;
    toLoad.config.group = 2U;
    config.addToLoad(std::move(toLoad));
  }

private:
  sen::kernel::TestComponent publisherComponent_;
  sen::kernel::TestComponent subscriberComponent_;
  std::unique_ptr<sen::kernel::TestKernel> kernel_;
};

}  // namespace

/// @test
/// Unregisters from the publisher as soon as the last subscriber of an interest leaves. The kernel frees the proxy
/// manager later, on any thread, so a publisher that still pointed at it could free it while using it.
TEST(SubscriptionRelease, removingASubscriberUnregistersFromThePublisherAtOnce)
{
  TwoParticipants participants;
  sen::ObjectMux mux;

  participants.subscriber->addSubscriber(participants.makeInterest(), &mux, true);
  ASSERT_TRUE(participants.publisherHasListeners());

  participants.subscriber->removeSubscriber(&mux, false);
  EXPECT_FALSE(participants.publisherHasListeners());
}

/// @test
/// Does the same when the subscriber leaves one interest, and only after the last subscriber of it has gone.
TEST(SubscriptionRelease, removingTheLastSubscriberOfAnInterestUnregistersFromThePublisher)
{
  TwoParticipants participants;
  sen::ObjectMux first;
  sen::ObjectMux second;
  const auto interest = participants.makeInterest();

  participants.subscriber->addSubscriber(interest, &first, true);
  participants.subscriber->addSubscriber(interest, &second, true);

  participants.subscriber->removeSubscriber(interest, &first, false);
  EXPECT_TRUE(participants.publisherHasListeners());

  participants.subscriber->removeSubscriber(interest, &second, false);
  EXPECT_FALSE(participants.publisherHasListeners());
}
