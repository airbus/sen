// === glue.h ==========================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The header a model package's generated glue includes. Unlike sen.h it is C++, and a binding never includes it: the
// glue and this library pass Sen's own objects, streams and type list through it.

#ifndef SEN_C_GLUE_H
#define SEN_C_GLUE_H

#include "sen/c/sen.h"

// sen
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type_traits.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/native_object.h"

// std
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

namespace sen::kernel
{
class RegistrationApi;
class RunApi;
}  // namespace sen::kernel

namespace sen::c
{

/// The glue's version, which the generator writes into GluePackage. linkPackage refuses a glue of any other version.
inline constexpr uint32_t currentGlueVersion = 1U;

/// The hooks of an owned object, in the order sen_impl_table lists them.
enum class Lifecycle : uint8_t
{
  registered,
  update,
  unregistered,
  preDrain,
  preCommit
};

/// Throws unless every byte the binding passed belonged to a value. When the typed read, this check or the setter
/// fails while building, staging, raising or calling, this library reads the bytes again with Sen's reader, to tell a
/// refused value from bytes that are not a value.
inline void glueRequireEnd(const ::sen::InputStream& in)
{
  if (!in.atEnd())
  {
    throw std::runtime_error("bytes are left over after the last value");
  }
}

/// A deferred method's promise. This library holds it from the body's call until the binding answers it, or until it
/// fails as sen_deferred describes. complete reads the value with the method's reader, and throws without setting the
/// promise when the bytes are not exactly one value or hold a value its type refuses. fail answers the caller with the
/// error.
class DeferredAnswer
{
public:
  DeferredAnswer() = default;
  virtual ~DeferredAnswer() = default;
  DeferredAnswer(const DeferredAnswer&) = delete;
  DeferredAnswer(DeferredAnswer&&) = delete;
  DeferredAnswer& operator=(const DeferredAnswer&) = delete;
  DeferredAnswer& operator=(DeferredAnswer&&) = delete;

public:
  virtual void complete(::sen::InputStream& value) = 0;
  virtual void fail(std::exception_ptr error) noexcept = 0;
};

/// The promise of a method that returns R, as Sen passes it to the generated body.
template <typename R>
class TypedDeferredAnswer final: public DeferredAnswer
{
public:
  explicit TypedDeferredAnswer(std::promise<R>&& promise): promise_(std::move(promise)) {}
  ~TypedDeferredAnswer() override = default;
  TypedDeferredAnswer(const TypedDeferredAnswer&) = delete;
  TypedDeferredAnswer(TypedDeferredAnswer&&) = delete;
  TypedDeferredAnswer& operator=(const TypedDeferredAnswer&) = delete;
  TypedDeferredAnswer& operator=(TypedDeferredAnswer&&) = delete;

public:
  void complete(::sen::InputStream& value) override
  {
    if constexpr (std::is_void_v<R>)
    {
      glueRequireEnd(value);
      promise_.set_value();
    }
    else
    {
      R result {};
      ::sen::SerializationTraits<R>::read(value, result);
      glueRequireEnd(value);
      promise_.set_value(std::move(result));
    }
  }

  void fail(std::exception_ptr error) noexcept override
  {
    try
    {
      promise_.set_exception(std::move(error));
    }
    catch (...)  // NOLINT(bugprone-empty-catch): answered already, which leaves nothing to tell
    {
    }
  }

private:
  std::promise<R> promise_;
};

/// How an owned object of the glue's class reaches the binding. This library implements it. The object holds it and
/// may outlive the binding's user: once user is no longer the binding's (see sen_impl_table), every hook does nothing,
/// every check accepts nothing and every body fails.
class OwnedLink
{
public:
  OwnedLink() = default;
  virtual ~OwnedLink() = default;
  OwnedLink(const OwnedLink&) = delete;
  OwnedLink(OwnedLink&&) = delete;
  OwnedLink& operator=(const OwnedLink&) = delete;
  OwnedLink& operator=(OwnedLink&&) = delete;

public:
  /// The pre-drain and pre-commit hooks, which Sen calls with no API.
  virtual void lifecycle(Lifecycle hook) = 0;

  /// The registered, update and unregistered hooks with the API Sen called them with: registered and unregistered with
  /// the RegistrationApi, update with the RunApi and its time (RunApi::getTime), the other pointer null.
  virtual void lifecycleWithApi(Lifecycle hook,
                                ::sen::kernel::RegistrationApi* registration,
                                ::sen::kernel::RunApi* run,
                                ::sen::TimeStamp time) = 0;

  /// True when the checked hook accepts every value, so the glue accepts one without encoding it.
  [[nodiscard]] virtual bool acceptsAnyValue() const noexcept = 0;

  /// The checked hook, given the value's bare encoding.
  [[nodiscard]] virtual bool accepts(uint32_t propertyId, ::sen::Span<const uint8_t> value) const = 0;

  /// A method's body by its slot, given the arguments' bare encodings. Returns the return value's bare
  /// encoding, and throws std::runtime_error with the body's text when the body fails.
  [[nodiscard]] virtual std::vector<uint8_t> call(std::size_t slot, const std::vector<uint8_t>& args) const = 0;

  [[nodiscard]] virtual bool wantsPreDrainOrPreCommit() const noexcept = 0;

