// === replayer_test_helpers.h =========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_REPLAYER_TEST_REPLAYER_TEST_HELPERS_H
#define SEN_COMPONENTS_REPLAYER_TEST_REPLAYER_TEST_HELPERS_H

// shared test helpers
#include "sen/test_support/archive_test_helpers.h"

// generated code
#include "stl/replay_test_class.stl.h"

// sen
#include "sen/core/base/compiler_macros.h"

// std
#include <filesystem>
#include <system_error>

namespace replayer::test
{

using sen::test::firstEventId;
using sen::test::firstPropertyId;
using sen::test::makeArchivePath;
using sen::test::makeArchiveSettings;
using sen::test::makeObjectInfo;
using sen::test::makeTime;
using sen::test::TempDir;

class DummyReplayObjImpl: public replayer_test::DummyReplayObjBase
{
public:
  SEN_NOCOPY_NOMOVE(DummyReplayObjImpl)
  using DummyReplayObjBase::DummyReplayObjBase;
  ~DummyReplayObjImpl() override = default;
};

/// Moves an archive that a replay has open. Returns false where the system does not allow that.
[[nodiscard]] inline bool moveArchive(const std::filesystem::path& from, const std::filesystem::path& to)
{
  std::error_code error;
  std::filesystem::rename(from, to, error);
  return !error;
}

}  // namespace replayer::test

#endif  // SEN_COMPONENTS_REPLAYER_TEST_REPLAYER_TEST_HELPERS_H
