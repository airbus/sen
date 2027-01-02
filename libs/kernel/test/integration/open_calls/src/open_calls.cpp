// === open_calls.cpp ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// Calls to an object of another process that are still open when the object or its process goes.

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/numbers.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_source.h"
#include "sen/core/obj/subscription.h"
#include "sen/kernel/component_api.h"

// generated code
#include "stl/open_calls.stl.h"

// spdlog
#include <spdlog/logger.h>
#include <spdlog/sinks/stdout_color_sinks.h>

// std
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <deque>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace open_calls
{

namespace
{

constexpr auto bus = "session.bus";
constexpr int aWhile = 30;  // cycles
constexpr auto answered = "answered";
constexpr auto connectionLost = "connection lost";
constexpr auto objectNotShown = "object no longer shown";
constexpr auto objectNotFound = "object not found";

/// What the office and the door of one process share.
struct Passage
{
  std::atomic_bool officeWaits {false};
  std::atomic_bool isOpen {false};
};

[[nodiscard]] Passage& passage()
{
  static Passage result;
  return result;
}

//--------------------------------------------------------------------------------------------------------------
// ClerkImpl
//--------------------------------------------------------------------------------------------------------------

class ClerkImpl final: public ClerkBase
{
public:
  SEN_NOCOPY_NOMOVE(ClerkImpl)

public:
  ClerkImpl(const std::string& name, std::function<void()> onAsked)
    : ClerkBase(name, sen::VarMap {}), onAsked_(std::move(onAsked))
  {
    setNextDesk(1U);
  }
  ~ClerkImpl() override = default;

  void answerAll()
  {
    for (auto& promise: std::exchange(asked_, {}))
    {
      promise.set_value(getDesk());
    }
  }

protected:
  void askImpl(std::promise<u32>&& promise) override
  {
    asked_.push_back(std::move(promise));
    onAsked_();
  }

private:
  std::function<void()> onAsked_;
  std::vector<std::promise<u32>> asked_;
};

}  // namespace

//--------------------------------------------------------------------------------------------------------------
// OfficeImpl
//--------------------------------------------------------------------------------------------------------------

class OfficeImpl final: public OfficeBase
{
public:
  SEN_NOCOPY_NOMOVE(OfficeImpl)

public:
  using OfficeBase::OfficeBase;
  ~OfficeImpl() override = default;

  void registered(sen::kernel::RegistrationApi& api) override
  {
    source_ = api.getSource(bus);
    bringBackImpl();
    callers_ = api.selectAllFrom<CallerInterface>(bus);
  }

protected:
  void answerImpl() override { clerk_->answerAll(); }
  void moveToImpl(u32 desk) override { clerk_->setNextDesk(desk); }
  void takeAwayImpl() override { source_->remove(clerk_); }
  void takeAwayAndWaitImpl() override
  {
    source_->remove(clerk_);
    waitForTheDoor();
  }
  void waitAndLetGoImpl() override
  {
    waitForTheDoor();
    source_->remove(clerk_);
    clerk_.reset();
  }
  void bringBackImpl() override
  {
    if (clerk_ == nullptr)
    {
      clerk_ = std::make_shared<ClerkImpl>("clerkOf" + getName(), [this]() { setNextAsked(++timesAsked_); });
    }
    source_->add(clerk_);
  }
  void askBackImpl() override
  {
    for (auto* caller: callers_->list.getObjects())
    {
      caller->hold({this, [](const sen::MethodResult<u32>& /*result*/) {}});
    }
  }
  void endProcessImpl() override { std::_Exit(EXIT_SUCCESS); }

private:
  /// Keeps this component inside its cycle.
  static void waitForTheDoor()
  {
    passage().officeWaits = true;
    while (!passage().isOpen.exchange(false))
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    passage().officeWaits = false;
  }

private:
  std::shared_ptr<sen::ObjectSource> source_;
  std::shared_ptr<sen::Subscription<CallerInterface>> callers_;
  std::shared_ptr<ClerkImpl> clerk_;
  u32 timesAsked_ = 0U;
};

SEN_EXPORT_CLASS(OfficeImpl)

//--------------------------------------------------------------------------------------------------------------
// DoorImpl
//--------------------------------------------------------------------------------------------------------------

class DoorImpl final: public DoorBase
{
public:
  SEN_NOCOPY_NOMOVE(DoorImpl)

public:
  using DoorBase::DoorBase;
  ~DoorImpl() override = default;

  void update(sen::kernel::RunApi& /*api*/) override { setNextOfficeWaits(passage().officeWaits); }

protected:
  void openImpl() override { passage().isOpen = true; }
};

SEN_EXPORT_CLASS(DoorImpl)

//--------------------------------------------------------------------------------------------------------------
// CallerImpl
//--------------------------------------------------------------------------------------------------------------

class CallerImpl final: public CallerBase
{
public:
  SEN_NOCOPY_NOMOVE(CallerImpl)

public:
  CallerImpl(const std::string& name, const sen::VarMap& args)
    : CallerBase(name, args), logger_(spdlog::stdout_color_mt("caller"))
  {
  }
  ~CallerImpl() override = default;

  void registered(sen::kernel::RegistrationApi& api) override
  {
    guests_ = api.getSource("local.guests");
    guest_ = std::make_shared<ClerkImpl>("guest", []() {});
    guests_->add(guest_);

    waitFor("the clerks of both offices",
            [this]()
            { return countOf(offices_) == 2U && countOf(doors_) == 1U && countOf(clerksAtTheFirstDesk_) == 2U; });

    aKeptObjectLeavesTheOnlyQuery();
    theObjectLeavesTheOnlyQuery();

    tell([this]() { wantsAnotherQuery_ = true; });
    waitFor("the clerks of the other query", [this]() { return clerks_ != nullptr && countOf(clerks_) == 2U; });
    anotherQueryShowsTheObject();
    theObjectIsTakenAway();
    theCallComesWhenTheObjectIsTakenAway();
    theCallWaitsWhenTheObjectIsTakenAway();
    theProcessEnds();
    theProcessOfAKeptObjectEnds();
  }

  void update(sen::kernel::RunApi& api) override
  {
    if (offices_ == nullptr)
    {
      offices_ = api.selectAllFrom<OfficeInterface>(bus);
      doors_ = api.selectAllFrom<DoorInterface>(bus);
      clerksAtTheFirstDesk_ =
        api.selectFrom<ClerkInterface>(bus, "SELECT open_calls.Clerk FROM session.bus WHERE desk = 1");
    }
    if (std::exchange(wantsAnotherQuery_, false))
    {
      clerks_ = api.selectAllFrom<ClerkInterface>(bus);
    }
    if (steps_.empty())
    {
      return;
    }
    auto& step = steps_.front();
    if (!step.begun)
    {
      logger_->info("{}", step.what);
      setNextWaitsFor(step.what);
      step.begun = true;
      step.begin();
    }
    ++step.cycles;
    if (!step.isOver(step.cycles))
    {
      return;
    }
    steps_.pop_front();
    if (failed_ || steps_.empty())
    {
      steps_.clear();
      kept_.reset();
      api.requestKernelStop(failed_ ? EXIT_FAILURE : EXIT_SUCCESS);
    }
  }

protected:
  void holdImpl(std::promise<u32>&& promise) override { held_.push_back(std::move(promise)); }

private:
  struct Step
  {
    std::string what;
    std::function<void()> begin;
    std::function<bool(int cycles)> isOver;
    bool begun = false;
    int cycles = 0;
  };

  void aKeptObjectLeavesTheOnlyQuery()
  {
    keep();
    call([this]() { return keptClerk_; }, "office1");
    moveTo("office1", 2U, 1U);
    expectNoAnswer();
    tell([this]() { office("office1")->answer(); });
    expectAnswer(answered);
    moveTo("office1", 1U, 2U);
    tell([this]() { kept_.reset(); });
  }

  void theObjectLeavesTheOnlyQuery()
  {
    call([this]() { return clerkOf("office2"); }, "office2");
    moveTo("office2", 2U, 1U);
    expectAnswer(objectNotShown);
    tell([this]() { office("office2")->answer(); });
    expectNoAnswer();
    moveTo("office2", 1U, 2U);
  }

  void anotherQueryShowsTheObject()
  {
    call([this]() { return clerkOf("office1"); }, "office1");
    moveTo("office1", 2U, 1U);
    expectNoAnswer();
    tell([this]() { office("office1")->answer(); });
    expectAnswer(answered);
    moveTo("office1", 1U, 2U);
  }

  void theObjectIsTakenAway()
  {
    callForAGuestThatGoes();
    call([this]() { return clerkOf("office1"); }, "office1");
    tell([this]() { office("office1")->takeAway(); });
    expectAnswer(objectNotShown);
    tell([this]() { office("office1")->answer(); });
    expectNoAnswer();
    bringBack();
  }

  /// The object is still shown here, and its office waits inside the cycle that takes it away.
  void theCallComesWhenTheObjectIsTakenAway()
  {
    keep();
    tell([this]() { office("office1")->takeAwayAndWait(); });
    callAndOpenTheDoor();
    expectAnswer(objectNotFound);
    waitFor("the clerk to go", [this]() { return countOf(clerks_) == 1U; });
    bringBack();
  }

  /// The call has reached the office when that takes the object away and lets go of it.
  void theCallWaitsWhenTheObjectIsTakenAway()
  {
    keep();
    tell([this]() { office("office1")->waitAndLetGo(); });
    callAndOpenTheDoor();
    expectAnswer(objectNotFound);
    waitFor("the clerk to go", [this]() { return countOf(clerks_) == 1U; });
    bringBack();
  }

  /// The process that ends has an open call here too.
  void theProcessEnds()
  {
    tell([this]() { office("office2")->askBack(); });
    waitFor("the call of the office", [this]() { return !held_.empty(); });
    call([this]() { return clerkOf("office2"); }, "office2");
    tell([this]() { office("office2")->endProcess(); });
    expectAnswer(connectionLost);
    expectNoAnswer();
  }

  /// No query shows the object when its process ends.
  void theProcessOfAKeptObjectEnds()
  {
    keep();
    tell(
      [this]()
      {
        clerks_.reset();
        clerksAtTheFirstDesk_.reset();
      });
    call([this]() { return keptClerk_; }, "office1");
    tell([this]() { office("office1")->endProcess(); });
    expectAnswer(connectionLost);
    expectNoAnswer();
    tell([this]() { check(!guestIsAnswered_); });
  }

private:
  template <typename Subscription>
  [[nodiscard]] static std::size_t countOf(const Subscription& subscription)
  {
    return subscription->list.getObjects().size();
  }

  template <typename Subscription>
  [[nodiscard]] static auto* find(const Subscription& subscription, const std::string& name)
  {
    const auto& objects = subscription->list.getObjects();
    const auto itr = std::find_if(
      objects.begin(), objects.end(), [&name](const auto* object) { return object->asObject().getName() == name; });
    SEN_ASSERT(itr != objects.end());
    return *itr;
  }

  [[nodiscard]] OfficeInterface* office(const std::string& name) const { return find(offices_, name); }
  [[nodiscard]] ClerkInterface* clerkOf(const std::string& name) const
  {
    return find(clerksAtTheFirstDesk_, "clerkOf" + name);
  }
  [[nodiscard]] DoorInterface* door() const { return find(doors_, "door"); }

  void tell(std::function<void()> action)
  {
    steps_.push_back({"tells an office or lets go", std::move(action), [](int) { return true; }});
  }

  void waitFor(std::string what, std::function<bool()> condition)
  {
    steps_.push_back(
      {"waits for " + std::move(what), []() {}, [condition = std::move(condition)](int) { return condition(); }});
  }

  void moveTo(const std::string& name, u32 desk, std::size_t atTheFirstDesk)
  {
    tell([this, name, desk]() { office(name)->moveTo(desk); });
    waitFor("the clerk to be at the other desk",
            [this, atTheFirstDesk]() { return countOf(clerksAtTheFirstDesk_) == atTheFirstDesk; });
  }

  void bringBack()
  {
    tell([this]() { office("office1")->bringBack(); });
    waitFor("the clerk to come back",
            [this]() { return countOf(clerks_) == 2U && countOf(clerksAtTheFirstDesk_) == 2U; });
  }

  void keep()
  {
    tell(
      [this]()
      {
        keptClerk_ = clerkOf("office1");
        kept_ = keptClerk_->asObject().shared_from_this();
      });
  }

  /// The door hears that it shall open after the clerk's office has got the call.
  void callAndOpenTheDoor()
  {
    waitFor("the office to wait", [this]() { return door()->getOfficeWaits(); });
    tell(
      [this]()
      {
        ask(keptClerk_);
        door()->open();
      });
    waitFor("the office to go on", [this]() { return !door()->getOfficeWaits(); });
  }

  /// A callback of an object that is gone when its call ends.
  void callForAGuestThatGoes()
  {
    tell(
      [this]()
      {
        askedBefore_ = office("office1")->getAsked();
        clerkOf("office1")->ask(
          {guest_.get(), [this](const sen::MethodResult<u32>& /*result*/) { guestIsAnswered_ = true; }});
        guests_->remove(guest_);
        goneGuest_ = guest_;
        guest_.reset();
      });
    waitFor("the guest to go",
            [this]() { return goneGuest_.expired() && office("office1")->getAsked() > askedBefore_; });
  }

  /// Calls and waits until the clerk has got the call.
  void call(std::function<ClerkInterface*()> clerk, const std::string& name)
  {
    steps_.push_back({"asks the clerk of " + name,
                      [this, clerk = std::move(clerk), name]()
                      {
                        askedBefore_ = office(name)->getAsked();
                        ask(clerk());
                      },
                      [this, name](int) { return office(name)->getAsked() > askedBefore_; }});
  }

  void ask(ClerkInterface* clerk)
  {
    clerk->ask({this, [this](const sen::MethodResult<u32>& result) { noteAnswer(result); }});
  }

  void expectAnswer(const std::string& answer)
  {
    steps_.push_back({"waits for one answer: " + answer,
                      []() {},
                      [this, answer](int)
                      {
                        if (answers_.empty())
                        {
                          return false;
                        }
                        check(answers_.size() == 1U && answers_.front() == answer);
                        answers_.clear();
                        return true;
                      }});
  }

  void expectNoAnswer()
  {
    steps_.push_back({"expects no answer",
                      []() {},
                      [this](int cycles)
                      {
                        check(answers_.empty());
                        return failed_ || cycles >= aWhile;
                      }});
  }

  void noteAnswer(const sen::MethodResult<u32>& result)
  {
    if (result.isOk())
    {
      answers_.emplace_back(answered);
      return;
    }
    try
    {
      std::rethrow_exception(result.getError());
    }
    catch (const std::exception& error)
    {
      answers_.emplace_back(error.what());
    }
  }

  void check(bool condition)
  {
    if (!condition)
    {
      logger_->error("not so, {} answers came, the last one: {}",
                     answers_.size(),
                     answers_.empty() ? std::string("none") : answers_.back());
      failed_ = true;
    }
  }

private:
  std::shared_ptr<spdlog::logger> logger_;
  std::shared_ptr<sen::Subscription<OfficeInterface>> offices_;
  std::shared_ptr<sen::Subscription<ClerkInterface>> clerks_;
  std::shared_ptr<sen::Subscription<ClerkInterface>> clerksAtTheFirstDesk_;
  std::shared_ptr<sen::Subscription<DoorInterface>> doors_;
  std::shared_ptr<sen::ObjectSource> guests_;
  std::shared_ptr<ClerkImpl> guest_;
  std::weak_ptr<ClerkImpl> goneGuest_;
  bool guestIsAnswered_ = false;
  bool wantsAnotherQuery_ = false;
  std::vector<std::promise<u32>> held_;
  ClerkInterface* keptClerk_ = nullptr;
  std::shared_ptr<sen::Object> kept_;
  u32 askedBefore_ = 0U;
  std::vector<std::string> answers_;
  std::deque<Step> steps_;
  bool failed_ = false;
};

SEN_EXPORT_CLASS(CallerImpl)

}  // namespace open_calls
