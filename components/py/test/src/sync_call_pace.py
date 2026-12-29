# === sync_call_pace.py ================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module to test that a synchronous call through the py component does not wait for a whole cycle."""

import time
from datetime import timedelta

import sen


def run():
    """Sen run: calls a method of an object synchronously, at the default rate of 1 Hz."""
    sen.api.syncCalls = True
    test_object = sen.api.make("py_test_package.TestObject", "test_object", staticProp=0)
    test_bus = sen.api.getBus("my.test")
    test_bus.add(test_object)
    test_query = sen.api.open("SELECT * FROM my.test")
    assert test_query.waitUntilNotEmpty(timedelta(seconds=5)), "the object was not seen within 5 s"

    start = time.monotonic()
    result = test_query[0].divide(6.0, 2.0)
    elapsed = time.monotonic() - start

    assert result == 3.0, f"divide(6.0, 2.0) returned {result}"
    # A cycle at 1 Hz is a whole second; a call needs only a few pauses of a millisecond.
    assert elapsed < 0.1, f"a synchronous call took {elapsed:.3f} s at 1 Hz"


def update():
    """Sen update: ends the test."""
    sen.api.requestKernelStop()
