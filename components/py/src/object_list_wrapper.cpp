// === object_list_wrapper.cpp =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "object_list_wrapper.h"

// component
#include "component_api.h"
#include "object_wrapper.h"
#include "script_functions.h"

// sen
#include "sen/core/obj/object_provider.h"
#include "sen/core/obj/object_source.h"

// pybind11
#include <pybind11/attr.h>
#include <pybind11/cast.h>
#include <pybind11/detail/common.h>
#include <pybind11/pybind11.h>
#include <pybind11/pytypes.h>

// std
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace sen::components::py
{

ObjectListWrapper::ObjectListWrapper(std::shared_ptr<ObjectSource> source,
                                     std::shared_ptr<ObjectProvider> provider,
                                     std::string providerName,
                                     RunApi* api)
  : source_(std::move(source))
  , provider_(std::move(provider))
  , providerName_(std::move(providerName))
  , api_(api)
  , functions_(api->getFunctions())
{
  // Once they have called the script, both use only what they copied before: it may let go of the query there, which
  // ends this wrapper, the list and the function that is running.
  std::ignore = list_.onAdded(
    [this](const auto& addedObjects)
    {
      auto* api = api_;
      const auto contents = contents_;
      contents->coming.insert(contents->coming.end(), addedObjects.untypedBegin, addedObjects.untypedEnd);
      while (!contents->coming.empty())
      {
        const auto wrapper =
          std::make_shared<ObjectWrapper>(ObjectWrapper::makeGeneric(std::move(contents->coming.front()), api));
        contents->coming.pop_front();
        contents->wrappers.push_back(wrapper);
        callBack(wrapper, ScriptFunctions::get(contents->onAddedCallback));
      }
    });

  std::ignore = list_.onRemoved(
    [this](const auto& removedObjects)
    {
      const auto contents = contents_;
      auto& coming = contents->coming;
      for (auto itr = removedObjects.untypedBegin; itr != removedObjects.untypedEnd; ++itr)
      {
        if (const auto untold = std::find(coming.begin(), coming.end(), *itr); untold != coming.end())
        {
          coming.erase(untold);  // the script never hears of it
        }
        else
        {
          contents->leaving.push_back(*itr);
        }
      }
      tellLeaving(*contents);
    });

  provider_->addListener(&list_, true);
}

ObjectListWrapper::~ObjectListWrapper()
{
  contents_->coming.clear();
  provider_->removeListener(&list_, true);
  tellLeaving(*contents_);  // the rest of a notice that is under way, so that the script hears nothing after it let go
  source_->removeNamedProvider(providerName_);
  functions_->release(contents_->onAddedCallback);
  functions_->release(contents_->onRemovedCallback);
}

void ObjectListWrapper::replaceCallback(ScriptFunctions::Handle& callback, const pybind11::object& replacement)
{
  const auto replaced = std::exchange(callback, functions_->keep(replacement));
  functions_->release(replaced);
}

void ObjectListWrapper::tellLeaving(Contents& contents)
{
  while (!contents.leaving.empty())
  {
    const auto obj = std::move(contents.leaving.front());
    contents.leaving.pop_front();

    const auto position = std::find_if(contents.wrappers.begin(),
                                       contents.wrappers.end(),
                                       [&obj](const auto& wrapper) { return wrapper->get()->getId() == obj->getId(); });
    if (position != contents.wrappers.end())
    {
      const auto wrapper = std::move(*position);
      contents.wrappers.erase(position);
      callBack(wrapper, ScriptFunctions::get(contents.onRemovedCallback));
    }
  }
}

// the function is a copy: the script may replace it while it runs
void ObjectListWrapper::callBack(const std::shared_ptr<ObjectWrapper>& wrapper,
                                 pybind11::object func)  // NOLINT(performance-unnecessary-value-param)
{
  if (!func)
  {
    return;
  }

  try
  {
    func(*wrapper);  // a copy, which does not keep the query
  }
  catch (pybind11::error_already_set& err)
  {
    getLogger()->error("error detected in Python callback: {}", err.what());
    err.discard_as_unraisable(__func__);
  }
  catch (const std::exception& err)
  {
    getLogger()->error("unknown error detected in Python callback: {}", err.what());
  }
}

void ObjectListWrapper::definePythonApi(pybind11::module_& self)
{
  // dependent types
  ObjectWrapper::definePythonApi(self);

  // our class
  pybind11::class_<ObjectListWrapper> cl(self, "ObjectList");

  using SizeType = typename WrapperList::size_type;
  using DiffType = typename WrapperList::difference_type;

  cl.def("onAdded",
         [](ObjectListWrapper& theWrapper, const pybind11::object& callback)
         { theWrapper.replaceCallback(theWrapper.contents_->onAddedCallback, callback); });

  cl.def("onRemoved",
         [](ObjectListWrapper& theWrapper, const pybind11::object& callback)
         { theWrapper.replaceCallback(theWrapper.contents_->onRemovedCallback, callback); });

  cl.def("waitUntilEmpty", &ObjectListWrapper::waitUntilEmpty, pybind11::arg("timeout") = std::chrono::nanoseconds {});

  cl.def(
    "waitUntilNotEmpty", &ObjectListWrapper::waitUntilNotEmpty, pybind11::arg("timeout") = std::chrono::nanoseconds {});

  cl.def("waitUntilSizeIs",
         &ObjectListWrapper::waitUntilSizeIs,
         pybind11::arg("count"),
         pybind11::arg("timeout") = std::chrono::nanoseconds {});

  cl.def(
    "__getitem__",
    [](ObjectListWrapper& v, DiffType i) -> ObjectWrapper&
    {
      if (i < 0)
      {
        i += v.contents_->wrappers.size();  // NOLINT
      }
      if (i < 0 || static_cast<SizeType>(i) >= v.contents_->wrappers.size())
      {
        throw pybind11::index_error();
      }
      return *v.contents_->wrappers[static_cast<SizeType>(i)];
    },
    pybind11::return_value_policy::reference_internal  // ref + keepalive
  );

  // over a copy, since the body of the loop may wait, and objects come and go meanwhile
  cl.def("__iter__",
         [](const pybind11::object& query)
         {
           pybind11::list objects;
           for (const auto& wrapper: query.cast<ObjectListWrapper&>().contents_->wrappers)
           {
             objects.append(pybind11::cast(*wrapper, pybind11::return_value_policy::reference_internal, query));
           }
           return pybind11::iter(objects);
         });

  cl.def("__bool__", [](const ObjectListWrapper& v) { return !v.contents_->wrappers.empty(); });
  cl.def("__len__", [](const ObjectListWrapper& v) { return v.contents_->wrappers.size(); });
  cl.def("__repr__",
         [](ObjectListWrapper& v)
         {
           std::ostringstream s;
           s << "[";

           for (std::size_t i = 0; i < v.contents_->wrappers.size(); ++i)
           {
             s << v.contents_->wrappers[i]->get()->getName();
             if (i != v.contents_->wrappers.size() - 1)
             {
               s << ", ";
             }
           }
           s << "]";
           return s.str();
         });
}

bool ObjectListWrapper::waitUntilEmpty(std::chrono::nanoseconds timeout)
{
  return api_->waitUntilCpp([this]() { return list_.getUntypedObjects().empty(); }, timeout);
}

bool ObjectListWrapper::waitUntilNotEmpty(std::chrono::nanoseconds timeout)
{
  return api_->waitUntilCpp([this]() { return !list_.getUntypedObjects().empty(); }, timeout);
}

bool ObjectListWrapper::waitUntilSizeIs(uint32_t count, std::chrono::nanoseconds timeout)
{
  return api_->waitUntilCpp([this, count] { return list_.getUntypedObjects().size() == count; }, timeout);
}

}  // namespace sen::components::py
