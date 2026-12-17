# === run_with_peer.py =================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Runs an example's check beside a `sen run` peer: starts the peer, runs the check, stops the peer.

A reader of a two-process example starts the peer in a terminal of their own; the test does it here, so the
example itself carries no process handling. The peer is cli_run, the program `sen run` starts, in a session or a
process group of its own. It is asked to stop with SIGTERM on POSIX and Ctrl+Break on Windows, so a recorder closes
its recording. On Windows `sen` ends at the event without waiting for cli_run, so `sen` is not started here.

    run_with_peer.py --cli-run <cli_run> --peer <configuration> [--before <seconds>] -- <check command...>

With --before, the peer runs first, for that many seconds, and is stopped before the check starts: a recording made
for the check to read. Both then run in a fresh directory, which is removed afterwards.

The exit status is the check's, or 1 when the peer had ended before it was asked to.
"""

import argparse
import os
import signal
import subprocess
import sys
import tempfile
import time

# How long the peer is given to stop once asked, before it is killed outright.
GRACE_SECONDS = 10


def own_group():
    """The Popen arguments that keep a stop sent to the process from reaching this one."""
    if os.name == "nt":
        return {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP}
    return {"start_new_session": True}


def ask_to_stop(process):
    """The stop a service manager sends: SIGTERM, or Ctrl+Break to the process's own group on Windows."""
    process.send_signal(signal.CTRL_BREAK_EVENT if os.name == "nt" else signal.SIGTERM)


def start(cli_run, configuration, directory=None):
    """Starts cli_run on the configuration, in a group of its own."""
    return subprocess.Popen([cli_run, configuration], cwd=directory, **own_group())  # noqa: S603


def stop(peer):
    """Stops the peer, killed if it ignores the request; True when it had ended before it was asked to."""
    ended_early = peer.poll() is not None
    if not ended_early:
        ask_to_stop(peer)
    try:
        peer.wait(timeout=GRACE_SECONDS)
    except subprocess.TimeoutExpired:
        peer.kill()
        peer.wait()
        print("run_with_peer.py: the peer ignored the request to stop and was killed", flush=True)
    if ended_early:
        print(f"run_with_peer.py: the peer ended before it was asked to, with {peer.returncode}", flush=True)
    return ended_early


def before(cli_run, configuration, seconds, check):
    """Runs the peer for the seconds given and stops it, then runs the check, both in a fresh directory."""
    with tempfile.TemporaryDirectory() as directory:
        peer = start(cli_run, configuration, directory)
        time.sleep(seconds)
        if stop(peer):
            return 1
        return subprocess.run(check, cwd=directory, check=False).returncode  # noqa: S603


def main():
    """Starts the peer, runs the check, stops the peer, and answers the check's status."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli-run", required=True)
    parser.add_argument("--peer", required=True)
    parser.add_argument("--before", type=float)
    parser.add_argument("check", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    check = args.check[1:] if args.check[:1] == ["--"] else args.check

    if args.before is not None:
        return before(args.cli_run, args.peer, args.before, check)

    peer = start(args.cli_run, args.peer)
    try:
        status = subprocess.run(check, check=False).returncode  # noqa: S603
    finally:
        ended_early = stop(peer)
    if ended_early:
        return status or 1
    return status


if __name__ == "__main__":
    sys.exit(main())
