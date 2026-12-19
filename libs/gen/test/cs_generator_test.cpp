// === cs_generator_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "every_kind_model.h"

// sen
#include "sen/core/lang/stl_resolver.h"
#include "sen/gen/cs.h"
#include "sen/gen/glue.h"

// 3rd party
#include <gtest/gtest.h>

// std
#include <array>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen::gen::test::everyKindStl;
using sen::gen::test::ResolvedModel;

/// The mark the generator puts on what only generated code calls, which hides it from an editor's completion.
[[nodiscard]] std::string hiddenMark()
{
  return "[global::System.ComponentModel.EditorBrowsable(global::System.ComponentModel.EditorBrowsableState.Never)]";
}

std::string csOf(const ResolvedModel& model)
{
  std::string all;
  for (const auto& [path, contents]: sen::gen::CsGenerator {}.generate(model.set()))
  {
    std::ignore = path;
    all += contents;
  }
  return all;
}

// The text with every mark replaced by the value.
std::string filled(std::string text, std::string_view mark, std::string_view value)
{
  for (std::size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at + value.size()))
  {
    text.replace(at, mark.size(), value);
  }
  return text;
}

// The text from a marker to the blank line that ends its member, searched from a starting point.
std::string memberAt(const std::string& out, const std::string& marker, std::size_t from = 0U)
{
  const std::size_t at = out.find(marker, from);
  if (at == std::string::npos)
  {
    return {};
  }
  return out.substr(at, out.find("\n\n", at) - at);
}

/// @test
/// Every kind renders with its decoder, and every kind but an enum and a quantity, which the writer writes directly,
/// with its encoder.
TEST(CsRender, everyKindRendersWithItsDecoderAndItsEncoder)
{
  const ResolvedModel model {everyKindStl};
  const auto out = csOf(model);

  for (const auto* type: {"Point", "Circle", "Figure", "Track", "Triple", "MaybeColour", "Metres"})
  {
    EXPECT_NE(out.find(std::string("public static ") + type + " ReadFrom(ref global::Sen.Impl.WireCursor wire)"),
              std::string::npos)
      << type;
  }
  const std::string encoder = "public void WriteTo(ref global::Sen.Impl.WireWriter wire)";
  std::size_t encoders = 0U;
  for (std::size_t at = out.find(encoder); at != std::string::npos; at = out.find(encoder, at + 1U))
  {
    ++encoders;
  }
  EXPECT_EQ(encoders, 6U) << "Point, Circle, Figure, Track, Triple and MaybeColour";
  for (const auto* type: {"Point", "Circle", "Figure", "Track", "Triple", "MaybeColour", "Metres"})
  {
    EXPECT_NE(out.find(hiddenMark() + "\n        public static " + type + " ReadFrom("), std::string::npos)
      << type << "'s decoder is the generated code's and hidden from completion";
  }
  std::size_t hiddenEncoders = 0U;
  for (std::size_t at = out.find(hiddenMark() + "\n        " + encoder); at != std::string::npos;
       at = out.find(hiddenMark() + "\n        " + encoder, at + 1U))
  {
    ++hiddenEncoders;
  }
  EXPECT_EQ(hiddenEncoders, encoders) << "every encoder is hidden from completion";
  EXPECT_NE(out.find("public Track(global::K.Deep.Point[] items)"), std::string::npos);
  EXPECT_NE(out.find("holds at most 8 elements"), std::string::npos) << "a bounded sequence refuses more";
  EXPECT_NE(out.find("holds exactly 3 elements"), std::string::npos) << "an array refuses any other count";
  EXPECT_NE(out.find("public enum Colour : byte"), std::string::npos);
  EXPECT_NE(out.find("public readonly partial struct Derived"), std::string::npos);
  EXPECT_EQ(out.find("Distance"), std::string::npos) << "an alias is its aliased type and emits nothing";
}

// The C# of a class with the given number of u8 properties, p0 first.
std::string csOfClassWith(int properties)
{
  std::string stl = "package p;\nclass C\n{\n";
  for (int i = 0; i < properties; ++i)
  {
    stl += "  var p" + std::to_string(i) + " : u8;\n";
  }
  stl += "}\n";
  const ResolvedModel model {stl};
  return csOf(model);
}

/// @test
/// Select has one shape whatever the property count: a struct of one word for each 64 properties, with None, All, a
/// value per property, |, &, ~, == and !=, which Subscribe takes in an overload of its own.
TEST(CsRender, everyClassSelectsThroughOneStructShape)
{
  for (const int properties: {3, 70})
  {
    const auto out = csOfClassWith(properties);
    EXPECT_NE(out.find("public readonly struct Select : global::System.IEquatable<Select>"), std::string::npos)
      << properties;
    EXPECT_EQ(out.find("enum Select"), std::string::npos) << properties;
    EXPECT_NE(out.find(properties > 64 ? "private Select(ulong word0, ulong word1)" : "private Select(ulong word0)"),
              std::string::npos)
      << properties;
    for (const auto* member: {"public static Select None",
                              "public static Select All",
                              "public static Select P2",
                              "public static Select operator |(Select left, Select right)",
                              "public static Select operator &(Select left, Select right)",
                              "public static Select operator ~(Select value)",
                              "public static bool operator ==(Select left, Select right)",
                              "public static bool operator !=(Select left, Select right)",
                              "public static Subscription Subscribe(global::Sen.RunContext context, string query)\n",
                              ("public static Subscription Subscribe(global::Sen.RunContext context, string query, "
                               "Select select)\n")})
    {
      EXPECT_NE(out.find(member), std::string::npos) << properties << ": " << member;
    }
  }

  const auto wide = csOfClassWith(70);
  EXPECT_NE(
    wide.find("public static Select P69\n            {\n                get { return new Select(0UL, 1UL << 5); }"),
    std::string::npos)
    << "p69 is the sixth bit of the second word";
  EXPECT_NE(wide.find("get { return new Select(0xffffffffffffffffUL, 0x3fUL); }"), std::string::npos)
    << "All holds the 70 bits and no more";
  EXPECT_NE(wide.find("~value.word1_ & 0x3fUL"), std::string::npos) << "~ keeps to the 70 bits";
}

/// @test
/// Every writable property gets SetNext<Name>Async on the object, as C++'s setNext<Name>, writing its value; a property
/// that is not writable gets none.
TEST(CsRender, everyWritablePropertyGetsASetNextRequest)
{
  const ResolvedModel model {R"(package p;
enum Mode : u8 { off, on }
quantity<f64, m> Height [min: 0.0, max: 10.0];
alias Level Height;
struct Pair { a : u8, b : u8 }
variant Either { Pair, Mode }
sequence<u8, 4> Bytes;
optional<u8> MaybeByte;
class Thing
{
  var live   : bool [writable];
  var mode   : Mode [writable];
  var level  : Level [writable];
  var label  : string [writable, confirmed];
  var pair   : Pair [writable];
  var either : Either [writable, confirmed];
  var bytes  : Bytes [writable];
  var maybe  : MaybeByte [writable];
  var row    : u8 [writable];
  var count  : u64;
}
)"};
  const auto out = csOf(model);

  const std::string task = "public global::System.Threading.Tasks.Task<global::Sen.RequestOutcome> SetNext";
  EXPECT_NE(out.find(task + "LiveAsync(bool value, "), std::string::npos);
  EXPECT_NE(out.find("wire.WriteBool(value);"), std::string::npos);
  EXPECT_NE(out.find(task + "ModeAsync(global::P.Mode value, "), std::string::npos);
  EXPECT_NE(out.find("wire.WriteUInt8((byte)(value));"), std::string::npos);
  EXPECT_NE(out.find(task + "LevelAsync(global::P.Height value, "), std::string::npos);
  EXPECT_NE(out.find("wire.WriteFloat64(value.Value);"), std::string::npos);
  EXPECT_NE(out.find(task + "LabelAsync(string value, "), std::string::npos);
  EXPECT_NE(out.find("wire.WriteUtf8(value);"), std::string::npos);
  EXPECT_NE(out.find(task + "RowAsync(byte value, "), std::string::npos) << "named as C++ names it, not as the row";
  EXPECT_NE(out.find(task + "PairAsync(global::P.Pair value, "), std::string::npos);
  EXPECT_NE(out.find(task + "EitherAsync(global::P.Either value, "), std::string::npos);
  EXPECT_NE(out.find(task + "BytesAsync(global::P.Bytes value, "), std::string::npos);
  EXPECT_NE(out.find(task + "MaybeAsync(global::P.MaybeByte value, "), std::string::npos);
  EXPECT_NE(out.find("value.WriteTo(ref wire);"), std::string::npos);
  EXPECT_EQ(out.find(task + "CountAsync("), std::string::npos) << "not writable";
}

