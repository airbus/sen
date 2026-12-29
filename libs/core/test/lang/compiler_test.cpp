// === compiler_test.cpp ===============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// sen
#include "sen/core/base/checked_conversions.h"
#include "sen/core/base/numbers.h"
#include "sen/core/lang/vm.h"

// google test
#include <gtest/gtest.h>

// std
#include <csignal>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

using sen::lang::VM;

namespace
{

bool checkQuery(std::string& program)
{
  VM vm;

  // compile and check program compilation went ok
  auto result = vm.compile(vm.parse(program));
  EXPECT_TRUE(result.isOk());

  // disassemble chunk of code
  auto chunk = std::move(result).getValue();
  chunk.disassemble("test");

  // interpret chunk of code and check each byte of the chunk was interpreted correctly as instruction
  auto codeResult = vm.interpret(chunk);
  EXPECT_TRUE(codeResult.isOk());

  EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
  return std::get<bool>(codeResult.getValue());
}

void checkCompilationFailure(std::string& program)
{
  VM vm;

  EXPECT_ANY_THROW(std::ignore = checkQuery(program));
}

}  // namespace

/// @test
/// Compiles and evaluates SELECT FROM WHERE programs: comparison and string-equality conditions
/// joined by AND and OR yield the expected truth value, unusual identifiers are accepted, a comma
/// and a second query are refused, and a chunk re-interpreted with a changed variable flips its
/// result.
/// @requirements(SEN-363)
TEST(Compiler, basic)
{
  // condition is true
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE "cucu" = "ownship" OR (9 > 5 OR 1 <
    7))";

    EXPECT_TRUE(checkQuery(program));
  }

  // condition is false
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE "cucu" = "ownship" AND (9 > 5 OR 1 <
    7))";

    EXPECT_FALSE(checkQuery(program));
  }

  // any class
  {
    std::string program = R"(SELECT some.obj FROM some.bus WHERE -10 < 0)";

    EXPECT_TRUE(checkQuery(program));
  }

  // condition is true 2
  {
    std::string program = R"(SELECT MY_CLASS_NAME.OTHER.THIS_THAT FROM SOME_SESSION._____BUS WHERE 1 > 0)";

    EXPECT_TRUE(checkQuery(program));
  }

  // a comma is not a separator
  {
    std::string program = R"(SELECT class1 FROM any.bus WHERE 1 = 1, false)";

    checkCompilationFailure(program);
  }

  // a chunk re-interpreted after its variable changed
  {
    std::string program = R"(SELECT rpr.Aircraft FROM se.env WHERE velocity >= 1.0)";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    float64_t velocity = 40.0;

    std::vector<sen::lang::ValueGetter> environment = {
      [&]() { return velocity; },
    };

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));

    velocity = -4.5;
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }

  // a second query in the same program
  {
    std::string program = R"(SELECT rpr.Aircraft       FROM se.env WHERE 6 >= 1.0
                             SELECT rpr.PhysicalEntity FROM se.env WHERE 3 < 225)";

    checkCompilationFailure(program);
  }
}

/// @test
/// '==' compares, the same as '='. The false case is the one that matters: a query that kept only
/// its left side would report `1 == 2` as true.
/// @requirements(SEN-363)
TEST(Compiler, equalityAcceptsBothSigns)
{
  {
    std::string program = R"(SELECT some.obj FROM some.bus WHERE 1 == 1)";

    EXPECT_TRUE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT some.obj FROM some.bus WHERE 1 == 2)";

    EXPECT_FALSE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT some.obj FROM some.bus WHERE "cucu" == "cucu" AND 2 != 3)";

    EXPECT_TRUE(checkQuery(program));
  }
}

/// @test
/// Evaluates the true and false keywords in WHERE conditions, alone and combined with AND, OR,
/// NOT, and the bang operator, each program yielding its expected truth value.
/// @requirements(SEN-363)
TEST(Compiler, trueFalse)
{
  // basic true
  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE true)";

    EXPECT_TRUE(checkQuery(program));
  }

  // basic false
  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE false)";

    EXPECT_FALSE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE true OR false)";

    EXPECT_TRUE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE true AND false)";

    EXPECT_FALSE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE NOT true)";

    EXPECT_FALSE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE true AND NOT false)";

    EXPECT_TRUE(checkQuery(program));
  }

  {
    std::string program = R"(SELECT someDummyClass FROM dummy.bus WHERE true AND !false)";

    EXPECT_TRUE(checkQuery(program));
  }
}