  /// A deferred method's body by its slot, given the arguments' bare encodings and the promise to answer, inside the
  /// call or later. Throws std::runtime_error with the body's text when the body fails at once.
  virtual void callDeferred(std::size_t slot,
                            const std::vector<uint8_t>& args,
                            std::unique_ptr<DeferredAnswer> answer) = 0;
};

/// Builds the owned object, reading the constructor's values from the stream in the constructor's order.
/// Throws what Sen or the decoding throws.
using GlueMakeFn = std::shared_ptr<sen::NativeObject> (*)(const std::string& name,
                                                          sen::InputStream& constructorValues,
                                                          std::shared_ptr<OwnedLink> link);

/// Stages one property of an owned object through its generated setter, reading the value from the stream.
/// Throws what Sen or the decoding throws.
using GlueStageFn = void (*)(sen::NativeObject& object, uint32_t propertyId, sen::InputStream& value);

/// Writes the next value of one property of an owned object, or its one value for a static property.
using GlueStagedFn = void (*)(const sen::NativeObject& object, uint32_t propertyId, sen::OutputStream& out);

/// Writes the current value of one property of an owned object: what its last commit published.
using GlueCurrentFn = void (*)(const sen::NativeObject& object, uint32_t propertyId, sen::OutputStream& out);

/// A call's answer: the return value's bare encoding, nothing for void, or the error as Sen raised it, with its
/// exception type kept.
struct GlueAnswer
{
  std::vector<uint8_t> result;
  std::exception_ptr error;
};

/// Where a call made through the generated interface answers, at most once, on the caller's queue.
using GlueAnswerFn = std::function<void(GlueAnswer&&)>;

/// Calls a method of an object of this class through its generated interface, reading the arguments in declaration
/// order, and keeps in handle the callback passed to Sen. Returns false, with the reader's text in why and nothing
/// sent, when the bytes are not exactly the arguments or hold a value its type refuses. Throws for an object that is
/// not of this class's generated code, and for an id the class does not declare.
using GlueCallFn = bool (*)(sen::Object& object,
                            uint32_t methodId,
                            sen::InputStream& args,
                            sen::impl::WorkQueue* queue,
                            GlueAnswerFn answer,
                            std::optional<sen::impl::CallbackBase>& handle,
                            std::string& why);

/// Raises an event of an owned object of this class through its generated emitter, reading the arguments in
/// declaration order: Emit::now when now is set, Emit::onCommit otherwise. Throws what the decoding throws, and for an
/// id the class does not declare.
using GlueRaiseFn = void (*)(sen::NativeObject& object, uint32_t eventId, sen::InputStream& args, bool now);

/// Where a registration made through the generated interface delivers, on the queue it was made with: the event's
/// arguments, or the property's value, as bare encodings, and the owner's commit time the delivery carries.
using GlueDeliverFn = std::function<void(const uint8_t* bytes, size_t length, sen::TimeStamp time)>;

/// Registers for an event of an object of this class through its generated interface; the guard ends it. Throws for an
/// object that is not of this class's generated code, and for an id the class does not declare.
using GlueOnEventFn = sen::ConnectionGuard (*)(sen::Object& object,
                                               uint32_t eventId,
                                               sen::impl::WorkQueue* queue,
                                               GlueDeliverFn deliver);

/// Registers for changes of a dynamic property of an object of this class through its generated interface; each
/// delivery carries the value the generated getter reads at that time. The guard ends it. Throws as GlueOnEventFn does.
using GlueOnChangedFn = sen::ConnectionGuard (*)(sen::Object& object,
                                                 uint32_t propertyId,
                                                 sen::impl::WorkQueue* queue,
                                                 GlueDeliverFn deliver);

/// What the glue implements for one class of its package, looked up by class id wherever this library works on an
/// object. size is sizeof(GlueClass).
struct GlueClass
{
  uint32_t size;
  uint32_t classId;           ///< ClassType::getId(), the hash of the qualified name
  const char* qualifiedName;  ///< the same name, which tells two colliding ids apart
  GlueMakeFn make;            ///< null for an abstract class; an interface has no entry, and no STL or FOM yields one
  GlueStageFn stage;          ///< null where make is
  GlueStagedFn staged;        ///< null where make is
  GlueCurrentFn current;      ///< null where make is
  GlueCallFn call;            ///< every class's, abstract ones included
  GlueRaiseFn raise;          ///< null where make is
  GlueOnEventFn onEvent;      ///< every class's
  GlueOnChangedFn onChanged;  ///< every class's
};

/// What one call of a package's link entry passes. The class table and the type list are read before the call
/// returns. The functions a class entry names must stay callable for the life of the process, because a package is
/// never unlinked. size is sizeof(GluePackage).
struct GluePackage
{
  uint32_t size;
  uint32_t glueVersion;  ///< currentGlueVersion when the glue was generated
  const char* packageName;
  uint64_t token;          ///< the contract token the generator computed for this package
  uint64_t expectedToken;  ///< the token the caller of the link entry passed, which must equal token
  const GlueClass* classes;
  uint64_t classCount;
  const sen::ExportedTypesList* types;  ///< what the package's own type getter filled
};

/// Records a package: its classes by id, and its exported types, which reach the kernel's registry at the first preload
/// of a component this library adds to the kernel, including the one it adds when a class is exported with
/// sen_export_class. Linking it again under the same token changes nothing. Any thread.
///
/// From that preload until the kernel's run returns, it adds no type to that kernel: it returns SEN_E_STATE, recording
/// nothing, when the kernel lacks one of the package's types, and otherwise records the package, whose types reach the
/// next kernel.
///
/// SEN_E_CONTRACT_MISMATCH for a glue version other than currentGlueVersion, when the two tokens differ, or when the
/// name is linked under another token; SEN_E_INVALID_ARGUMENT for a size other than sizeof(GluePackage), a missing or
/// empty name, a class count above zero with no class table, or a class entry whose size is not sizeof(GlueClass), has
/// no name, or gives stage, staged, current or raise without make or make without one of them; SEN_E_INTERNAL when two
/// classes share a class id.
sen_status linkPackage(const GluePackage* package);

}  // namespace sen::c

#endif  // SEN_C_GLUE_H
