# === run_service.py ===================================================================================================
#                                               Sen Infrastructure
#                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
#                                    See the LICENSE.txt file for more information.
#                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
# ======================================================================================================================
"""Runs an example that is a web service: starts it, asks it over HTTP, then stops it as a service manager does.

A reader runs the service and stops it with Ctrl+C; the test does it here, so the example itself carries no test
code. The service listens on a free port of this machine, given in ASPNETCORE_URLS. Once a GET of the path answers
with the text asked for, the service is asked to stop: SIGTERM on POSIX, Ctrl+Break on Windows, both of which the
.NET host takes as a stop.

    run_service.py [--cli-run <cli_run> --peer <configuration>] --get <path> --until <text> --expected <expected.txt>
                   -- <command...>

With --peer, cli_run runs the configuration beside the service, started first and stopped last, as
run_with_peer.py runs it. The exit status is 0 when the answer came, the service then stopped by itself with 0, its
output holds every line of expected.txt in order, and the peer was still running at the end; 1 otherwise, with the
reason.
"""

import argparse
import os
import socket
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request

import run_with_peer

# How long the service has to answer, and how long it has to stop once asked.
ANSWER_SECONDS = 60
STOP_SECONDS = 30


def free_port():
    """A port nothing listens on now, which the service then takes."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def wait_for_answer(service, url, text):
    """The first answer that holds the text; None after ANSWER_SECONDS, or once the service has ended."""
    deadline = time.monotonic() + ANSWER_SECONDS
    while time.monotonic() < deadline and service.poll() is None:
        try:
            with urllib.request.urlopen(url, timeout=5) as response:  # noqa: S310
                body = response.read().decode("utf-8")
            if text in body:
                return body
        except (urllib.error.URLError, ConnectionError, TimeoutError):
            pass
        time.sleep(0.5)
    return None


def in_order(lines, output):
    """The first line of lines not found in output after the one before it, or None when all are."""
    rest = output
    for line in lines:
        at = rest.find(line)
        if at < 0:
            return line
        rest = rest[at + len(line) :]
    return None


def serve(args, command):
    """Starts the service, waits for its answer, stops it and checks what it did: None, or why it failed."""
    port = free_port()
    env = dict(os.environ, ASPNETCORE_URLS=f"http://127.0.0.1:{port}")
    service = subprocess.Popen(  # noqa: S603
        command,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        **run_with_peer.own_group(),
    )
    output = []
    reader = threading.Thread(target=lambda: output.extend(service.stdout), daemon=True)
    reader.start()

    body = wait_for_answer(service, f"http://127.0.0.1:{port}{args.get}", args.until)
    failure = None
    if body is None and service.poll() is not None:
        failure = f"the service ended with {service.returncode} before GET {args.get} answered"
    elif body is None:
        failure = f"GET {args.get} never answered with {args.until!r} within {ANSWER_SECONDS} s"
    else:
        print(f"run_service.py: GET {args.get} answered {body}", flush=True)

    run_with_peer.ask_to_stop(service)
    try:
        service.wait(timeout=STOP_SECONDS)
    except subprocess.TimeoutExpired:
        service.kill()
        service.wait()
        failure = failure or f"the service ignored the request to stop for {STOP_SECONDS} s and was killed"
    reader.join(timeout=5)

    text = "".join(output)
    print(text, end="", flush=True)
    if failure is None and service.returncode != 0:
        failure = f"the service ended with {service.returncode}"
    if failure is None:
        with open(args.expected, encoding="utf-8") as expected:
            missing = in_order([line.rstrip("\n") for line in expected if line.strip()], text)
        if missing is not None:
            failure = f"the service did not print, in the order of {args.expected}: {missing}"
    return failure


def main():
    """Starts the peer if there is one, then the service; checks the service, and stops the peer."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli-run")
    parser.add_argument("--peer")
    parser.add_argument("--get", required=True)
    parser.add_argument("--until", required=True)
    parser.add_argument("--expected", required=True)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if (args.cli_run is None) != (args.peer is None):
        parser.error("--cli-run and --peer go together")
    command = args.command[1:] if args.command[:1] == ["--"] else args.command

    peer = run_with_peer.start(args.cli_run, args.peer) if args.peer is not None else None
    failure = None
    try:
        failure = serve(args, command)
    finally:
        if peer is not None and run_with_peer.stop(peer):
            failure = failure or "the peer had ended before the service was done"
    if failure is not None:
        print(f"run_service.py: {failure}", flush=True)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
