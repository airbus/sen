# === run_raises.py ====================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Module to test that an exception raised by run() fails cleanly without crashing on unload."""


def run():
    """Raises, to trigger the early error return after the module is imported."""
    raise RuntimeError("raised from run() on purpose")
