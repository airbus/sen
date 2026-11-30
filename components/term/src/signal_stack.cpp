// === signal_stack.cpp ================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "signal_stack.h"

// std
#include <atomic>
#include <cstdlib>
#include <exception>
#include <string_view>
#include <tuple>

#if defined(_WIN32)
#  include <io.h>

#  include <cstdio>
#else
// std
#  include <array>
#  include <cerrno>
#  include <cstddef>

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

namespace
{

// Bracketed paste, focus reporting, and the mouse modes FTXUI enables.
constexpr std::string_view inputModesOffSequence =
  "\x1b[?2004l"
  "\x1b[?1004l"
  "\x1b[?1003l\x1b[?1002l\x1b[?1000l"
  "\x1b[?1006l\x1b[?1015l";

// Same as above, plus leave alternate screen, show cursor, and reset SGR.
constexpr std::string_view emergencyResetSequence =
  "\x1b[?2004l"
  "\x1b[?1004l"
  "\x1b[?1003l\x1b[?1002l\x1b[?1000l"
  "\x1b[?1006l\x1b[?1015l"
  "\x1b[?1049l"
  "\x1b[?25h"
  "\x1b[0m";

std::atomic<int> guardedTtyFd {-1};
std::atomic<bool> guardInstalled {false};
std::atomic<bool> emergencyRestored {false};
std::atomic<std::terminate_handler> savedTerminate {nullptr};

}  // namespace

#if defined(_WIN32)

namespace
{

bool writeSequence(int fd, std::string_view sequence) noexcept
{
  if (fd < 0)
  {
    return false;
  }
  std::ignore = ::_write(fd, sequence.data(), static_cast<unsigned int>(sequence.size()));
  return true;
}

void restoreTerminalEmergency() noexcept
{
  if (emergencyRestored.exchange(true, std::memory_order_acq_rel))
  {
    return;
  }
  std::ignore = writeSequence(guardedTtyFd.load(std::memory_order_acquire), emergencyResetSequence);
}

[[noreturn]] void onTerminate() noexcept
{
  restoreTerminalEmergency();
  if (const auto previous = savedTerminate.load(std::memory_order_acquire); previous != nullptr)
  {
    previous();
  }
  std::abort();
}

}  // namespace

int restoreAltStackOnFatalHandlers() { return 0; }

void captureTerminalState()
{
  emergencyRestored.store(false, std::memory_order_release);
  if (::_isatty(::_fileno(stdin)) == 0 || ::_isatty(::_fileno(stdout)) == 0)
  {
    return;
  }

  if (const int oldFd = guardedTtyFd.exchange(::_dup(::_fileno(stdout)), std::memory_order_acq_rel); oldFd >= 0)
  {
    ::_close(oldFd);
  }
  savedTerminate.store(std::get_terminate(), std::memory_order_release);
}

void installTerminalGuard()
{
  if (guardedTtyFd.load(std::memory_order_acquire) < 0)
  {
    return;
  }
  std::set_terminate(&onTerminate);
  guardInstalled.store(true, std::memory_order_release);
}

void reassertTerminalGuard() {}

bool disableTerminalInputModes() noexcept
{
  return writeSequence(guardedTtyFd.load(std::memory_order_acquire), inputModesOffSequence);
}

void flushTerminalInput() noexcept {}

void uninstallTerminalGuard() noexcept
{
  if (guardInstalled.exchange(false, std::memory_order_acq_rel))
  {
    if (std::get_terminate() == &onTerminate)
    {
      std::set_terminate(savedTerminate.load(std::memory_order_acquire));
    }
  }
  if (const int fd = guardedTtyFd.exchange(-1, std::memory_order_acq_rel); fd >= 0)
  {
    ::_close(fd);
  }
  emergencyRestored.store(false, std::memory_order_release);
}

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

// glibc declares sigset_t in a private <bits/...> header, so alias it once here.
using SigSet = sigset_t;  // NOLINT(misc-include-cleaner)

struct GuardedSignalSlot
{
  int signalNumber = 0;
  bool guarded = false;
  struct sigaction savedAction {};
};

// Fatal faults plus termination signals FTXUI leaves unhandled. SIGINT and SIGTERM are left alone so
// SignalStopper and FTXUI keep their orderly shutdown paths.
std::array<GuardedSignalSlot, 12> signalSlots {{
  {SIGSEGV, false, {}},
  {SIGBUS, false, {}},
  {SIGILL, false, {}},
  {SIGFPE, false, {}},
  {SIGABRT, false, {}},
  {SIGHUP, false, {}},
  {SIGQUIT, false, {}},
  {SIGPIPE, false, {}},
  {SIGSYS, false, {}},
  {SIGTRAP, false, {}},
  {SIGXCPU, false, {}},
  {SIGXFSZ, false, {}},
}};

