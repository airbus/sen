# === lost_class_owner.py ==============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""The other program of lost_class.py: owns an object, and removes it when it is told to divide by zero."""

import sen

bus = test_object = None


def run():
    """Publishes the object."""
    global bus, test_object  # noqa: PLW0603

    bus = sen.api.getBus("my.test")
    test_object = sen.api.make("py_test_package.TestObject", "test_object", staticProp=0)
    test_object.onDivisionByZero(lambda _args: bus.remove(test_object))
    bus.add(test_object)
