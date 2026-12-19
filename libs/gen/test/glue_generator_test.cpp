// === glue_generator_test.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "every_kind_model.h"

// sen
#include "sen/c/glue.h"
#include "sen/gen/glue.h"

// 3rd party
#include <gtest/gtest.h>

// std
#include <cstddef>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{

using sen::gen::test::ResolvedModel;

// The glue of a model's type set, its files joined.
std::string glueOf(const ResolvedModel& model)
{
  std::string all;
  for (const auto& [path, contents]: sen::gen::GlueGenerator {}.generate(model.set()))
  {
    std::ignore = path;
    all += contents;
  }
  return all;
}

// The text of a generated function, from its signature to the brace that closes it at column zero.
std::string memberOf(const std::string& out, const std::string& marker)
{
  const std::size_t at = out.find(marker);
  if (at == std::string::npos)
  {
    return {};
  }
  return out.substr(at, out.find("\n}\n", at) - at);
}

/// @test
/// The package's link hands over the glue's version as the generator writes it, which is what the library checks a
/// class against at its export.
TEST(GlueRender, thePackageHandsOverTheGlueVersionTheLibraryChecks)
{
  const ResolvedModel model {"package p;\nclass A\n{\n  var label : string [static];\n}\n"};
  sen::gen::GlueOptions opts;
  opts.packageName = "p";
  std::string glue;
  for (const auto& [path, contents]: sen::gen::GlueGenerator {}.generatePackage({&model.set()}, opts))
  {
    std::ignore = path;
    glue += contents;
  }
  const std::string written = "package.glueVersion = " + std::to_string(sen::c::currentGlueVersion) + "U;";
  EXPECT_NE(glue.find(written), std::string::npos) << "the template's version is not the library's:\n" << glue;
}

/// @test
/// The package's link entry is named from the package name, each byte that is not an ASCII letter or digit written as
/// '_', which is the name the C# runtime's Glue.LinkEntryOf looks up.
TEST(GlueRender, theLinkEntryIsNamedFromThePackageNameAsTheRuntimeLooksItUp)
{
  const ResolvedModel model {"package p;\nclass A\n{\n  var label : string [static];\n}\n"};
  const std::vector<std::pair<std::string, std::string>> names {{"airfield", "sen_airfield_link"},
                                                                {"a.b_c", "sen_a_b_c_link"},
                                                                {"my-pkg+2", "sen_my_pkg_2_link"},
                                                                {"caf\xc3\xa9", "sen_caf___link"}};
  for (const auto& [package, entry]: names)
  {
    sen::gen::GlueOptions opts;
    opts.packageName = package;
    std::string glue;
    for (const auto& [path, contents]: sen::gen::GlueGenerator {}.generatePackage({&model.set()}, opts))
    {
      std::ignore = path;
      glue += contents;
    }
    EXPECT_NE(glue.find(" " + entry + "(uint64_t expected_token)"), std::string::npos) << package << ":\n" << glue;
  }
}

/// @test
/// The hosted class's switches have no case for a class with no property of their kind, which MSVC warns of, so the
/// file silences that warning as Sen's own generated files do.
TEST(GlueRender, theFileSilencesTheEmptySwitchWarningAsSensOwnFilesDo)
{
  const ResolvedModel model {"package p;\nclass A\n{\n  var label : string [static];\n}\n"};
  const auto out = glueOf(model);
  const std::size_t off = out.find("#  pragma warning( disable: 4065 )");
  const std::size_t hosted = out.find("senGlueStage");
  const std::size_t on = out.find("#  pragma warning( pop )");
  ASSERT_NE(off, std::string::npos) << "the warning is not silenced";
  ASSERT_NE(hosted, std::string::npos);
  ASSERT_NE(on, std::string::npos) << "the warning is not restored";
  EXPECT_LT(off, hosted);
  EXPECT_LT(hosted, on);
}

