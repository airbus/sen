// === owned.cpp =======================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// implementation
#include "bounded_writer.h"
#include "counts.h"
#include "exports.h"
#include "handles.h"
#include "held_handles.h"
#include "intrusive_list.h"
#include "last_error.h"
#include "objects.h"
#include "owned.h"
#include "packages.h"
#include "sources.h"

// sen
#include "sen/core/base/compiler_macros.h"
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/native_object.h"
#include "sen/kernel/component_api.h"

// spdlog
#include <spdlog/spdlog.h>

// std
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen::c::impl::BindingLink;
using sen::c::impl::bodiesOf;
using sen::c::impl::constructorTypesOf;
using sen::c::impl::decodesAs;
using sen::c::impl::fail;
using sen::c::impl::guard;
using sen::c::impl::InsideSen;
using sen::c::impl::ObjectRecord;
using sen::c::impl::OwnedState;
using sen::c::impl::SourceRecord;

/// Where a method body writes its return value, on the stack of the call that runs the body.
class SinkRecord final
{
  SEN_NOCOPY_NOMOVE(SinkRecord)

public:
  explicit SinkRecord(const sen::Method& method) noexcept: method_(method) {}
  ~SinkRecord() = default;

public:
  [[nodiscard]] sen_status write(const uint8_t* bytes, size_t len)
  {
    if (written_)
    {
      return fail(SEN_E_STATE, "a body writes its return value once");
    }
    const sen::ConstTypeHandle<> type = method_.getReturnType();
    if (type->isVoidType())
    {
      if (len != 0U)
      {
        return fail(SEN_E_TYPE_MISMATCH, "a method that returns nothing takes no return value");
      }
      written_ = true;
      return SEN_OK;
    }

    // The glue reads the value with the typed reader, once; a value that does not decode fails the call.
    bytes_.assign(bytes, bytes + len);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    written_ = true;
    return SEN_OK;
  }

  [[nodiscard]] bool written() const noexcept { return written_; }
  [[nodiscard]] std::vector<uint8_t> take() noexcept { return std::move(bytes_); }

private:
  const sen::Method& method_;
  std::vector<uint8_t> bytes_;
  bool written_ = false;
};

/// The sink of the body running on this thread, the only one a write may reach, and the handle it was given: a number
/// counted per call across the process, so a handle kept from another call never matches, where a frame's address can.
thread_local SinkRecord* liveSink = nullptr;
thread_local uint64_t liveSinkHandle = 0U;
std::atomic<uint64_t> sinkHandles {0U};

[[nodiscard]] sen_sink toSinkHandle(uint64_t handle) noexcept
{
  // NOLINTNEXTLINE(performance-no-int-to-ptr,cppcoreguidelines-pro-type-reinterpret-cast)
  return reinterpret_cast<sen_sink>(static_cast<uintptr_t>(handle));
}

/// The number a deferred body's answer is known by, counted across the process as a sink's handle is, so a number
/// answered already or given to another call never matches a held one.
std::atomic<uint64_t> answerNumbers {0U};

[[nodiscard]] sen_deferred toAnswerHandle(uint64_t number) noexcept
{
  // NOLINTNEXTLINE(performance-no-int-to-ptr,cppcoreguidelines-pro-type-reinterpret-cast)
  return reinterpret_cast<sen_deferred>(static_cast<uintptr_t>(number));
}

[[nodiscard]] uint64_t answerNumberOf(sen_deferred answer) noexcept
{
  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return static_cast<uint64_t>(reinterpret_cast<uintptr_t>(answer));
}

[[nodiscard]] std::string lastErrorOr(const char* fallback)
{
  const char* text = sen_last_error();
  return text != nullptr && *text != '\0' ? std::string(text) : std::string(fallback);
}

/// Whether the kernel knows a class of that id, for one no linked package declares.
[[nodiscard]] bool kernelKnowsClass(const sen::CustomTypeRegistry& types, uint32_t classId)
{
  for (const auto& entry: types.getAll())
  {
    const sen::ClassType* klass = entry.second->asClassType();
    if (klass != nullptr && klass->getId().get() == classId)
    {
      return true;
    }
  }
  return false;
}

/// Every entry that takes an owned handle starts here: the handle, the record's check, then that the binding still
/// holds it as an owned object.
[[nodiscard]] sen_status enterOwned(sen_object owned, ObjectRecord** record, OwnedState** state)
{
  if (owned == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "owned is required");
  }
  *record = sen::c::impl::toObjectRecord(owned);
  if (const sen_status checked = (*record)->checkRunnerEntry(); checked != SEN_OK)
  {
    return checked;
  }
  *state = (*record)->owned();
  if (*state == nullptr || !(*state)->bindingHolds)
  {
    return fail(SEN_E_NOT_OWNED, "the handle is not an owned object's");
  }
  return SEN_OK;
}

/// The property an owned object's class declares under the id, parents' included.
[[nodiscard]] const sen::Property* propertyOf(const OwnedState& state, uint32_t propertyId)
{
  return state.object->getClass()->searchPropertyById(sen::MemberHash {propertyId});
}

