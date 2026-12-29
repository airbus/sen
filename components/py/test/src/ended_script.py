# === ended_script.py ==================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that Sen lets go of the functions of a script: at once when it is done with them, the others at the end.

A function keeps the variables of its script, so a single one that is kept for ever keeps all the objects in them.
"""

import os
from datetime import timedelta

import sen

names_in_use: set = set()
objects: list = []


class Variable:
    """Tells when it ends, also after the script has ended."""

    def __init__(self, name):
        """Starts to be in use."""
        self._name = name
        self._names_in_use = names_in_use
        self._names_in_use.add(name)

    def __del__(self, write=os.write):
        """Tells what is still in use."""
        self._names_in_use.remove(self._name)
        rest = ", ".join(sorted(self._names_in_use)) or "nothing"
        write(1, f"{self._name} has ended, still in use: {rest}\n".encode())


def function_for(name):
    """Makes a function that keeps a variable of its own."""
    variable = Variable(name)
    return lambda *_args: variable


def run():
    """Gives a function to Sen in every way that there is."""
    bus = sen.api.getBus("my.test")
    bus.add(sen.api.make("py_test_package.TestObject", "test_object", staticProp=0))
    query = sen.api.open("SELECT * FROM my.test")
    assert query.waitUntilNotEmpty(timedelta(seconds=10)), "the object was not seen"
    objects.extend([bus, query, query[0]])

    kept = {"script", "added", "removed", "property", "event"}
    query.onAdded(function_for("replaced"))
    query.onAdded(function_for("added"))
    query.onRemoved(function_for("removed"))
    query[0].onRateChanged(function_for("property"))
    query[0].onDivisionByZero(function_for("event"))
    query[0].divide(6.0, 2.0, function_for("answered call"))

    dropped_query = sen.api.open("SELECT * FROM my.test")
    dropped_query.onAdded(function_for("dropped query"))
    del dropped_query

    if not sen.api.waitUntil(lambda: names_in_use == kept, timeout=timedelta(seconds=10)):
        print(f"Wrong functions are kept, in use: {sorted(names_in_use)}", flush=True)
    sen.api.requestKernelStop()


def stop():
    """Makes a call whose answer comes too late."""
    objects[-1].divide(6.0, 2.0, function_for("open call"))


of_the_script = Variable("script")
