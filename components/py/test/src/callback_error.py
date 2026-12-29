# === callback_error.py ================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that the program goes on after an error in a function that an object calls, and calls each function once."""

import sen

LAST_CYCLE = 20

called: list = []

bus = test_object = None
cycle = 0


def failing(name):
    """Makes a function that notes its name and fails."""

    def function(*_args):
        called.append(name)
        raise ValueError(f"the function for the {name} fails")

    return function


def run():
    """Publishes an object, and makes it call the three functions."""
    global bus, test_object  # noqa: PLW0603

    bus = sen.api.getBus("my.test")
    test_object = sen.api.make("py_test_package.TestObject", "test_object", staticProp=0)
    bus.add(test_object)

    test_object.onDynamicPropChanged(failing("change"))
    test_object.onDivisionByZero(failing("event"))
    test_object.dynamicProp = 1.0
    test_object.divide(1.0, 0.0)
    test_object.divide(6.0, 2.0, failing("answer"))


def update():
    """Compares which functions were called, after some cycles."""
    global cycle  # noqa: PLW0603

    cycle += 1
    if cycle == LAST_CYCLE:
        passed = sorted(called) == ["answer", "change", "event"]
        if not passed:
            print(f"Expected one call for the answer, the change and the event, but got {called}", flush=True)
        sen.api.requestKernelStop(0 if passed else 1)


def stop():
    """Lets go of the object."""
    global bus, test_object  # noqa: PLW0603

    bus = test_object = None
