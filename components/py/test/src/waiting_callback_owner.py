# === waiting_callback_owner.py ========================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""The other program of waiting_callback.py: owns three objects, and keeps only the one told to divide by zero."""

import sen

names = ["first", "second", "third"]
objects: dict = {}

bus = None


def keep_only(kept):
    """Removes the objects with another name."""
    for name in names:
        if name != kept:
            bus.remove(objects[name])


def run():
    """Publishes the objects."""
    global bus  # noqa: PLW0603

    bus = sen.api.getBus("my.test")
    for name in names:
        objects[name] = sen.api.make("py_test_package.TestObject", name, staticProp=0)
        objects[name].onDivisionByZero(lambda _args, kept=name: keep_only(kept))
        bus.add(objects[name])