/// @test
/// The Base a class publishes through follows C++'s chain: its parent's Base, the constructor's static values parents'
/// first, a static value read only, a static_no_config one set by the owner only, a checked hook per checked property,
/// a body per method numbered parents' first, a deferred one answering through its task, and a local one the author's.
TEST(CsRender, aClassBaseFollowsCppsChainAndDeclaresWhatAnOwnerImplements)
{
  sen::lang::TypeSettings settings;
  settings.classAnnotations["p.Ship"].checkedProperties.insert("speed");
  settings.classAnnotations["p.Ship"].deferredMethods.insert("plot");
  const ResolvedModel model {R"(package p;
class Vessel
{
  var hull  : string [static];
  var draft : f64;
  fn dock(berth: u32) -> bool;
}
class Ship : extends Vessel
{
  var port  : string [static];
  var flag  : string [static_no_config];
  var speed : f64 [writable];
  var name  : u8;
  var meta  : u8;
  var body  : u8;
  fn steer(course: f64);
  fn plot(to: string) -> string;
  fn secret() -> u32 [local];
}
abstract class Squadron
{
  var size : u32;
}
class Buoy
{
  var lit : bool;
}
)",
                             settings};
  const auto out = csOf(model);

  const std::size_t vessel = out.find("public readonly partial struct Vessel");
  const std::size_t ship = out.find("public readonly partial struct Ship");
  const std::size_t squadron = out.find("public readonly partial struct Squadron");
  const std::size_t buoy = out.find("public readonly partial struct Buoy");
  ASSERT_NE(vessel, std::string::npos);
  ASSERT_NE(ship, std::string::npos);
  ASSERT_NE(squadron, std::string::npos);
  ASSERT_NE(buoy, std::string::npos);

  EXPECT_LT(out.find("public abstract partial class Base : global::Sen.NativeObject", vessel), ship);
  EXPECT_NE(out.find("new Body[] { Body.Returns };", vessel), std::string::npos) << "dock";
  EXPECT_NE(out.find("protected abstract bool DockImpl(uint berth);", vessel), std::string::npos);
  EXPECT_NE(out.find("WriteDockAnswer(ref result, DockImpl(a0));", vessel), std::string::npos);

  const std::size_t shipBase = out.find("public abstract partial class Base : global::P.Vessel.Base", ship);
  ASSERT_NE(shipBase, std::string::npos);
  EXPECT_LT(shipBase, squadron);
  EXPECT_NE(out.find("new Body[] { Body.Returns, Body.Void, Body.Deferred };", shipBase), std::string::npos)
    << "dock, steer and plot; secret is local";
  EXPECT_NE(out.find("protected Base(string name, string hull, string port)", shipBase), std::string::npos)
    << "parents' first, and flag is not the constructor's";
  EXPECT_NE(
    out.find(": this(Build(Meta.Package, Meta.ClassId, name, EncodeConstructor(hull, port), Bodies))", shipBase),
    std::string::npos);

  const auto port = memberAt(out, "public string Port", shipBase);
  ASSERT_FALSE(port.empty());
  EXPECT_EQ(port.find("set"), std::string::npos) << "a static value is read only:\n" << port;
  const auto flag = memberAt(out, "public string Flag", shipBase);
  ASSERT_FALSE(flag.empty());
  EXPECT_NE(flag.find("protected set"), std::string::npos) << flag;
  const auto speed = memberAt(out, "public double Speed", shipBase);
  ASSERT_FALSE(speed.empty());
  EXPECT_NE(speed.find("\n                set\n"), std::string::npos) << speed;
  EXPECT_EQ(speed.find("protected"), std::string::npos) << speed;

  EXPECT_NE(out.find("protected virtual bool SpeedAcceptsSet(double value)", shipBase), std::string::npos);
  EXPECT_NE(out.find("return SpeedAcceptsSet(wire.ReadFloat64());", shipBase), std::string::npos);
  EXPECT_NE(out.find("protected abstract void SteerImpl(double course);", shipBase), std::string::npos);
  EXPECT_NE(out.find("case 1:", shipBase), std::string::npos) << "steer's slot follows dock's";
  EXPECT_NE(out.find("SteerImpl(a0);\n                        return false;", shipBase), std::string::npos);
  EXPECT_NE(out.find("protected abstract global::System.Threading.Tasks.Task<string> PlotImpl(string to);", shipBase),
            std::string::npos)
    << "a deferred body answers through its task";
  EXPECT_NE(out.find("protected override DeferredAnswer InvokeDeferred(int slot, ref global::Sen.Impl.WireCursor wire)",
                     shipBase),
            std::string::npos);
  EXPECT_NE(out.find("case 2:\n                    {\n                        string a0 = wire.ReadUtf8().ToString();\n"
                     "                        return Answer(PlotImpl(a0), WritePlotAnswer);",
                     shipBase),
            std::string::npos)
    << "plot's slot follows steer's, and its task is answered with its writer";
  for (const auto* plumbing: {"protected Base(Construction construction)",
                              "protected override bool AcceptsSet(",
                              "protected override bool InvokeBody(",
                              "protected override DeferredAnswer InvokeDeferred("})
  {
    EXPECT_NE(out.find(hiddenMark() + "\n            " + plumbing, shipBase), std::string::npos)
      << plumbing << " is the generated code's and hidden from completion";
  }
  const auto immediate = memberAt(out, "protected override bool InvokeBody", shipBase);
  ASSERT_FALSE(immediate.empty());
  EXPECT_EQ(immediate.find("PlotImpl"), std::string::npos) << "a deferred method is not an immediate body";
  EXPECT_NE(out.find("public abstract uint Secret();", shipBase), std::string::npos)
    << "a local method is the author's, public, and has no slot";
  EXPECT_EQ(out.find("SecretImpl"), std::string::npos);
  EXPECT_NE(out.find("public byte NameMember", shipBase), std::string::npos);
  EXPECT_NE(out.find("public byte MetaMember", shipBase), std::string::npos);
  EXPECT_NE(out.find("public byte BodyMember", shipBase), std::string::npos);

  EXPECT_LT(out.find("public abstract partial class Base : global::Sen.NativeObject", squadron), buoy);
  EXPECT_EQ(out.substr(squadron, buoy - squadron).find("Base(string name"), std::string::npos)
    << "an abstract class cannot be built";
  EXPECT_NE(out.find("public partial class Base : global::Sen.NativeObject", buoy), std::string::npos);
  EXPECT_NE(out.find("public Base(string name)", buoy), std::string::npos);
}

