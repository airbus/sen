# === record_the_school.py =============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module that ends the recorder's example once it has recorded the school for a while."""

from datetime import timedelta

import sen

# Bounds a failure: the objects are normally there within a few cycles.
LIMIT = timedelta(seconds=10)

# RecorderState.recording. The value of an enumeration reaches Python as its number.
IS_RECORDING = 1

# How many cycles the recording goes on once the objects are there: about a second.
RECORDING_CYCLES = 30

recordings = None
classrooms = None
cycle = 0


def run():
    """Sen run: waits until the recording has begun and both classrooms are on their buses."""
    global recordings, classrooms  # noqa: PLW0603

    recordings = sen.api.open("SELECT * FROM local.recorder")
    classrooms = [sen.api.open(f"SELECT * FROM school.{name}") for name in ("primary", "secondary")]

    if not sen.api.waitUntil(lambda: len(recordings) > 0 and recordings[0].state == IS_RECORDING, LIMIT):
        print(f"no recording had begun within {LIMIT}")
        sen.api.requestKernelStop(1)
    elif not sen.api.waitUntil(lambda: all(len(objects) > 0 for objects in classrooms), LIMIT):
        print(f"the school was not there within {LIMIT}")
        sen.api.requestKernelStop(1)


def update():
    """Sen update: ends the run after a while."""
    global cycle  # noqa: PLW0603

    cycle += 1
    if cycle == RECORDING_CYCLES:
        sen.api.requestKernelStop()


def stop():
    """Sen stop: lets go of the objects."""
    global recordings, classrooms  # noqa: PLW0603

    recordings = None
    classrooms = None
