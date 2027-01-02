// === strong_type_gen_test.cpp ========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// The code generated for strong_type declarations, run against every basic type a strong type can
// wrap. A strong type is a distinct C++ type and nothing else: its bytes, variants, JSON and query
// values are those of the type it wraps.

// sen
#include "sen/core/base/span.h"
#include "sen/core/base/timestamp.h"
#include "sen/core/io/buffer_writer.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/io/util.h"
#include "sen/core/lang/vm.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/event.h"
#include "sen/core/meta/method.h"
#include "sen/core/meta/property.h"
#include "sen/core/meta/strong_type_type.h"
#include "sen/core/meta/struct_type.h"
#include "sen/core/meta/type.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/callback.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/native_object.h"

// generated
#include "stl/strong_types.stl.h"

// google test
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

using namespace test::strong;  // NOLINT(google-build-using-namespace)

namespace
{

// distinct from each other and from what they wrap, but built implicitly from it
static_assert(!std::is_same_v<UserId, OrderId>);
static_assert(!std::is_convertible_v<UserId, OrderId>);
static_assert(!std::is_convertible_v<UserId, uint32_t>);
static_assert(std::is_convertible_v<uint32_t, UserId>);
static_assert(std::is_convertible_v<std::string, StrongString>);
static_assert(std::is_same_v<AnyId, std::variant<UserId, OrderId>>);

using Bytes = std::vector<uint8_t>;

/// One value of each strong type, in the order of the fields of Everything.
[[nodiscard]] auto someValues()
{
  return std::make_tuple(StrongU8 {7U},
                         StrongI16 {-12},
                         StrongU16 {60000U},
                         StrongI32 {-70000},
                         StrongU32 {4000000000U},
                         StrongI64 {-5000000000LL},
                         StrongU64 {10000000000000000000ULL},
                         StrongF32 {0.25F},
                         StrongF64 {-1.5},
                         StrongBool {true},
                         StrongString {"zipi"},
                         StrongEnum {Colour::blue},
                         StrongText {"zape"});
}

/// Calls f(index, value) for each of someValues().
template <typename F>
void forEachValue(F&& f)
{
  std::apply(
    [&f](const auto&... values)
    {
      std::size_t index = 0U;
      (f(index++, values), ...);
    },
    someValues());
}

[[nodiscard]] Everything someEverything()
{
  return std::apply([](const auto&... values) { return Everything {values...}; }, someValues());
}

[[nodiscard]] Containers someContainers()
{
  return Containers {UserIds {UserId {1U}, UserId {2U}},
                     FewColours {StrongEnum {Colour::red}, StrongEnum {Colour::blue}},
                     MaybeName {StrongString {"maybe"}},
                     AnyId {OrderId {3U}}};
}

[[nodiscard]] EverythingPlain somePlainEverything()
{
  return std::apply([](const auto&... values) { return EverythingPlain {values.get()...}; }, someValues());
}

/// What a query reads for a wrapped value: an enum as its underlying number, anything else as itself.
template <typename T>
[[nodiscard]] auto queryValueOf(const T& value)
{
  if constexpr (std::is_enum_v<T>)
  {
    return static_cast<std::underlying_type_t<T>>(value);
  }
  else
  {
    return value;
  }
}

template <typename T>
[[nodiscard]] Bytes bytesOf(const T& value)
{
  Bytes buffer;
  sen::ResizableBufferWriter writer(buffer);
  sen::OutputStream out(writer);
  sen::SerializationTraits<T>::write(out, value);
  return buffer;
}

template <typename T>
[[nodiscard]] T fromBytes(const Bytes& bytes)
{
  sen::InputStream in(sen::makeConstSpan(bytes));
  T value {};
  sen::SerializationTraits<T>::read(in, value);
  EXPECT_TRUE(in.atEnd());
  return value;
}

/// The value survives the bindings' round trips, bytes, variant and JSON, and the meta type
/// agrees: reading the bytes through it gives a variant that writes them back and converts back.
template <typename T>
void expectRoundTrips(const T& value)
{
  const auto bytes = bytesOf(value);
  EXPECT_EQ(bytes.size(), sen::SerializationTraits<T>::serializedSize(value));
  EXPECT_EQ(fromBytes<T>(bytes), value);
  EXPECT_EQ(sen::toValue<T>(sen::toVariant(value)), value);

  T fromJson {};
  sen::SerializationTraits<T>::fromJsonString(sen::SerializationTraits<T>::toJsonString(value), fromJson);
  EXPECT_EQ(fromJson, value);

  const auto meta = sen::MetaTypeTrait<T>::meta();
  sen::InputStream in(sen::makeConstSpan(bytes));
  sen::Var var;
  sen::impl::readFromStream(var, in, *meta);
  EXPECT_EQ(sen::impl::getSerializedSize(var, meta.type()), bytes.size());
  EXPECT_EQ(sen::toValue<T>(var), value);

  Bytes written;
  sen::ResizableBufferWriter writer(written);
  sen::OutputStream out(writer);
  sen::impl::writeToStream(var, out, *meta);
  EXPECT_EQ(written, bytes);
}

[[nodiscard]] std::string qualifiedName(const sen::ConstTypeHandle<>& type)
{
  return std::string(type->asCustomType()->getQualifiedName());
}

class ShopImpl final: public ShopBase
{
public:
  using ShopBase::commit;
  using ShopBase::ShopBase;

