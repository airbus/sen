// === package_test.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "sen/c/glue.h"
#include "sen/c/sen.h"

// test support
#include "test_support.h"

// implementation
#include "packages.h"

// generated
#include "stl/sen_c_model.stl.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/result.h"
#include "sen/core/io/input_stream.h"
#include "sen/core/io/output_stream.h"
#include "sen/core/meta/class_type.h"
#include "sen/core/meta/type_registry.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/connection_guard.h"
#include "sen/core/obj/detail/work_queue.h"
#include "sen/core/obj/native_object.h"
#include "sen/core/obj/object.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"

// google test
#include <gtest/gtest.h>

// std
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace
{

using namespace sen_c_fixture;  // NOLINT(google-build-using-namespace)

// The glue's two structs follow the same rule as the ones a binding sees: a leading size, a second
// four-byte field, natural alignment, and every eight-byte field on an eight-byte offset. They
// carry no layout query, because only C++ compiled beside a package ever declares them.
static_assert(offsetof(sen::c::GlueClass, size) == 0U);
static_assert(offsetof(sen::c::GlueClass, classId) == 4U);
static_assert(offsetof(sen::c::GlueClass, qualifiedName) == 8U);
static_assert(offsetof(sen::c::GlueClass, make) == 16U);
static_assert(offsetof(sen::c::GlueClass, stage) == 24U);
static_assert(offsetof(sen::c::GlueClass, staged) == 32U);
static_assert(offsetof(sen::c::GlueClass, current) == 40U);
static_assert(offsetof(sen::c::GlueClass, call) == 48U);
static_assert(offsetof(sen::c::GlueClass, raise) == 56U);
static_assert(offsetof(sen::c::GlueClass, onEvent) == 64U);
static_assert(offsetof(sen::c::GlueClass, onChanged) == 72U);
static_assert(sizeof(sen::c::GlueClass) == 80U);
static_assert(offsetof(sen::c::GluePackage, size) == 0U);
static_assert(offsetof(sen::c::GluePackage, glueVersion) == 4U);
static_assert(offsetof(sen::c::GluePackage, packageName) == 8U);
static_assert(offsetof(sen::c::GluePackage, token) == 16U);
static_assert(offsetof(sen::c::GluePackage, expectedToken) == 24U);
static_assert(offsetof(sen::c::GluePackage, classes) == 32U);
static_assert(offsetof(sen::c::GluePackage, classCount) == 40U);
static_assert(offsetof(sen::c::GluePackage, types) == 48U);
static_assert(sizeof(sen::c::GluePackage) == 56U);

/// Publishing functions for a class entry whose link is refused or that nothing builds: never called.
std::shared_ptr<sen::NativeObject> makeNothing(const std::string& /* name */,
                                               sen::InputStream& /* ctor */,
                                               std::shared_ptr<sen::c::OwnedLink> /* link */)
{
  return nullptr;
}
void stageNothing(sen::NativeObject& /* object */, uint32_t /* propertyId */, sen::InputStream& /* in */) {}
void readNothing(const sen::NativeObject& /* object */, uint32_t /* propertyId */, sen::OutputStream& /* out */) {}
void raiseNothing(sen::NativeObject& /* object */, uint32_t /* eventId */, sen::InputStream& /* args */, bool /* now */)
{
}
sen_status exportNothing(void* /* user */, const char* /* name */, const uint8_t* /* ctor */, size_t /* ctorLen */)
{
  return SEN_OK;
}

/// A change registration through generated code for a class entry whose presence alone is read: never called.
sen::ConnectionGuard registerNoChange(sen::Object& /* object */,
                                      uint32_t /* propertyId */,
                                      sen::impl::WorkQueue* /* queue */,
                                      sen::c::GlueDeliverFn /* deliver */)
{
  return {};
}

/// The model package as its glue would hand it over: Plain with its maker, Other with none.
[[nodiscard]] Glue modelGlue(const char* packageName)
{
  Glue glue;
  glue.name = packageName;
  glue.classes.push_back(classEntry(idOf(*sen_c_model::PlainBase::meta()), "sen_c_model.Plain"));
  glue.classes.push_back(classEntry(idOf(*sen_c_model::OtherBase::meta()), "sen_c_model.Other"));
  glue.types.emplace_back(sen_c_model::PlainBase::meta(), &makePlain);
  glue.types.emplace_back(sen_c_model::OtherBase::meta(), nullptr);
  return glue;
}

/// What the kernel's own registry held when the first component loaded. A plain Sen component
/// reads it, so the assertion reads Sen's registry itself.
struct RegistrySeen
{
  std::atomic<bool> loaded {false};
  std::atomic<bool> plainPresent {false};
  std::atomic<bool> otherPresent {false};
  std::atomic<bool> enumPresent {false};
  std::atomic<bool> plainMade {false};
  std::atomic<bool> otherRefusedForWantOfAMaker {false};
};

/// Reads the registry in load: whatever order the groups are in, no component loads before every
/// runner has been preloaded.
class RegistryWatcher final: public sen::kernel::Component
{
public:
  explicit RegistryWatcher(RegistrySeen& seen) noexcept: seen_(seen) {}

  sen::kernel::FuncResult load(sen::kernel::LoadApi&& api) override
  {
    auto& registry = api.getTypes();
    seen_.plainPresent.store(registry.get(std::string("sen_c_model.Plain")).has_value());
    seen_.otherPresent.store(registry.get(std::string("sen_c_model.Other")).has_value());
    seen_.enumPresent.store(registry.get(std::string("sen_c_model.Colour")).has_value());

    try
    {
      seen_.plainMade.store(registry.makeInstance(&*sen_c_model::PlainBase::meta(), "one", {}) != nullptr);
    }
    catch (const std::exception&)
    {
      seen_.plainMade.store(false);
    }

    try
    {
      std::ignore = registry.makeInstance(&*sen_c_model::OtherBase::meta(), "two", {});
    }
    catch (const std::exception& err)
    {
      // The registry has one throw for a maker it does not hold and another for a maker that
      // failed, and only the first says the class was skipped.
      seen_.otherRefusedForWantOfAMaker.store(std::string(err.what()).find("is not found") != std::string::npos);
    }

    seen_.loaded.store(true);
    return sen::Ok();
  }

private:
  RegistrySeen& seen_;
};

/// What the kernel's registry holds while it runs, read every cycle by a plain Sen component.
struct RegistryLater
{
  std::atomic<bool> running {false};
  std::atomic<uint32_t> reads {0U};  ///< the registry reads made, one per cycle
  std::atomic<bool> plainPresent {false};
  std::atomic<bool> plainMade {false};
};

/// Reads the registry each cycle until the stand-in package's class is there, then builds one through its maker.
class RunningRegistryWatcher final: public sen::kernel::Component
{
public:
  explicit RunningRegistryWatcher(RegistryLater& seen) noexcept: seen_(seen) {}

  sen::kernel::FuncResult run(sen::kernel::RunApi& api) override
  {
    return api.execLoop(
      sen::Duration {oneMillisecond},
      [this, &api]
      {
        seen_.running.store(true);
        auto& registry = api.getTypes();
        const bool found = !seen_.plainPresent.load() && registry.get(std::string("sen_c_model.Plain")).has_value();
        seen_.reads.fetch_add(1U);
        if (!found)
        {
          return;
        }
        try
        {
          seen_.plainMade.store(registry.makeInstance(&*sen_c_model::PlainBase::meta(), "late", {}) != nullptr);
        }
        catch (const std::exception&)
        {
          seen_.plainMade.store(false);
        }
        seen_.plainPresent.store(true);
      });
  }

private:
  RegistryLater& seen_;
};

extern "C"
{

sen_status onNothing(void* user, sen_component component)
{
  std::ignore = user;
  std::ignore = component;
  return SEN_OK;
}

}  // extern "C"

[[nodiscard]] sen_component_hooks emptyHooks()
{
  sen_component_hooks hooks {};
  hooks.size = static_cast<uint32_t>(sizeof(sen_component_hooks));
  hooks.cycle = &onNothing;
  return hooks;
}

/// Holds whatever a test took. The kernel slot, the component records and the linked packages are
/// process-wide and outlive one test, so every test here names its own package.
class SenCPackage: public ::testing::Test
{
protected:
  void TearDown() override
  {
    if (kernel_ != nullptr)
    {
      std::ignore = sen_kernel_request_stop(kernel_, 0);
      std::ignore = sen_kernel_join(kernel_, nullptr);
      if (sen_kernel_release(kernel_) != SEN_OK)
      {
        ADD_FAILURE() << "the kernel could not be released and is leaked: " << sen_last_error();
      }
      kernel_ = nullptr;
    }
    if (config_ != nullptr)
    {
      std::ignore = sen_config_release(config_);
      config_ = nullptr;
    }
    for (sen_component component: components_)
    {
      std::ignore = sen_component_release(component);
    }
    components_.clear();
  }

  [[nodiscard]] sen_config takeConfig()
  {
    EXPECT_EQ(sen_config_take_from_yaml_string("kernel:\n  appName: sen_c_tests\n", &config_), SEN_OK)
      << sen_last_error();
    return config_;
  }

  void addLibraryComponent(const char* name)
  {
    const sen_component_desc desc = descriptorFor(name);
    const sen_component_hooks hooks = emptyHooks();
    sen_component component = nullptr;
    EXPECT_EQ(sen_config_add_component(config_, &desc, &hooks, &component), SEN_OK) << sen_last_error();
    components_.push_back(component);
  }

  /// Adds a plain Sen component to the configuration this library is holding, so the test watches the
  /// kernel's own registry without going through the C API.
  [[nodiscard]] RegistrySeen& addWatcher()
  {
    RegistrySeen& seen = seens_.emplace_back();
    addCppComponent(config_, watchers_.emplace_back(seen), "watcher", 1U);
    return seen;
  }

  /// The same for a component that reads the registry while the kernel runs.
  [[nodiscard]] RegistryLater& addRunningWatcher()
  {
    RegistryLater& seen = laters_.emplace_back();
    addCppComponent(config_, runningWatchers_.emplace_back(seen), "running-watcher", 1U);
    return seen;
  }

  [[nodiscard]] sen_kernel takeKernel()
  {
    EXPECT_EQ(sen_kernel_take_new(config_, &kernel_), SEN_OK) << sen_last_error();
    config_ = nullptr;
    return kernel_;
  }

  // NOLINTBEGIN(misc-non-private-member-variables-in-classes,readability-identifier-naming)
  sen_config config_ = nullptr;
  sen_kernel kernel_ = nullptr;
  std::vector<sen_component> components_;
  std::deque<RegistrySeen> seens_;
  std::deque<RegistryWatcher> watchers_;
  std::deque<RegistryLater> laters_;
  std::deque<RunningRegistryWatcher> runningWatchers_;
  // NOLINTEND(misc-non-private-member-variables-in-classes,readability-identifier-naming)
};

//--------------------------------------------------------------------------------------------------------------
// What the link records
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a link records every class of its table by id with the name the glue gave, and that a
/// class id no linked package declares is not found, so an object of that class goes by name.
TEST_F(SenCPackage, ALinkRecordsItsClassesByIdAndLeavesOthersUnknown)
{
  const Glue glue = modelGlue("record.classes");
  const sen::c::GluePackage package = glue.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  const auto* plain = sen::c::impl::findLinkedClass(idOf(*sen_c_model::PlainBase::meta()));
  ASSERT_NE(plain, nullptr);
  EXPECT_EQ(plain->qualifiedName, "sen_c_model.Plain");

  const auto* other = sen::c::impl::findLinkedClass(idOf(*sen_c_model::OtherBase::meta()));
  ASSERT_NE(other, nullptr);
  EXPECT_EQ(other->qualifiedName, "sen_c_model.Other");

  EXPECT_EQ(sen::c::impl::findLinkedClass(0xDEADBEEFU), nullptr);
}

/// @test
/// Verifies an owner's kept answer to which glue a member goes through is asked again once a package links: Child's
/// own entry registers no change, so a change of the property it inherits from Plain goes by name until Plain's glue,
/// linked later, gives one.
TEST_F(SenCPackage, AKeptGluePathIsAskedAgainOnceAPackageLinks)
{
  Glue early;
  early.name = "paths.early";
  early.classes.push_back(classEntry(idOf(*sen_c_model::ChildBase<>::meta()), "sen_c_model.Child"));
  sen::c::GluePackage package = early.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  sen::c::impl::LinkedPaths paths;
  const sen::ConstTypeHandle<sen::ClassType> child = sen_c_model::ChildBase<>::meta();
  ASSERT_NE(child->searchPropertyByName("count"), nullptr);
  const uint32_t count = child->searchPropertyByName("count")->getId().get();
  EXPECT_EQ(paths.find(child, count, sen::c::impl::GluePath::change), nullptr);

  Glue late;
  late.name = "paths.late";
  late.classes.push_back(classEntry(idOf(*sen_c_model::PlainBase::meta()), "sen_c_model.Plain"));
  late.classes.front().onChanged = &registerNoChange;
  package = late.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  const sen::c::impl::LinkedClass* found = paths.find(child, count, sen::c::impl::GluePath::change);
  ASSERT_NE(found, nullptr) << "the answer kept from before the link was not asked again";
  EXPECT_EQ(found->qualifiedName, "sen_c_model.Plain");
  EXPECT_EQ(paths.find(child, count, sen::c::impl::GluePath::event), nullptr) << "a property is no event";
}

/// @test
/// Verifies this library compares the two tokens itself: a token that is not the one the glue was
/// generated with is refused, and nothing of the package is recorded.
TEST_F(SenCPackage, ALinkWhoseTokensDifferIsRefusedAndRecordsNothing)
{
  const Glue glue = modelGlue("record.mismatch");
  const std::size_t before = sen::c::impl::linkedPackageCount();
  const sen::c::GluePackage package = glue.describe(modelToken, modelToken + 1U);

  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_CONTRACT_MISMATCH);
  EXPECT_NE(std::string(sen_last_error()).find("generated with"), std::string::npos) << sen_last_error();
  EXPECT_EQ(sen::c::impl::linkedPackageCount(), before);
}