/// @test
/// Resolves variables in a WHERE condition from the ValueGetter environment at interpret time,
/// so re-running the same chunk after a variable change flips the result from true to false.
/// @requirements(SEN-363)
TEST(Compiler, variables)
{
  std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE situation.lat > 33.0 AND lon < 44.53)";

  VM vm;
  auto result = vm.compile(vm.parse(program));

  EXPECT_TRUE(result.isOk());
  auto chunk = std::move(result).getValue();
  chunk.disassemble("test");

  float64_t lat = 40.0;
  float64_t lon = 35.0;

  std::vector<sen::lang::ValueGetter> environment = {
    [&]() { return lat; },
    [&]() { return lon; },
  };

  auto codeResult = vm.interpret(chunk, environment);
  EXPECT_TRUE(codeResult.isOk());

  EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
  EXPECT_TRUE(std::get<bool>(codeResult.getValue()));

  lon = 44.54;
  codeResult = vm.interpret(chunk, environment);
  EXPECT_TRUE(codeResult.isOk());

  EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
  EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
}

/// @test
/// Compares a string variable from the environment against a string literal, evaluating true for
/// a matching value and false otherwise.
/// @requirements(SEN-363)
TEST(Compiler, variables2)
{
  std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE name = "myWeapon")";

  std::vector<sen::lang::ValueGetter> environment = {
    []() { return std::string("myWeapon"); },
  };

  {
    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    std::ignore = chunk.getOrRegisterVariable("name");

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));
  }

  {
    VM vm;
    auto result = vm.compile(vm.parse(program));
    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    environment.front() = []() { return std::string("xyz"); };

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());
    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }
}

/// @test
/// Throws at compilation for malformed programs, covering a missing condition, session, bus, or
/// class name, keyword-only and empty programs, and dangling binary operators, while a bad
/// BETWEEN form and an undefined variable abort at interpretation.
/// @requirements(SEN-363)
TEST(Compiler, failure)
{  // no condition
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE)";

    checkCompilationFailure(program);
  }

  // no session name
  {
    std::string program = R"(SELECT myClassName FROM WHERE 1 > 2)";

    checkCompilationFailure(program);
  }

  // no bus name
  {
    std::string program = R"(SELECT myClassName FROM badsession WHERE 1 > 2)";

    checkCompilationFailure(program);
  }

  // no bus name 2
  {
    std::string program = R"(SELECT myClassName FROM badsession. WHERE 1 > 2)";

    checkCompilationFailure(program);
  }

  // bad bus name
  {
    std::string program = R"(SELECT myClassName FROM badsession.* WHERE 1 > 2)";

    checkCompilationFailure(program);
  }

  // no class name
  {
    std::string program = R"(SELECT FROM asce.c WHERE 1 > 2)";

    checkCompilationFailure(program);
  }

  // only query keywords
  {
    std::string program = R"(SELECT FROM WHERE)";

    checkCompilationFailure(program);
  }

  // empty
  {
    std::string program;

    checkCompilationFailure(program);
  }

  // binary operator 1
  {
    std::string program = R"(SELECT rpr.object FROM bla.bla WHERE +)";

    checkCompilationFailure(program);
  }

  // binary operator 2
  {
    std::string program = R"(SELECT rpr.aircraft FROM bla.bla WHERE =)";

    checkCompilationFailure(program);
  }

  // binary operator 3
  {
    std::string program = R"(SELECT rpr.aircraft FROM bla.bla WHERE < 3)";

    checkCompilationFailure(program);
  }

  // binary operator 4
  {
    std::string program = R"(SELECT rpr.aircraft FROM bla.bla WHERE  2<)";

    checkCompilationFailure(program);
  }

  // bad chars
  {
    std::string program = R"(SELECT &%$ FROM bla.bla WHERE 1)";

    checkCompilationFailure(program);
  }

