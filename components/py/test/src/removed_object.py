# === removed_object.py ================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that a query tells a script which object was removed."""

import sen

# not in the order in which they are published
to_remove = ["first", "third", "second"]
objects: dict = {}
told: list = []

bus = query = None

cycle = 0


def on_removed(obj):
    """Keeps the name of the object that the callback is given."""
    told.append(obj.name)


def run():
    """Publishes the objects and opens a query that finds them."""
    global bus, query  # noqa: PLW0603

    bus = sen.api.getBus("my.test")
    query = sen.api.open("SELECT * FROM my.test")
    query.onRemoved(on_removed)

    for name in ["first", "second", "third"]:
        objects[name] = sen.api.make("py_open_query.OpenQueryObject", name)
        bus.add(objects[name])


def update():
    """Removes one object after the other, each when the one before has left the query."""
    global cycle  # noqa: PLW0603

    removed = len(objects) - len(query)
    if cycle == 0 and len(query) < len(objects):
        return

    if removed == len(to_remove):
        if told != to_remove:
            print(f"Removed {to_remove}, but the callback was given {told}")
        sen.api.requestKernelStop(0 if told == to_remove else 1)
    elif cycle == removed:
        bus.remove(objects[to_remove[cycle]])
        cycle += 1


def stop():
    """Lets go of the objects."""
    global bus, query  # noqa: PLW0603

    objects.clear()
    bus = query = None