/// @test
/// Verifies a second link of the same package under the same token answers OK and adds nothing,
/// so a caller can link without knowing whether another already has.
TEST_F(SenCPackage, LinkingThePackageAgainUnderTheSameTokenChangesNothing)
{
  const Glue glue = modelGlue("record.idempotent");
  const sen::c::GluePackage package = glue.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  const std::size_t after = sen::c::impl::linkedPackageCount();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen::c::impl::linkedPackageCount(), after);
}

/// @test
/// Verifies one package name linked under two tokens is refused: two artefacts claiming one name
/// with two tokens is the condition the status names.
TEST_F(SenCPackage, OneNameUnderTwoTokensIsRefused)
{
  const Glue glue = modelGlue("record.two.tokens");
  const sen::c::GluePackage first = glue.describe();
  ASSERT_EQ(sen::c::linkPackage(&first), SEN_OK) << sen_last_error();

  const sen::c::GluePackage second = glue.describe(modelToken + 9U, modelToken + 9U);
  EXPECT_EQ(sen::c::linkPackage(&second), SEN_E_CONTRACT_MISMATCH);
  EXPECT_NE(std::string(sen_last_error()).find("different token"), std::string::npos) << sen_last_error();
}

/// @test
/// Verifies two classes whose names hash to one id are refused with both names in the message, and
/// that the whole package is left unrecorded: a later call would otherwise reach the wrong class.
TEST_F(SenCPackage, TwoClassesUnderOneClassIdAreRefusedAndNothingIsRecorded)
{
  Glue glue = modelGlue("record.collision");
  const uint32_t shared = idOf(*sen_c_model::PlainBase::meta());
  glue.classes[1].classId = shared;  // what a name collision looks like from here

  const std::size_t before = sen::c::impl::linkedPackageCount();
  const sen::c::GluePackage package = glue.describe();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INTERNAL);

  const std::string message(sen_last_error());
  EXPECT_NE(message.find("sen_c_model.Plain"), std::string::npos) << message;
  EXPECT_NE(message.find("sen_c_model.Other"), std::string::npos) << message;
  EXPECT_EQ(sen::c::impl::linkedPackageCount(), before);
}