#ifndef WIN32
  // TODO Fix in windows
  // runtime error (bad between use)
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE 5834.43 BETWEEN _ AND _)";

    EXPECT_EXIT(checkQuery(program), ::testing::KilledBySignal(SIGABRT), ".*");
  }

  // runtime error (undefined var)
  {
    std::string program = R"(SELECT rpr.Platform FROM se.env WHERE coordinate.x > 125.35)";

    EXPECT_EXIT(checkQuery(program), ::testing::KilledBySignal(SIGABRT), ".*");
  }

#endif
}

/// @test
/// Refuses a query with a character the language does not have, or with a string left open, and says which.
/// @requirements(SEN-363)
TEST(Compiler, textThatCannotBeScanned)
{
  const auto messageOf = [](const std::string& program) -> std::string
  {
    try
    {
      std::ignore = VM().parse(program);
    }
    catch (const std::runtime_error& err)
    {
      return err.what();
    }
    return "parsed";
  };

  EXPECT_EQ(messageOf("SELECT some.Class FROM some.bus WHERE a = 1 # 2"), "unexpected character");
  EXPECT_EQ(messageOf("SELECT some.Class FROM some.bus WHERE a = \"open"), "Unterminated string.");
}

/// @test
/// Evaluates float literals in conditions: equality, inequality, and ordering comparisons across
/// float and integer operands each yield the expected truth value.
/// @requirements(SEN-363)
TEST(Compiler, floatingNumbers)
{
  // condition is true
  {
    std::string program =
      R"(SELECT rpr.PhysicalEntity FROM se.env WHERE "myvar" = "true" OR (9 != 9.1 AND 3.141516 >= 3.14))";

    EXPECT_TRUE(checkQuery(program));
  }

  // condition is false
  {
    std::string program = R"(SELECT myClassName FROM se.env WHERE "cucu" = "ownship" OR 9.100 = 9.101 OR 2.674 > 3.14)";

    EXPECT_FALSE(checkQuery(program));
  }

  // equal
  {
    std::string program =
      R"(SELECT rpr.PhysicalEntity FROM se.env WHERE (9.0001 = 9.0001 AND -1.1923 = -1.1923 AND 0.0 = 0))";

    EXPECT_TRUE(checkQuery(program));
  }

  // not equal
  {
    std::string program =
      R"(SELECT myClassName FROM se.env WHERE -3.14159 != 3.14159 AND (23.0000000001 != 23.0) AND 76 != 75.9999999)";

    EXPECT_TRUE(checkQuery(program));
  }

  // NOT equal
  {
    std::string program =
      R"(SELECT myClassName FROM se.env WHERE NOT (-3.14159 = 3.14158) AND NOT (23.0000000001 = 23.0) AND NOT (76 = 75.9999999))";

    EXPECT_TRUE(checkQuery(program));
  }
}

/// @test
/// Compares string literals in conditions with case-sensitive equality, including special
/// characters and empty strings.
/// @requirements(SEN-363)
TEST(Compiler, strings)
{
  // basic
  {
    std::string program = R"(SELECT myClassName FROM se.env WHERE "hello world" = "hello world")";

    EXPECT_TRUE(checkQuery(program));
  }

  // case sensitivity
  {
    std::string program = R"(SELECT myClassName FROM se.env WHERE "Hello world" = "hello world")";

    EXPECT_FALSE(checkQuery(program));
  }

  // basic
  {
    std::string program = R"(SELECT myClassName FROM se.env WHERE ("$&%·ñ/%·") = "$&%·ñ/%·")";

    EXPECT_TRUE(checkQuery(program));
  }

  // empty
  {
    std::string program = R"(SELECT myClassName FROM se.env WHERE ("" = ""))";

    EXPECT_TRUE(checkQuery(program));
  }

  // empty 2
  {
    std::string program = R"(SELECT myClassName FROM se.env WHERE "" = "")";

    EXPECT_TRUE(checkQuery(program));
  }
}

