// === object_list.h ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_OBJ_OBJECT_LIST_H
#define SEN_CORE_OBJ_OBJECT_LIST_H

// sen
#include "sen/core/base/assert.h"
#include "sen/core/base/iterator_adapters.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/obj/object_provider.h"

// std
#include <algorithm>
#include <list>
#include <map>

namespace sen
{

/// \addtogroup obj
/// @{

/// A list of objects that is managed by some
/// source based on user-expressed interests.
/// It may serve several interests. It then holds an object once, for as long as any of them matches it: the first one
/// to match it adds it and the last one to let it go removes it. An interest that is ended without notice of its
/// objects lets go of none of them.
template <typename T>
class ObjectList final: public ObjectProviderListener
{
public:
  SEN_MOVE_ONLY(ObjectList)

  static constexpr std::size_t defaultListSizeHint = 10U;

public:  // types
  /// How to search for objects
  enum class SearchMode
  {
    includeSubClasses,
    ignoreSubClasses,
  };

  using TypedObjectList = std::list<T*>;
  using UntypedObjectList = std::list<std::shared_ptr<Object>>;

  // Plain aggregate carrying the four range endpoints; the member functions are only
  // range-for sugar over them, so the public members are the point of the type.
  // NOLINTBEGIN(misc-non-private-member-variables-in-classes)
  struct Iterators
  {
    typename TypedObjectList::iterator typedBegin;
    typename TypedObjectList::iterator typedEnd;
    typename UntypedObjectList::iterator untypedBegin;
    typename UntypedObjectList::iterator untypedEnd;

    // NOLINTEND(misc-non-private-member-variables-in-classes)

    /// Range-for support iterates over typed objects.
    [[nodiscard]] typename TypedObjectList::iterator begin() const { return typedBegin; }
    [[nodiscard]] typename TypedObjectList::iterator end() const { return typedEnd; }

    /// Range-for support iterates over untyped objects.
    [[nodiscard]] auto untyped() const { return sen::util::makeRange(untypedBegin, untypedEnd); }

    /// Range-for support iterates over untype objects (here for simmetry with untyped()).
    [[nodiscard]] auto typed() const { return sen::util::makeRange(typedBegin, typedEnd); }
  };

  using Callback = std::function<void(const Iterators& iterators)>;

public:  // special members
  /// The sizeHint reserves space the internal containers
  /// to prevent memory reallocation in the initial iterations.
  /// Passes the remaining arguments to the imp::Subscriber constructor.
  explicit ObjectList(std::size_t sizeHint = defaultListSizeHint) { iteratorMap_.reserve(sizeHint); }

  /// Automatically adds itself as a listener to the provider
  ObjectList(ObjectProvider& provider, std::size_t sizeHint): ObjectList(sizeHint) { provider.addListener(this, true); }

  ~ObjectList() override = default;

public:
  /// Installs a function to be called when objects are added / discovered.
  /// This function will be called during drainInputs().
  /// Replaces any previously-installed function.
  [[nodiscard]] Callback onAdded(Callback&& function) noexcept;

  /// Installs a function to be called when objects are added / discovered.
  /// This function will be called during drainInputs().
  /// Replaces any previously-installed function.
  [[nodiscard]] Callback onRemoved(Callback&& function) noexcept
  {
    return std::exchange(onRemoved_, std::move(function));
  }

public:  // multiple object lookup
  /// Gets the list of currently-registered objects.
  [[nodiscard]] const std::list<T*>& getObjects() const noexcept { return typedObjects_; }