/// @test
/// The Package class names the glue library and carries the token the glue embeds, from the same inputs.
TEST(CsRender, thePackageNamesItsGlueAndCarriesTheGluesToken)
{
  const ResolvedModel model {everyKindStl};
  sen::gen::CsOptions opts;
  opts.packageName = "kinds";
  opts.packageNamespace = "K.Kinds";
  const auto files = sen::gen::CsGenerator {}.generatePackage({&model.set()}, opts);
  ASSERT_EQ(files.size(), 1U);
  EXPECT_EQ(files.begin()->first, std::filesystem::path("kinds_package.cs"));
  const std::string& cs = files.begin()->second;
  EXPECT_NE(cs.find("namespace K.Kinds"), std::string::npos);
  EXPECT_NE(cs.find("public sealed class Package : global::Sen.Impl.ModelPackage"), std::string::npos);
  EXPECT_NE(cs.find("get { return \"kinds\"; }"), std::string::npos);
  EXPECT_NE(cs.find(hiddenMark() + "\n        public override string PackageName"), std::string::npos);
  EXPECT_NE(cs.find(hiddenMark() + "\n        public override ulong ContractToken"), std::string::npos);

  sen::gen::GlueOptions glueOpts;
  glueOpts.packageName = "kinds";
  std::string glue;
  for (const auto& [path, contents]: sen::gen::GlueGenerator {}.generatePackage({&model.set()}, glueOpts))
  {
    std::ignore = path;
    glue += contents;
  }
  const std::string glueMarker = "constexpr uint64_t contractToken = ";
  const std::size_t glueAt = glue.find(glueMarker);
  ASSERT_NE(glueAt, std::string::npos);
  const std::string glueToken =
    glue.substr(glueAt + glueMarker.size(), glue.find("ULL;", glueAt) - glueAt - glueMarker.size());
  EXPECT_EQ(glueToken.rfind("0x", 0U), 0U) << glueToken;
  EXPECT_NE(cs.find("get { return " + glueToken + "UL; }"), std::string::npos) << "the glue's " << glueToken << ":\n"
                                                                               << cs;

  sen::gen::CsOptions unnamed;
  EXPECT_THROW(std::ignore = sen::gen::CsGenerator {}.generatePackage({&model.set()}, unnamed), std::runtime_error);
}

/// @test
/// Every class that can be built gets an exporter on the Package, named after it; a name two packages of the assembly
/// share takes its namespace's last part first. An abstract class gets none, and nor does a package another carries.
TEST(CsRender, thePackageHasAnExporterPerClassThatCanBeBuilt)
{
  const ResolvedModel air {
    "package fleet.air;\nclass Craft { var tail : string [static]; }\nabstract class Shape { var size : u32; }\n"};
  const ResolvedModel sea {
    "package fleet.sea;\nclass Craft { var hull : string [static]; }\nclass Buoy { var depth : f32; }\n"};
  sen::gen::CsOptions opts;
  opts.packageName = "fleet";
  opts.packageNamespace = "Fleet";
  const auto files = sen::gen::CsGenerator {}.generatePackage({&air.set(), &sea.set()}, opts);
  ASSERT_EQ(files.size(), 1U);
  const std::string& cs = files.begin()->second;
  EXPECT_NE(cs.find("public AirCraftExporter AirCraft\n"), std::string::npos) << cs;
  EXPECT_NE(cs.find("public SeaCraftExporter SeaCraft\n"), std::string::npos) << cs;
  EXPECT_NE(cs.find("public BuoyExporter Buoy\n"), std::string::npos) << cs;
  EXPECT_EQ(cs.find("ShapeExporter"), std::string::npos) << cs;
  EXPECT_NE(cs.find("global::System.Func<string, global::Fleet.Sea.Craft.Statics, TImpl> factory"), std::string::npos)
    << cs;

  opts.providedPackages = {"fleet.sea"};
  const std::string alone = sen::gen::CsGenerator {}.generatePackage({&air.set(), &sea.set()}, opts).begin()->second;
  EXPECT_NE(alone.find("public CraftExporter Craft\n"), std::string::npos) << alone;
  EXPECT_EQ(alone.find("BuoyExporter"), std::string::npos) << alone;
}

/// @test
/// A type named Package in the namespace of the generated Package class is refused.
TEST(CsRender, aTypeNamedPackageBesideThePackageClassIsRefused)
{
  const ResolvedModel package {"package p;\nstruct Package { x : u8 }\n"};
  sen::gen::CsOptions opts;
  opts.packageName = "p";
  opts.packageNamespace = "P";
  try
  {
    std::ignore = sen::gen::CsGenerator {}.generatePackage({&package.set()}, opts);
    FAIL() << "a type named Package rendered beside the Package class";
  }
  catch (const std::exception& err)
  {
    EXPECT_NE(std::string(err.what()).find("p.Package"), std::string::npos) << err.what();
  }
  opts.packageNamespace = "P.Glue";
  EXPECT_NO_THROW(std::ignore = sen::gen::CsGenerator {}.generatePackage({&package.set()}, opts))
    << "a Package in another namespace does not clash";
}

/// @test
/// A type named like a member its generated type declares keeps its name, and the member takes "Member": a class's
/// Base, Row, Name or Subscription, a struct's ReadFrom, a quantity's Value, a sequence's Count, a variant's Kind. The
/// code that names the member, in the type and in the types that use it, names it so.
TEST(CsRender, aTypeNamedLikeAGeneratedMemberRenamesTheMember)
{
  const ResolvedModel model {R"(package p;
quantity<f64, m> Value;
struct ReadFrom { v : Value }
sequence<u8, 4> Count;
variant Kind { Value, ReadFrom }
class Base
{
  var count : Count;
  fn ping(k : Kind) -> ReadFrom;
}
class Row : extends Base
{
  var tag : string [static];
}
class Name
{
  var label : string [static];
}
class Subscription
{
  var x : u8;
}
)"};
  const auto out = csOf(model);

  const std::array<std::pair<const char*, const char*>, 13U> renamed {{
    {"public readonly double ValueMember;", "a quantity's number"},
    {"wire.WriteFloat64(V.ValueMember);", "a struct writes the number so"},
    {"public static ReadFrom ReadFromMember(ref global::Sen.Impl.WireCursor wire)", "a struct's decoder"},
    {"return global::P.ReadFrom.ReadFromMember(ref wire);", "a call's answer is read so"},
    {"public int CountMember\n", "a sequence's count"},
    {"int global::System.Collections.Generic.IReadOnlyCollection<byte>.Count\n", "which still implements the list"},
    {"public readonly Kinds KindMember;", "a variant's kind"},
    {"public abstract partial class BaseMember : global::Sen.NativeObject", "a class's Base"},
    {"public abstract partial class Base : global::P.Base.BaseMember", "which a subclass's Base derives from"},
    {"public struct RowMember\n", "a class's Row"},
    {"public string NameMember\n", "a class's name"},
    {"string global::Sen.IObject.Name\n", "which still implements IObject"},
    {"public sealed class SubscriptionMember : global::Sen.Subscription<Row, Subscription>", "a class's Subscription"},
  }};
  for (const auto& [text, what]: renamed)
  {
    EXPECT_NE(out.find(text), std::string::npos) << what << ": " << text;
  }
  EXPECT_NE(out.find("public static SubscriptionMember Subscribe(global::Sen.RunContext context, string query)"),
            std::string::npos);
  EXPECT_NE(out.find("global::Sen.Subscription<RowMember, Row>.RowOf(in core_)"), std::string::npos);

  sen::gen::CsOptions opts;
  opts.packageName = "p";
  opts.packageNamespace = "P.Model";
  const std::string package = sen::gen::CsGenerator {}.generatePackage({&model.set()}, opts).begin()->second;
  EXPECT_NE(package.find("where TImpl : global::P.Base.BaseMember"), std::string::npos) << package;
}

