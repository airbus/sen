# === run_with_term.py =================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Runs the thermostat example and does in Sen's terminal what its page does, then stops both.

The example publishes a thermostat over ether and runs until it is asked to stop. This starts it, waits for the line
that says it is up, then starts a kernel with the configuration `sen term` uses and types the page's commands into its
terminal: it opens the bus, prints the thermostat, listens to its event, calls setTarget and waits for the event. It
drives the terminal through a pseudo terminal, with the harness of the term's own tests. Then it asks the program to
stop as Ctrl+C would, with SIGTERM, which Kernel.Run takes as a stop.

    run_with_term.py --cli-run <cli_run> --term-config <term.yaml> --harness <folder of term_runner.py>
                     -- <command...>

On Windows, which has no pseudo terminal, it only starts the program, waits for that line and asks it to stop with
Ctrl+Break. The exit status is 0 when every step happened and the program then ended by itself with 0; 1 otherwise,
with the step that failed and what the terminal showed.
"""

import argparse
import os
import subprocess
import sys
import threading
import time
import traceback

from run_service import in_order
from run_with_peer import ask_to_stop, own_group

# How long the program has to come up, the terminal to see the thermostat over ether, and the program to stop.
START_SECONDS = 60
DISCOVERY_SECONDS = 30
STOP_SECONDS = 30

# What the program prints once the thermostat is published, and once it reaches the target the call sets.
UP = "livingRoom is on examples.heating."
REACHED = "livingRoom reached 22"


class Failed(Exception):
    """A step that did not happen."""


def wait_for_line(program, output, text, seconds):
    """Waits until the program has printed the text; fails once it has ended or the time is up."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if text in "".join(output):
            return
        if program.poll() is not None:
            raise Failed(f"the program ended with {program.returncode} before it printed {text!r}")
        time.sleep(0.2)
    raise Failed(f"the program did not print {text!r} within {seconds} s")


def expect(term, needle, step, seconds=10.0):
    """Waits for the needle on the terminal's screen; fails with the screen when it does not come."""
    if not term.wait_for(needle, timeout=seconds):
        raise Failed(f"{step}: {needle!r} did not appear. Screen:\n{term.screen()}")


def drive_the_terminal(args):
    """The page's session: open the bus, print the thermostat, listen, call setTarget, see the event."""
    sys.path.insert(0, args.harness)
    from term_runner import TermTester  # noqa: PLC0415 - the harness folder is known only at run time

    term = TermTester(args.cli_run, args.term_config)
    try:
        term.start(timeout=20.0)
        if "sen:" not in term.screen():
            raise Failed(f"the terminal did not show its prompt. Screen:\n{term.screen()}")
        term.send_command("open examples.heating")
        expect(term, "examples.heating.livingRoom  [Thermostat, Remote]", "open examples.heating", DISCOVERY_SECONDS)
        term.send_command("cd examples.heating")
        term.send_command("livingRoom.print")
        expect(term, "temperature: 20", "livingRoom.print")
        expect(term, "target: 20", "livingRoom.print")
        term.send_command("listen livingRoom.targetReached")
        expect(term, "Listening to 'livingRoom.targetReached'.", "listen livingRoom.targetReached")
        # The term repaints its whole output on every frame, so each needle below is one that only the call's answer
        # or the event itself paints, never the commands typed before them.
        term.send_command("livingRoom.setTarget 22")
        expect(term, "✓ livingRoom.setTarget 22", "the answer to livingRoom.setTarget 22")
        term.read_output(timeout=1.0)  # the rest of the frame, so the row under the check mark is this frame's
        grid = term.grid()
        row = grid.row_of("✓ livingRoom.setTarget 22")
        answer = grid.line(row + 1).strip() if 0 < row < grid.rows else None
        if answer != "2":
            raise Failed(f"livingRoom.setTarget 22 answered {answer!r}, not '2'. Screen:\n{grid.numbered()}")
        expect(term, "examples.heating.livingRoom → targetReached", "the event", 15.0)
        expect(term, "temperature: 22", "the event's argument")
        last_frame = "\n".join(line.rstrip() for line in term.grid().lines() if line.strip())
        print(f"run_with_term.py: the terminal's last frame:\n{last_frame}", flush=True)
        term.send_command("exit")
        if not term.wait_for_exit():
            raise Failed("exit did not end the terminal")
    finally:
        term.stop()


def run(args, command):
    """Starts the program, drives the terminal, stops the program and checks it: None, or why it failed."""
    program = subprocess.Popen(  # noqa: S603
        command,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        **own_group(),
    )
    output = []
    reader = threading.Thread(target=lambda: output.extend(program.stdout), daemon=True)
    reader.start()

    failure = None
    try:
        wait_for_line(program, output, UP, START_SECONDS)
        if os.name != "nt":
            drive_the_terminal(args)
            wait_for_line(program, output, REACHED, 10)
    except Failed as reason:
        failure = str(reason)
    except Exception as error:  # noqa: BLE001 - whatever went wrong, the program below must still be stopped
        failure = f"{type(error).__name__}: {error}\n{traceback.format_exc()}"

    ask_to_stop(program)
    try:
        program.wait(timeout=STOP_SECONDS)
    except subprocess.TimeoutExpired:
        program.kill()
        program.wait()
        failure = failure or f"the program ignored the request to stop for {STOP_SECONDS} s and was killed"
    reader.join(timeout=5)

    text = "".join(output)
    print(text, end="", flush=True)
    if failure is None and program.returncode != 0:
        failure = f"the program ended with {program.returncode}"
    if failure is None and os.name != "nt" and in_order([UP, REACHED], text) is not None:
        failure = f"the program did not print {UP!r} and then {REACHED!r}"
    return failure


def main():
    """Runs the example and the terminal; the exit status says whether everything happened."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli-run", required=True)
    parser.add_argument("--term-config", required=True)
    parser.add_argument("--harness", required=True)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command

    failure = run(args, command)
    if failure is not None:
        print(f"run_with_term.py: {failure}", flush=True)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