  [[nodiscard]] sen::lang::Value read(std::string_view property, std::vector<uint16_t> path = {}) const
  {
    return senImplGetFieldValueGetter(getClass()->searchPropertyByName(property)->getId(), sen::makeSpan(path))
      .getterFunc();
  }

protected:
  [[nodiscard]] UserId findImpl(const OrderId& order) const override { return UserId {order.get() + 100U}; }

  StrongString renameImpl(const StrongString& name, const StrongEnum& colour) override
  {
    return StrongString {name.get() + "/" + std::to_string(static_cast<int>(colour.get()))};
  }
};

[[nodiscard]] std::shared_ptr<ShopImpl> makeShop()
{
  return std::make_shared<ShopImpl>("shop", sen::VarMap {{"owner", uint32_t {7U}}, {"colour", std::string("green")}});
}

void runAll(sen::impl::WorkQueue* queue)
{
  while (queue->executeAll())
  {
  }
}

}  // namespace

/// @test
/// A strong type over every basic type, numbers of every width, bool, string, an enum and a plain
/// alias, has a StrongTypeType meta type wrapping that type, round trips, and is its wrapped
/// value in bytes, variants, JSON and hash.
/// @requirements(SEN-351)
TEST(StrongTypeGen, everyBasicTypeBehavesAsTheTypeItWraps)
{
  forEachValue(
    [](std::size_t /*index*/, const auto& strong)
    {
      using Strong = std::decay_t<decltype(strong)>;
      using Wrapped = typename Strong::ValueType;
      const auto meta = sen::MetaTypeTrait<Strong>::meta();
      SCOPED_TRACE(std::string(meta->getName()));

      EXPECT_TRUE(meta->isStrongTypeType());
      EXPECT_FALSE(meta->isAliasType());
      EXPECT_EQ(*meta->getWrappedType(), *sen::MetaTypeTrait<Wrapped>::meta());

      expectRoundTrips(strong);
      EXPECT_EQ(bytesOf(strong), bytesOf(strong.get()));
      EXPECT_EQ(sen::toVariant(strong), sen::toVariant(strong.get()));
      EXPECT_EQ(sen::SerializationTraits<Strong>::toJsonString(strong),
                sen::SerializationTraits<Wrapped>::toJsonString(strong.get()));
      EXPECT_EQ(std::hash<Strong> {}(strong), std::hash<Wrapped> {}(strong.get()));
    });

  std::ostringstream printed;
  printed << UserId {42U};
  EXPECT_EQ(printed.str(), "42");

  EXPECT_EQ(sen::MetaTypeTrait<UserId>::meta()->getQualifiedName(), "test.strong.UserId");
  EXPECT_EQ(sen::MetaTypeTrait<UserId>::meta()->getDescription(), "a user identifier");
  EXPECT_EQ(sen::MetaTypeTrait<OrderId>::meta()->getDescription(), "an order identifier");
}

