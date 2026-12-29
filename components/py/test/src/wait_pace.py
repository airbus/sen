# === wait_pace.py =====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module to test that a wait through the py component pauses between the checks of its condition."""

from datetime import timedelta

import sen

checks = 0


def never():
    """Condition that never holds, counting how often it is checked."""
    global checks  # noqa: PLW0603
    checks += 1
    return False


def run():
    """Sen run: waits one second, at 10 Hz, for a condition that never holds."""
    met = sen.api.waitUntil(never, timedelta(seconds=1))
    assert met is False, "waitUntil returned True for a condition that never holds"

    # A pause of a millisecond allows about 1,000 checks in the second, and a busier machine only fewer.
    assert 1 <= checks <= 2000, f"the condition was checked {checks} times in a wait of 1 s at 10 Hz"


def update():
    """Sen update: ends the test."""
    sen.api.requestKernelStop()