/// @test
/// A class named like the Args or the Handler one of its own events declares keeps its name, and the nested type takes
/// "Member", which the registration names.
TEST(CsRender, aClassNamedLikeItsOwnEventsArgsOrHandlerRenamesThem)
{
  const ResolvedModel model {
    "package p;\nclass AlarmHandler\n{\n  event alarm(level: u8);\n}\n"
    "class ShotArgs\n{\n  event shot();\n}\n"};
  const auto out = csOf(model);
  EXPECT_NE(out.find("public delegate void AlarmHandlerMember(in AlarmArgs args, in global::Sen.EventInfo info);"),
            std::string::npos)
    << out;
  EXPECT_NE(out.find("OnAlarm(global::P.AlarmHandler.AlarmHandlerMember handler)"), std::string::npos);
  EXPECT_NE(out.find("public readonly struct ShotArgsMember\n"), std::string::npos);
  EXPECT_NE(out.find("global::P.ShotArgs.ShotArgsMember args = new global::P.ShotArgs.ShotArgsMember();"),
            std::string::npos);
}

/// @test
/// A type named Equals or GetHashCode is refused: its generated type overrides both, and an override keeps its name.
TEST(CsRender, aTypeNamedEqualsOrGetHashCodeIsRefused)
{
  const std::array<std::pair<const char*, const char*>, 2U> cases {
    {{"package p;\nstruct Equals { x : u8 }\n", "p.Equals: its generated type overrides Equals"},
     {"package p;\nclass GetHashCode\n{\n  var x : u8;\n}\n",
      "p.GetHashCode: its generated type overrides GetHashCode"}}};
  for (const auto& [stl, refusal]: cases)
  {
    const ResolvedModel model {stl};
    try
    {
      std::ignore = csOf(model);
      ADD_FAILURE() << stl << " rendered";
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what()).find(refusal), std::string::npos) << err.what();
    }
  }
}

/// @test
/// Every method a consumer can call is <Name>Async, as C++'s <name> with a MethodCallback, a parent's included and a
/// local one left out; the answer is decoded by the method's own reader, and an argument named deadline is renamed.
TEST(CsRender, everyMethodThatIsNotLocalGetsACallOnTheObject)
{
  const ResolvedModel model {R"(package p;
class A
{
  fn ping(x: u8) -> string;
  fn quiet();
  fn mine() [local];
}
class B : extends A
{
  fn wait(deadline: u8) -> bool;
}
)"};
  const auto out = csOf(model);

  const std::string task = "public global::System.Threading.Tasks.Task";
  EXPECT_NE(out.find(task + "<string> PingAsync(byte x, global::Sen.Deadline deadline = default)"), std::string::npos)
    << out;
  EXPECT_NE(out.find(task + " QuietAsync(global::Sen.Deadline deadline = default)"), std::string::npos);
  EXPECT_NE(out.find(task + "<bool> WaitAsync(byte deadlineValue, global::Sen.Deadline deadline = default)"),
            std::string::npos);
  EXPECT_NE(out.find("wire.WriteUInt8(deadlineValue);"), std::string::npos);
  EXPECT_NE(out.find("return core_.Call("), std::string::npos);
  EXPECT_NE(out.find("DecodePingAnswer);"), std::string::npos);
  EXPECT_NE(out.find("return wire.ReadUtf8().ToString();"), std::string::npos);
  EXPECT_EQ(out.find("MineAsync"), std::string::npos) << "no consumer is offered a local method";

  const std::size_t classB = out.find("public readonly partial struct B");
  ASSERT_NE(classB, std::string::npos);
  EXPECT_NE(out.find(task + "<string> PingAsync(", classB), std::string::npos) << "a parent's method on B itself";
}

/// @test
/// A method whose call would take a request's name on the object is refused.
TEST(CsRender, aMethodNamedLikeARequestIsRefused)
{
  const ResolvedModel model {"package p;\nclass A\n{\n  var speed : f64 [writable];\n  fn setNextSpeed(v: f64);\n}\n"};
  try
  {
    std::ignore = csOf(model);
    FAIL() << "a method and a request both named SetNextSpeedAsync rendered";
  }
  catch (const std::exception& err)
  {
    EXPECT_NE(std::string(err.what())
                .find("p.A: the request of speed and the method setNextSpeed are both "
                      "SetNextSpeedAsync in C#"),
              std::string::npos)
      << err.what();
  }
}

/// @test
/// The class's own type is the object a consumer holds, as C++'s generated interface: its name, whether it is still
/// there, the instant of its values, a getter for every property read from its row, a parent's included, and equality.
TEST(CsRender, theClassItselfIsTheObjectWithItsNameItsPropertiesAndEquality)
{
  const ResolvedModel model {R"(package p;
class A
{
  var label : string [static];
  var armed : bool;
}
class B : extends A
{
  var speed : f64;
}
)"};
  const auto out = csOf(model);
  const std::size_t classB =
    out.find("public readonly partial struct B : global::Sen.IObject, global::System.IEquatable<B>");
  ASSERT_NE(classB, std::string::npos) << out;
  const std::string forB = out.substr(classB);

  EXPECT_NE(forB.find("public string Name"), std::string::npos);
  EXPECT_NE(forB.find("public bool IsAlive"), std::string::npos);
  EXPECT_NE(forB.find("public global::Sen.TimeStamp LastCommitTime"), std::string::npos);
  const std::string row = "get { return global::Sen.Subscription<Row, B>.RowOf(in core_).";
  EXPECT_NE(forB.find("public double Speed\n        {\n            " + row + "Speed; }"), std::string::npos) << forB;
  EXPECT_NE(forB.find("public global::Sen.Utf8Ref Label\n        {\n            " + row + "Label; }"),
            std::string::npos)
    << "a parent's property, the type its row holds";
  EXPECT_NE(forB.find("public bool Armed\n        {\n            " + row + "Armed; }"), std::string::npos);
  EXPECT_NE(forB.find("As C++'s getSpeed(): the value the last cycle read."), std::string::npos);
  EXPECT_NE(forB.find("public bool Equals(B other)"), std::string::npos);
  EXPECT_NE(forB.find("public static bool operator ==(B left, B right)"), std::string::npos);
  EXPECT_NE(forB.find("public override int GetHashCode()"), std::string::npos);
}

