# === interacting_with_objects.py ======================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
# --8<-- [start:script]
"""Example module that demonstrates how to interact with objects."""

from dataclasses import dataclass
from typing import Any

import sen


@dataclass
class _State:
    """Holds the tracked object list and cycle count across updates."""

    objects: Any = None
    cycles: int = 0


state = _State()


def run():
    """Sen run: to setup the initial component state."""
    state.objects = sen.api.open('SELECT * FROM local.kernel WHERE name = "api"')


def update():
    """Sen update: triggers test execution."""
    print("Python: update")

    # if the object is present, do something with it
    if state.objects is None or len(state.objects) == 0:
        return

    api_obj = state.objects[0]
    if state.cycles == 0:
        print("Python: interacting with the kernel api object")
        print(f"Python: build info: {api_obj.buildInfo}")
        api_obj.getTypes(lambda types: print(f"Python: registered types ({len(types)}): {types}"))
        api_obj.getConfig(lambda cfg: print(f"Python: kernel runMode: {cfg['runMode']}"))

    state.cycles += 1
    if state.cycles >= 5:
        print("Python: asking the process to shut down")
        api_obj.shutdown()  # trigger the process shutdown


# --8<-- [end:script]