/// @test
/// Verifies the entry refuses what it cannot read: no package, a size other than the library's, no name, a class
/// count with no table, and a class entry whose size is not the library's.
TEST_F(SenCPackage, ALinkTheLibraryCannotReadIsRefused)
{
  EXPECT_EQ(sen::c::linkPackage(nullptr), SEN_E_INVALID_ARGUMENT);

  const Glue glue = modelGlue("record.unreadable");
  sen::c::GluePackage package = glue.describe();

  package.size = 4U;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT);
  package.size = static_cast<uint32_t>(sizeof(sen::c::GluePackage) + 8U);
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT);

  package = glue.describe();
  package.packageName = "";
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT);

  package = glue.describe();
  package.classes = nullptr;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT);

  package = glue.describe();
  sen::c::GlueClass entry = classEntry(1U, "sen_c_model.Plain");
  entry.size = 4U;
  package.classes = &entry;
  package.classCount = 1U;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT);
  entry.size = static_cast<uint32_t>(sizeof(sen::c::GlueClass) + 8U);
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT);
}

/// @test
/// Verifies a package whose glue is of another version than the library reads is refused, with a message that says
/// to generate it again, and records nothing; the same package of the library's version links.
TEST_F(SenCPackage, AGlueOfAnotherVersionIsRefused)
{
  const Glue glue = modelGlue("record.other.version");
  const std::size_t before = sen::c::impl::linkedPackageCount();
  sen::c::GluePackage package = glue.describe();

  package.glueVersion = sen::c::currentGlueVersion + 1U;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_CONTRACT_MISMATCH);
  const std::string message(sen_last_error());
  EXPECT_NE(message.find("generate it again"), std::string::npos) << message;
  package.glueVersion = sen::c::currentGlueVersion - 1U;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_CONTRACT_MISMATCH);
  EXPECT_EQ(sen::c::impl::linkedPackageCount(), before);

  package.glueVersion = sen::c::currentGlueVersion;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();
  EXPECT_EQ(sen::c::impl::linkedPackageCount(), before + 1U);
}