/// One property of an owned object as the glue writes it, its next value or its current one. Throws what the glue
/// throws, which the entry's guard answers.
[[nodiscard]] sen_status readOwned(sen_object owned,
                                   uint32_t propertyId,
                                   uint8_t* out,
                                   size_t cap,
                                   size_t* needed,
                                   bool current)
{
  if (out == nullptr || needed == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "out and needed are required");
  }
  *needed = 0U;
  ObjectRecord* record = nullptr;
  OwnedState* state = nullptr;
  if (const sen_status checked = enterOwned(owned, &record, &state); checked != SEN_OK)
  {
    return checked;
  }
  if (propertyOf(*state, propertyId) == nullptr)
  {
    return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no property with that id");
  }

  sen::c::impl::BoundedWriter writer(out, cap);
  sen::OutputStream stream(writer);
  if (current)
  {
    state->glue->current(*state->object, propertyId, stream);
  }
  else
  {
    state->glue->staged(*state->object, propertyId, stream);
  }
  *needed = writer.needed();
  if (writer.overflowed())
  {
    return fail(SEN_E_BUFFER_TOO_SMALL, "the buffer is too short for this value");
  }

  sen::c::impl::clearLastError();
  return SEN_OK;
}

/// The handles of a batch, each an owned object of the source's owner; every refusal is answered before anything moves.
[[nodiscard]] sen_status enterBatch(sen_source source,
                                    const sen_object* owned,
                                    size_t count,
                                    SourceRecord** sourceRecord,
                                    std::vector<OwnedState*>* states)
{
  if (source == nullptr || (owned == nullptr && count != 0U))
  {
    return fail(SEN_E_INVALID_ARGUMENT, "source is required, and owned when count is not zero");
  }
  *sourceRecord = sen::c::impl::toSourceRecord(source);
  if (const sen_status checked = (*sourceRecord)->owner().checkRunnerEntry(); checked != SEN_OK)
  {
    return checked;
  }
  if ((*sourceRecord)->owner().heldHandles().isReleasing())
  {
    return fail(SEN_E_STATE, "the host is releasing what it holds, and publishes or removes nothing more");
  }
  if (sen::c::impl::insideAccepts())
  {
    return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
  }
  if ((*sourceRecord)->owner().heldHandles().isGivingRefusals())
  {
    return fail(SEN_E_STATE, "nothing is published or removed inside on_publication_refused: that is the next cycle's");
  }
  if ((*sourceRecord)->isReleased())
  {
    return fail(SEN_E_STATE, "the source has been released");
  }

  states->reserve(count);
  for (size_t at = 0U; at < count; ++at)
  {
    sen_object handle = owned[at];
    if (handle == nullptr)
    {
      return fail(SEN_E_INVALID_ARGUMENT, "a batch holds no null handle");
    }
    ObjectRecord* record = sen::c::impl::toObjectRecord(handle);
    if (record->isPipelineRoot())
    {
      return fail(SEN_E_REFUSED, "an object a pipeline built is its pipeline's, and is published on no source");
    }
    OwnedState* state = record->isDetached() ? nullptr : record->owned();
    if (state == nullptr || !state->bindingHolds || &record->owner() != &(*sourceRecord)->owner())
    {
      return fail(SEN_E_NOT_OWNED, "a handle of the batch is not this component's owned object");
    }
    if (state->removed)
    {
      return fail(SEN_E_DETACHED, "an object of the batch was removed from its source");
    }
    if (std::find(states->begin(), states->end(), state) != states->end())
    {
      return fail(SEN_E_REFUSED, "an object appears twice in the batch");
    }
    if (state->inside != InsideSen::nothing)
    {
      return fail(SEN_E_STATE, "Sen is adding, removing or running a hook of an object of the batch");
    }
    states->push_back(state);
  }
  return SEN_OK;
}

/// The held answer an entry gives or fails, by its owned object and the number its body was given. The record's
/// check answers DETACHED once the object has left its source or its owner has been released, which failed its answers.
[[nodiscard]] sen_status enterAnswer(sen_object owned,
                                     sen_deferred answer,
                                     std::unique_ptr<sen::c::DeferredAnswer>* held)
{
  if (answer == nullptr)
  {
    return fail(SEN_E_INVALID_ARGUMENT, "answer is required");
  }
  ObjectRecord* record = nullptr;
  OwnedState* state = nullptr;
  if (const sen_status checked = enterOwned(owned, &record, &state); checked != SEN_OK)
  {
    return checked;
  }
  *held = state->link->takeAnswer(answerNumberOf(answer));
  if (*held == nullptr)
  {
    return fail(SEN_E_STATE, "the answer has been given or failed already, or is not this object's");
  }
  return SEN_OK;
}

[[nodiscard]] std::vector<std::shared_ptr<sen::NativeObject>> objectsOf(const std::vector<OwnedState*>& states)
{
  std::vector<std::shared_ptr<sen::NativeObject>> objects;
  objects.reserve(states.size());
  for (const OwnedState* state: states)
  {
    objects.push_back(state->object);
  }
  return objects;
}

/// Whether an accepts hook runs on this thread: one at most, since nothing that could start another runs inside it.
thread_local int acceptsDepth = 0;

/// Marks a batch for the length of one of Sen's calls on it: Sen's runner is not re-entrant for the same object.
class SenCall final
{
  SEN_NOCOPY_NOMOVE(SenCall)

public:
  SenCall(std::vector<OwnedState*> states, InsideSen call) noexcept: states_(std::move(states))
  {
    for (OwnedState* state: states_)
    {
      state->inside = call;
    }
  }

  ~SenCall()
  {
    for (OwnedState* state: states_)
    {
      state->inside = InsideSen::nothing;
    }
  }

private:
  std::vector<OwnedState*> states_;
};

