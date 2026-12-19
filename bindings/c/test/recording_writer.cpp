// === recording_writer.cpp ============================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

// Writes the recording the recording tests read into the folder its argument names, for the tests of a binding.

#include "recording_fixture.h"

// std
#include <cstdio>
#include <exception>

int main(int argc, char* argv[])
{
  if (argc != 2)
  {
    std::fputs("usage: sen_c_recording_writer <folder>\n", stderr);
    return 2;
  }
  try
  {
    sen::c::test::writeRecording(argv[1]);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    return 0;
  }
  catch (const std::exception& err)
  {
    std::fputs(err.what(), stderr);
    std::fputs("\n", stderr);
    return 1;
  }
}
