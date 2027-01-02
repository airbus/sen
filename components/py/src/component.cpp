// === component.cpp ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// component
#include "component_api.h"
#include "interpreter_obj.h"
#include "script_functions.h"

// sen
#include "sen/core/base/duration.h"
#include "sen/core/base/numbers.h"
#include "sen/core/base/result.h"
#include "sen/core/base/scope_guard.h"
#include "sen/core/io/util.h"
#include "sen/core/meta/var.h"
#include "sen/core/obj/object_source.h"
#include "sen/kernel/component.h"
#include "sen/kernel/component_api.h"
#include "sen/kernel/package_manager.h"

// generated
#include "stl/configuration.stl.h"
#include "stl/sen/kernel/basic_types.stl.h"

// pybind
#include <pybind11/embed.h>
#include <pybind11/pybind11.h>
#include <pybind11/pytypes.h>

// std
#include <algorithm>
#include <chrono>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace
{

// -------------------------------------------------------------------------------------------------------------
// Constants
// -------------------------------------------------------------------------------------------------------------

constexpr float32_t defaultCycleFreqHz = 1.0f;

}  // namespace

// -------------------------------------------------------------------------------------------------------------
// Python Module
// -------------------------------------------------------------------------------------------------------------

PYBIND11_EMBEDDED_MODULE(sen, m) { sen::components::py::RunApi::definePythonApi(m); }

// -------------------------------------------------------------------------------------------------------------
// Component
// -------------------------------------------------------------------------------------------------------------

namespace sen::components::py
{

struct PyComponent: public kernel::Component
{
private:
  struct ModuleNode
  {
    pybind11::module_ pyModule;
    std::map<std::string, ModuleNode, std::less<>> subModules;
  };

public:
  [[nodiscard]] kernel::FuncResult load(kernel::LoadApi&& api) override
  {
    // instantiate the package manager
    packageManager_ = std::make_unique<kernel::PackageManager>(api.getTypes());

    // read the config and handle default values
    config_ = toValue<Configuration>(api.getConfig());
    if (config_.freqHz == 0.0f)
    {
      config_.freqHz = defaultCycleFreqHz;
    }

    if (!config_.imports.empty())
    {
      packageManager_->import(config_.imports.asVector());
    }

    return done();
  }