/// @test
/// A structure of strong fields is its plain twin on the wire, keeps the strong types in its meta
/// type, and a query reads each field as the wrapped value, an enum as its underlying number.
/// @requirements(SEN-351)
TEST(StrongTypeGen, aStructOfStrongFieldsIsItsPlainTwinOnTheWire)
{
  const auto everything = someEverything();
  expectRoundTrips(everything);
  EXPECT_EQ(bytesOf(everything), bytesOf(somePlainEverything()));
  EXPECT_EQ(sen::toVariant(everything), sen::toVariant(somePlainEverything()));

  const auto fields = sen::MetaTypeTrait<Everything>::meta()->getFields();
  forEachValue(
    [&everything, &fields](std::size_t index, const auto& strong)
    {
      SCOPED_TRACE(fields[index].name);
      EXPECT_TRUE(fields[index].type->isStrongTypeType());

      std::vector<uint16_t> path {static_cast<uint16_t>(index)};
      const auto value = sen::VariantTraits<Everything>::getFieldValueGetterFunction(sen::makeSpan(path))(&everything);
      const auto expected = queryValueOf(strong.get());
      using Expected = std::decay_t<decltype(expected)>;
      ASSERT_TRUE(std::holds_alternative<Expected>(value));
      EXPECT_EQ(std::get<Expected>(value), expected);
    });
}

/// @test
/// Containers of strong types, and a structure holding them, round trip and are read back
/// through their meta types.
/// @requirements(SEN-351)
TEST(StrongTypeGen, containersOfStrongTypes)
{
  expectRoundTrips(someContainers());
  expectRoundTrips(UserIds {});
  expectRoundTrips(MaybeName {});
}

/// @test
/// Two strong types over the same type are two variant alternatives: the alternative held survives
/// the round trips, and a named alternative, as configuration gives one, is taken by its own name,
/// short or qualified, or its key, never by the name of the type it wraps.
/// @requirements(SEN-351)
TEST(StrongTypeGen, variantsKeepTheStrongAlternative)
{
  for (const auto& id: {AnyId {UserId {7U}}, AnyId {OrderId {7U}}})
  {
    expectRoundTrips(id);
    EXPECT_EQ(fromBytes<AnyId>(bytesOf(id)).index(), id.index());
  }
  EXPECT_NE(bytesOf(AnyId {UserId {7U}}), bytesOf(AnyId {OrderId {7U}}));

  const auto named = [](sen::Var type)
  { return sen::Var(sen::VarMap {{"type", std::move(type)}, {"value", sen::Var(uint32_t {9U})}}); };
  EXPECT_EQ(sen::toValue<AnyId>(named(std::string("OrderId"))), AnyId {OrderId {9U}});
  EXPECT_EQ(sen::toValue<AnyId>(named(std::string("test.strong.UserId"))), AnyId {UserId {9U}});
  EXPECT_EQ(sen::toValue<AnyId>(named(uint32_t {1U})), AnyId {OrderId {9U}});
  EXPECT_THROW(std::ignore = sen::toValue<AnyId>(named(std::string("u32"))), std::exception);
}

/// @test
/// A variant of two strong types over string and a bare string has three distinct C++ alternatives:
/// std::get and std::holds_alternative take each by its type, and the alternative held survives the
/// round trips.
/// @requirements(SEN-351)
TEST(StrongTypeGen, variantOfStrongStringsAndAString)
{
  static_assert(std::is_same_v<AnyName, std::variant<StrongString, Nickname, std::string>>);

  const AnyName strong {StrongString {"zipi"}};
  const AnyName nickname {Nickname {"zape"}};
  const AnyName bare {std::string("pantuflo")};

  EXPECT_EQ(std::get<StrongString>(strong), StrongString {"zipi"});
  EXPECT_EQ(std::get<Nickname>(nickname), Nickname {"zape"});
  EXPECT_EQ(std::get<std::string>(bare), "pantuflo");
  EXPECT_FALSE(std::holds_alternative<Nickname>(strong));
  EXPECT_FALSE(std::holds_alternative<std::string>(nickname));
  EXPECT_THROW(std::ignore = std::get<StrongString>(bare), std::bad_variant_access);

  for (const auto& name: {strong, nickname, bare})
  {
    expectRoundTrips(name);
    EXPECT_EQ(fromBytes<AnyName>(bytesOf(name)).index(), name.index());
  }
}

