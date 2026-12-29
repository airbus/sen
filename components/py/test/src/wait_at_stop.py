# === wait_at_stop.py ==================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a wait without a limit ends when the kernel is asked to stop, and that waits go on in stop()."""

import threading
from datetime import timedelta

import sen

# how long the script has waited when the stop comes
DELAY = 0.5
LIMIT = timedelta(seconds=10)
NO_LIMIT = timedelta()


def wait_for_fourth_look(limit):
    """Waits for something that is there at the fourth look."""
    looks = iter([False, False, False, True])
    return sen.api.waitUntil(lambda: next(looks), limit)


def run():
    """Waits twice for something that never happens. A worker asks for the stop during the first wait."""
    threading.Timer(DELAY, sen.api.requestKernelStop).start()
    for _ in range(2):
        assert not sen.api.waitUntil(lambda: False), "a condition that is never met was met"


def stop():
    """Waits with a limit and without one."""
    print(f"Waits in stop(): {wait_for_fourth_look(LIMIT)} {wait_for_fourth_look(NO_LIMIT)}")