/// @test
/// A property spelled like a member its class's own type declares, or like the class, takes a suffix there; its row
/// keeps Sen's spelling, which meets nothing in the row.
TEST(CsRender, aPropertySpelledLikeAMemberOfItsClassTakesASuffixOnTheObject)
{
  const ResolvedModel model {R"(package p;
class Gauge
{
  var name : u8;
  var meta : u8;
  var gauge : u8;
  var isAlive : bool;
}
)"};
  const auto out = csOf(model);
  const std::string row = "RowOf(in core_).";

  EXPECT_NE(
    out.find("public byte NameMember\n        {\n            get { return global::Sen.Subscription<Row, Gauge>." + row +
             "Name; }"),
    std::string::npos)
    << out;
  EXPECT_NE(out.find("public byte MetaMember\n"), std::string::npos);
  EXPECT_NE(out.find("public byte GaugeField\n"), std::string::npos) << "C# refuses a member named as its type";
  EXPECT_NE(out.find("public bool IsAliveMember\n"), std::string::npos);
  EXPECT_NE(out.find("public byte Gauge { get; internal set; }"), std::string::npos) << "the row's keeps the name";
  EXPECT_NE(out.find("public string Name\n"), std::string::npos) << "the object's own name is still there";
}

/// @test
/// A property that would share a name with a call, a request or a registration of its class is refused.
TEST(CsRender, aPropertyNamedLikeAnotherMemberOfItsClassIsRefused)
{
  const std::array<std::pair<const char*, const char*>, 3U> cases {
    {{"  var pingAsync : u8;\n  fn ping();\n", "the property pingAsync and the method ping are both PingAsync in C#"},
     {"  var onMoved : u8;\n  event moved(x: u8);\n",
      "the property onMoved and the event moved are both OnMoved in C#"},
     {"  var speed : u8;\n  var onSpeedChanged : u8;\n",
      "the property onSpeedChanged and the change watch of speed are both OnSpeedChanged in C#"}}};
  for (const auto& [members, why]: cases)
  {
    const ResolvedModel model {std::string("package p;\nclass A\n{\n") + members + "}\n"};
    try
    {
      std::ignore = csOf(model);
      FAIL() << "rendered: " << why;
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what()).find(std::string("p.A: ") + why), std::string::npos) << err.what();
    }
  }
}

/// @test
/// An argument whose C# name would meet another's, once wire or deadline is renamed, is refused.
TEST(CsRender, anArgumentNamedLikeAnotherIsRefused)
{
  const std::array<std::pair<const char*, const char*>, 2U> cases {
    {{"wire: u8, wireValue: u8", "the argument wire of f and the argument wireValue of f are both wireValue in C#"},
     {"deadline: u8, deadlineValue: u8",
      "the argument deadline of f and the argument deadlineValue of f are both deadlineValue in C#"}}};
  for (const auto& [args, refusal]: cases)
  {
    const ResolvedModel model {std::string("package p;\nclass A\n{\n  fn f(") + args + ");\n}\n"};
    try
    {
      std::ignore = csOf(model);
      ADD_FAILURE() << "f(" << args << ") rendered";
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what()).find(std::string("p.A: ") + refusal), std::string::npos) << err.what();
    }
  }
}

/// @test
/// Every event, a parent's included, gets On<Name> on the handle, as C++'s on<Name>, its Args and Handler living in
/// the class that declares it; every dynamic property gets On<Name>Changed; the Base raises its own events only.
TEST(CsRender, everyEventGetsARegistrationOnTheObjectAndARaiseOnTheBase)
{
  const ResolvedModel model {R"(package p;
class A
{
  var level : u8;
  var label : string [static];
  event moved(x: u8, why: string);
  event levelChanged(previous: u8);
}
class B : extends A
{
  var speed : f32 [writable];
  event stopped();
  event turned(mode: u8);
}
)"};
  const auto out = csOf(model);
  const std::string forB = out.substr(out.find("public readonly partial struct B"));

  EXPECT_NE(out.find("public MovedArgs(byte x, global::Sen.Utf8Ref why)"), std::string::npos) << out;
  EXPECT_NE(out.find("public readonly global::Sen.Utf8Ref Why;"), std::string::npos) << "a string is a view";
  EXPECT_NE(out.find("public delegate void MovedHandler(in MovedArgs args, in global::Sen.EventInfo info);"),
            std::string::npos);
  EXPECT_EQ(forB.find("struct MovedArgs"), std::string::npos) << "a parent's Args live in the parent's class";
  EXPECT_EQ(out.find("public StoppedArgs("), std::string::npos) << "no constructor without arguments, as C# 9 asks";

  EXPECT_NE(forB.find("public global::System.IDisposable OnMoved(global::P.A.MovedHandler handler)"), std::string::npos)
    << forB;
  EXPECT_NE(forB.find("global::P.A.MovedArgs args = new global::P.A.MovedArgs(wire.ReadUInt8(), wire.ReadUtf8());"),
            std::string::npos);
  EXPECT_NE(forB.find("public global::System.IDisposable OnStopped(global::P.B.StoppedHandler handler)"),
            std::string::npos);
  EXPECT_NE(forB.find("OnLevelChanged(global::Sen.ChangedHandler<byte> handler)"), std::string::npos)
    << "a parent's dynamic property";
  EXPECT_NE(forB.find("OnSpeedChanged(global::Sen.ChangedHandler<float> handler)"), std::string::npos);
  EXPECT_EQ(out.find("OnLabelChanged"), std::string::npos) << "a static property has no change watch";
  EXPECT_NE(forB.find("new global::Sen.Impl.WireCursor(block, 8, block.Length - 8)"), std::string::npos);
  EXPECT_NE(forB.find("handler(value, info);"), std::string::npos) << "a ChangedHandler takes the value as it is";
  EXPECT_EQ(out.find("handler(in value"), std::string::npos);

  EXPECT_NE(out.find("protected void Moved(byte x, string why, global::Sen.Emit mode = global::Sen.Emit.OnCommit)"),
            std::string::npos);
  EXPECT_NE(out.find("wire.WriteUtf8(why);"), std::string::npos);
  EXPECT_EQ(forB.find("protected void Moved("), std::string::npos) << "the parent's Base raises its own";
  EXPECT_NE(forB.find("protected void Stopped(global::Sen.Emit mode = global::Sen.Emit.OnCommit)"), std::string::npos);
  EXPECT_NE(forB.find("protected void Turned(byte modeValue, global::Sen.Emit mode = global::Sen.Emit.OnCommit)"),
            std::string::npos)
    << "an argument named mode is renamed";
  const std::size_t turned = forB.find("protected void Turned(");
  const std::string raise = forB.substr(turned, forB.find("\n            }\n", turned) - turned);
  EXPECT_NE(raise.find("wire.WriteUInt8(modeValue);"), std::string::npos) << raise;
  EXPECT_NE(raise.find("Raise(0x"), std::string::npos);
  EXPECT_NE(raise.find("U, wire.ToArray(), mode);"), std::string::npos);

  EXPECT_NE(forB.find("OnLevelChanged(global::P.A.LevelChangedHandler handler)"), std::string::npos)
    << "an event named like a change watch is its overload, as C++ declares both";
  EXPECT_NE(forB.find("OnLevelChanged(global::Sen.ChangedHandler<byte> handler)"), std::string::npos);
}

