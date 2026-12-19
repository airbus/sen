// === school_impl.cpp =================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================
#include "school_impl.h"

// sen
#include "sen/core/meta/class_type.h"
#include "sen/kernel/component_api.h"

// std
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace school_cpp
{

std::string PersonImpl::askImpl(const std::string& question) { return getFullName() + " does not know: " + question; }

StudentImpl::StudentImpl(std::string name, std::string fullName): Parent(std::move(name), std::move(fullName))
{
  setNextActivity(school_model::Resting {});
}

void StudentImpl::update(sen::kernel::RunApi& runApi)
{
  const auto* working = std::get_if<school_model::Working>(&getActivity());
  if (working == nullptr)
  {
    return;
  }
  if (working->progress >= 1.0F)
  {
    setNextActivity(school_model::Resting {runApi.getTime()});
    return;
  }
  setNextActivity(school_model::Working {working->task, working->progress + 0.1F});
}

std::string StudentImpl::askImpl(const std::string& question) { return getFullName() + " answers " + question; }

bool StudentImpl::startTaskImpl(const std::string& task)
{
  if (std::holds_alternative<school_model::Working>(getActivity()))
  {
    return false;
  }
  setNextActivity(school_model::Working {task, 0.0F});
  return true;
}

ClassroomImpl::~ClassroomImpl()
{
  if (bus_)
  {
    bus_->remove(students_);
  }
}

void ClassroomImpl::registered(sen::kernel::RegistrationApi& api) { bus_ = api.getSource(getStudentsBus()); }

// --8<-- [start:add_students]
uint32_t ClassroomImpl::addStudentsImpl(uint32_t count)
{
  std::vector<std::shared_ptr<StudentImpl>> added;
  added.reserve(count);
  for (uint32_t i = 0U; i < count; ++i)
  {
    const std::string number = std::to_string(students_.size() + added.size() + 1U);
    added.push_back(std::make_shared<StudentImpl>(getName() + ".student" + number, "Student " + number));
  }
  bus_->add(added);
  students_.insert(students_.end(), added.begin(), added.end());
  return static_cast<uint32_t>(students_.size());
}
// --8<-- [end:add_students]

SEN_EXPORT_CLASS(ClassroomImpl)

}  // namespace school_cpp
