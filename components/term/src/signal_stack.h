// === signal_stack.h ==================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifndef SEN_COMPONENTS_TERM_SRC_SIGNAL_STACK_H
#define SEN_COMPONENTS_TERM_SRC_SIGNAL_STACK_H

namespace sen::components::term
{

/// Put `SA_ONSTACK` back on the fatal signal handlers, keeping whatever handler is installed.
///
/// FTXUI installs its own handlers for the fatal signals when the terminal goes up, with a plain `sigaction`
/// and no `SA_ONSTACK`. Its handler is well behaved, restoring the terminal and re-raising into the handler
/// it displaced so that a crash still reaches the crash reporter, but the missing flag quietly undoes the
/// alternate signal stack the kernel gives every thread it starts. That stack is what lets a stack overflow
/// be reported: without it the handler runs on the exhausted stack and faults again, and the process dies
/// with no dump.
///
/// Call this after the terminal is installed. It changes only the flag, so FTXUI's handler and its
/// uninstall still work. Returns the number of handlers it changed. A no-op on Windows, which has no
/// alternate signal stack.
int restoreAltStackOnFatalHandlers();

/// Save the original termios, tty descriptor and signal/terminate handlers before FTXUI or
/// `OutputCapture` touch standard streams.
void captureTerminalState();

/// Install async-signal-safe handlers (with `SA_ONSTACK`) and a terminate hook that reset the saved
/// tty before chaining to the previous handlers. Call right after FTXUI's `Loop` is created.
void installTerminalGuard();

/// Re-install the signal guard if FTXUI's `SIGTSTP` resume replaced the handlers.
void reassertTerminalGuard();

/// Turn off mouse reporting, focus events and bracketed paste on the saved tty.
[[nodiscard]] bool disableTerminalInputModes() noexcept;

/// Drop unread bytes (e.g. in-flight mouse reports) queued on standard input.
void flushTerminalInput() noexcept;

/// Restore displaced handlers and saved termios, flush stdin, and close the saved tty descriptor.
void uninstallTerminalGuard() noexcept;

}  // namespace sen::components::term

#endif  // SEN_COMPONENTS_TERM_SRC_SIGNAL_STACK_H
