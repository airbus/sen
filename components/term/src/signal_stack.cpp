// === signal_stack.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "signal_stack.h"

#if !defined(_WIN32)
// std
#  include <array>
#  include <atomic>
#  include <cerrno>
#  include <cstddef>
#  include <cstdlib>
#  include <exception>
#  include <string_view>
#  include <tuple>

// other posix
#  include <fcntl.h>
// sigaction, SA_ONSTACK and SIGBUS are POSIX; <csignal> has neither the call nor the flag.
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#  include <signal.h>
#  include <sys/types.h>
#  include <termios.h>
#  include <unistd.h>
#endif

namespace sen::components::term
{

#if defined(_WIN32)

// Windows has no alternate signal stack, OutputCapture leaves stdout on the real console there, and
// FTXUI's own exit hooks restore the console mode.
int restoreAltStackOnFatalHandlers() { return 0; }
void captureTerminalState() {}
void installTerminalGuard() {}
void reassertTerminalGuard() {}
bool disableTerminalInputModes() noexcept { return false; }
void flushTerminalInput() noexcept {}
void uninstallTerminalGuard() noexcept {}

#else

int restoreAltStackOnFatalHandlers()
{
  // The signals whose handler can run on an exhausted stack. SIGABRT and SIGFPE are here because the
  // same handler serves them and the flag costs nothing; SIGSEGV and SIGBUS are the ones that matter.
  static constexpr std::array<int, 5> fatalSignals {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

  int changed = 0;
  for (const int signalNumber: fatalSignals)
  {
    struct sigaction current {};
    if (::sigaction(signalNumber, nullptr, &current) != 0)
    {
      continue;
    }
    // Through unsigned: sa_flags is a signed int on every platform Sen builds for, and a bitwise
    // operation on a signed operand is undefined once the sign bit is in play.
    const auto flags = static_cast<unsigned int>(current.sa_flags);
    constexpr auto onStack = static_cast<unsigned int>(SA_ONSTACK);
    if ((flags & onStack) != 0U)
    {
      continue;
    }

    // Only the flag changes: the handler stays whoever installed it, so FTXUI's terminal restore and
    // its own uninstall are untouched.
    current.sa_flags = static_cast<int>(flags | onStack);
    if (::sigaction(signalNumber, &current, nullptr) == 0)
    {
      ++changed;
    }
  }
  return changed;
}

namespace
{

// glibc declares sigset_t in a private <bits/...> header, so include-cleaner does not connect it to
// <signal.h> above.
using SigSet = sigset_t;  // NOLINT(misc-include-cleaner)

// The input modes term and FTXUI 7.0.3 (ftxui/component/app.cpp) turn on: bracketed paste (2004) and the
// four mouse modes — VT200 clicks (1000), any-event motion (1003), urxvt (1015) and SGR encoding (1006).
constexpr std::string_view inputModesOffSequence =
  "\x1b[?2004l"
  "\x1b[?1006l\x1b[?1015l\x1b[?1003l\x1b[?1000l";

// Input modes off, plus the display modes FTXUI changes on entry: leave the alternate screen (1049),
// restore line wrap (7) and the cursor (25), and clear SGR attributes.
constexpr std::string_view emergencyResetSequence =
  "\x1b[?2004l"
  "\x1b[?1006l\x1b[?1015l\x1b[?1003l\x1b[?1000l"
  "\x1b[?1049l\x1b[?7h\x1b[?25h\x1b[0m";

struct GuardedSignal
{
  int number = 0;
  bool active = false;
  struct sigaction saved {};
};

// Fatal faults plus the session and pipe signals FTXUI leaves unhandled. SIGINT and SIGTERM stay out so
// SignalStopper and FTXUI keep their orderly shutdown paths.
std::array<GuardedSignal, 8> guardedSignals {{
  {SIGSEGV, false, {}},
  {SIGBUS, false, {}},
  {SIGILL, false, {}},
  {SIGFPE, false, {}},
  {SIGABRT, false, {}},
  {SIGHUP, false, {}},
  {SIGQUIT, false, {}},
  {SIGPIPE, false, {}},
}};

std::atomic<int> ttyFd {-1};
std::atomic_bool stateCaptured {false};
std::atomic_bool guardInstalled {false};
std::atomic_bool emergencyRestored {false};
std::atomic_bool hasSavedTermios {false};
termios savedTermios {};
std::atomic<std::terminate_handler> savedTerminate {nullptr};

bool isIgnoredAction(const struct sigaction& action) noexcept
{
  const auto flags = static_cast<unsigned int>(action.sa_flags);
  constexpr auto sigInfo = static_cast<unsigned int>(SA_SIGINFO);
  return (flags & sigInfo) == 0U && action.sa_handler == SIG_IGN;
}

bool writeSequence(int fd, std::string_view sequence) noexcept
{
  if (fd < 0)
  {
    return false;
  }

  while (!sequence.empty())
  {
    const ssize_t written = ::write(fd, sequence.data(), sequence.size());
    if (written < 0)
    {
      if (errno == EINTR)
      {
        continue;
      }
      return false;
    }
    if (written == 0)
    {
      return false;
    }
    sequence.remove_prefix(static_cast<std::size_t>(written));
  }
  return true;
}

// Block SIGTTOU while touching the tty so a backgrounded process is not stopped by job control.
class ScopedSigttouBlock
{
public:
  ScopedSigttouBlock() noexcept
  {
    SigSet block {};
    ::sigemptyset(&block);
    ::sigaddset(&block, SIGTTOU);
    blocked_ = (::pthread_sigmask(SIG_BLOCK, &block, &previous_) == 0);
  }

  ~ScopedSigttouBlock() noexcept
  {
    if (blocked_)
    {
      std::ignore = ::pthread_sigmask(SIG_SETMASK, &previous_, nullptr);
    }
  }

  ScopedSigttouBlock(const ScopedSigttouBlock&) = delete;
  ScopedSigttouBlock& operator=(const ScopedSigttouBlock&) = delete;
  ScopedSigttouBlock(ScopedSigttouBlock&&) = delete;
  ScopedSigttouBlock& operator=(ScopedSigttouBlock&&) = delete;

private:
  SigSet previous_ {};
  bool blocked_ = false;
};

void restoreTerminalEmergency() noexcept
{
  if (emergencyRestored.exchange(true))
  {
    return;
  }

  const int savedErrno = errno;
  {
    const ScopedSigttouBlock sigttouBlocked;
    std::ignore = writeSequence(ttyFd.load(), emergencyResetSequence);
    if (hasSavedTermios.load())
    {
      std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
      std::ignore = ::tcsetattr(STDIN_FILENO, TCSANOW, &savedTermios);
    }
  }
  errno = savedErrno;
}

const GuardedSignal* findGuardedSignal(int sig) noexcept
{
  for (const auto& entry: guardedSignals)
  {
    if (entry.number == sig && entry.active)
    {
      return &entry;
    }
  }
  return nullptr;
}

// NOLINTNEXTLINE(misc-include-cleaner)
void onGuardedSignal(int sig, siginfo_t* info, void* ucontext) noexcept
{
  restoreTerminalEmergency();

  if (const auto* entry = findGuardedSignal(sig); entry != nullptr)
  {
    const struct sigaction& previous = entry->saved;
    std::ignore = ::sigaction(sig, &previous, nullptr);

    const auto prevFlags = static_cast<unsigned int>(previous.sa_flags);
    constexpr auto sigInfo = static_cast<unsigned int>(SA_SIGINFO);
    if ((prevFlags & sigInfo) != 0U && previous.sa_sigaction != nullptr)
    {
      previous.sa_sigaction(sig, info, ucontext);
      return;
    }

    if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN && previous.sa_handler != nullptr)
    {
      previous.sa_handler(sig);
      return;
    }
  }

  struct sigaction dfl {};
  dfl.sa_handler = SIG_DFL;
  ::sigemptyset(&dfl.sa_mask);
  std::ignore = ::sigaction(sig, &dfl, nullptr);

  SigSet unblock {};
  ::sigemptyset(&unblock);
  ::sigaddset(&unblock, sig);
  std::ignore = ::pthread_sigmask(SIG_UNBLOCK, &unblock, nullptr);
  std::ignore = ::raise(sig);
}

void installGuardedAction(const GuardedSignal& entry) noexcept
{
  struct sigaction action {};
  action.sa_sigaction = &onGuardedSignal;
  action.sa_mask = entry.saved.sa_mask;
  const auto kept = static_cast<unsigned int>(entry.saved.sa_flags) &
                    (static_cast<unsigned int>(SA_RESTART) | static_cast<unsigned int>(SA_NODEFER));
  constexpr auto required = static_cast<unsigned int>(SA_SIGINFO) | static_cast<unsigned int>(SA_ONSTACK);
  action.sa_flags = static_cast<int>(kept | required);
  std::ignore = ::sigaction(entry.number, &action, nullptr);
}

[[noreturn]] void onTerminate() noexcept
{
  restoreTerminalEmergency();
  if (const auto previous = savedTerminate.load(); previous != nullptr)
  {
    previous();
  }
  std::abort();
}

}  // namespace

void captureTerminalState()
{
  emergencyRestored = false;
  stateCaptured = false;
  hasSavedTermios = false;
  for (auto& entry: guardedSignals)
  {
    entry.active = false;
  }

  if (::isatty(STDIN_FILENO) == 0 || ::isatty(STDOUT_FILENO) == 0)
  {
    return;
  }

  const int dupFd = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 0);  // NOLINT(hicpp-vararg)
  if (dupFd < 0)
  {
    return;
  }
  if (const int oldFd = ttyFd.exchange(dupFd); oldFd >= 0)
  {
    ::close(oldFd);
  }

