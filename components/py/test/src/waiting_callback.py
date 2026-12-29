# === waiting_callback.py ==============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a query never tells of an object that left it while the function called for another object waited."""

import subprocess
from datetime import timedelta
from pathlib import Path

import sen

TIMEOUT = timedelta(seconds=20)
NO_TIME = timedelta(microseconds=-1)  # a wait looks before it waits, so this says what the query holds already
QUERIES = 10

added: list = []
removed: list = []

query = None
have_left = False


def on_added(obj):
    """At the first of three objects that came together, lets the owner remove the others, and waits for that."""
    global have_left  # noqa: PLW0603

    added.append(obj.name)
    if len(added) == 1 and query.waitUntilSizeIs(3, NO_TIME):
        obj.divide(1.0, 0.0)  # the owner removes the others at this
        have_left = query.waitUntilSizeIs(1, TIMEOUT)


def run():
    """Starts the program that owns the objects, and compares what the query holds with what the script was told of."""
    global query  # noqa: PLW0603

    all_objects = sen.api.open("SELECT * FROM my.test")
    config = Path(__file__).parent.parent / "config" / "waiting_callback_owner.yaml"
    owner = subprocess.Popen(["./cli_run", str(config)])  # noqa: S603  # pylint: disable=consider-using-with
    try:
        assert all_objects.waitUntilSizeIs(3, TIMEOUT), "the objects were not seen within 20 s"

        # They are all there, so a query is given them together, unless it looks while they are being handed over. Then
        # none was removed, and the next query tries again.
        for number in range(QUERIES):
            query = None
            added.clear()
            removed.clear()
            query = sen.api.open(f'SELECT * FROM my.test WHERE name != "{number}"')
            query.onAdded(on_added)
            query.onRemoved(lambda obj: removed.append(obj.name))
            query.waitUntilNotEmpty(TIMEOUT)
            if have_left:
                break
        held = [obj.name for obj in query]
        passed = have_left and len(added) == 1 and held == added and not removed
    finally:
        owner.kill()
        owner.wait()

    if not passed:
        print(f"Two left while the function waited: {have_left}. Told that {added} came, and that {removed} left.")
        print(f"The query holds {held}.", flush=True)
    sen.api.requestKernelStop(0 if passed else 1)