/// @test
/// Accepts deeply nested and mixed parenthesis groupings in conditions, and throws at
/// compilation when one closing parenthesis is missing.
/// @requirements(SEN-363)
TEST(Compiler, parenthesis)
{
  // multiple
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE (((((("myvar1" != "blabla")))))))";

    EXPECT_TRUE(checkQuery(program));
  }

  // different bracket group levels
  {
    std::string program =
      R"(SELECT rpr.PhysicalEntity FROM se.env WHERE ((( ("myvar1" != "blabla") AND (1 < 2 ) )) OR (4 > 5) ))";

    EXPECT_TRUE(checkQuery(program));
  }

  // missing parenthesis
  {
    std::string program =
      R"(SELECT rpr.PhysicalEntity FROM se.env WHERE ((( ("myvar1" != "blabla") AND (1 < 2 ) )) OR (4 > 5)  )";

    checkCompilationFailure(program);
  }
}

/// @test
/// Applies the bang operator to negate conditions, including double negation, nesting inside
/// AND and OR groups, and combination with the NOT keyword.
/// @requirements(SEN-363)
TEST(Compiler, bang)
{
  // basic
  {
    std::string program = R"(SELECT myClass FROM some.bus WHERE !(5 = 4))";

    EXPECT_TRUE(checkQuery(program));
  }

  // concatenated
  {
    std::string program = R"(SELECT myClass FROM some.bus WHERE !(!(5 = 4)))";

    EXPECT_FALSE(checkQuery(program));
  }

  // multiple
  {
    std::string program = R"(SELECT myClass FROM some.bus WHERE !( 5 = 4 OR (3 != 4 AND !(!(20.3 = 20.3)) ) ))";

    EXPECT_FALSE(checkQuery(program));
  }

  // NOT + bang
  {
    std::string program = R"(SELECT myClass FROM some.bus WHERE NOT !(5 = 4))";

    EXPECT_FALSE(checkQuery(program));
  }
}

/// @test
/// Evaluates BETWEEN and NOT BETWEEN range conditions, including equal bounds, several ranges in
/// one condition, float bounds, and variable operands re-evaluated after a change, while
/// incomplete forms and descending bounds fail compilation.
/// @requirements(SEN-363)
TEST(Compiler, between)
{
  // basic
  {
    std::string program = R"(SELECT rpr.aircraft FROM ascse.env WHERE 5 BETWEEN 4 AND 902492756)";

    EXPECT_TRUE(checkQuery(program));
  }

  // not between
  {
    std::string program = R"(SELECT rpr.aircraftPhysical FROM se.env WHERE 5 NOT BETWEEN 3 AND 4)";

    EXPECT_TRUE(checkQuery(program));
  }

  // no bounds
  {
    std::string program = R"(SELECT rpr.aircraft FROM ascse.env WHERE 20 BETWEEN 20 AND 20)";

    EXPECT_TRUE(checkQuery(program));
  }

  // multiple between keywords
  {
    std::string program = R"(SELECT rpr.aircraft FROM ascse.env WHERE (5 BETWEEN 4 AND 8) OR (-5 BETWEEN 1 AND 10))";

    EXPECT_TRUE(checkQuery(program));
  }

  // floats
  {
    std::string program =
      R"(SELECT rpr.aircraft FROM ascse.env WHERE (534.5 BETWEEN 4 AND 5.5) AND (5 BETWEEN 1 AND 10))";

    EXPECT_FALSE(checkQuery(program));
  }

  // floats 2
  {
    std::string program =
      R"(SELECT rpr.aircraft FROM ascse.env WHERE (534.5 BETWEEN 4 AND 5.5) AND (5 BETWEEN 1 AND 10))";

    EXPECT_FALSE(checkQuery(program));
  }

  // variable
  {
    std::string program =
      R"(SELECT rpr.aircraft FROM ascse.env WHERE (val1 BETWEEN 4 AND 5.5) AND (val2 BETWEEN 1 AND 10))";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    float64_t val1 = 5.23;
    float64_t val2 = 7;

    std::vector<sen::lang::ValueGetter> environment = {
      [&]() { return val1; },
      [&]() { return val2; },
    };

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));

    val2 = 10.0001;
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }

  // incorrect
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE 5834.43 BETWEEN )";

    checkCompilationFailure(program);
  }

  // incorrect 2
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE 5834.43 BETWEEN *)";

    checkCompilationFailure(program);
  }

  // incorrect 3
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE 5834.43 BETWEEN 56)";

    checkCompilationFailure(program);
  }

  // incorrect 4
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE 5 BETWEEN 10 AND 3)";

    checkCompilationFailure(program);
  }

  // incorrect 5
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE 5 BETWEEN 10 AND -11)";

    checkCompilationFailure(program);
  }
}