//--------------------------------------------------------------------------------------------------------------
// What reaches the kernel
//--------------------------------------------------------------------------------------------------------------

/// @test
/// Verifies a class entry with a maker gives its stager, both read-backs and its raise too: an entry missing one of
/// them is refused, and one with all of them links. The class id is this test's own, so nothing else can build
/// through it.
TEST_F(SenCPackage, AMakerComesWithItsStagerReadBacksAndRaise)
{
  Glue glue;
  glue.name = "record.maker";
  glue.classes.push_back(classEntry(0x5EC0C0DEU, "record.maker.Hosted"));
  sen::c::GlueClass& hosted = glue.classes.front();
  hosted.make = &makeNothing;
  hosted.stage = &stageNothing;
  hosted.staged = &readNothing;
  hosted.current = &readNothing;
  sen::c::GluePackage package = glue.describe();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT) << "an entry with no raise";
  const std::string message(sen_last_error());
  EXPECT_NE(message.find("raise"), std::string::npos) << message;

  hosted.raise = &raiseNothing;
  hosted.current = nullptr;
  package = glue.describe();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_INVALID_ARGUMENT) << "an entry with no current-value read";

  hosted.current = &readNothing;
  package = glue.describe();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies a class whose glue builds it is exported.
TEST_F(SenCPackage, AClassWhoseGlueBuildsItIsExported)
{
  Glue glue = modelGlue("export.built");
  sen::c::GlueClass& plain = glue.classes.front();
  plain.make = &makeNothing;
  plain.stage = &stageNothing;
  plain.staged = &readNothing;
  plain.current = &readNothing;
  plain.raise = &raiseNothing;
  const sen::c::GluePackage package = glue.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  const uint32_t plainId = idOf(*sen_c_model::PlainBase::meta());
  EXPECT_EQ(sen_export_class(plainId, "export.built", "Exported", &exportNothing, nullptr), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies the linked types are in the kernel's own registry by the time a component loads, that
/// a type they depend on arrives with them, and that the class whose maker was null has none.
TEST_F(SenCPackage, TheLinkedTypesAreInTheRegistryBeforeAnyComponentLoads)
{
  const Glue glue = modelGlue("kernel.registry");
  const sen::c::GluePackage package = glue.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  std::ignore = takeConfig();
  addLibraryComponent("host");
  RegistrySeen& seen = addWatcher();
  sen_kernel kernel = takeKernel();

  ASSERT_EQ(sen_kernel_start(kernel), SEN_OK) << sen_last_error();
  EXPECT_TRUE(seen.loaded.load());
  EXPECT_TRUE(seen.plainPresent.load());
  EXPECT_TRUE(seen.otherPresent.load());
  EXPECT_TRUE(seen.enumPresent.load());
  EXPECT_TRUE(seen.plainMade.load());
  EXPECT_TRUE(seen.otherRefusedForWantOfAMaker.load());
}

/// @test
/// Verifies a link after the kernel has started adds no type to its running registry: a package the kernel lacks a
/// type of is refused with the remedy and recorded nowhere, so the same link is refused again.
TEST_F(SenCPackage, ALinkAfterTheKernelHasStartedIsRefusedForTypesItsRegistryLacks)
{
  std::ignore = takeConfig();
  addLibraryComponent("started");
  RegistryLater& later = addRunningWatcher();
  sen_kernel kernel = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel), SEN_OK) << sen_last_error();

  ASSERT_TRUE(eventually([&later] { return later.running.load(); }));
  EXPECT_FALSE(later.plainPresent.load()) << "the class was in the registry before its package was linked";

  const Glue glue = modelGlue("kernel.late");
  const sen::c::GluePackage package = glue.describe();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_STATE);
  const std::string message(sen_last_error());
  EXPECT_NE(message.find("the kernel is running and does not hold sen_c_model."), std::string::npos) << message;
  EXPECT_NE(message.find("link this package in the configuration"), std::string::npos) << message;
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_E_STATE) << "a refused link is recorded nowhere";

  // Three more reads of the registry, each of which would have found a class had the refused link added one.
  const uint32_t readsAtTheLink = later.reads.load();
  ASSERT_TRUE(eventually([&] { return later.reads.load() >= readsAtTheLink + 3U; }))
    << "the watcher read the registry " << later.reads.load() - readsAtTheLink << " more times";
  EXPECT_FALSE(later.plainPresent.load()) << "the refused link gave the running registry a class";
}

