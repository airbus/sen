# === dropped_query.py =================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks what a script can do to a query inside the functions that the query calls.

It can let go of the query, open another one, and give it another function. A query that the script lets go of says at
once that the objects it told of have left, and nothing more after that.
"""

from datetime import timedelta

import sen

names = ["first", "second", "third"]

# what the script is told, with objects that come and leave together in any order
expected = ["added", "removed", "dropped", "replaced", "added", "added", "removed", "removed", "removed", "dropped"]
told: list = []
told_names: list = []
objects: list = []

bus = other_bus = query = None
are_removed = is_published = False

# a wait looks before it waits, so this short one says what the query holds already
NO_TIME = timedelta(microseconds=1)


def on_added(obj):
    """Keeps the name of an object that came."""
    told.append("added")
    told_names.append(obj.name)


def on_removed(obj):
    """Keeps the name of an object that left."""
    told.append("removed")
    told_names.append(obj.name)


def drop_when_added(obj):
    """Lets go of the query at the first of three objects that came together, and opens one on the other bus."""
    global query  # noqa: PLW0603

    on_added(obj)
    if not query.waitUntilSizeIs(3, NO_TIME):
        told.append("the objects came one by one")
    query = None
    told.append("dropped")

    query = sen.api.open("SELECT * FROM my.other")
    query.onAdded(replace_when_added)
    query.onRemoved(drop_when_removed)


def replace_when_added(obj):
    """Gives the query another function for the objects that follow."""
    told.append("replaced")
    told_names.append(obj.name)
    query.onAdded(on_added)


def drop_when_removed(obj):
    """Lets go of the query at the first of three objects that left together."""
    global query  # noqa: PLW0603

    on_removed(obj)
    if query is not None:
        if not query.waitUntilEmpty(NO_TIME):
            told.append("the objects left one by one")
        query = None
        told.append("dropped")


def publish(target):
    """Publishes three objects together."""
    objects.clear()
    for name in names:
        objects.append(sen.api.make("py_open_query.OpenQueryObject", name))
        target.add(objects[-1])


def run():
    """Opens a query and publishes the objects that it finds."""
    global bus, other_bus, query  # noqa: PLW0603

    bus = sen.api.getBus("my.test")
    other_bus = sen.api.getBus("my.other")

    query = sen.api.open("SELECT * FROM my.test")
    query.onAdded(drop_when_added)
    query.onRemoved(on_removed)
    publish(bus)


def update():
    """Gives the second query its objects, removes them again, and compares what the script was told."""
    global are_removed, is_published  # noqa: PLW0603

    if told != expected[: len(told)]:
        print(f"Expected {expected}, but the script was told {told}", flush=True)
        sen.api.requestKernelStop(1)
    elif len(told) == len(expected):
        of_first, of_second = told_names[:2], [sorted(told_names[2:5]), sorted(told_names[5:])]
        passed = of_first[0] == of_first[1] and of_second == [names, names]
        if not passed:
            print(f"Expected one object and then {names} twice, but the script was told of {told_names}", flush=True)
        sen.api.requestKernelStop(0 if passed else 1)
    elif len(told) == 3 and not is_published:
        is_published = True
        publish(other_bus)
    elif len(told) == 6 and not are_removed:
        are_removed = True
        for obj in objects:
            other_bus.remove(obj)


def stop():
    """Lets go of the objects."""
    global bus, other_bus, query  # noqa: PLW0603

    objects.clear()
    bus = other_bus = query = None
