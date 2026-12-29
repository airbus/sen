# === equal_objects.py =================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a script finds an object that it kept again with another Python object for the same Sen object."""

from datetime import timedelta

import sen

TIMEOUT = timedelta(seconds=10)


def run():
    """Compares what two queries give for the same two objects, also after one of them has left."""
    kept: list = []
    others: list = []
    queries = [sen.api.open("SELECT * FROM my.test") for _ in range(2)]
    queries[0].onAdded(kept.append)
    queries[1].onAdded(others.append)

    bus = sen.api.getBus("my.test")
    first, second = (sen.api.make("py_open_query.OpenQueryObject", name) for name in ["first", "second"])
    bus.add(first)
    bus.add(second)
    for query in queries:
        assert query.waitUntilSizeIs(2, TIMEOUT), "the objects were not seen"

    assert kept == others, "the objects of the two callbacks are not equal"
    assert kept == list(queries[0]), "the objects of the callback are not those of the query"
    assert kept[0] != kept[1], "two objects are equal"
    assert not any(kept[0] == other for other in ["first", 1, None]), "an object is equal to something else"

    names = {obj: obj.name for obj in kept}
    assert [names.get(obj) for obj in others] == ["first", "second"], "the keys of the dictionary were not found"

    bus.remove(first)
    for query in queries:
        assert query.waitUntilSizeIs(1, TIMEOUT), "the object did not leave"
    assert kept == others, "the object that left is not equal any more"
    kept.remove(others[0])
    assert kept == list(queries[0]), "the list did not lose the object that left"
    sen.api.requestKernelStop()