/// @test
/// Verifies a link after the kernel has started records the glue of a package whose types the kernel was given
/// before it started, under another package's name here, and that a second such link changes nothing.
TEST_F(SenCPackage, ALinkAfterTheKernelHasStartedRecordsTheGlueOfTypesItsRegistryHolds)
{
  const Glue early = modelGlue("kernel.early");
  const sen::c::GluePackage earlyPackage = early.describe();
  ASSERT_EQ(sen::c::linkPackage(&earlyPackage), SEN_OK) << sen_last_error();

  std::ignore = takeConfig();
  addLibraryComponent("started");
  sen_kernel kernel = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel), SEN_OK) << sen_last_error();

  const Glue late = modelGlue("kernel.late.held");
  const sen::c::GluePackage latePackage = late.describe();
  EXPECT_EQ(sen::c::linkPackage(&latePackage), SEN_OK) << sen_last_error();
  EXPECT_NE(sen::c::impl::findLinkedClass(idOf(*sen_c_model::PlainBase::meta())), nullptr) << "the glue's classes";
  EXPECT_EQ(sen::c::linkPackage(&latePackage), SEN_OK) << "a second link under the same token changes nothing";
}

/// @test
/// Verifies a package links again once the kernel is released: a second kernel in one process has a
/// fresh registry, which needs the types again.
TEST_F(SenCPackage, ALinkIsLegalAgainOnceTheKernelIsReleased)
{
  std::ignore = takeConfig();
  addLibraryComponent("first");
  sen_kernel kernel = takeKernel();
  ASSERT_EQ(sen_kernel_start(kernel), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_request_stop(kernel, 0), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_join(kernel, nullptr), SEN_OK) << sen_last_error();
  ASSERT_EQ(sen_kernel_release(kernel), SEN_OK) << sen_last_error();
  kernel_ = nullptr;

  const Glue glue = modelGlue("kernel.after.release");
  const sen::c::GluePackage package = glue.describe();
  EXPECT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();
}

