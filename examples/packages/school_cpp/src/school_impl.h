// === school_impl.h ===================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================
#pragma once

// sen
#include "sen/kernel/component_api.h"

// generated code
#include "stl/school_model/school.stl.h"

// std
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace school_cpp
{

// Exported because the generated StudentBase<PersonImpl> is, and MSVC requires the base of an exported class to be
// exported too.
class SEN_EXPORT PersonImpl: public school_model::PersonBase
{
public:
  SEN_NOCOPY_NOMOVE(PersonImpl)

  using school_model::PersonBase::PersonBase;
  ~PersonImpl() override = default;

protected:
  [[nodiscard]] std::string askImpl(const std::string& question) override;
};

// A student works on one task at a time, a tenth of it each cycle, then rests.
class StudentImpl: public school_model::StudentBase<PersonImpl>
{
public:
  SEN_NOCOPY_NOMOVE(StudentImpl)

  using Parent = school_model::StudentBase<PersonImpl>;
  StudentImpl(std::string name, std::string fullName);
  ~StudentImpl() override = default;

public:
  void update(sen::kernel::RunApi& runApi) override;

protected:
  [[nodiscard]] std::string askImpl(const std::string& question) override;
  [[nodiscard]] bool startTaskImpl(const std::string& task) override;
};

// Builds students when asked, and publishes them on its students' bus.
class ClassroomImpl: public school_model::ClassroomBase
{
public:
  SEN_NOCOPY_NOMOVE(ClassroomImpl)

  using school_model::ClassroomBase::ClassroomBase;
  ~ClassroomImpl() override;

public:
  void registered(sen::kernel::RegistrationApi& api) override;

protected:
  [[nodiscard]] uint32_t addStudentsImpl(uint32_t count) override;

private:
  std::shared_ptr<sen::ObjectSource> bus_;
  std::vector<std::shared_ptr<StudentImpl>> students_;
};

}  // namespace school_cpp
