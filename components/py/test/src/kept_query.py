# === kept_query.py ====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that an object taken out of a query gets its new values when the script no longer holds the query itself."""

from datetime import timedelta

import sen

TIMEOUT = timedelta(seconds=10)


def open_query(on_added=None):
    """Opens a query that holds the object of the other component."""
    query = sen.api.open("SELECT * FROM my.test")
    if on_added:
        query.onAdded(on_added)
    assert query.waitUntilNotEmpty(TIMEOUT), "the object was not seen"
    return query


def by_index():
    """Takes the object by its position."""
    return [open_query()[0]]


def by_loop():
    """Takes the object out of a loop over the query."""
    return list(open_query())


def by_index_after_callback():
    """Takes the object by its position while the script holds the one that the callback was given.

    This has to be the first query: a later one holds the object from the start, and calls no function for it.
    """
    objects = []
    query = open_query(objects.append)
    assert objects, "the function was not called"
    objects.append(query[0])
    return objects


def run():
    """Takes the object in every way, and waits for a value that it is given after that."""
    failed = []
    for value, take in enumerate([by_index_after_callback, by_index, by_loop], start=1):
        objects = take()
        objects[-1].dynamicProp = float(value)
        if not sen.api.waitUntil(lambda kept=objects[-1], new=value: kept.dynamicProp == new, timeout=TIMEOUT):
            failed.append(take.__name__)

    if failed:
        print(f"The object did not get its new value when it was taken {failed}", flush=True)
    sen.api.requestKernelStop(1 if failed else 0)
