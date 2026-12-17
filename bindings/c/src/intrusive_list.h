// === intrusive_list.h ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_C_INTRUSIVE_LIST_H
#define SEN_C_INTRUSIVE_LIST_H

// std
#include <cstddef>

namespace sen::c::impl
{

template <typename T>
class IntrusiveList;

/// The links an element of an IntrusiveList carries. T derives from it publicly; only the list reads the links.
template <typename T>
class IntrusiveListNode
{
protected:
  IntrusiveListNode() = default;
  ~IntrusiveListNode() = default;

public:
  IntrusiveListNode(const IntrusiveListNode&) = delete;
  IntrusiveListNode(IntrusiveListNode&&) = delete;
  IntrusiveListNode& operator=(const IntrusiveListNode&) = delete;
  IntrusiveListNode& operator=(IntrusiveListNode&&) = delete;

private:
  friend class IntrusiveList<T>;
  T* previous_ = nullptr;
  T* next_ = nullptr;
  bool listed_ = false;
};

/// A list through its elements, which carry their own links: an element joins at the end and leaves from anywhere in
/// constant time with no allocation, and the list keeps the order of joining. It owns nothing and takes no lock; an
/// element is in at most one list at a time.
template <typename T>
class IntrusiveList final
{
public:
  IntrusiveList() = default;
  ~IntrusiveList() = default;
  IntrusiveList(const IntrusiveList&) = delete;
  IntrusiveList(IntrusiveList&&) = delete;
  IntrusiveList& operator=(const IntrusiveList&) = delete;
  IntrusiveList& operator=(IntrusiveList&&) = delete;

public:
  [[nodiscard]] T* front() const noexcept { return front_; }
  [[nodiscard]] T* back() const noexcept { return back_; }
  [[nodiscard]] std::size_t size() const noexcept { return size_; }
  [[nodiscard]] bool empty() const noexcept { return size_ == 0U; }

  /// The element after this one, or nullptr after the last.
  [[nodiscard]] static T* next(const T* element) noexcept { return node(element)->next_; }

  void pushBack(T* element) noexcept
  {
    Node* added = node(element);
    added->previous_ = back_;
    added->next_ = nullptr;
    added->listed_ = true;
    if (back_ != nullptr)
    {
      node(back_)->next_ = element;
    }
    else
    {
      front_ = element;
    }
    back_ = element;
    ++size_;
  }

  /// Takes the element out of the list; false when it was in none.
  bool remove(T* element) noexcept
  {
    Node* removed = node(element);
    if (!removed->listed_)
    {
      return false;
    }
    if (removed->previous_ != nullptr)
    {
      node(removed->previous_)->next_ = removed->next_;
    }
    else
    {
      front_ = removed->next_;
    }
    if (removed->next_ != nullptr)
    {
      node(removed->next_)->previous_ = removed->previous_;
    }
    else
    {
      back_ = removed->previous_;
    }
    removed->previous_ = nullptr;
    removed->next_ = nullptr;
    removed->listed_ = false;
    --size_;
    return true;
  }

  /// Takes the first element out of the list and returns it; nullptr when the list is empty.
  [[nodiscard]] T* popFront() noexcept
  {
    T* first = front_;
    if (first == nullptr)
    {
      return nullptr;
    }
    Node* removed = node(first);
    front_ = removed->next_;
    if (front_ != nullptr)
    {
      node(front_)->previous_ = nullptr;
    }
    else
    {
      back_ = nullptr;
    }
    removed->next_ = nullptr;
    removed->listed_ = false;
    --size_;
    return first;
  }

private:
  using Node = IntrusiveListNode<T>;

  [[nodiscard]] static Node* node(T* element) noexcept { return element; }
  [[nodiscard]] static const Node* node(const T* element) noexcept { return element; }

private:
  T* front_ = nullptr;
  T* back_ = nullptr;
  std::size_t size_ = 0U;
};

}  // namespace sen::c::impl

#endif  // SEN_C_INTRUSIVE_LIST_H