  [[nodiscard]] kernel::FuncResult run(kernel::RunApi& api) override
  {
    // other threads are writing to stdout, and with PYTHONUNBUFFERED Python would free its buffer under them
    PyConfig pythonConfig;                     // NOLINT(misc-include-cleaner)
    PyConfig_InitPythonConfig(&pythonConfig);  // NOLINT(misc-include-cleaner)
    pythonConfig.parse_argv = 0;
    pythonConfig.configure_c_stdio = 0;
    pybind11::scoped_interpreter guard {&pythonConfig};

    ModuleNode senModule;
    pybind11::module userModule;

    // lets go of them on every way out, before the module and the interpreter end
    const auto functions = std::make_shared<ScriptFunctions>();
    const auto functionsGuard = makeScopeGuard([&functions]() { functions->releaseAll(); });

    // load our module to register our functions
    senModule.pyModule = pybind11::module_::import("sen");

    // make the package types available to Python
    addImportedTypes(senModule);
    senModule.pyModule.reload();

    if (!config_.module.empty())
    {
      try
      {
        userModule = pybind11::module::import(config_.module.c_str());
      }
      catch (const pybind11::error_already_set& err)
      {
        return Err(kernel::ExecError {kernel::ErrorCategory::expectationsNotMet, err.what()});
      }

      // A wait checks its condition at the component's rate, but at least once a millisecond: a whole period at
      // a low rate would hold every synchronous call that long.
      const auto waitPause = std::min(Duration::fromHertz(config_.freqHz).toChrono(),
                                      std::chrono::nanoseconds {std::chrono::milliseconds {1}});
      RunApi apiWrapper(&api, Duration(waitPause), packageManager_.get(), functions);
      senModule.pyModule.attr("api") = apiWrapper;

      auto runFunction = getFunctionIfExists(userModule, "run");
      if (runFunction)
      {
        try
        {
          runFunction();
        }
        catch (const pybind11::error_already_set& err)
        {
          return Err(kernel::ExecError {kernel::ErrorCategory::runtimeError, err.what()});
        }
      }
    }

    std::shared_ptr<InterpreterObj> interpreterObj;
    std::shared_ptr<ObjectSource> bus;
    // The bus holds a reference, so leaving it registered outlives the interpreter guard above
    // and every method on it takes the GIL.
    auto interpreterGuard = makeScopeGuard(
      [&bus, &interpreterObj]()
      {
        if (interpreterObj)
        {
          bus->remove(interpreterObj);
          interpreterObj.reset();
        }
      });

    if (!config_.bus.empty())
    {
      bus = api.getSource(config_.bus);
      auto obj = std::make_shared<InterpreterObj>("interpreter");
      bus->add(obj);
      interpreterObj = std::move(obj);
    }

    kernel::FuncResult result = done();

    if (!config_.module.empty())
    {

      if (auto updateFunction = getFunctionIfExists(userModule, "update"); updateFunction)
      {
        result = api.execLoop(Duration::fromHertz(config_.freqHz),
                              [&updateFunction]()
                              {
                                try
                                {
                                  updateFunction();
                                }
                                catch (pybind11::error_already_set& err)
                                {
                                  getLogger()->error(err.what());
                                  err.discard_as_unraisable("PyComponent::run");
                                }
                                catch (const std::exception& err)
                                {
                                  getLogger()->error("unknown error detected: {}", err.what());
                                }
                              });
      }
      else
      {
        result = api.execLoop(Duration::fromHertz(config_.freqHz));
      }
    }
    else if (!config_.bus.empty())
    {
      result = api.execLoop(Duration::fromHertz(config_.freqHz));
    }
    else
    {
      // no code needed
    }

    // Caught here, like update(), rather than left to the runner: by the time the runner reads the
    // error, the interpreter guard above is gone, and formatting a Python error takes the GIL.
    if (!config_.module.empty())
    {
      auto stopFunction = getFunctionIfExists(userModule, "stop");
      if (stopFunction)
      {
        try
        {
          senModule.pyModule.attr("api").cast<RunApi&>().enterStopFunction();
          stopFunction();
        }
        catch (pybind11::error_already_set& err)
        {
          getLogger()->error(err.what());
          err.discard_as_unraisable("PyComponent::stop");
        }
        catch (const std::exception& err)
        {
          getLogger()->error("unknown error detected: {}", err.what());
        }
      }
    }

    return result;
  }

  [[nodiscard]] bool isRealTimeOnly() const noexcept override { return true; }

  void addImportedTypes(ModuleNode& senModule) const
  {
    std::set<std::string, std::less<>> definedEnums;
    const auto& allTypes = packageManager_->getImportedTypes().getAll();
    for (const auto& [typeName, regType]: allTypes)
    {
      if (const auto* type = regType->asEnumType())
      {
        if (definedEnums.count(typeName) == 0)
        {
          auto tokens = impl::split(std::string(type->getQualifiedName()), '.');
          const auto& ns = getOrCreateNamespace(tokens, senModule);

          for (const auto& enumerator: type->getEnums())
          {
            ns.attr(enumerator.name.c_str()) = enumerator.name;
          }
          definedEnums.insert(typeName);
        }
      }
    }
  }

private:
  [[nodiscard]] static pybind11::module_& getOrCreateNamespace(const std::vector<std::string>& path,
                                                               ModuleNode& rootNode)
  {
    auto* currentNode = &rootNode;
    for (const auto& elem: path)
    {
      // check if we have a submodule with the said name
      if (auto currentItr = currentNode->subModules.find(elem); currentItr != currentNode->subModules.end())
      {
        currentNode = &currentItr->second;
        continue;
      }

      ModuleNode node {};
      node.pyModule = currentNode->pyModule.def_submodule(elem.c_str());

      // we don't have submodule with the said name, so we must create it
      auto itr = currentNode->subModules.try_emplace(elem, std::move(node)).first;
      currentNode = &itr->second;
    }

    return currentNode->pyModule;
  }

  [[nodiscard]] static pybind11::function getFunctionIfExists(const pybind11::module& userModule, std::string_view name)
  {
    try
    {
      return pybind11::reinterpret_borrow<pybind11::function>(userModule.attr(name.data()));
    }
    catch (const std::exception&)
    {
      return {};
    }
  }

private:
  Configuration config_;
  std::unique_ptr<kernel::PackageManager> packageManager_;
};

}  // namespace sen::components::py

SEN_COMPONENT(sen::components::py::PyComponent)
