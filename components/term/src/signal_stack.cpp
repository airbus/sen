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
// sigaction, SA_ONSTACK, SIGBUS and nanosleep are POSIX; <csignal> and <ctime> omit them.
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#  include <signal.h>
#  include <sys/types.h>
#  include <termios.h>
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#  include <time.h>
#  include <unistd.h>
#endif

namespace sen::components::term
{

#if defined(_WIN32)

// No-op on Windows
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

static_assert(std::atomic_bool::is_always_lock_free, "signal handler requires lock-free atomic_bool");
static_assert(std::atomic<int>::is_always_lock_free, "signal handler requires lock-free atomic<int>");

using SigSet = sigset_t;  // NOLINT(misc-include-cleaner)

// Disable bracketed paste and mouse tracking modes.
constexpr std::string_view inputModesOffSequence =
  "\x1b[?2004l"
  "\x1b[?1006l\x1b[?1015l\x1b[?1003l\x1b[?1000l";

// Disable input modes, exit alt screen, show cursor and reset SGR.
constexpr std::string_view emergencyResetSequence =
  "\x1b[?2004l"
  "\x1b[?1006l\x1b[?1015l\x1b[?1003l\x1b[?1000l"
  "\x1b[?1049l\x1b[?7h\x1b[?25h\x1b[0m";

struct GuardedSignal
{
  int number = 0;
  std::atomic_bool active {false};
  struct sigaction saved {};
};

// Fatal and session signals (SIGINT/SIGTERM stay with SignalStopper).
std::array<GuardedSignal, 8> guardedSignals {
  {{SIGSEGV}, {SIGBUS}, {SIGILL}, {SIGFPE}, {SIGABRT}, {SIGHUP}, {SIGQUIT}, {SIGPIPE}}};

std::atomic<int> ttyFd {-1};
std::atomic<int> activeEmergencyCalls {0};
std::atomic_bool stateCaptured {false};
std::atomic_bool guardInstalled {false};
std::atomic_bool emergencyRestored {false};
std::atomic_bool hasSavedTermios {false};
termios savedTermios {};
std::atomic<std::terminate_handler> savedTerminate {nullptr};

// Track in-flight emergency writes before closing ttyFd.
class ScopedEmergencyUse
{
public:
  ScopedEmergencyUse() noexcept { activeEmergencyCalls.fetch_add(1, std::memory_order_seq_cst); }
  ~ScopedEmergencyUse() noexcept { activeEmergencyCalls.fetch_sub(1, std::memory_order_seq_cst); }

  ScopedEmergencyUse(const ScopedEmergencyUse&) = delete;
  ScopedEmergencyUse& operator=(const ScopedEmergencyUse&) = delete;
  ScopedEmergencyUse(ScopedEmergencyUse&&) = delete;
  ScopedEmergencyUse& operator=(ScopedEmergencyUse&&) = delete;
};

bool waitForEmergencyCallsToDrain() noexcept
{
  if (activeEmergencyCalls.load(std::memory_order_seq_cst) == 0)
  {
    return true;
  }

  // Wait up to 200ms for in-flight writes
  constexpr int maxAttempts = 2000;
  constexpr int pollIntervalNs = 100000;
  for (int attempt = 0; attempt < maxAttempts; ++attempt)
  {
    if (activeEmergencyCalls.load(std::memory_order_seq_cst) == 0)
    {
      return true;
    }
    struct timespec delay {};  // NOLINT(misc-include-cleaner)
    delay.tv_sec = 0;
    delay.tv_nsec = pollIntervalNs;
    std::ignore = ::nanosleep(&delay, nullptr);
  }
  return activeEmergencyCalls.load(std::memory_order_seq_cst) == 0;
}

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

// Block SIGTTOU while accessing the tty.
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
  if (emergencyRestored.exchange(true, std::memory_order_acq_rel))
  {
    return;
  }

  const int fd = ttyFd.load(std::memory_order_seq_cst);
  const bool restoreTermios = hasSavedTermios.load(std::memory_order_seq_cst);