/// @test
/// Beside the delegate with in parameters, every registration, a parent's event's included, takes an Action of the
/// Args, with or without the EventInfo, which refuses a null handler and goes through the delegate's registration.
TEST(CsRender, everyEventRegistrationAlsoTakesAnActionOfItsArgs)
{
  const ResolvedModel model {R"(package p;
class A
{
  event moved(x: u8);
}
class B : extends A
{
  event stopped();
}
)"};
  const auto out = csOf(model);
  const std::string forB = out.substr(out.find("public readonly partial struct B"));

  const std::array<std::pair<const char*, const char*>, 4U> overloads {{
    {"OnMoved(global::System.Action<global::P.A.MovedArgs> handler)",
     "return OnMoved((in global::P.A.MovedArgs args, in global::Sen.EventInfo info) => handler(args));"},
    {"OnMoved(global::System.Action<global::P.A.MovedArgs, global::Sen.EventInfo> handler)",
     "return OnMoved((in global::P.A.MovedArgs args, in global::Sen.EventInfo info) => handler(args, info));"},
    {"OnStopped(global::System.Action<global::P.B.StoppedArgs> handler)",
     "return OnStopped((in global::P.B.StoppedArgs args, in global::Sen.EventInfo info) => handler(args));"},
    {"OnStopped(global::System.Action<global::P.B.StoppedArgs, global::Sen.EventInfo> handler)",
     "return OnStopped((in global::P.B.StoppedArgs args, in global::Sen.EventInfo info) => handler(args, info));"},
  }};
  for (const auto& [signature, forwarding]: overloads)
  {
    const std::size_t at = forB.find(std::string("public global::System.IDisposable ") + signature);
    ASSERT_NE(at, std::string::npos) << signature << "\n" << forB;
    const std::string body = forB.substr(at, forB.find("\n        }\n", at) - at);
    EXPECT_NE(body.find("throw new global::System.ArgumentNullException(nameof(handler));"), std::string::npos) << body;
    EXPECT_NE(body.find(forwarding), std::string::npos) << body;
  }
}

/// @test
/// An event whose registration would take a change watch's name where C++ cannot carry both, whose raise would take a
/// Base member's name, its own or a parent's, or whose arguments would meet once mode is renamed, is refused.
TEST(CsRender, anEventNamedLikeAnotherMemberIsRefused)
{
  const std::array<std::pair<const char*, const char*>, 5U> cases {
    {{"class A\n{\n  var level : u8;\n  event levelChanged();\n}\n",
      "p.A: the event levelChanged and the change watch of level are both OnLevelChanged in C#, with one signature in "
      "C++"},
     {"class A\n{\n  event levelChanged(x: u8);\n}\nclass B : extends A\n{\n  var level : u8;\n}\n",
      "p.B: the event levelChanged and the change watch of level are both OnLevelChanged in C#, declared in different "
      "classes"},
     {"class A\n{\n  var level : u8;\n  event level();\n}\n",
      "p.A: the property level and the event level are both Level in C#"},
     {"class A\n{\n  event level();\n}\nclass B : extends A\n{\n  var level : u8;\n}\n",
      "p.B: the property level and the event level of p.A are both Level in C#"},
     {"class A\n{\n  event turned(mode: u8, modeValue: u8);\n}\n",
      "p.A: the argument mode of turned and the argument modeValue of turned are both modeValue in C#"}}};
  for (const auto& [classes, expected]: cases)
  {
    const ResolvedModel model {std::string("package p;\n") + classes};
    try
    {
      std::ignore = csOf(model);
      ADD_FAILURE() << classes << " rendered";
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what()).find(expected), std::string::npos) << err.what();
    }
  }
}

/// @test
/// A local method keeps its own name in C#, so one named like a property of its class or of a parent is refused.
TEST(CsRender, aLocalMethodNamedLikeAPropertyIsRefused)
{
  const ResolvedModel own {"package p;\nclass A\n{\n  var speed : f64;\n  fn speed() -> f64 [local];\n}\n"};
  try
  {
    std::ignore = csOf(own);
    FAIL() << "a local method and a property both named Speed rendered";
  }
  catch (const std::exception& err)
  {
    EXPECT_NE(std::string(err.what()).find("p.A: the property speed and the local method speed are both Speed"),
              std::string::npos)
      << err.what();
  }

  const ResolvedModel inherited {
    "package p;\nclass A\n{\n  var speed : f64;\n}\nclass B : extends A\n{\n  fn speed() -> f64 [local];\n}\n"};
  try
  {
    std::ignore = csOf(inherited);
    FAIL() << "a local method named like a parent's property rendered";
  }
  catch (const std::exception& err)
  {
    EXPECT_NE(std::string(err.what()).find("p.B"), std::string::npos) << err.what();
  }
}

/// @test
/// Each shape gives two members of one C# name in one scope of the generated code, or a Base member named like one a
/// parent's Base declares, and is refused.
TEST(CsRender, twoMembersOfOneNameInAGeneratedScopeAreRefused)
{
  const std::vector<std::pair<std::string, std::string>> cases = {
    {"class A\n{\n  var fooImpl : u8;\n  fn foo();\n}\n",
     "p.A: the property fooImpl and the method foo are both FooImpl in C#"},
    {"class A\n{\n  fn foo();\n}\nclass B : extends A\n{\n  var fooImpl : u8;\n}\n",
     "p.B: the property fooImpl and the method foo of p.A are both FooImpl in C#"},
    {"class A\n{\n  event raise(a: u8);\n  event raiseMember(b: u8);\n}\n",
     "p.A: the event raise and the event raiseMember are both RaiseMember in C#"},
    {"class A\n{\n  var update : u8;\n  var updateMember : u8;\n}\n",
     "p.A: the property update and the property updateMember are both UpdateMember in C#"},
    {"class A\n{\n  var row : u8;\n  var rowField : u8;\n}\n",
     "p.A: the property row and the property rowField are both RowField in C#"},
    {"class A\n{\n  fn jot(wire: u8, wireValue: u8) [local];\n}\n",
     "p.A: the argument wire of jot and the argument wireValue of jot are both wireValue in C#"},
    {"class A\n{\n  event rang(toString: u8, toStringMember: u8);\n}\n",
     "p.A: the argument toString of rang and the argument toStringMember of rang are both ToStringMember in C#"},
  };
  for (const auto& [stl, refusal]: cases)
  {
    const ResolvedModel model {"package p;\n" + stl};
    try
    {
      std::ignore = csOf(model);
      ADD_FAILURE() << "rendered: " << stl;
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what()).find(refusal), std::string::npos) << err.what();
    }
  }
}

/// @test
/// A type named like its own namespace compiles but reads badly, so it is reported, with the package to move; a mapping
/// that moves the namespace clears it. The last segment counts, so a nested package's type is reported too.
TEST(CsRender, aTypeNamedLikeItsOwnNamespaceIsReported)
{
  const ResolvedModel timer {"package timer;\nstruct Timer { x : u8 }\nstruct Other { x : u8 }\n"};
  const auto warnings = sen::gen::CsGenerator::namingWarnings({&timer.set()}, {});
  ASSERT_EQ(warnings.size(), 1U);
  EXPECT_NE(warnings[0].find("timer.Timer is named like its C# namespace Timer"), std::string::npos) << warnings[0];
  EXPECT_NE(warnings[0].find("timer=Timers"), std::string::npos) << warnings[0];

  sen::gen::CsOptions moved;
  moved.namespaces = {{"timer", "Timers"}};
  EXPECT_TRUE(sen::gen::CsGenerator::namingWarnings({&timer.set()}, moved).empty());

  const ResolvedModel ship {"package fleet.ship;\nstruct Ship { x : u8 }\n"};
  EXPECT_EQ(sen::gen::CsGenerator::namingWarnings({&ship.set()}, {}).size(), 1U);
}

