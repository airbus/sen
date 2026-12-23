// === object_source.h =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_OBJ_OBJECT_SOURCE_H
#define SEN_CORE_OBJ_OBJECT_SOURCE_H

// sen
#include "sen/core/base/span.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/obj/object.h"
#include "sen/core/obj/object_filter.h"
#include "sen/core/obj/object_provider.h"

// std
#include <memory>
#include <mutex>
#include <type_traits>
#include <typeinfo>
#include <vector>

namespace sen::kernel::impl
{
class Runner;
}  // namespace sen::kernel::impl

namespace sen
{

/// \addtogroup obj
/// @{

/// Allows adding and receiving objects.
class ObjectSource: public ObjectFilter
{
public:
  SEN_NOCOPY_NOMOVE(ObjectSource)

public:
  using NativeObjectPtr = std::shared_ptr<NativeObject>;

public:
  explicit ObjectSource(const ObjectOwnerId& id): ObjectFilter(id) {}
  ~ObjectSource() override = default;

public:
  /// Registers an object (including its type).
  /// It does nothing if the object is already registered.
  /// Returns false if one or more objects could not be added.
  /// This method is thread-safe.
  virtual bool add(const Span<NativeObjectPtr>& instances) = 0;

  /// Registers an object (including its type).
  /// It does nothing if the objects are already present.
  /// Returns false if the objects could not be added.
  /// This method is thread-safe.
  bool add(NativeObjectPtr instance) { return add(makeSpan<NativeObjectPtr>(instance)); }

  /// Same as above. If `T` is the object's own class and does not override update(), the object is never updated.
  /// This method is thread-safe.
  template <typename T, typename = std::enable_if_t<std::is_convertible_v<T*, NativeObject*>>>
  bool add(const std::shared_ptr<T>& instance)
  {
    noteOwnClass(instance);
    return add(NativeObjectPtr(instance));
  }

  /// Convenience helper.
  template <typename T>
  bool add(const std::vector<std::shared_ptr<T>>& instances)
  {
    for (const auto& instance: instances)
    {
      noteOwnClass(instance);
    }
    std::vector<NativeObjectPtr> vec(instances.begin(), instances.end());
    return add(makeSpan(vec));
  }

  /// Unregisters an object and notifies any registered listeners.
  /// Ignores objects that are not present.
  /// This method is thread-safe.
  virtual void remove(const Span<NativeObjectPtr>& instances) = 0;

  /// Unregisters an object.
  /// Does nothing if the object is not present.
  /// This method is thread-safe.
  void remove(NativeObjectPtr instance) { remove(makeSpan<NativeObjectPtr>(instance)); }

  /// Convenience helper.
  template <typename T>
  void remove(const std::vector<std::shared_ptr<T>>& instances)
  {
    std::vector<NativeObjectPtr> vec(instances.begin(), instances.end());
    remove(makeSpan(vec));
  }

protected:
  friend class kernel::impl::Runner;
  virtual void flushOutputs() = 0;
  virtual void drainInputs() = 0;

private:
  /// Notes whether `T` overrides update(), if `T` is the object's own class.
  template <typename T>
  static void noteOwnClass(const std::shared_ptr<T>& instance) noexcept
  {
    if (instance != nullptr && typeid(*instance) == typeid(T))
    {
      instance->template senImplNoteOwnClass<T>();
    }
  }
};

/// @}

}  // namespace sen

#endif  // SEN_CORE_OBJ_OBJECT_SOURCE_H
