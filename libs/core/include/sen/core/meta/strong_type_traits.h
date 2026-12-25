// === strong_type_traits.h ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_CORE_META_STRONG_TYPE_TRAITS_H
#define SEN_CORE_META_STRONG_TYPE_TRAITS_H

// sen
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/type_traits.h"
#include "sen/core/meta/var.h"

// std
#include <cstdint>
#include <string>
#include <utility>

namespace sen
{

/// \addtogroup traits
/// @{

/// Base class for the traits of a strong type generated from STL (`strong_type<T>`).
///
/// A strong type is the same data as the type it wraps, so every trait forwards to it.
/// The wrapped value is only reachable through get() and set(), hence the temporaries.
template <typename T>
struct StrongTypeTraitsBase
{
  using ValueType = typename T::ValueType;

  static constexpr bool available = true;

  static void valueToVariant(const T& val, Var& var) { VariantTraits<ValueType>::valueToVariant(val.get(), var); }

  static void variantToValue(const Var& var, T& val)
  {
    ValueType value {};
    VariantTraits<ValueType>::variantToValue(var, value);
    val.set(std::move(value));
  }

  static void write(OutputStream& out, const T& val) { SerializationTraits<ValueType>::write(out, val.get()); }

  static void read(InputStream& in, T& val)
  {
    ValueType value {};
    SerializationTraits<ValueType>::read(in, value);
    val.set(std::move(value));
  }

  [[nodiscard]] static uint32_t serializedSize(const T& val) noexcept
  {
    return SerializationTraits<ValueType>::serializedSize(val.get());
  }

  static std::string toJsonString(const T& val) { return SerializationTraits<ValueType>::toJsonString(val.get()); }

  static void fromJsonString(const std::string& str, T& val)
  {
    ValueType value {};
    SerializationTraits<ValueType>::fromJsonString(str, value);
    val.set(std::move(value));
  }
};

/// @}

}  // namespace sen

#endif  // SEN_CORE_META_STRONG_TYPE_TRAITS_H
