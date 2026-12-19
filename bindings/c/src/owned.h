// === owned.h =========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_OWNED_H
#define SEN_C_OWNED_H

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// implementation
#include "counts.h"
#include "intrusive_list.h"
#include "packages.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/method.h"
#include "sen/core/obj/native_object.h"

// std
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace sen::c::impl
{

class ObjectRecord;
class PipelineOwner;
class SourceRecord;

/// True while a binding's accepts hook runs on this thread: nothing that stages, calls, subscribes or publishes
/// starts inside it, since it runs halfway through Sen's own setter.
[[nodiscard]] bool insideAccepts() noexcept;

/// The methods an owned object's class takes a body for: every method of the class that is not local, parents' first.
[[nodiscard]] std::vector<const sen::Method*> bodiesOf(const sen::ClassType& klass);

/// Whether the bytes are exactly the types, one after another, by Sen's own reader.
[[nodiscard]] bool decodesAs(const uint8_t* bytes, size_t len, const std::vector<const sen::Type*>& types);

/// The constructor's value types, in its order.
[[nodiscard]] std::vector<const sen::Type*> constructorTypesOf(const sen::ClassType& klass);

/// The binding's side of one owned object, as the glue's object reaches it. Hooks run on the owner's runner; the sever
/// runs there too, or once nothing else can reach the object. So nothing here takes a lock.
class BindingLink final: public sen::c::OwnedLink
{
public:
  BindingLink(const sen_impl_table& table, std::vector<const sen::Method*> methods);
  ~BindingLink() override;
  BindingLink(const BindingLink&) = delete;
  BindingLink(BindingLink&&) = delete;
  BindingLink& operator=(const BindingLink&) = delete;
  BindingLink& operator=(BindingLink&&) = delete;

public:
  void bind(sen_object self) noexcept { self_ = self; }

  /// Ends the binding's side: every answer still held fails with Sen's error for why, then user_free runs, once,
  /// and nothing reaches the binding again.
  void sever(sen::MethodCallErrorReason why) noexcept;

  /// As sever, but user_free is handed back to run later, for a caller that holds locks a user_free may take.
  [[nodiscard]] PendingFree severWithoutFree(sen::MethodCallErrorReason why) noexcept;

  /// Fails every answer still held with Sen's error for why, and keeps the binding's user and hooks: the release of
  /// an object a pipeline built, before its released hook.
  void failHeldAnswers(sen::MethodCallErrorReason why) noexcept;

  /// The released hook of an object a pipeline built, once its release has run: SEN_OK when none was given or the link
  /// is severed, else its answer, its text in the last error.
  [[nodiscard]] sen_status runReleased() noexcept;

  /// The held answer of that number, which the caller now answers; null when it is not held.
  [[nodiscard]] std::unique_ptr<sen::c::DeferredAnswer> takeAnswer(uint64_t number) noexcept;

  /// The object's add was refused; the binding's on_publication_refused, if it set one.
  void publicationRefused(int32_t reason, const std::string& detail);

  /// Whether Sen holds the object registered with a runner, which is when an event raised on it is dispatched.
  [[nodiscard]] bool isRegisteredInSen() const noexcept { return registeredInSen_; }

  /// Whether the binding's side has ended, after which nothing reaches it.
  [[nodiscard]] bool isSevered() const noexcept { return severed_; }

  /// Whether the object lives on a pipeline's thread: an object a pipeline built, or one of its own objects.
  [[nodiscard]] bool onAPipeline() const noexcept;

  /// The owner of an object a pipeline built: its registered hook binds the owner's thread, and the link's
  /// destruction, which is the object's, ends the binding's side and the owner's state.
  void ownBy(PipelineOwner* owner) noexcept { pipelineOwner_ = owner; }

  /// A hook's failure on an object a pipeline built, thrown into Sen once the hook returns.
  [[nodiscard]] sen_status failHook(const char* what);

public:  // implements OwnedLink
  void lifecycle(Lifecycle hook) override;
  [[nodiscard]] bool acceptsAnyValue() const noexcept override;
  [[nodiscard]] bool accepts(uint32_t propertyId, sen::Span<const uint8_t> value) const override;
  [[nodiscard]] std::vector<uint8_t> call(std::size_t slot, const std::vector<uint8_t>& args) const override;
  [[nodiscard]] bool wantsPreDrainOrPreCommit() const noexcept override;
  void callDeferred(std::size_t slot,
                    const std::vector<uint8_t>& args,
                    std::unique_ptr<sen::c::DeferredAnswer> answer) override;
  void lifecycleWithApi(Lifecycle hook,
                        sen::kernel::RegistrationApi* registration,
                        sen::kernel::RunApi* run,
                        sen::TimeStamp time) override;

private:
  /// The body Sen's dispatch asks for at a slot, and its method: refused with why once the link is severed.
  [[nodiscard]] sen_method_fn bodyAt(std::size_t slot, const sen::Method*& method) const;

private:
  sen_impl_table table_ {};
  std::vector<sen_method_fn> bodies_;
  std::vector<const sen::Method*> methods_;
  std::map<uint64_t, std::unique_ptr<sen::c::DeferredAnswer>> held_;  ///< by the number the body was given
  sen_object self_ = nullptr;
  bool severed_ = false;
  sen::MethodCallErrorReason severedWhy_ = sen::MethodCallErrorReason::objectRemoved;
  bool registeredInSen_ = false;
  PipelineOwner* pipelineOwner_ = nullptr;
  bool insideHook_ = false;
  std::string hookFailure_;
};

/// Which of Sen's calls on the object is running: its add, its remove, or the object's own update, pre_drain or
/// pre_commit from Sen's loop over its objects. Sen's runner cannot add or remove the object until that returns.
enum class InsideSen
{
  nothing,
  add,
  remove,
  loop,
};

/// One owned object as its owner holds it, from its making until the binding has let go of it and it is not
/// published, or until the owner's release. Its owner's list owns it.
struct OwnedState: public IntrusiveListNode<OwnedState>
{
  std::shared_ptr<sen::NativeObject> object;
  std::shared_ptr<BindingLink> link;
  std::weak_ptr<BindingLink> weakLink;  ///< an object a pipeline built: its link, which the object owns
  const LinkedClass* glue = nullptr;
  ObjectRecord* record = nullptr;
  SourceRecord* source = nullptr;  ///< where it is published, or null; set through HeldHandles::setSource
  bool removed = false;            ///< taken off its source, which ends its binding side for good
  bool bindingHolds = true;        ///< the binding has not released its handle
  bool staticsSealed = false;      ///< an object a pipeline built, once its registered hook has returned
  InsideSen inside = InsideSen::nothing;
};

}  // namespace sen::c::impl

#endif  // SEN_C_OWNED_H
