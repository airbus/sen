# === output_buffer.py =================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Checks that Python leaves the buffer of the output alone, because other threads of the program are writing to it."""

import ctypes

import sen


def run():
    """Asks the C library for the size of the buffer, which is a single byte once it has been taken away."""
    libc = ctypes.CDLL(None)
    libc.__fbufsize.argtypes = [ctypes.c_void_p]
    libc.__fbufsize.restype = ctypes.c_size_t
    size = libc.__fbufsize(ctypes.c_void_p.in_dll(libc, "stdout"))
    assert size != 1, "starting Python took away the buffer of the output"


def update():
    """Ends the test."""
    sen.api.requestKernelStop()