  /// Gets the list of currently-registered objects.
  [[nodiscard]] const std::list<std::shared_ptr<Object>>& getUntypedObjects() const noexcept { return untypedObjects_; }

protected:  // implements ObjectProviderListener
  void onObjectsAdded(const ObjectAdditionList& additions) override;
  void onObjectsRemoved(const ObjectRemovalList& removals) override;

private:
  [[nodiscard]] T* getCastedObject(Object* object);

private:
  struct IteratorPair
  {
    typename TypedObjectList::const_iterator typed;
    typename UntypedObjectList::const_iterator untyped;
  };

private:
  /// The entry of this very object among the additions of its id, or nullptr. Another instance with the same id is
  /// another object to the list.
  [[nodiscard]] const IteratorPair* findEntry(const IteratorPair& first, const Object& object) const;

private:
  TypedObjectList typedObjects_;
  UntypedObjectList untypedObjects_;
  std::unordered_map<ObjectId, IteratorPair> iteratorMap_;
  std::multimap<ObjectId, IteratorPair> repeatedMap_;  // later additions of an id in iteratorMap_, the oldest first
  Callback onAdded_ = nullptr;
  Callback onRemoved_ = nullptr;
};

/// @}

//----------------------------------------------------------------------------------------------------------------------
// Inline implementation
//----------------------------------------------------------------------------------------------------------------------

template <typename T>
inline typename ObjectList<T>::Callback ObjectList<T>::onAdded(Callback&& function) noexcept
{
  auto previous = std::exchange(onAdded_, std::move(function));

  if (onAdded_ && !untypedObjects_.empty())
  {
    onAdded_({typedObjects_.begin(), typedObjects_.end(), untypedObjects_.begin(), untypedObjects_.end()});
  }

  return previous;
}

template <typename T>
inline T* ObjectList<T>::getCastedObject(Object* object)
{
  if constexpr (!std::is_same_v<T, Object>)
  {
    auto* castedObject = dynamic_cast<T*>(object);
    if (castedObject == nullptr)
    {
      std::string err;
      err.append("error casting object named '");
      err.append(object->getName());
      err.append("' of class '");
      err.append(object->getClass()->getQualifiedName());
      err.append("' to a native type '");
      err.append(typeid(T).name());
      err.append("' within an ObjectList");
      throwRuntimeError(err);
    }

    return castedObject;
  }
  else
  {
    return object;
  }
}

template <typename T>
inline const typename ObjectList<T>::IteratorPair* ObjectList<T>::findEntry(const IteratorPair& first,
                                                                            const Object& object) const
{
  if (first.untyped->get() == &object)
  {
    return &first;
  }
  const auto [begin, end] = repeatedMap_.equal_range(object.getId());
  const auto found =
    std::find_if(begin, end, [&object](const auto& later) { return later.second.untyped->get() == &object; });
  return found == end ? nullptr : &found->second;
}

template <typename T>
inline void ObjectList<T>::onObjectsAdded(const ObjectAdditionList& additions)
{
  Iterators iterators;
  bool added = false;

  for (const auto& addition: additions)
  {
    // only react to discovered instances
    auto* instance = getObjectInstance(addition);
    if (instance == nullptr)
    {
      continue;
    }

    auto castedObject = getCastedObject(instance);
    auto lastTyped = typedObjects_.insert(typedObjects_.end(), castedObject);
    auto lastUntyped = untypedObjects_.insert(untypedObjects_.end(), instance->shared_from_this());

    // store the object
    const IteratorPair stored {lastTyped, lastUntyped};
    if (const auto [first, isNew] = iteratorMap_.insert({instance->getId(), stored}); !isNew)
    {
      if (const auto* entry = findEntry(first->second, *instance); entry != nullptr)
      {
        // another query shows it already
        repeatedMap_.insert({instance->getId(), *entry});
        typedObjects_.pop_back();
        untypedObjects_.pop_back();
        continue;
      }
      repeatedMap_.insert({instance->getId(), stored});
    }

    if (!added)
    {
      iterators.untypedBegin = lastUntyped;
      iterators.typedBegin = lastTyped;
      added = true;
    }
  }

  if (!added)
  {
    return;
  }

  if (onAdded_)
  {
    iterators.typedEnd = typedObjects_.end();
    iterators.untypedEnd = untypedObjects_.end();
    onAdded_(iterators);
  }
}

template <typename T>
inline void ObjectList<T>::onObjectsRemoved(const ObjectRemovalList& removals)
{
  TypedObjectList typedRemovals;
  UntypedObjectList untypedRemovals;

  for (const auto& removal: removals)
  {
    auto itr = iteratorMap_.find(removal.objectid);
    if (itr != iteratorMap_.end())
    {
      const IteratorPair oldest = itr->second;
      auto castedObject = *(oldest.typed);
      auto nonCastedObject = *(oldest.untyped);

      // the next addition of the same id, if any, takes the place of the oldest one
      if (const auto next = repeatedMap_.lower_bound(removal.objectid);
          next != repeatedMap_.end() && next->first == removal.objectid)
      {
        itr->second = next->second;
        repeatedMap_.erase(next);
        if (findEntry(itr->second, *nonCastedObject) != nullptr)
        {
          // another query shows it still
          continue;
        }
      }
      else
      {
        iteratorMap_.erase(itr);
      }

      untypedObjects_.erase(oldest.untyped);
      typedObjects_.erase(oldest.typed);

      if (onRemoved_)
      {
        typedRemovals.push_back(castedObject);
        untypedRemovals.push_back(nonCastedObject);
      }
    }
  }

  if (onRemoved_ && !typedRemovals.empty())
  {
    Iterators iterators;
    iterators.typedBegin = typedRemovals.begin();
    iterators.typedEnd = typedRemovals.end();
    iterators.untypedBegin = untypedRemovals.begin();
    iterators.untypedEnd = untypedRemovals.end();

    onRemoved_(iterators);
  }
}

}  // namespace sen

#endif  // SEN_CORE_OBJ_OBJECT_LIST_H