/// An object the binding released and nobody publishes: its binding side ends and its owner lets go of it; a
/// registration may still hold the record. The state is gone when this returns.
void forget(OwnedState* state)
{
  ObjectRecord* record = state->record;
  state->link->sever(sen::MethodCallErrorReason::objectRemoved);
  record->clearOwned();
  record->owner().eraseOwned(state);
  record->dropOwner();
}

/// Takes each object off the source in a remove of its own, so a hook that fails stops none of the others. The first
/// failure is kept, unless one is kept already.
void removeEach(const SourceRecord& source,
                const std::vector<OwnedState*>& states,
                std::exception_ptr& failure) noexcept
{
  for (OwnedState* state: states)
  {
    try
    {
      auto objects = objectsOf({state});
      source.source()->remove(objects);
    }
    catch (...)
    {
      if (failure == nullptr)
      {
        failure = std::current_exception();
      }
    }
  }
}

}  // namespace

namespace sen::c::impl
{

bool insideAccepts() noexcept { return acceptsDepth != 0; }

std::vector<const sen::Method*> bodiesOf(const sen::ClassType& klass)
{
  std::vector<const sen::Method*> result;
  for (const auto& method: klass.getMethods(sen::ClassType::SearchMode::includeParents))
  {
    if (!method->getLocalOnly())
    {
      result.push_back(method.get());
    }
  }
  return result;
}

bool decodesAs(const uint8_t* bytes, size_t len, const std::vector<const sen::Type*>& types)
{
  sen::InputStream in(sen::Span<const uint8_t>(bytes, len));
  try
  {
    for (const sen::Type* type: types)
    {
      sen::Var value;
      sen::impl::readFromStream(value, in, *type);
    }
  }
  catch (const std::exception&)
  {
    return false;
  }
  return in.atEnd();
}

std::vector<const sen::Type*> constructorTypesOf(const sen::ClassType& klass)
{
  std::vector<const sen::Type*> result;
  if (const sen::Method* constructor = klass.getConstructor(); constructor != nullptr)
  {
    for (const auto& arg: constructor->getArgs())
    {
      result.push_back(arg.type.type());
    }
  }
  return result;
}

//--------------------------------------------------------------------------------------------------------------
// BindingLink
//--------------------------------------------------------------------------------------------------------------

BindingLink::BindingLink(const sen_impl_table& table, std::vector<const sen::Method*> methods)
  : table_(table), methods_(std::move(methods))
{
  if (table.methods != nullptr)
  {
    bodies_.assign(table.methods, table.methods + table.method_count);  // NOLINT
  }
  table_.methods = nullptr;
}

BindingLink::~BindingLink()
{
  // An object a pipeline built goes when the pipeline lets go of it, and its binding side with it.
  if (pipelineOwner_ != nullptr)
  {
    sever(sen::MethodCallErrorReason::objectRemoved);
    pipelineOwner_->objectDestroyed();
  }
}

void BindingLink::sever(sen::MethodCallErrorReason why) noexcept { severWithoutFree(why).run(); }

PendingFree BindingLink::severWithoutFree(sen::MethodCallErrorReason why) noexcept
{
  if (severed_)
  {
    return {};
  }
  severed_ = true;
  severedWhy_ = why;
  failHeldAnswers(why);  // nothing can answer them from here on, so their callers are told why now
  return {std::exchange(table_.user_free, nullptr), std::exchange(table_.user, nullptr)};
}

void BindingLink::failHeldAnswers(sen::MethodCallErrorReason why) noexcept
{
  auto held = std::move(held_);
  held_.clear();
  counts().heldAnswers.fetch_sub(held.size());
  for (auto& entry: held)
  {
    entry.second->fail(std::make_exception_ptr(sen::MethodCallError(why)));
  }
}

sen_status BindingLink::runReleased() noexcept
{
  if (severed_ || table_.released == nullptr)
  {
    return SEN_OK;
  }
  clearLastError();
  const RunnerMark mark(onAPipeline());
  return table_.released(table_.user, self_);
}

std::unique_ptr<sen::c::DeferredAnswer> BindingLink::takeAnswer(uint64_t number) noexcept
{
  const auto found = held_.find(number);
  if (found == held_.end())
  {
    return nullptr;
  }
  std::unique_ptr<sen::c::DeferredAnswer> answer = std::move(found->second);
  held_.erase(found);
  counts().heldAnswers.fetch_sub(1U);
  return answer;
}

void BindingLink::lifecycle(Lifecycle hook)
{
  // The runner gives the object its queues just before registered() and takes them just before unregistered().
  if (hook == Lifecycle::registered || hook == Lifecycle::unregistered)
  {
    registeredInSen_ = hook == Lifecycle::registered;
  }
  if (severed_)
  {
    return;
  }
  sen_lifecycle_fn fn = nullptr;
  bool fromLoop = true;  // registered and unregistered run inside an add or a remove, which marks the object
  switch (hook)
  {
    case Lifecycle::registered:
      fn = table_.registered;
      fromLoop = false;
      break;
    case Lifecycle::update:
      fn = table_.update;
      break;
    case Lifecycle::unregistered:
      fn = table_.unregistered;
      fromLoop = false;
      break;
    case Lifecycle::preDrain:
      fn = table_.pre_drain;
      break;
    case Lifecycle::preCommit:
      fn = table_.pre_commit;
      break;
  }
  if (fn == nullptr)
  {
    return;
  }
  OwnedState* state = fromLoop ? toObjectRecord(self_)->owned() : nullptr;
  if (state != nullptr)
  {
    state->inside = InsideSen::loop;  // a hook cannot remove the object it runs for, so the state outlives the call
  }
  const RunnerMark mark(onAPipeline());
  insideHook_ = true;
  fn(table_.user, self_);
  insideHook_ = false;
  if (state != nullptr)
  {
    state->inside = InsideSen::nothing;
  }
  if (!hookFailure_.empty())
  {
    std::string text;
    text.swap(hookFailure_);
    throw std::runtime_error(text);
  }
}

void BindingLink::lifecycleWithApi(Lifecycle hook,
                                   sen::kernel::RegistrationApi* registration,
                                   sen::kernel::RunApi* run,
                                   sen::TimeStamp time)
{
  // Only the root of a pipeline's object has an owner of its own: a child shares its parent's held handles, whose cycle
  // step the parent runs, and a component's objects have the component's.
  if (pipelineOwner_ == nullptr)
  {
    lifecycle(hook);
    return;
  }
  const RunnerMark mark(true);  // the cycle step's completions and the release's hooks run inside
  switch (hook)
  {
    case Lifecycle::registered:
      if (!pipelineOwner_->enterRegistered())
      {
        // A pipeline never adds its objects again, so a second registered is Sen's mistake: it runs no hook.
        spdlog::error("'{}', an object a pipeline built, was registered a second time; that one is refused",
                      toObjectRecord(self_)->object().getName());
        return;
      }
      pipelineOwner_->keepRegistrationApi(registration);
      lifecycle(hook);
      // A read-only static is set until the add returns, and no hook of the object runs in the add after this one.
      toObjectRecord(self_)->owned()->staticsSealed = true;
      return;
    case Lifecycle::update:
      if (pipelineOwner_->isRegistered())
      {
        pipelineOwner_->keepRunApi(run);
        pipelineOwner_->heldHandles().cycleStep(time, pipelineOwner_->failedFlag());
      }
      lifecycle(hook);
      return;
    case Lifecycle::unregistered:
    {
      if (!pipelineOwner_->isRegistered())
      {
        return;  // the second registered was refused, so its unregistered has nothing to end
      }
      // Everything is still live in the hook; then the release, whether the hook returned, threw, or was never given;
      // then the binding's released hook. The first failure of the three is thrown into Sen after all have run.
      std::exception_ptr failure;
      try
      {
        lifecycle(hook);
      }
      catch (...)
      {
        failure = std::current_exception();
      }
      pipelineOwner_->releaseHandles(*this, failure);
      if (const sen_status status = runReleased(); status != SEN_OK && failure == nullptr)
      {
        failure =
          std::make_exception_ptr(std::runtime_error(lastErrorOr("the released hook failed and gave no message")));
      }
      if (failure != nullptr)
      {
        std::rethrow_exception(failure);
      }
      return;
    }
    case Lifecycle::preDrain:
    case Lifecycle::preCommit:
      lifecycle(hook);
      return;
  }
}

bool BindingLink::onAPipeline() const noexcept
{
  return pipelineOwner_ != nullptr ||
         (self_ != nullptr && toObjectRecord(self_)->owner().kind() == OwnerKind::pipelineObject);
}

sen_status BindingLink::failHook(const char* what)
{
  if (!onAPipeline())
  {
    return fail(SEN_E_UNSUPPORTED, "a component's object reports a hook's failure with sen_component_report_failure");
  }
  if (!insideHook_)
  {
    return fail(SEN_E_STATE, "a hook's failure is reported from inside the hook");
  }
  hookFailure_ =
    what != nullptr && *what != '\0' ? std::string(what) : std::string("a hook failed and gave no message");
  return SEN_OK;
}

bool BindingLink::acceptsAnyValue() const noexcept { return !severed_ && table_.accepts == nullptr; }

bool BindingLink::accepts(uint32_t propertyId, sen::Span<const uint8_t> value) const
{
  // A hook nobody wrote accepts, as the generated base does; a binding side that has ended accepts nothing.
  if (severed_)
  {
    return false;
  }
  if (table_.accepts == nullptr)
  {
    return true;
  }
  const RunnerMark mark(onAPipeline());
  ++acceptsDepth;
  const sen_bool verdict = table_.accepts(table_.user, self_, propertyId, value.data(), value.size());
  --acceptsDepth;
  return verdict != 0U;
}

sen_method_fn BindingLink::bodyAt(std::size_t slot, const sen::Method*& method) const
{
  method = slot < methods_.size() ? methods_[slot] : nullptr;
  if (method == nullptr)
  {
    throw std::logic_error("the glue asked for a method body this class does not have");
  }
  if (severed_)
  {
    // Cut loose by its removal or its component's stop: the call is told which, in Sen's own words for it.
    throw sen::MethodCallError(severedWhy_);
  }
  const sen_method_fn body = slot < bodies_.size() ? bodies_[slot] : nullptr;
  if (body == nullptr)
  {
    throw std::runtime_error(std::string(method->getName()) + " has no implementation in this process");
  }
  return body;
}

std::vector<uint8_t> BindingLink::call(std::size_t slot, const std::vector<uint8_t>& args) const
{
  const sen::Method* method = nullptr;
  const sen_method_fn body = bodyAt(slot, method);

  SinkRecord sink(*method);
  SinkRecord* const outer = liveSink;
  const uint64_t outerHandle = liveSinkHandle;
  liveSink = &sink;
  liveSinkHandle = sinkHandles.fetch_add(1U) + 1U;
  clearLastError();
  const RunnerMark mark(onAPipeline());
  const sen_status status = body(table_.user, self_, args.data(), args.size(), toSinkHandle(liveSinkHandle));
  liveSink = outer;
  liveSinkHandle = outerHandle;
  if (status != SEN_OK)
  {
    throw std::runtime_error(lastErrorOr("the body failed and gave no message"));
  }
  if (!sink.written() && !method->getReturnType()->isVoidType())
  {
    throw std::runtime_error(std::string(method->getName()) + " returned without writing its value");
  }
  return sink.take();
}

void BindingLink::callDeferred(std::size_t slot,
                               const std::vector<uint8_t>& args,
                               std::unique_ptr<sen::c::DeferredAnswer> answer)
{
  const sen::Method* method = nullptr;
  const sen_method_fn body = bodyAt(slot, method);

  // Held before the body runs, so the body may answer inside it.
  const uint64_t number = answerNumbers.fetch_add(1U) + 1U;
  held_.emplace(number, std::move(answer));
  counts().heldAnswers.fetch_add(1U);

  clearLastError();
  const auto deferredBody = reinterpret_cast<sen_deferred_fn>(body);  // NOLINT: the table's one type, as sen.h says
  const RunnerMark mark(onAPipeline());
  const sen_status status = deferredBody(table_.user, self_, args.data(), args.size(), toAnswerHandle(number));
  if (status != SEN_OK)
  {
    // Sen answers the caller with this throw at once, so the answer is not the binding's to give.
    const std::string text = lastErrorOr("the body failed and gave no message");
    std::ignore = takeAnswer(number);
    throw std::runtime_error(text);
  }
}

void BindingLink::publicationRefused(int32_t reason, const std::string& detail)
{
  if (severed_ || table_.on_publication_refused == nullptr)
  {
    return;
  }
  const RunnerMark mark(onAPipeline());
  table_.on_publication_refused(table_.user, self_, reason, detail.c_str());
}

bool BindingLink::wantsPreDrainOrPreCommit() const noexcept
{
  return table_.pre_drain != nullptr || table_.pre_commit != nullptr;
}

//--------------------------------------------------------------------------------------------------------------
// HeldHandles: the owned objects
//--------------------------------------------------------------------------------------------------------------

OwnedState& HeldHandles::addOwned(std::unique_ptr<OwnedState> state)
{
  OwnedState* held = state.release();
  owned_.pushBack(held);
  counts().ownedObjects.fetch_add(1U);
  return *held;
}

void HeldHandles::eraseOwned(OwnedState* state)
{
  for (auto& refusal: refusals_)
  {
    if (refusal.state == state)
    {
      refusal.state = nullptr;
    }
  }
  if (owned_.remove(state))
  {
    counts().ownedObjects.fetch_sub(1U);
    delete state;  // NOLINT(cppcoreguidelines-owning-memory): the list owned it
  }
}

void HeldHandles::queueRefusal(OwnedState* state, int32_t reason, std::string detail)
{
  refusals_.push_back(Refusal {state, reason, std::move(detail)});
}

void HeldHandles::giveRefusals()
{
  // A hook may release another object of the list, which empties its entry and leaves it in place; nothing is
  // queued meanwhile, since an add is refused while this runs.
  givingRefusals_ = true;
  for (const auto& refusal: refusals_)
  {
    if (OwnedState* state = refusal.state; state != nullptr)
    {
      state->link->publicationRefused(refusal.reason, refusal.detail);
    }
  }
  refusals_.clear();
  givingRefusals_ = false;
}

void HeldHandles::setSource(OwnedState& state, SourceRecord* source)
{
  // The names are kept by Sen's source, not by handle: every handle on one bus is a view of that source, whose names
  // are checked whole.
  if (state.source != nullptr)
  {
    const auto names = publishedNames_.find(state.source->source().get());
    if (names != publishedNames_.end() && names->second.erase(state.object->getName()) != 0U && names->second.empty())
    {
      publishedNames_.erase(names);
    }
  }
  state.source = source;
  if (source != nullptr)
  {
    publishedNames_[source->source().get()].insert(state.object->getName());
  }
}

bool HeldHandles::publishesOn(const SourceRecord* source) const noexcept
{
  for (const OwnedState* held = owned_.front(); held != nullptr; held = IntrusiveList<OwnedState>::next(held))
  {
    if (held->source == source)
    {
      return true;
    }
  }
  return false;
}

bool HeldHandles::publishesName(const SourceRecord* source, const std::string& name) const
{
  const auto names = publishedNames_.find(source->source().get());
  return names != publishedNames_.end() && names->second.count(name) != 0U;
}

void HeldHandles::releaseOwned(std::exception_ptr* firstFailure) noexcept
{
  refusals_.clear();  // a refusal not yet given is dropped with its owner

  // Published objects leave their sources first, each source's in one call, so their unregistered hooks run
  // while the binding side is still there; then every binding side ends. Every one of them stays published, and so
  // held, until the last call returns; a hook can add or remove nothing once the release has begun.
  std::map<SourceRecord*, std::vector<OwnedState*>> published;
  std::vector<OwnedState*> leaving;
  for (OwnedState* state = owned_.front(); state != nullptr; state = IntrusiveList<OwnedState>::next(state))
  {
    if (state->source != nullptr)
    {
      published[state->source].push_back(state);
      leaving.push_back(state);
    }
  }
  for (auto& [source, states]: published)
  {
    if (firstFailure == nullptr)
    {
      try
      {
        auto objects = objectsOf(states);
        source->source()->remove(objects);
      }
      catch (const std::exception& err)
      {
        spdlog::error("{} could not remove its published objects: {}", label_, err.what());
      }
      continue;
    }
    removeEach(*source, states, *firstFailure);
  }
  for (OwnedState* state: leaving)
  {
    setSource(*state, nullptr);
    state->removed = true;
    state->record->markRemoved();
  }

  // A record the binding still holds is a detached handle from here on, released from any thread; the others drop
  // the owner's hold. The pending calls completed before this; a registration may still hold either record.
  std::vector<std::unique_ptr<OwnedState>> states;
  states.reserve(owned_.size());
  while (OwnedState* state = owned_.popFront())
  {
    states.emplace_back(state);
  }
  counts().ownedObjects.fetch_sub(states.size());
  for (auto& state: states)
  {
    state->link->sever(sen::MethodCallErrorReason::objectRemoved);
    ObjectRecord* record = state->record;
    if (state->bindingHolds)
    {
      record->detach();
    }
    else
    {
      record->clearOwned();
      record->dropOwner();
    }
  }
}

}  // namespace sen::c::impl

