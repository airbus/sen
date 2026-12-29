# === lost_class.py ====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a script hears how its calls ended when the object, its class and the program that owned them are gone.

This program does not import the class of the object, so it knows it from the other program only.
"""

import os
import subprocess
import tempfile
import time
from datetime import timedelta
from pathlib import Path

import sen

# Long enough for an answer to arrive, and for the kernel to forget a lost program. The first pause has to be.
PAUSE_SECONDS = 2

# both calls end with an error that names what was called
EXPECTED = ["calling the method divide on object", "could not set property dynamicProp"]

STDOUT = 1
terminal = os.dup(STDOUT)
printed = tempfile.TemporaryFile(mode="w+", encoding="utf-8", errors="replace")  # pylint: disable=consider-using-with

query = None
cycle = 0


def run():
    """Calls an object that has just left, and lets the other program end before the answers are read."""
    global query  # noqa: PLW0603

    query = sen.api.open("SELECT * FROM my.test")
    config = Path(__file__).parent.parent / "config" / "lost_class_owner.yaml"
    owner = subprocess.Popen(["./cli_run", str(config)])  # noqa: S603  # pylint: disable=consider-using-with
    try:
        assert query.waitUntilNotEmpty(timedelta(seconds=20)), "the object was not seen within 20 s"
        test_object = query[0]
        test_object.divide(1.0, 0.0)  # the owner removes the object at this
        assert query.waitUntilEmpty(timedelta(seconds=10)), "the object did not leave within 10 s"

        test_object.divide(6.0, 2.0, print)
        test_object.dynamicProp = 1.0
        del test_object
        time.sleep(PAUSE_SECONDS)
    finally:
        owner.kill()
        owner.wait()
    time.sleep(PAUSE_SECONDS)
    os.dup2(printed.fileno(), STDOUT)


def update():
    """Looks at what the program printed when the answers have been read, and ends the test."""
    global cycle  # noqa: PLW0603

    cycle += 1
    if cycle == 3:
        os.dup2(terminal, STDOUT)
        printed.seek(0)
        output = printed.read()
        missing = [text for text in EXPECTED if text not in output]
        print(f"{output}Not printed: {missing}", flush=True)
        sen.api.requestKernelStop(1 if missing else 0)