/// @test
/// Verifies a second kernel receives the types too: the packages belong to the process and the
/// mark saying they have been handed over belongs to the kernel.
TEST_F(SenCPackage, ASecondKernelIsGivenTheLinkedTypesAsWell)
{
  const Glue glue = modelGlue("kernel.second");
  const sen::c::GluePackage package = glue.describe();
  ASSERT_EQ(sen::c::linkPackage(&package), SEN_OK) << sen_last_error();

  for (int round = 0; round < 2; ++round)
  {
    std::ignore = takeConfig();
    addLibraryComponent(round == 0 ? "round.one" : "round.two");
    RegistrySeen& seen = addWatcher();
    sen_kernel kernel = takeKernel();

    ASSERT_EQ(sen_kernel_start(kernel), SEN_OK) << sen_last_error();
    EXPECT_TRUE(seen.plainPresent.load()) << "round " << round;
    EXPECT_TRUE(seen.plainMade.load()) << "round " << round;

    ASSERT_EQ(sen_kernel_request_stop(kernel, 0), SEN_OK) << sen_last_error();
    ASSERT_EQ(sen_kernel_join(kernel, nullptr), SEN_OK) << sen_last_error();
    ASSERT_EQ(sen_kernel_release(kernel), SEN_OK) << sen_last_error();
    kernel_ = nullptr;
    for (sen_component component: components_)
    {
      std::ignore = sen_component_release(component);
    }
    components_.clear();
  }
}

}  // namespace
