# === kept_function.py =================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a script can use a function of an object after the object has left its query."""

from datetime import timedelta

import sen


def run():
    """Keeps three functions of the only object of a query, and calls them when the object has left the query."""
    bus = sen.api.getBus("my.test")
    test_object = sen.api.make("py_test_package.TestObject", "the_kept_object", staticProp=0)
    bus.add(test_object)
    query = sen.api.open("SELECT * FROM my.test WHERE dynamicProp < 1.0")
    assert query.waitUntilNotEmpty(timedelta(seconds=10)), "the object was not seen within 10 s"

    divide = query[0].divide
    kept = {
        query[0].onRateChanged: (ValueError, "the_kept_object"),
        query[0].onDivisionByZero: (ValueError, "the_kept_object"),
        divide: (AttributeError, "py_test_package.TestObject"),
    }
    test_object.dynamicProp = 2.0
    assert sen.api.waitUntil(lambda: len(query) == 0, timeout=timedelta(seconds=10)), "the object did not leave"

    for function, (error_type, name) in kept.items():
        try:
            function()
        except error_type as error:
            assert name in str(error), f"the error names another object: {error}"
        else:
            raise AssertionError(f"the call without arguments was accepted, expected an error that names {name}")

    answers = []
    divide(6.0, 2.0, answers.append)
    assert sen.api.waitUntil(lambda: len(answers) == 1, timeout=timedelta(seconds=10)), "the kept method did not answer"
    assert answers == [3.0], f"expected the kept method to answer 3.0, but got {answers}"


def update():
    """Ends the test."""
    sen.api.requestKernelStop()