/// @test
/// A type named like a namespace another input of its assembly declares, or one above it, is refused; a mapping that
/// moves the namespace away lets both through. The generated Package class is such a type too.
TEST(CsRender, aTypeNamedLikeANamespaceOfItsAssemblyIsRefused)
{
  const ResolvedModel fleet {"package fleet;\nstruct Ship { x : u8 }\n"};
  const ResolvedModel parts {"package fleet.ship;\nstruct Part { x : u8 }\n"};
  const ResolvedModel hull {"package fleet.ship.hull;\nstruct Plate { x : u8 }\n"};
  for (const auto& [other, package]: {std::pair {&parts, "fleet.ship"}, std::pair {&hull, "fleet.ship.hull"}})
  {
    try
    {
      sen::gen::CsGenerator::checkAssembly({&other->set(), &fleet.set()}, {});
      ADD_FAILURE() << "a type and a namespace of one name passed, beside " << package;
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what())
                  .find(std::string("fleet.Ship: its C# name Fleet.Ship is also a namespace, from package ") + package),
                std::string::npos)
        << err.what();
    }
  }

  sen::gen::CsOptions moved;
  moved.namespaces = {{"fleet.ship", "Fleet.Parts"}};
  EXPECT_NO_THROW(sen::gen::CsGenerator::checkAssembly({&parts.set(), &fleet.set()}, moved));
  EXPECT_NO_THROW(sen::gen::CsGenerator::checkAssembly({&fleet.set()}, {}));

  sen::gen::CsOptions packaged;
  packaged.namespaces = {{"fleet.ship", "Fleet.Package"}};
  packaged.packageName = "fleet";
  packaged.packageNamespace = "Fleet";
  try
  {
    sen::gen::CsGenerator::checkAssembly({&parts.set()}, packaged);
    ADD_FAILURE() << "the Package class and a namespace of one name passed";
  }
  catch (const std::exception& err)
  {
    EXPECT_NE(std::string(err.what()).find("the Package class of fleet: its C# name Fleet.Package is also a namespace"),
              std::string::npos)
      << err.what();
  }
}

/// @test
/// A class of an assembly built beside a glue names its package, which its subscriptions and owners link on first use;
/// one built with no glue names none.
TEST(CsRender, aGluedClassLinksItsPackageOnFirstUse)
{
  const ResolvedModel model {"package p;\nclass A\n{\n  var x : u8;\n}\n"};
  sen::gen::CsOptions opts;
  opts.packageName = "p";
  opts.packageNamespace = "P.Glued";
  std::string glued;
  for (const auto& [path, contents]: sen::gen::CsGenerator {}.generate(model.set(), opts))
  {
    std::ignore = path;
    glued += contents;
  }
  EXPECT_NE(
    glued.find("internal static readonly global::Sen.Impl.ModelPackage Package = new global::P.Glued.Package();"),
    std::string::npos)
    << glued;
  EXPECT_NE(glued.find("IdsOf(select), Meta.Package)"), std::string::npos) << "the subscription links it";
  EXPECT_NE(glued.find("Build(Meta.Package, Meta.ClassId, name,"), std::string::npos) << "the owner links it";

  const auto unglued = csOf(model);
  EXPECT_NE(unglued.find("internal static readonly global::Sen.Impl.ModelPackage Package = null;"), std::string::npos);
}

/// @test
/// An STL file's C# goes under its own directory relative to the given one, so two files of one name in different
/// directories stay apart; a file outside it is refused.
TEST(CsRender, anStlFilesCsGoesUnderItsOwnDirectory)
{
  const ResolvedModel model {"package p;\nstruct S { x : u8 }\n"};
  sen::gen::CsOptions opts;
  opts.relativeTo = "/models";
  sen::gen::CsGenerator generator;
  const auto pathOf = [&](const std::string& fileName)
  {
    sen::lang::TypeSet set = model.set();
    set.fileName = fileName;
    const auto files = generator.generate(set, opts);
    return files.size() == 1U ? files.begin()->first : std::filesystem::path {};
  };
  EXPECT_EQ(pathOf("/models/a/types.stl"), std::filesystem::path("a/types.stl.cs"));
  EXPECT_EQ(pathOf("/models/b/types.stl"), std::filesystem::path("b/types.stl.cs"));
  EXPECT_EQ(pathOf("/models/types.stl"), std::filesystem::path("types.stl.cs"));
  EXPECT_THROW(std::ignore = pathOf("/elsewhere/types.stl"), std::runtime_error);
}

/// @test
/// Every value type compares by value: it is IEquatable of itself, compares its fields, its alternative or its
/// elements, and has GetHashCode, Equals(object), == and !=.
TEST(CsRender, everyValueTypeComparesByValue)
{
  const ResolvedModel model {everyKindStl};
  const auto out = csOf(model);
  for (const std::string type: {"Point", "Circle", "Figure", "Track", "Triple", "MaybeColour", "Metres"})
  {
    for (const auto* text: {"global::System.IEquatable<@type>",
                            "public bool Equals(@type other)",
                            "public override int GetHashCode()",
                            "return obj is @type other && Equals(other);",
                            "public static bool operator ==(@type left, @type right)",
                            "public static bool operator !=(@type left, @type right)"})
    {
      const auto member = filled(text, "@type", type);
      EXPECT_NE(out.find(member, out.find("struct " + type)), std::string::npos) << type << ": " << member;
    }
  }
  const std::string comparer = "global::System.Collections.Generic.EqualityComparer<";
  const auto circle = memberAt(out, "public bool Equals(Circle other)");
  EXPECT_NE(circle.find(comparer + "global::K.Deep.Metres>.Default.Equals(X, other.X)"), std::string::npos) << circle;
  EXPECT_NE(circle.find(comparer + "global::K.Deep.Point>.Default.Equals(Centre, other.Centre)"), std::string::npos)
    << "a struct compares its parent's fields and its own";
  const auto figure = memberAt(out, "public bool Equals(Figure other)");
  EXPECT_NE(figure.find("if (Kind != other.Kind)"), std::string::npos) << figure;
  EXPECT_NE(figure.find("case Kinds.Circle:\n                    return " + comparer +
                        "global::K.Deep.Circle>.Default.Equals(Circle, other.Circle);"),
            std::string::npos)
    << "a variant compares the alternative it holds";
  const auto track = memberAt(out, "public bool Equals(Track other)");
  EXPECT_NE(track.find(comparer + "global::K.Deep.Point>.Default.Equals(this[i], other[i])"), std::string::npos)
    << "a sequence compares its elements:\n"
    << track;
}

/// @test
/// A sequence is an IReadOnlyList of its elements; foreach takes its struct enumerator, and the interface's
/// GetEnumerator gives the same enumerator.
TEST(CsRender, aSequenceIsAReadOnlyListOfItsElements)
{
  const ResolvedModel model {everyKindStl};
  const auto out = csOf(model);
  for (const auto& [type, element]: {std::pair<std::string, std::string> {"Track", "global::K.Deep.Point"},
                                     std::pair<std::string, std::string> {"Triple", "global::K.Deep.Metres"}})
  {
    const std::size_t at = out.find("public readonly struct " + type);
    ASSERT_NE(at, std::string::npos) << type;
    for (const auto* text:
         {"public readonly struct @type : @generic.IReadOnlyList<@element>, global::System.IEquatable<@type>",
          "public Enumerator GetEnumerator()",
          ("@generic.IEnumerator<@element> @generic.IEnumerable<@element>.GetEnumerator()\n        {\n            "
           "return GetEnumerator();"),
          "global::System.Collections.IEnumerator global::System.Collections.IEnumerable.GetEnumerator()",
          "public struct Enumerator : @generic.IEnumerator<@element>"})
    {
      const auto member = filled(
        filled(filled(text, "@type", type), "@element", element), "@generic", "global::System.Collections.Generic");
      EXPECT_NE(out.find(member, at), std::string::npos) << type << ": " << member;
    }
  }
}