/// @test
/// A native object with strong members: static properties configured with plain values, typed
/// and untyped access, queries reading wrapped values, a method and an event, and a class meta
/// type that keeps the strong types.
/// @requirements(SEN-351)
TEST(StrongTypeGen, nativeObject)
{
  auto shop = makeShop();
  EXPECT_EQ(shop->getOwner(), UserId {7U});
  EXPECT_EQ(shop->getColour(), StrongEnum {Colour::green});

  shop->setNextLabel(StrongString {"label"});
  shop->setNextEverything(someEverything());
  shop->setNextContainers(someContainers());
  shop->commit(sen::TimeStamp {100});
  EXPECT_EQ(shop->getLabel(), StrongString {"label"});
  EXPECT_EQ(shop->getEverything(), someEverything());
  EXPECT_EQ(shop->getContainers(), someContainers());

  const auto& meta = *shop->getClass();
  EXPECT_EQ(shop->getPropertyUntyped(meta.searchPropertyByName("owner")), sen::Var(uint32_t {7U}));
  EXPECT_EQ(shop->getPropertyUntyped(meta.searchPropertyByName("label")), sen::Var(std::string("label")));

  EXPECT_EQ(std::get<uint32_t>(shop->read("owner")), 7U);
  EXPECT_EQ(std::get<std::string>(shop->read("colour")), "green");
  EXPECT_EQ(std::get<std::string>(shop->read("label")), "label");
  EXPECT_EQ(std::get<uint64_t>(shop->read("everything", {6U})), 10000000000000000000ULL);

  EXPECT_EQ(qualifiedName(meta.searchPropertyByName("owner")->getType()), "test.strong.UserId");
  const auto* find = meta.searchMethodByName("find");
  ASSERT_NE(find, nullptr);
  EXPECT_EQ(qualifiedName(find->getArgs()[0].type), "test.strong.OrderId");
  EXPECT_EQ(qualifiedName(find->getReturnType()), "test.strong.UserId");

  auto* queue = sen::impl::getWorkQueue(shop.get());
  queue->enable();

  std::optional<UserId> found;
  shop->find(OrderId {5U},
             {queue,
              [&found](const sen::MethodCallInfo&, const auto& result)
              {
                ASSERT_TRUE(result.isOk());
                found = result.getValue();
              }});

  // untyped, from plain values, the way the shell or Python calls
  std::optional<sen::Var> renamed;
  shop->invokeUntyped(meta.searchMethodByName("rename"),
                      {sen::Var(std::string("n")), sen::Var(std::string("blue"))},
                      {queue,
                       [&renamed](const sen::MethodCallInfo&, const auto& result)
                       {
                         ASSERT_TRUE(result.isOk());
                         renamed = result.getValue();
                       }});

  std::optional<std::pair<UserId, StrongString>> served;
  auto guard = shop->onServed(
    {queue, [&served](const sen::EventInfo&, const auto& user, const auto& name) { served.emplace(user, name); }});

  std::optional<sen::VarList> untyped;
  auto untypedGuard = shop->onEventUntyped(
    meta.searchEventByName("served"), {queue, [&untyped](const sen::EventInfo&, const auto& args) { untyped = args; }});

  // emitted now: on commit, the event waits for the kernel to run the object's post-commit work
  shop->served(UserId {1U}, StrongString {"zipi"}, sen::Emit::now);
  runAll(queue);

  EXPECT_EQ(found, UserId {105U});
  EXPECT_EQ(renamed, sen::Var(std::string("n/2")));
  EXPECT_EQ(served, std::make_pair(UserId {1U}, StrongString {"zipi"}));
  EXPECT_EQ(untyped, (sen::VarList {sen::Var(uint32_t {1U}), sen::Var(std::string("zipi"))}));
}