  if (::tcgetattr(STDIN_FILENO, &savedTermios) == 0)
  {
    hasSavedTermios = true;
  }

  for (auto& entry: guardedSignals)
  {
    struct sigaction current {};
    if (::sigaction(entry.number, nullptr, &current) != 0)
    {
      continue;
    }
    entry.saved = current;
    if (!isIgnoredAction(current))
    {
      entry.active = true;
    }
  }

  savedTerminate = std::get_terminate();
  stateCaptured = true;
}

void installTerminalGuard()
{
  if (!stateCaptured.load())
  {
    return;
  }

  for (const auto& entry: guardedSignals)
  {
    if (entry.active)
    {
      installGuardedAction(entry);
    }
  }

  std::set_terminate(&onTerminate);
  guardInstalled = true;
}

void reassertTerminalGuard()
{
  if (!guardInstalled.load())
  {
    return;
  }

  for (auto& entry: guardedSignals)
  {
    if (!entry.active)
    {
      continue;
    }

    struct sigaction current {};
    if (::sigaction(entry.number, nullptr, &current) != 0)
    {
      continue;
    }

    if (isIgnoredAction(current))
    {
      entry.active = false;
      continue;
    }

    const auto flags = static_cast<unsigned int>(current.sa_flags);
    constexpr auto required = static_cast<unsigned int>(SA_SIGINFO) | static_cast<unsigned int>(SA_ONSTACK);
    if ((flags & required) != required || current.sa_sigaction != &onGuardedSignal)
    {
      installGuardedAction(entry);
    }
  }
}