/// @test
/// A caller per class reads a call's arguments whole and calls through the generated interface, a parent's methods
/// included and a local one left out, so a call from generated code never takes Sen's reflection entry.
TEST(GlueRender, aCallerPerClassCallsThroughTheGeneratedInterface)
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
  fn more(text: string, flag: bool) -> u8;
}
class C
{
  var level : u8;
}
)"};
  const auto out = glueOf(model);

  const std::string forB = memberOf(out, "static bool BSenGlueCall(");
  ASSERT_FALSE(forB.empty()) << out;
  EXPECT_NE(forB.find("dynamic_cast<::p::BInterface*>(&senGlueObject)"), std::string::npos) << forB;
  EXPECT_NE(forB.find("static_cast<::p::AInterface*>(senGlueTarget)->ping(x, std::move(senGlueCallback));"),
            std::string::npos)
    << "a parent's";
  EXPECT_NE(forB.find("static_cast<::p::AInterface*>(senGlueTarget)->quiet(std::move(senGlueCallback));"),
            std::string::npos);
  EXPECT_NE(forB.find("static_cast<::p::BInterface*>(senGlueTarget)->more(text, flag, std::move(senGlueCallback));"),
            std::string::npos);
  EXPECT_NE(forB.find("::sen::MethodCallback<void> senGlueCallback"), std::string::npos);
  EXPECT_NE(forB.find("::sen::SerializationTraits<std::string>::write(senGlueStream, senGlueResult.getValue());"),
            std::string::npos);
  EXPECT_NE(forB.find("::sen::SerializationTraits<bool>::read(senGlueIn, flag);"), std::string::npos);
  EXPECT_EQ(forB.find("mine"), std::string::npos) << "a local method is the owner's own code's";
  EXPECT_NE(out.find("&p::ASenGlueCall,"), std::string::npos) << "the table names every class's caller";
  EXPECT_NE(out.find("&p::BSenGlueCall,"), std::string::npos);
  EXPECT_NE(forB.find("senGlueOut.error = std::current_exception();"), std::string::npos)
    << "a result the writer cannot write answers as the call's failure";

  const std::string forC = memberOf(out, "static bool CSenGlueCall(");
  ASSERT_FALSE(forC.empty());
  EXPECT_EQ(forC.find("switch"), std::string::npos) << "no switch without a case, which MSVC refuses";
  EXPECT_NE(forC.find("declares no method under that id"), std::string::npos);
}

/// @test
/// A member of another kind and the same name, declared in a subclass, hides nothing: the glue calls each member
/// through the class that declares it, and the object's hooks through NativeObject.
TEST(GlueRender, eachMemberIsCalledThroughTheClassThatDeclaresIt)
{
  const ResolvedModel model {R"(package p;
class A
{
  var reading : f64;
  event fire(level: u8);
}
class B : extends A
{
  fn fire(level: u8);
  fn setNextReading(value: f64);
}
)"};
  const auto out = glueOf(model);

  const std::size_t hostedB = out.find("class BHosted final");
  ASSERT_NE(hostedB, std::string::npos) << out;
  const std::string hosted = out.substr(hostedB, out.find("\n};\n", hostedB) - hostedB);
  EXPECT_NE(hosted.find("senGlueSelf.::p::ABase::fire(level, senGlueNow ? ::sen::Emit::now : ::sen::Emit::onCommit);"),
            std::string::npos)
    << "the parent's emitter, past the subclass's method: " << hosted;
  EXPECT_NE(hosted.find("self.::p::ABase::setNextReading(value);"), std::string::npos)
    << "the parent's setter, past the subclass's method";
  EXPECT_NE(hosted.find("::sen::NativeObject::update(api);"), std::string::npos);
  EXPECT_NE(hosted.find("::sen::NativeObject::preDrain();"), std::string::npos);
  EXPECT_EQ(hosted.find("SenGlueBase::update"), std::string::npos);

  const std::string calls = memberOf(out, "static bool BSenGlueCall(");
  ASSERT_FALSE(calls.empty()) << out;
  EXPECT_NE(calls.find("static_cast<::p::BInterface*>(senGlueTarget)->fire(level, std::move(senGlueCallback));"),
            std::string::npos)
    << calls;

  const std::string events = memberOf(out, "static ::sen::ConnectionGuard BSenGlueOnEvent(");
  ASSERT_FALSE(events.empty()) << out;
  EXPECT_NE(events.find("return static_cast<::p::AInterface*>(senGlueTarget)->onFire("), std::string::npos) << events;
}