  const int savedErrno = errno;
  {
    const ScopedSigttouBlock sigttouBlocked;
    if (fd >= 0)
    {
      std::ignore = writeSequence(fd, emergencyResetSequence);
    }
    if (restoreTermios)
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
    if (entry.number == sig && entry.active.load(std::memory_order_acquire))
    {
      return &entry;
    }
  }
  return nullptr;
}

// NOLINTNEXTLINE(misc-include-cleaner)
void onGuardedSignal(int sig, siginfo_t* info, void* ucontext) noexcept
{
  bool hasPrevious = false;
  struct sigaction previous {};
  {
    const ScopedEmergencyUse emergencyUse;
    restoreTerminalEmergency();
    if (const auto* entry = findGuardedSignal(sig); entry != nullptr)
    {
      previous = entry->saved;
      hasPrevious = true;
    }
  }

  if (hasPrevious)
  {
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
  std::terminate_handler previous = nullptr;
  {
    const ScopedEmergencyUse emergencyUse;
    restoreTerminalEmergency();
    previous = savedTerminate.load(std::memory_order_acquire);
  }

  if (previous != nullptr)
  {
    previous();
  }
  std::abort();
}

}  // namespace

void captureTerminalState()
{
  if (guardInstalled.load(std::memory_order_acquire) || ttyFd.load(std::memory_order_acquire) >= 0)
  {
    uninstallTerminalGuard();
  }

  emergencyRestored.store(false, std::memory_order_release);
  stateCaptured.store(false, std::memory_order_release);
  hasSavedTermios.store(false, std::memory_order_release);
  for (auto& entry: guardedSignals)
  {
    entry.active.store(false, std::memory_order_release);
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
  ttyFd.store(dupFd, std::memory_order_seq_cst);

  if (::tcgetattr(STDIN_FILENO, &savedTermios) == 0)
  {
    hasSavedTermios.store(true, std::memory_order_seq_cst);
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
      entry.active.store(true, std::memory_order_release);
    }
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

  for (const auto& entry: guardedSignals)
  {
    if (entry.active.load(std::memory_order_acquire))
    {
      installGuardedAction(entry);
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

  for (auto& entry: guardedSignals)
  {
    if (!entry.active.load(std::memory_order_acquire))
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
      entry.active.store(false, std::memory_order_release);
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
  const ScopedEmergencyUse emergencyUse;
  const int fd = ttyFd.load(std::memory_order_seq_cst);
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
  const ScopedEmergencyUse emergencyUse;
  if (!hasSavedTermios.load(std::memory_order_seq_cst))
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

  if (guardInstalled.exchange(false, std::memory_order_seq_cst))
  {
    if (std::get_terminate() == &onTerminate)
    {
      std::set_terminate(savedTerminate.load(std::memory_order_acquire));
    }

    for (const auto& entry: guardedSignals)
    {
      if (!entry.active.load(std::memory_order_acquire))
      {
        continue;
      }

      // Keep SIG_IGN if set while the guard was active.
      struct sigaction current {};
      if (::sigaction(entry.number, nullptr, &current) == 0 && isIgnoredAction(current))
      {
        continue;
      }

      std::ignore = ::sigaction(entry.number, &entry.saved, nullptr);
    }
  }

  for (auto& entry: guardedSignals)
  {
    entry.active.store(false, std::memory_order_seq_cst);
  }

  const bool restoreTermios = hasSavedTermios.exchange(false, std::memory_order_seq_cst);
  stateCaptured.store(false, std::memory_order_seq_cst);
  const int fdToClose = ttyFd.exchange(-1, std::memory_order_seq_cst);

  const bool drained = waitForEmergencyCallsToDrain();

  if (restoreTermios)
  {
    const ScopedSigttouBlock sigttouBlocked;
    std::ignore = ::tcflush(STDIN_FILENO, TCIFLUSH);
    std::ignore = ::tcsetattr(STDIN_FILENO, TCSANOW, &savedTermios);
  }

  if (drained && fdToClose >= 0)
  {
    ::close(fdToClose);
  }

  if (drained)
  {
    emergencyRestored.store(false, std::memory_order_seq_cst);
  }

  errno = savedErrno;
}

#endif

}  // namespace sen::components::term