bool disableTerminalInputModes() noexcept
{
  const int fd = ttyFd.load();
  if (fd < 0)
  {
    return false;
  }

  const int savedErrno = errno;
  bool ok = false;
  {
    const ScopedSigttouBlock sigttouBlocked;
    ok = writeSequence(fd, inputModesOffSequence);
  }
  errno = savedErrno;
  return ok;
}

void flushTerminalInput() noexcept
{
  if (!hasSavedTermios.load())
  {
    return;
  }

  const int savedErrno = errno;
  {
    const ScopedSigttouBlock sigttouBlocked;
    std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
  }
  errno = savedErrno;
}

void uninstallTerminalGuard() noexcept
{
  const int savedErrno = errno;

  if (hasSavedTermios.load())
  {
    const ScopedSigttouBlock sigttouBlocked;
    std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
    std::ignore = ::tcsetattr(STDIN_FILENO, TCSANOW, &savedTermios);
  }

  if (guardInstalled.exchange(false))
  {
    if (std::get_terminate() == &onTerminate)
    {
      std::set_terminate(savedTerminate.load());
    }

    for (const auto& entry: guardedSignals)
    {
      if (entry.active)
      {
        std::ignore = ::sigaction(entry.number, &entry.saved, nullptr);
      }
    }
  }

  for (auto& entry: guardedSignals)
  {
    entry.active = false;
  }
  hasSavedTermios = false;
  stateCaptured = false;

  if (const int fd = ttyFd.exchange(-1); fd >= 0)
  {
    ::close(fd);
  }

  emergencyRestored = false;
  errno = savedErrno;
}

#endif

}  // namespace sen::components::term