/// @test
/// Evaluates IN and NOT IN list membership, matching variables case-sensitively against string
/// lists that may repeat entries and mix quoted and unquoted members, while lists without
/// parentheses, trailing commas, a bare IN, and an empty list fail compilation.
/// @requirements(SEN-363)
TEST(Compiler, in)
{
  // basic
  {
    std::string program = R"(SELECT rpr.aircraft FROM ascse.env WHERE 1 IN (1, 2, 3, 4, 5, 6, 7, 8, 9, 10))";

    EXPECT_TRUE(checkQuery(program));
  }

  // NOT keyword
  {
    std::string program = R"(SELECT rpr.aircraft FROM ascse.env WHERE 1 NOT IN (1, 2, 3, 4, 5, 6, 7, 8, 9, 10))";

    EXPECT_FALSE(checkQuery(program));
  }

  // variables
  {
    std::string program =
      R"(SELECT rpr.physicalAircraft FROM se.env WHERE city IN (("Madrid"), ("Barcelona"), ("Pamplona"), ("Vitoria")))";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    std::string city = "vitoria";

    std::vector<sen::lang::ValueGetter> environment = {[&]() { return city; }};

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));

    city = "Vitoria";
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));
  }

  // match twice and no ""
  {
    std::string program =
      R"(SELECT rpr.physicalAircraft FROM se.env WHERE valueType IN ("On", "Off", "Standby", "Switch", "Toggle", Switch, "Off"))";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    std::string city = "Off";

    std::vector<sen::lang::ValueGetter> environment = {[&]() { return city; }};

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));

    city = "Switch";
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));
  }

  // incorrect
  {
    std::string program =
      R"(SELECT rpr.physicalAircraft FROM se.env WHERE valueType IN "On", "Off", "Standby", "Switch", "Toggle")";

    checkCompilationFailure(program);
  }

  // incorrect 2
  {
    std::string program = R"(SELECT rpr.physicalAircraft FROM se.env WHERE valueType IN "On", "Off", "Standby",)";

    checkCompilationFailure(program);
  }

  // incorrect 3
  {
    std::string program = R"(SELECT rpr.aircraft FROM se.env WHERE IN)";

    checkCompilationFailure(program);
  }

  // empty
  {
    std::string program = R"(SELECT rpr.aircraft FROM se.env WHERE 1 IN ())";

    checkCompilationFailure(program);
  }
}