extern "C"
{

sen_status sen_host_owned_take_new(sen_host host,
                                   uint32_t class_id,
                                   const char* name,
                                   const uint8_t* ctor,
                                   size_t ctor_len,
                                   const sen_impl_table* impl,
                                   sen_object* out)
{
  return guard(
    [&]() -> sen_status
    {
      if (host == nullptr || name == nullptr || impl == nullptr || out == nullptr ||
          (ctor == nullptr && ctor_len != 0U))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "host, name, impl and out are required, and ctor when ctor_len is set");
      }
      *out = nullptr;
      if (impl->size != sizeof(sen_impl_table))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "impl.size is not this library's sizeof(sen_impl_table)");
      }
      if (impl->method_count != 0U && impl->methods == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "method_count says there are bodies and no array came with them");
      }

      sen::c::impl::ObjectOwner* owner = sen::c::impl::toOwner(host);
      if (owner == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "that handle is not a host");
      }
      if (const sen_status checked = owner->checkRunnerEntry(); checked != SEN_OK)
      {
        return checked;
      }
      if (const sen_status made = owner->checkMaker(); made != SEN_OK)
      {
        return made;
      }
      if (owner->heldHandles().isReleasing())
      {
        return fail(SEN_E_STATE, "the host is releasing what it holds, and makes nothing more");
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
      }

      sen::kernel::KernelApi* api = owner->kernelApi();
      if (api == nullptr)
      {
        return fail(SEN_E_STATE, "the host has no running kernel to build in");
      }

      const sen::c::impl::LinkedClass* glue = sen::c::impl::findLinkedClass(class_id);
      if (glue == nullptr)
      {
        if (kernelKnowsClass(api->getTypes(), class_id))
        {
          return fail(SEN_E_UNSUPPORTED, "the kernel knows the class, and no linked package carries its glue");
        }
        return fail(SEN_E_NOT_FOUND, "no linked package declares a class with that id, and the kernel knows none");
      }
      if (glue->make == nullptr)
      {
        return fail(SEN_E_UNSUPPORTED, "the class cannot be built: it is abstract");
      }

      const auto found = api->getTypes().get(glue->qualifiedName);
      const sen::ClassType* klass = found.has_value() ? found.value()->asClassType() : nullptr;
      if (klass == nullptr)
      {
        return fail(SEN_E_INTERNAL, "the linked class is not in the kernel's registry: " + glue->qualifiedName);
      }

      std::vector<const sen::Method*> methods = bodiesOf(*klass);
      if (impl->method_count != methods.size())
      {
        return fail(SEN_E_INVALID_ARGUMENT,
                    "the table gives " + std::to_string(impl->method_count) + " method bodies and " +
                      glue->qualifiedName + " has " + std::to_string(methods.size()));
      }

      // The glue reads the values with the typed reader, once, and requires every byte to be one of theirs; only a read
      // that fails is read again.
      auto link = std::make_shared<BindingLink>(*impl, std::move(methods));
      std::shared_ptr<sen::NativeObject> object;
      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(ctor, ctor_len));
        object = glue->make(std::string(name), in, link);
      }
      catch (const std::exception& err)
      {
        if (decodesAs(ctor, ctor_len, constructorTypesOf(*klass)))
        {
          return fail(SEN_E_REFUSED, err.what());  // a value the class refused: its range or its check
        }
        return fail(SEN_E_TYPE_MISMATCH,
                    std::string("the bytes are not exactly the constructor's values: ") + err.what());
      }
      if (object == nullptr)
      {
        return fail(SEN_E_INTERNAL, "the glue built no object");
      }

      auto state = std::make_unique<OwnedState>();
      state->object = object;
      state->link = link;
      state->glue = glue;
      state->record = new ObjectRecord(object, *owner);  // NOLINT(cppcoreguidelines-owning-memory): owned by count
      state->record->setOwned(state.get());
      link->bind(state->record->handle());
      sen::c::impl::holdUser(impl->user_free);
      *out = owner->heldHandles().addOwned(std::move(state)).record->handle();

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_owned_stage(sen_object owned, uint32_t property_id, const uint8_t* value, size_t value_len)
{
  return guard(
    [&]() -> sen_status
    {
      if (value == nullptr && value_len != 0U)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "value is required when value_len is set");
      }
      ObjectRecord* record = nullptr;
      OwnedState* state = nullptr;
      if (const sen_status checked = enterOwned(owned, &record, &state); checked != SEN_OK)
      {
        return checked;
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "nothing is staged, called, subscribed or published from inside an accepts hook");
      }

      const sen::Property* property = propertyOf(*state, property_id);
      if (property == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no property with that id");
      }
      switch (property->getCategory())
      {
        case sen::PropertyCategory::staticRW:
          return fail(SEN_E_UNSUPPORTED, "a static property is set by the constructor");
        case sen::PropertyCategory::staticRO:
          // Sen writes it with no lock while its transport reads it under one, so once the add has returned it would
          // race; inside the add, from registered(), no other participant has seen the object yet. An object a pipeline
          // built is added by its pipeline, and sealed when its registered hook returns.
          if ((state->source != nullptr && state->inside != InsideSen::add) || state->staticsSealed)
          {
            return fail(SEN_E_STATE, "a read-only static property is set until the add returns, never after");
          }
          break;
        default:
          break;
      }

      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(value, value_len));
        state->glue->stage(*state->object, property_id, in);
      }
      catch (const std::exception& err)
      {
        if (decodesAs(value, value_len, {property->getType().type()}))
        {
          return fail(SEN_E_REFUSED, err.what());  // a value the class refused: its range or its check
        }
        return fail(SEN_E_TYPE_MISMATCH, std::string("the bytes are not exactly the property's value: ") + err.what());
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_owned_raise(sen_object owned, uint32_t event_id, const uint8_t* args, size_t args_len, sen_bool emit_now)
{
  return guard(
    [&]() -> sen_status
    {
      if (args == nullptr && args_len != 0U)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "args is required when args_len is set");
      }
      ObjectRecord* record = nullptr;
      OwnedState* state = nullptr;
      if (const sen_status checked = enterOwned(owned, &record, &state); checked != SEN_OK)
      {
        return checked;
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "no event is raised from inside an accepts hook");
      }

      const sen::Event* event = state->object->getClass()->searchEventById(sen::MemberHash {event_id});
      if (event == nullptr)
      {
        return fail(SEN_E_NO_SUCH_MEMBER, "the object's class declares no event with that id");
      }
      // Sen drops an event raised on an object it does not hold registered: before its add reaches it, and from its
      // remove on.
      if (!state->link->isRegisteredInSen())
      {
        return fail(SEN_E_STATE, "the object is not registered in Sen now, which would drop an event raised on it");
      }

      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(args, args_len));
        state->glue->raise(*state->object, event_id, in, emit_now != 0U);
      }
      catch (const std::exception& err)
      {
        std::vector<const sen::Type*> types;
        for (const auto& arg: event->getArgs())
        {
          types.push_back(arg.type.type());
        }
        if (decodesAs(args, args_len, types))
        {
          return fail(SEN_E_REFUSED, err.what());  // a value its type refuses: a quantity's range
        }
        return fail(SEN_E_TYPE_MISMATCH, std::string("the bytes are not exactly the event's arguments: ") + err.what());
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_owned_staged(sen_object owned, uint32_t property_id, uint8_t* out, size_t cap, size_t* needed)
{
  return guard([&]() -> sen_status { return readOwned(owned, property_id, out, cap, needed, false); });
}

sen_status sen_owned_current(sen_object owned, uint32_t property_id, uint8_t* out, size_t cap, size_t* needed)
{
  return guard([&]() -> sen_status { return readOwned(owned, property_id, out, cap, needed, true); });
}

sen_status sen_owned_release(sen_object owned)
{
  return guard(
    [&]() -> sen_status
    {
      if (owned == nullptr)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "owned is required");
      }
      ObjectRecord* record = sen::c::impl::toObjectRecord(owned);
      if (record->isPipelineRoot())
      {
        return fail(SEN_E_UNSUPPORTED, "an object a pipeline built is the pipeline's to let go");
      }
      if (!record->isDetached())
      {
        // The owner's check first: the runner's release writes the record's state, and only the runner may read it. A
        // release that ended between the two reads left a detached handle, which is released below.
        if (const sen_status checked = record->owner().checkRunnerEntry(); checked != SEN_OK && !record->isDetached())
        {
          return checked;
        }
      }
      if (record->isDetached())
      {
        if (!record->wasOwned())
        {
          return fail(SEN_E_NOT_OWNED, "the handle is not an owned object's");
        }
        record->dropOwner();  // the detached handle the release left, freed with its last owner
        sen::c::impl::clearLastError();
        return SEN_OK;
      }

      OwnedState* state = record->owned();
      if (state == nullptr || !state->bindingHolds)
      {
        return fail(SEN_E_NOT_OWNED, "the handle is not an owned object's");
      }
      if (sen::c::impl::insideAccepts())
      {
        return fail(SEN_E_STATE, "nothing is released from inside an accepts hook: Sen's setter is still running");
      }

      state->bindingHolds = false;
      if (state->source == nullptr)
      {
        forget(state);  // never published, or published and removed
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_source_add(sen_source source, const sen_object* owned, size_t count)
{
  return guard(
    [&]() -> sen_status
    {
      SourceRecord* sourceRecord = nullptr;
      std::vector<OwnedState*> states;
      if (const sen_status status = enterBatch(source, owned, count, &sourceRecord, &states); status != SEN_OK)
      {
        return status;
      }

      sen::c::impl::HeldHandles& held = sourceRecord->owner().heldHandles();
      std::set<std::string> names;
      for (const OwnedState* state: states)
      {
        if (state->source != nullptr)
        {
          return fail(SEN_E_STATE, "an object of the batch is already published");
        }
        const std::string& name = state->object->getName();
        if (!names.insert(name).second || held.publishesName(sourceRecord, name))
        {
          return fail(SEN_E_REFUSED, "the name '" + name + "' is repeated on this source; nothing was published");
        }
      }

      // Published from before the add, so a hook that runs inside it, registered(), finds the object published.
      for (OwnedState* state: states)
      {
        held.setSource(*state, sourceRecord);
      }
      auto objects = objectsOf(states);
      bool added = false;
      std::exception_ptr failure;
      {
        const SenCall marked(states, InsideSen::add);
        try
        {
          added = sourceRecord->source()->add(objects);
        }
        catch (...)
        {
          failure = std::current_exception();  // a hook failed after Sen had taken the batch, and added stays false
        }
      }
      if (!added)
      {
        // Sen publishes the objects whose names were free and refuses the rest, and a hook's failure leaves the batch
        // taken; taking the whole batch back keeps this entry's rule that a refusal or a failure publishes nothing.
        {
          const SenCall marked(states, InsideSen::remove);
          removeEach(*sourceRecord, states, failure);
        }
        for (OwnedState* state: states)
        {
          held.setSource(*state, nullptr);
          if (!state->bindingHolds)
          {
            forget(state);  // released inside the add, and now not published
            continue;
          }
          if (failure == nullptr)
          {
            // Sen's refusal reaches the binding after the add returns, before the owner's next cycle hook.
            held.queueRefusal(state,
                              SEN_REFUSAL_DUPLICATE_NAME,
                              "a name of the batch is already used on this bus; nothing was published");
          }
        }
      }
      if (failure != nullptr)
      {
        std::rethrow_exception(failure);  // the guard answers INTERNAL with the hook's text
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_source_remove(sen_source source, const sen_object* owned, size_t count)
{
  return guard(
    [&]() -> sen_status
    {
      SourceRecord* sourceRecord = nullptr;
      std::vector<OwnedState*> states;
      if (const sen_status status = enterBatch(source, owned, count, &sourceRecord, &states); status != SEN_OK)
      {
        return status;
      }
      for (const OwnedState* state: states)
      {
        if (state->source != sourceRecord)
        {
          return fail(SEN_E_STATE, "an object of the batch is not published on this source");
        }
      }

      auto objects = objectsOf(states);
      std::exception_ptr failure;
      {
        const SenCall marked(states, InsideSen::remove);
        try
        {
          sourceRecord->source()->remove(objects);
        }
        catch (...)
        {
          // A hook failed. Sen has taken the whole batch off the bus all the same, and unregistered it only up to that
          // hook: removing each object again unregisters the rest, so the batch leaves whole.
          failure = std::current_exception();
          removeEach(*sourceRecord, states, failure);
        }
      }
      for (OwnedState* state: states)
      {
        sourceRecord->owner().heldHandles().setSource(*state, nullptr);
        state->removed = true;
        state->record->markRemoved();
        state->link->sever(sen::MethodCallErrorReason::objectRemoved);
        if (!state->bindingHolds)
        {
          forget(state);  // released inside the remove, and now not published
        }
      }
      if (failure != nullptr)
      {
        std::rethrow_exception(failure);  // the guard answers INTERNAL with the hook's text
      }

      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_sink_write(sen_sink sink, const uint8_t* bytes, size_t len)
{
  return guard(
    [&]() -> sen_status
    {
      if (sink == nullptr || (bytes == nullptr && len != 0U))
      {
        return fail(SEN_E_INVALID_ARGUMENT, "sink is required, and bytes when len is set");
      }
      if (liveSink == nullptr || sink != toSinkHandle(liveSinkHandle))
      {
        return fail(SEN_E_STATE, "a sink is written inside its body, on the runner");
      }
      if (const sen_status status = liveSink->write(bytes, len); status != SEN_OK)
      {
        return status;
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_deferred_complete(sen_object owned, sen_deferred answer, const uint8_t* bytes, size_t len)
{
  return guard(
    [&]() -> sen_status
    {
      if (bytes == nullptr && len != 0U)
      {
        return fail(SEN_E_INVALID_ARGUMENT, "bytes is required when len is set");
      }
      std::unique_ptr<sen::c::DeferredAnswer> held;
      if (const sen_status status = enterAnswer(owned, answer, &held); status != SEN_OK)
      {
        return status;
      }
      try
      {
        sen::InputStream in(sen::Span<const uint8_t>(bytes, len));
        held->complete(in);
      }
      catch (const std::exception& err)
      {
        // As a sink's bytes that are not the value: the caller is answered with the reader's own failure.
        held->fail(std::current_exception());
        return fail(SEN_E_TYPE_MISMATCH,
                    std::string("the bytes are not exactly the method's return value: ") + err.what());
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_deferred_fail(sen_object owned, sen_deferred answer, const char* message)
{
  return guard(
    [&]() -> sen_status
    {
      std::unique_ptr<sen::c::DeferredAnswer> held;
      if (const sen_status status = enterAnswer(owned, answer, &held); status != SEN_OK)
      {
        return status;
      }
      const char* text = message != nullptr && *message != '\0' ? message : "the body failed and gave no message";
      held->fail(std::make_exception_ptr(std::runtime_error(text)));
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

sen_status sen_owned_fail_hook(sen_object owned, const char* what)
{
  return guard(
    [&]() -> sen_status
    {
      ObjectRecord* record = nullptr;
      OwnedState* state = nullptr;
      if (const sen_status checked = enterOwned(owned, &record, &state); checked != SEN_OK)
      {
        return checked;
      }
      if (const sen_status status = state->link->failHook(what); status != SEN_OK)
      {
        return status;
      }
      sen::c::impl::clearLastError();
      return SEN_OK;
    });
}

}  // extern "C"