std::atomic<bool> hasSavedTermios {false};
std::atomic<bool> stateCaptured {false};
termios savedTermios {};

bool writeSequenceAsyncSafe(int fd, std::string_view sequence) noexcept
{
  if (fd < 0)
  {
    return false;
  }

  while (!sequence.empty())
  {
    const ssize_t chunk = ::write(fd, sequence.data(), sequence.size());
    if (chunk < 0)
    {
      if (errno == EINTR)
      {
        continue;
      }
      return false;
    }
    if (chunk == 0)
    {
      return false;
    }
    sequence.remove_prefix(static_cast<std::size_t>(chunk));
  }
  return true;
}

// Block SIGTTOU while touching the tty so a backgrounded process is not stopped by job control.
class ScopedBlockSigttou
{
public:
  ScopedBlockSigttou() noexcept
  {
    SigSet block {};
    ::sigemptyset(&block);
    ::sigaddset(&block, SIGTTOU);
    blocked_ = (::pthread_sigmask(SIG_BLOCK, &block, &previous_) == 0);
  }

  ~ScopedBlockSigttou() noexcept
  {
    if (blocked_)
    {
      std::ignore = ::pthread_sigmask(SIG_SETMASK, &previous_, nullptr);
    }
  }

  ScopedBlockSigttou(const ScopedBlockSigttou&) = delete;
  ScopedBlockSigttou& operator=(const ScopedBlockSigttou&) = delete;
  ScopedBlockSigttou(ScopedBlockSigttou&&) = delete;
  ScopedBlockSigttou& operator=(ScopedBlockSigttou&&) = delete;

private:
  SigSet previous_ {};
  bool blocked_ = false;
};

void restoreTerminalEmergency() noexcept
{
  if (emergencyRestored.exchange(true, std::memory_order_acq_rel))
  {
    return;
  }

  const int savedErrno = errno;
  {
    const ScopedBlockSigttou blockSigttou;
    std::ignore = writeSequenceAsyncSafe(guardedTtyFd.load(std::memory_order_acquire), emergencyResetSequence);
    if (hasSavedTermios.load(std::memory_order_acquire))
    {
      std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
      std::ignore = ::tcsetattr(STDIN_FILENO, TCSANOW, &savedTermios);
    }
  }
  errno = savedErrno;
}

// NOLINTNEXTLINE(misc-include-cleaner)
void onGuardedSignal(int sig, siginfo_t* info, void* ucontext) noexcept
{
  restoreTerminalEmergency();

  for (const auto& slot: signalSlots)
  {
    if (slot.signalNumber != sig || !slot.guarded)
    {
      continue;
    }

    const struct sigaction& previous = slot.savedAction;
    std::ignore = ::sigaction(sig, &previous, nullptr);

    const auto prevFlags = static_cast<unsigned int>(previous.sa_flags);
    constexpr auto sigInfoFlag = static_cast<unsigned int>(SA_SIGINFO);
    if ((prevFlags & sigInfoFlag) != 0U && previous.sa_sigaction != nullptr)
    {
      previous.sa_sigaction(sig, info, ucontext);
      return;
    }

    if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN && previous.sa_handler != nullptr)
    {
      previous.sa_handler(sig);
      return;
    }

    break;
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

void installSlot(const GuardedSignalSlot& slot) noexcept
{
  struct sigaction action {};
  action.sa_sigaction = &onGuardedSignal;
  action.sa_mask = slot.savedAction.sa_mask;
  constexpr auto flags = static_cast<unsigned int>(SA_SIGINFO) | static_cast<unsigned int>(SA_ONSTACK);
  action.sa_flags = static_cast<int>(flags);
  std::ignore = ::sigaction(slot.signalNumber, &action, nullptr);
}

[[noreturn]] void onTerminate() noexcept
{
  restoreTerminalEmergency();
  if (const auto previous = savedTerminate.load(std::memory_order_acquire); previous != nullptr)
  {
    previous();
  }
  std::abort();
}

}  // namespace