/// @test
/// Events go through the generated interface both ways: the hosted class raises through the base's emitter, and a
/// registrar per class registers for a parent's event and for every dynamic property, never for a static one.
TEST(GlueRender, eventsAreRaisedAndWatchedThroughTheGeneratedInterface)
{
  const ResolvedModel model {R"(package p;
class A
{
  var level : u8;
  var label : string [static];
  event moved(x: u8, why: string);
}
class B : extends A
{
  var speed : f32 [writable];
  event stopped();
}
class C
{
  var depth : u8;
}
)"};
  const auto out = glueOf(model);

  const std::size_t hostedB = out.find("class BHosted final");
  ASSERT_NE(hostedB, std::string::npos) << out;
  const std::string raiseB = out.substr(hostedB, out.find("\n};\n", hostedB) - hostedB);
  EXPECT_NE(
    raiseB.find("senGlueSelf.::p::ABase::moved(x, why, senGlueNow ? ::sen::Emit::now : ::sen::Emit::onCommit);"),
    std::string::npos)
    << "a parent's event raised through the subclass's own emitter";
  EXPECT_NE(raiseB.find("senGlueSelf.::p::BBase<>::stopped(senGlueNow ? ::sen::Emit::now : ::sen::Emit::onCommit);"),
            std::string::npos);
  EXPECT_NE(out.find("::sen::SerializationTraits<std::string>::read(senGlueIn, why);"), std::string::npos);

  const std::string events = memberOf(out, "static ::sen::ConnectionGuard BSenGlueOnEvent(");
  ASSERT_FALSE(events.empty()) << out;
  EXPECT_NE(events.find("dynamic_cast<::p::BInterface*>(&senGlueObject)"), std::string::npos) << events;
  EXPECT_NE(events.find("return static_cast<::p::AInterface*>(senGlueTarget)->onMoved("), std::string::npos)
    << "a parent's event";
  EXPECT_NE(events.find("return static_cast<::p::BInterface*>(senGlueTarget)->onStopped(::sen::EventCallback<>("),
            std::string::npos)
    << events;
  EXPECT_NE(events.find("::sen::SerializationTraits<std::string>::write(senGlueOut, why);"), std::string::npos);
  EXPECT_NE(events.find("senGlueDeliver(senGlueBytes.data(), senGlueBytes.size(), senGlueInfo.creationTime);"),
            std::string::npos);

  const std::string changes = memberOf(out, "static ::sen::ConnectionGuard BSenGlueOnChanged(");
  ASSERT_FALSE(changes.empty()) << out;
  EXPECT_NE(
    changes.find("return static_cast<::p::AInterface*>(senGlueTarget)->onLevelChanged(::sen::PropertyCallback("),
    std::string::npos)
    << changes;
  EXPECT_NE(changes.find("return static_cast<::p::BInterface*>(senGlueTarget)->onSpeedChanged("), std::string::npos);
  EXPECT_NE(changes.find("static_cast<::p::BInterface*>(senGlueTarget)->getSpeed()"), std::string::npos)
    << "the value the getter reads then";
  EXPECT_EQ(changes.find("Label"), std::string::npos) << "a static property has no change registration";

  EXPECT_NE(out.find("&p::BHosted::senGlueRaise,"), std::string::npos) << "the table names the raise";
  EXPECT_NE(out.find("&p::BSenGlueOnEvent,"), std::string::npos);
  EXPECT_NE(out.find("&p::BSenGlueOnChanged});"), std::string::npos);

  const std::string none = memberOf(out, "static ::sen::ConnectionGuard CSenGlueOnEvent(");
  ASSERT_FALSE(none.empty());
  EXPECT_EQ(none.find("switch"), std::string::npos) << "no switch without a case, which MSVC refuses";
}

}  // namespace
