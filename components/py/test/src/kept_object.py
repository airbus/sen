# === kept_object.py ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a script can keep the objects of a query while others leave it."""

import datetime

import sen

names = ["first", "second", "third"]
objects: dict = {}

bus = query = None


def run():
    """Publishes the objects and opens a query that finds them."""
    global bus, query  # noqa: PLW0603

    bus = sen.api.getBus("my.test")
    query = sen.api.open("SELECT * FROM my.test")

    for name in names:
        objects[name] = sen.api.make("py_open_query.OpenQueryObject", name)
        bus.add(objects[name])


def update():
    """Removes the first object of the query while the script goes through it."""
    if len(query) < len(names):
        return

    kept = [query[0], query[1], query[2]]
    expected = [obj.name for obj in kept]
    visited = []
    for obj in query:
        visited.append(obj.name)
        if len(visited) == 1:
            bus.remove(objects[obj.name])
            if not sen.api.waitUntil(lambda: len(query) == 2, timeout=datetime.timedelta(seconds=10)):
                print("The removed object did not leave the query")
                sen.api.requestKernelStop(1)
                return

    kept_names = [obj.name for obj in kept]
    if visited != expected or kept_names != expected:
        print(f"Expected {expected} twice, but went through {visited} and kept {kept_names}")
    sen.api.requestKernelStop(0 if visited == expected and kept_names == expected else 1)


def stop():
    """Lets go of the objects."""
    global bus, query  # noqa: PLW0603

    objects.clear()
    bus = query = None
