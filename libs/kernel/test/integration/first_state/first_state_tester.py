# === first_state_tester.py ============================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Runs a program that writes and one that reads, and checks the values that the reader sees in the end."""

import pathlib
import re
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent.parent))

import runner  # noqa: E402

BUDGET_SECONDS = 12


def run_programs(configs, log):
    """Starts a program for each configuration, waits for the reader's line, ends them all and gives the values."""
    programs = []
    seen = None
    with log.open("w", encoding="utf-8") as output:
        try:
            for config in configs:
                programs.append(subprocess.Popen(["./sen", "run", config], stdout=output, stderr=output))  # noqa: S603
            deadline = time.monotonic() + BUDGET_SECONDS
            while seen is None and time.monotonic() < deadline:
                time.sleep(0.1)
                text = log.read_text(encoding="utf-8", errors="replace")
                seen = re.search(r"READER confirmed \d+ then (\d+), changes \d+; best effort", text)
        finally:
            runner.stop(programs)
    return seen


def main():
    """Checks that the reader has the early value; it speaks once the later one has come, so the two programs talk."""
    with tempfile.TemporaryDirectory() as folder:
        log = pathlib.Path(folder) / "log.txt"
        seen = run_programs(sys.argv[1:], log)
        print(log.read_text(encoding="utf-8", errors="replace"))

    if seen is None:
        print("The reader has said nothing.")
        return 1
    return 0 if seen.group(1) == "7" else 1


if __name__ == "__main__":
    sys.exit(main())