void captureTerminalState()
{
  emergencyRestored.store(false, std::memory_order_release);
  stateCaptured.store(false, std::memory_order_release);
  hasSavedTermios.store(false, std::memory_order_release);
  for (auto& slot: signalSlots)
  {
    slot.guarded = false;
  }

  if (::isatty(STDIN_FILENO) == 0 || ::isatty(STDOUT_FILENO) == 0)
  {
    return;
  }

  if (::tcgetattr(STDIN_FILENO, &savedTermios) == 0)
  {
    hasSavedTermios.store(true, std::memory_order_release);
  }

  const int dupFd = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 0);  // NOLINT(hicpp-vararg)
  if (const int oldFd = guardedTtyFd.exchange(dupFd, std::memory_order_acq_rel); oldFd >= 0)
  {
    ::close(oldFd);
  }

  for (auto& slot: signalSlots)
  {
    struct sigaction current {};
    if (::sigaction(slot.signalNumber, nullptr, &current) != 0)
    {
      continue;
    }
    slot.savedAction = current;

    // Leave signals ignored by the environment (e.g. nohup's SIGHUP) untouched.
    const auto curFlags = static_cast<unsigned int>(current.sa_flags);
    constexpr auto sigInfoFlag = static_cast<unsigned int>(SA_SIGINFO);
    if ((curFlags & sigInfoFlag) == 0U && current.sa_handler == SIG_IGN)
    {
      continue;
    }
    slot.guarded = true;
  }

  savedTerminate.store(std::get_terminate(), std::memory_order_release);
  stateCaptured.store(true, std::memory_order_release);
}

void installTerminalGuard()
{
  if (!stateCaptured.load(std::memory_order_acquire))
  {
    return;
  }

  for (const auto& slot: signalSlots)
  {
    if (slot.guarded)
    {
      installSlot(slot);
    }
  }

  std::set_terminate(&onTerminate);
  guardInstalled.store(true, std::memory_order_release);
}

void reassertTerminalGuard()
{
  if (!guardInstalled.load(std::memory_order_acquire))
  {
    return;
  }

  for (auto& slot: signalSlots)
  {
    if (!slot.guarded)
    {
      continue;
    }

    struct sigaction current {};
    if (::sigaction(slot.signalNumber, nullptr, &current) != 0)
    {
      continue;
    }

    const auto curFlags = static_cast<unsigned int>(current.sa_flags);
    constexpr auto sigInfoFlag = static_cast<unsigned int>(SA_SIGINFO);
    if ((curFlags & sigInfoFlag) == 0U && current.sa_handler == SIG_IGN)
    {
      slot.guarded = false;
      continue;
    }

    constexpr auto required = static_cast<unsigned int>(SA_SIGINFO) | static_cast<unsigned int>(SA_ONSTACK);
    if ((curFlags & required) != required || current.sa_sigaction != &onGuardedSignal)
    {
      installSlot(slot);
    }
  }
}

bool disableTerminalInputModes() noexcept
{
  const int fd = guardedTtyFd.load(std::memory_order_acquire);
  if (fd < 0)
  {
    return false;
  }

  const int savedErrno = errno;
  bool ok = false;
  {
    const ScopedBlockSigttou blockSigttou;
    ok = writeSequenceAsyncSafe(fd, inputModesOffSequence);
  }
  errno = savedErrno;
  return ok;
}

void flushTerminalInput() noexcept
{
  if (!hasSavedTermios.load(std::memory_order_acquire))
  {
    return;
  }

  const int savedErrno = errno;
  {
    const ScopedBlockSigttou blockSigttou;
    std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
  }
  errno = savedErrno;
}

void uninstallTerminalGuard() noexcept
{
  const int savedErrno = errno;

  if (hasSavedTermios.load(std::memory_order_acquire))
  {
    const ScopedBlockSigttou blockSigttou;
    std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
    std::ignore = ::tcsetattr(STDIN_FILENO, TCSANOW, &savedTermios);
  }

  if (guardInstalled.exchange(false, std::memory_order_acq_rel))
  {
    if (std::get_terminate() == &onTerminate)
    {
      std::set_terminate(savedTerminate.load(std::memory_order_acquire));
    }

    for (const auto& slot: signalSlots)
    {
      if (slot.guarded)
      {
        std::ignore = ::sigaction(slot.signalNumber, &slot.savedAction, nullptr);
      }
    }
  }

  for (auto& slot: signalSlots)
  {
    slot.guarded = false;
  }
  hasSavedTermios.store(false, std::memory_order_release);
  stateCaptured.store(false, std::memory_order_release);

  if (const int fd = guardedTtyFd.exchange(-1, std::memory_order_acq_rel); fd >= 0)
  {
    ::close(fd);
  }

  emergencyRestored.store(false, std::memory_order_release);
  errno = savedErrno;
}

#endif

}  // namespace sen::components::term