/// @test
/// A fixed-size sequence holds its count in every value, a default one included, whose elements are their type's
/// default, as its encoding writes them.
TEST(CsRender, aFixedSizeSequenceHoldsItsCountInADefaultValue)
{
  const ResolvedModel model {"package p;\narray<u8, 3> Bytes;\narray<string, 2> Names;\n"};
  const auto out = csOf(model);
  const std::size_t bytes = out.find("public readonly struct Bytes");
  const std::size_t names = out.find("public readonly struct Names");
  ASSERT_NE(bytes, std::string::npos);
  ASSERT_NE(names, std::string::npos);

  EXPECT_LT(out.find("public int Count\n        {\n            get { return MaxCount; }", bytes), names);
  EXPECT_LT(out.find("if (bytes_ == null)\n                {\n                    return default(byte);", bytes), names)
    << "an element read where it lies";
  EXPECT_NE(out.find("public int Count\n        {\n            get { return MaxCount; }", names), std::string::npos);
  EXPECT_NE(out.find("return items_ == null ? default(global::Sen.Utf8Ref) : items_[index];", names), std::string::npos)
    << "an element decoded into an array";
}

/// @test
/// The generated code writes its rows and builds its variants through members of its own assembly: a row's properties
/// have internal setters, and a variant has private constructors. It names nothing that writes through a read-only
/// reference.
TEST(CsRender, generatedCodeWritesItsRowsAndVariantsItself)
{
  const ResolvedModel model {everyKindStl};
  const auto out = csOf(model);
  EXPECT_EQ(out.find("RowField"), std::string::npos);
  EXPECT_EQ(out.find("Unsafe"), std::string::npos);

  const std::size_t derived = out.find("public readonly partial struct Derived");
  ASSERT_NE(derived, std::string::npos);
  for (const auto* text: {"public struct Row\n",
                          "public global::Sen.TimeStamp CommitTime { get; internal set; }",
                          "public global::K.Deep.Figure Shape { get; internal set; }",
                          "internal byte Live_;",
                          "public readonly bool Live\n",
                          "row.Shape = global::K.Deep.Figure.ReadFrom(ref wire);",
                          "row.Live_ = wire.ReadUInt8();",
                          "row.CommitTime = at;"})
  {
    EXPECT_NE(out.find(text, derived), std::string::npos) << text;
  }
  for (const auto* text: {"private Figure(Kinds kind, global::K.Deep.Point value)\n            : this()",
                          "return new Figure(Kinds.Point, value);",
                          "return new Figure(Kinds.Circle, global::K.Deep.Circle.ReadFrom(ref wire));"})
  {
    EXPECT_NE(out.find(text), std::string::npos) << text;
  }
}

/// @test
/// A generated method's doc comment gives the model's description first, then each parameter, the answer and the
/// exceptions; an argument's line is its model description, or a plain line where the model has none.
TEST(CsRender, generatedMethodsDocumentTheirParametersAnswerAndExceptions)
{
  const ResolvedModel model {R"(package p;
class A
{
  // Turns the craft.
  fn turn(heading : f64 // The heading to take, in degrees.
         , rate : f64) -> bool;

  // Emitted on arrival.
  event arrived(place : string // Where it arrived.
               );
}
)"};
  const auto out = csOf(model);

  EXPECT_NE(out.find("        /// <summary>Turns the craft.</summary>\n        /// <remarks>\n"), std::string::npos)
    << out;
  EXPECT_NE(out.find("        /// <param name=\"heading\">The heading to take, in degrees.</param>\n"
                     "        /// <param name=\"rate\">The rate argument.</param>\n"
                     "        /// <param name=\"deadline\">The bound on the call; the default leaves it to Sen, which "
                     "sets none.</param>\n"
                     "        /// <returns>A task that ends with the answer, or faults with a "
                     "CallFailedException.</returns>\n"
                     "        /// <exception cref=\"global::Sen.SenException\">The call cannot be "
                     "started.</exception>\n"
                     "        public global::System.Threading.Tasks.Task<bool> TurnAsync(double heading, "
                     "double rate, "),
            std::string::npos)
    << "the call";
  EXPECT_NE(out.find("            /// <param name=\"heading\">The heading to take, in degrees.</param>\n"
                     "            /// <param name=\"rate\">The rate argument.</param>\n"
                     "            /// <returns>The answer.</returns>\n"
                     "            protected abstract bool TurnImpl(double heading, double rate);"),
            std::string::npos)
    << "the body";
  EXPECT_NE(out.find("            /// <param name=\"place\">Where it arrived.</param>\n"
                     "            /// <param name=\"mode\">When the event is sent: at this object's commit unless "
                     "given.</param>\n"),
            std::string::npos)
    << "the raise";
  EXPECT_NE(
    out.find("/// <summary>Where it arrived.</summary>\n            public readonly global::Sen.Utf8Ref Place;"),
    std::string::npos)
    << "the argument as a handler reads it";
}

/// @test
/// An argument or a field named like a C# keyword is a parameter escaped with @, and its param tag names it without
/// the @, as C# matches a param tag to its parameter.
TEST(CsRender, aParamTagNamesAKeywordParameterWithoutItsEscape)
{
  const ResolvedModel model {R"(package p;
struct S { base : u8 }
class A
{
  var lit : string [static];
  fn take(object : u8) -> u8;
  fn mine(params : u8) [local];
  event took(lock : u8);
}
)"};
  const auto out = csOf(model);
  for (const auto* text: {"public S(byte @base)",
                          "TakeAsync(byte @object, ",
                          "protected abstract byte TakeImpl(byte @object);",
                          "public abstract void Mine(byte @params);",
                          "public TookArgs(byte @lock)",
                          "protected void Took(byte @lock, "})
  {
    EXPECT_NE(out.find(text), std::string::npos) << text;
  }
  for (const auto* tag:
       {"<param name=\"base\">", "<param name=\"object\">", "<param name=\"params\">", "<param name=\"lock\">"})
  {
    EXPECT_NE(out.find(tag), std::string::npos) << tag;
  }
  EXPECT_EQ(out.find("<param name=\"@"), std::string::npos) << out;
}

/// @test
/// A struct whose members would meet in C#, as fields or as constructor parameters once renamed, is refused, and so
/// is a class whose constructor would take one parameter name twice.
TEST(CsRender, aStructOrAConstructorWhoseNamesWouldMeetIsRefused)
{
  const std::array<std::pair<const char*, const char*>, 4U> cases {
    {{"struct S { wire : u8, wireValue : u8 }\n", "p.S: the field wire and the field wireValue are both wireValue"},
     {"struct S { s : u8, sField : u8 }\n", "p.S: the field s and the field sField are both SField"},
     {"struct S { readFrom : u8, readFromMember : u8 }\n",
      "p.S: the field readFrom and the field readFromMember are both ReadFromMember"},
     {"class A\n{\n  var name : string [static];\n  var nameValue : string [static];\n}\n",
      "p.A: the argument name of the constructor and the argument nameValue of the constructor are both nameValue"}}};
  for (const auto& [stl, refusal]: cases)
  {
    const ResolvedModel model {std::string("package p;\n") + stl};
    try
    {
      std::ignore = csOf(model);
      ADD_FAILURE() << stl << " rendered";
    }
    catch (const std::exception& err)
    {
      EXPECT_NE(std::string(err.what()).find(refusal), std::string::npos) << err.what();
    }
  }
}

}  // namespace