/// @test
/// Compiles and interprets arithmetic in conditions: add, subtract, double minus, multiply,
/// divide, precedence, and grouping cases execute to a boolean, variable and computed BETWEEN
/// expressions assert their truth value as inputs change, and dangling operators fail
/// compilation.
/// @requirements(SEN-363)
TEST(Compiler, operations)
{
  // add and substract
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 20.40 + 5.60 = 26.00 AND 20.40 - 5.60 = 14.80)";

    checkQuery(program);
  }

  // allowed double substract
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 20.40 -- 10 = 30.40)";

    checkQuery(program);
  }

  // multiplication
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 3 * 0.01 >= 0.03 AND 3 * 0.01 <= 0.03)";

    checkQuery(program);
  }

  // division
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 3 / 0.01 >= 300 AND 3 / 0.01 <= 300)";

    checkQuery(program);
  }

  // operations priority
  {
    std::string program = R"(SELECT se.PhysicalEntity FROM se.env WHERE 3 + 5 * 2 - 5 = 8)";

    checkQuery(program);
  }

  // grouped operations
  {
    std::string program = R"(SELECT se.PhysicalEntity FROM se.env WHERE (3 + 5) * 2 - 5 = 11)";

    checkQuery(program);
  }

  // variables
  {
    std::string program =
      R"(SELECT rpr.EnvironmentalProcess FROM synthetic.environment WHERE arealObjectMass + linearObjectMass > 500.50
                                                                                        AND   arealObjectMass - linearObjectMass >= 0)";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    float32_t arealObjectMass = 375.60f;
    float32_t linearObjectMass = 425.90f;

    std::vector<sen::lang::ValueGetter> environment = {
      [&]() { return arealObjectMass; },
      [&]() { return linearObjectMass; },
    };

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));

    arealObjectMass = 425.91f;
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));
  }

  // between operations
  {
    std::string program =
      R"(SELECT se.Aircraft FROM se.env WHERE currentSpeed BETWEEN commandedSpeed - 10.0 AND commandedSpeed + 10.0)";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    float32_t currentSpeed = 20.854f;
    float32_t commandedSpeed = 25.5f;

    std::vector<sen::lang::ValueGetter> environment = {
      [&]() { return currentSpeed; },
      [&]() { return commandedSpeed; },
    };

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));

    currentSpeed = 0.0f;
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }

  // between operations 2
  {
    std::string program =
      R"(SELECT rpr.aircraft FROM se.env WHERE currentLocation BETWEEN (-0.5 + waypoint) / 2.0 AND waypoint * 2.0 - 1.0)";

    VM vm;
    auto result = vm.compile(vm.parse(program));

    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();
    chunk.disassemble("test");

    float32_t currentLocation = 1.50f;
    float32_t waypoint = 2.75f;

    std::vector<sen::lang::ValueGetter> environment = {
      [&]() { return currentLocation; },
      [&]() { return waypoint; },
    };

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));

    currentLocation = -1.50f;
    codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());

    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }

  // incorrect
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 20.40 +)";

    checkCompilationFailure(program);
  }

  // incorrect 2
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 34.4 -)";

    checkCompilationFailure(program);
  }

  // incorrect 3
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 11.0 *)";

    checkCompilationFailure(program);
  }

  // incorrect 4
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 0.4873 /)";

    checkCompilationFailure(program);
  }

  // incorrect 5
  {
    std::string program = R"(SELECT se.Aircraft FROM se.env WHERE 20.40 +* 43.3)";

    checkCompilationFailure(program);
  }
}

/// @test
/// Compares variables against dotted user-defined type literals and optional values from the
/// environment, matching enum-style values by their numeric representation and evaluating a
/// comparison against an empty optional to false.
/// @requirements(SEN-363)
TEST(Compiler, userDefinedTypesAndOptionals)
{
  // User defined type correctly matching
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE currentStatus = Status.active)";

    VM vm;
    auto result = vm.compile(vm.parse(program));
    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();

    std::vector<sen::lang::ValueGetter> environment = {
      []() -> sen::lang::Value { return sen::std_util::checkedConversion<uint8_t>(1); },
      []() -> sen::lang::Value { return sen::std_util::checkedConversion<uint8_t>(1); }};

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());
    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));
  }

  // User defined type failing the match
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE currentStatus = Status.error)";

    VM vm;
    auto result = vm.compile(vm.parse(program));
    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();

    std::vector<sen::lang::ValueGetter> environment = {
      []() -> sen::lang::Value { return sen::std_util::checkedConversion<uint8_t>(1); },
      []() -> sen::lang::Value { return sen::std_util::checkedConversion<uint8_t>(2); }};

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());
    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }

  // Optional type with a valid value
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE targetStatus = 10)";

    VM vm;
    auto result = vm.compile(vm.parse(program));
    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();

    std::vector<sen::lang::ValueGetter> environment = {[]() -> sen::lang::Value
                                                       { return sen::std_util::checkedConversion<uint8_t>(10); }};

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());
    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_TRUE(std::get<bool>(codeResult.getValue()));
  }

  // Empty optional type
  {
    std::string program = R"(SELECT rpr.PhysicalEntity FROM se.env WHERE targetStatus = 10)";

    VM vm;
    auto result = vm.compile(vm.parse(program));
    EXPECT_TRUE(result.isOk());
    auto chunk = std::move(result).getValue();

    std::vector<sen::lang::ValueGetter> environment = {[]() -> sen::lang::Value
                                                       { return sen::lang::VariantAccessError {}; }};

    auto codeResult = vm.interpret(chunk, environment);
    EXPECT_TRUE(codeResult.isOk());
    EXPECT_TRUE(std::holds_alternative<bool>(codeResult.getValue()));
    EXPECT_FALSE(std::get<bool>(codeResult.getValue()));
  }
}
