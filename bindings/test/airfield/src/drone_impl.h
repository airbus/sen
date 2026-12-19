// === drone_impl.h ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_BINDINGS_TEST_AIRFIELD_DRONE_IMPL_H
#define SEN_BINDINGS_TEST_AIRFIELD_DRONE_IMPL_H

// generated code
#include "stl/airfield.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"

// std
#include <cstdint>
#include <string>

namespace airfield
{

// The C++ owner of a Drone. Its hook refuses a cruise speed above hookLimit, which the range allows, so a
// refusal from here is the owner's and not the range's.
class SEN_EXPORT DroneImpl: public DroneBase<>
{
  SEN_NOCOPY_NOMOVE(DroneImpl)

public:
  static constexpr double hookLimit = 500.0;

public:
  using DroneBase<>::DroneBase;
  ~DroneImpl() override = default;

public:
  [[nodiscard]] uint64_t requestsSeen() const noexcept { return requestsSeen_; }
  [[nodiscard]] uint64_t requestsRefused() const noexcept { return requestsRefused_; }

protected:
  [[nodiscard]] bool cruiseSpeedAcceptsSet(Speed val) const override;
  [[nodiscard]] std::string describeImpl(const std::string& prefix, bool fixed) const override;
  [[nodiscard]] bool takeOffImpl(sen::TimeStamp at) override;

private:
  mutable uint64_t requestsSeen_ = 0;
  mutable uint64_t requestsRefused_ = 0;
};

}  // namespace airfield

#endif  // SEN_BINDINGS_TEST_AIRFIELD_DRONE_IMPL_H
