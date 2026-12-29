# === late_answer.py ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module to test that an answer that arrives after a synchronous call timed out does not reach a later call."""

from datetime import timedelta

import sen


def run():
    """Sen run: lets one synchronous call time out, and gets its answer during the next one."""
    sen.api.syncCalls = True
    test_object = sen.api.make("py_test_package.TestObject", "test_object", staticProp=0)
    test_bus = sen.api.getBus("my.test")
    test_bus.add(test_object)
    test_query = sen.api.open("SELECT * FROM my.test")
    assert test_query.waitUntilNotEmpty(timedelta(seconds=5)), "the object was not seen within 5 s"

    sen.api.defaultTimeout = timedelta(milliseconds=200)
    timed_out = False
    try:
        test_query[0].answerLate(1)
    except AttributeError as error:
        timed_out = "time out" in str(error)
    assert timed_out, "the first call did not time out"

    sen.api.defaultTimeout = timedelta(seconds=5)
    result = test_query[0].answerLate(2)
    assert result == 2, f"the second call returned {result}"


def update():
    """Sen update: ends the test."""
    sen.api.requestKernelStop()
