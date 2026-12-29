# === replay_to_the_end.py =============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module that ends the replayer's example once it has played its recording to the end."""

from datetime import timedelta

import sen

# Bounds a failure: the recording is about a second long.
LIMIT = timedelta(seconds=10)

# ReplayStatus.paused, which is how a replay stands at the end of its recording.
IS_PAUSED = 1

replays = None


def run():
    """Sen run: waits for the end of the replay."""
    global replays  # noqa: PLW0603

    # The replay itself and not the objects of the school: those can also come from another program on the network.
    replays = sen.api.open('SELECT * FROM local.replay WHERE name = "replay"')

    if not replays.waitUntilNotEmpty(LIMIT):
        print(f"no recording was opened within {LIMIT}")
        sen.api.requestKernelStop(1)
    elif replays[0].archiveInfo["objectCount"] == 0:
        print("the recording holds no objects")
        sen.api.requestKernelStop(1)
    elif not sen.api.waitUntil(lambda: replays[0].status == IS_PAUSED, LIMIT):
        print(f"the recording was not played to its end within {LIMIT}")
        sen.api.requestKernelStop(1)
    else:
        sen.api.requestKernelStop()


def stop():
    """Sen stop: lets go of the replay."""
    global replays  # noqa: PLW0603

    replays = None
