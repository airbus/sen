// === signal_stack_test.cpp ===========================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#include "signal_stack.h"

// google test
#include <gtest/gtest.h>

// std
#include <exception>

#if !defined(_WIN32)
// other posix
#  include <fcntl.h>
#  include <poll.h>
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#  include <signal.h>
// NOLINTNEXTLINE(hicpp-deprecated-headers,modernize-deprecated-headers)
#  include <stdlib.h>
#  include <sys/types.h>
#  include <termios.h>
#  include <unistd.h>

// std
#  include <array>
#  include <atomic>
#  include <cerrno>
#  include <chrono>
#  include <cstddef>
#  include <cstdio>
#  include <string>
#  include <string_view>
#  include <thread>
#  include <tuple>
#endif

namespace sen::components::term
{
namespace
{

#if !defined(_WIN32)

void noopHandler(int /*signalNumber*/) {}

std::atomic_bool relaxedPipeHandled {false};

void relaxedPipeHandler(int /*signalNumber*/) { relaxedPipeHandled.store(true, std::memory_order_relaxed); }

[[nodiscard]] bool waitReadable(int fd, int timeoutMs)
{
  pollfd pfd {};  // NOLINT(misc-include-cleaner)
  pfd.fd = fd;
  pfd.events = POLLIN;  // NOLINT(misc-include-cleaner)
  int rc = 0;
  do
  {
    rc = ::poll(&pfd, 1U, timeoutMs);  // NOLINT(misc-include-cleaner)
  } while (rc < 0 && errno == EINTR);
  return rc > 0 && (static_cast<unsigned int>(pfd.revents) & static_cast<unsigned int>(POLLIN)) != 0U;
}

/// Installs a handler the way FTXUI does, with SA_RESTART and no SA_ONSTACK, and puts back whatever was
/// there when the test ends, so one test cannot change how the rest of the binary handles a fault.
class FtxuiStyleHandler
{
public:
  explicit FtxuiStyleHandler(int signalNumber, void (*handler)(int) = noopHandler): signalNumber_(signalNumber)
  {
    struct sigaction replacement {};
    replacement.sa_handler = handler;
    replacement.sa_flags = SA_RESTART;
    sigemptyset(&replacement.sa_mask);
    EXPECT_EQ(::sigaction(signalNumber_, &replacement, &saved_), 0);
  }

  ~FtxuiStyleHandler() { EXPECT_EQ(::sigaction(signalNumber_, &saved_, nullptr), 0); }

  FtxuiStyleHandler(const FtxuiStyleHandler&) = delete;
  FtxuiStyleHandler& operator=(const FtxuiStyleHandler&) = delete;
  FtxuiStyleHandler(FtxuiStyleHandler&&) = delete;
  FtxuiStyleHandler& operator=(FtxuiStyleHandler&&) = delete;

  [[nodiscard]] static bool altStackFlagIsSet(int signalNumber)
  {
    struct sigaction current {};
    EXPECT_EQ(::sigaction(signalNumber, nullptr, &current), 0);
    return (static_cast<unsigned int>(current.sa_flags) & static_cast<unsigned int>(SA_ONSTACK)) != 0U;
  }

  [[nodiscard]] static bool sigInfoFlagIsSet(int signalNumber)
  {
    struct sigaction current {};
    EXPECT_EQ(::sigaction(signalNumber, nullptr, &current), 0);
    return (static_cast<unsigned int>(current.sa_flags) & static_cast<unsigned int>(SA_SIGINFO)) != 0U;
  }

  [[nodiscard]] static bool isIgnored(int signalNumber)
  {
    struct sigaction current {};
    EXPECT_EQ(::sigaction(signalNumber, nullptr, &current), 0);
    return (static_cast<unsigned int>(current.sa_flags) & static_cast<unsigned int>(SA_SIGINFO)) == 0U &&
           current.sa_handler == SIG_IGN;
  }

  [[nodiscard]] static void* handlerOf(int signalNumber)
  {
    struct sigaction current {};
    EXPECT_EQ(::sigaction(signalNumber, nullptr, &current), 0);
    return reinterpret_cast<void*>(current.sa_handler);  // NOLINT(*-reinterpret-cast) identity only
  }

private:
  int signalNumber_;
  struct sigaction saved_ {};
};

class ScopedIgnoreSignal
{
public:
  explicit ScopedIgnoreSignal(int signalNumber): signalNumber_(signalNumber)
  {
    struct sigaction ignore {};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    EXPECT_EQ(::sigaction(signalNumber_, &ignore, &saved_), 0);
  }

  ~ScopedIgnoreSignal() { EXPECT_EQ(::sigaction(signalNumber_, &saved_, nullptr), 0); }

  ScopedIgnoreSignal(const ScopedIgnoreSignal&) = delete;
  ScopedIgnoreSignal& operator=(const ScopedIgnoreSignal&) = delete;
  ScopedIgnoreSignal(ScopedIgnoreSignal&&) = delete;
  ScopedIgnoreSignal& operator=(ScopedIgnoreSignal&&) = delete;

private:
  int signalNumber_;
  struct sigaction saved_ {};
};

struct ScopedUninstallGuard
{
  ScopedUninstallGuard() = default;
  ~ScopedUninstallGuard() { uninstallTerminalGuard(); }

  ScopedUninstallGuard(const ScopedUninstallGuard&) = delete;
  ScopedUninstallGuard& operator=(const ScopedUninstallGuard&) = delete;
  ScopedUninstallGuard(ScopedUninstallGuard&&) = delete;
  ScopedUninstallGuard& operator=(ScopedUninstallGuard&&) = delete;
};

class ScopedPtyStreams
{
public:
  ScopedPtyStreams()
  {
    masterFd_ = ::posix_openpt(O_RDWR | O_NOCTTY);
    if (masterFd_ < 0 || ::grantpt(masterFd_) != 0 || ::unlockpt(masterFd_) != 0)
    {
      cleanup();
      return;
    }

#  if defined(__linux__)
    std::array<char, 128> slaveNameBuf {};
    if (::ptsname_r(masterFd_, slaveNameBuf.data(), slaveNameBuf.size()) != 0)
    {
      cleanup();
      return;
    }
    const char* slaveName = slaveNameBuf.data();
#  else
    const char* slaveName = ::ptsname(masterFd_);  // NOLINT(concurrency-mt-unsafe)
    if (slaveName == nullptr)
    {
      cleanup();
      return;
    }
#  endif

    slaveFd_ = ::open(slaveName, O_RDWR | O_NOCTTY | O_CLOEXEC);  // NOLINT(hicpp-vararg)
    if (slaveFd_ < 0)
    {
      cleanup();
      return;
    }

    termios cooked {};
    if (::tcgetattr(slaveFd_, &cooked) == 0)
    {
      cooked.c_lflag |= static_cast<tcflag_t>(ECHO | ICANON);
      std::ignore = ::tcsetattr(slaveFd_, TCSANOW, &cooked);
    }

    std::ignore = std::fflush(stdout);
    savedStdin_ = ::fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 0);    // NOLINT(hicpp-vararg)
    savedStdout_ = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 0);  // NOLINT(hicpp-vararg)
    if (savedStdin_ < 0 || savedStdout_ < 0)
    {
      cleanup();
      return;
    }

    if (::dup2(slaveFd_, STDIN_FILENO) < 0 || ::dup2(slaveFd_, STDOUT_FILENO) < 0)
    {
      cleanup();
      return;
    }

    ready_ = true;
  }

  ~ScopedPtyStreams() { cleanup(); }

  ScopedPtyStreams(const ScopedPtyStreams&) = delete;
  ScopedPtyStreams& operator=(const ScopedPtyStreams&) = delete;
  ScopedPtyStreams(ScopedPtyStreams&&) = delete;
  ScopedPtyStreams& operator=(ScopedPtyStreams&&) = delete;

  [[nodiscard]] bool isReady() const noexcept { return ready_; }
  [[nodiscard]] int masterFd() const noexcept { return masterFd_; }

  [[nodiscard]] bool enterRawMode() const
  {
    termios raw {};
    if (::tcgetattr(STDIN_FILENO, &raw) != 0)
    {
      return false;
    }
    raw.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON);
    return ::tcsetattr(STDIN_FILENO, TCSANOW, &raw) == 0;
  }

  [[nodiscard]] std::string readMasterAvailable() const
  {
    std::string out;
    std::array<char, 256> buf {};
    int timeoutMs = 200;
    while (waitReadable(masterFd_, timeoutMs))
    {
      const ssize_t n = ::read(masterFd_, buf.data(), buf.size());
      if (n <= 0)
      {
        break;
      }
      out.append(buf.data(), static_cast<std::size_t>(n));
      timeoutMs = 10;
    }
    return out;
  }

  void restoreStandardStreams()
  {
    if (savedStdin_ >= 0)
    {
      std::ignore = ::dup2(savedStdin_, STDIN_FILENO);
      ::close(savedStdin_);
      savedStdin_ = -1;
    }
    if (savedStdout_ >= 0)
    {
      std::ignore = ::dup2(savedStdout_, STDOUT_FILENO);
      ::close(savedStdout_);
      savedStdout_ = -1;
    }
  }

private:
  void cleanup()
  {
    restoreStandardStreams();
    if (slaveFd_ >= 0)
    {
      ::close(slaveFd_);
      slaveFd_ = -1;
    }
    if (masterFd_ >= 0)
    {
      ::close(masterFd_);
      masterFd_ = -1;
    }
    ready_ = false;
  }

  int masterFd_ = -1;
  int slaveFd_ = -1;
  int savedStdin_ = -1;
  int savedStdout_ = -1;
  bool ready_ = false;
};

class ScopedPipeStreams
{
public:
  ScopedPipeStreams()
  {
    std::ignore = std::fflush(stdout);
    savedStdin_ = ::fcntl(STDIN_FILENO, F_DUPFD_CLOEXEC, 0);    // NOLINT(hicpp-vararg)
    savedStdout_ = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 0);  // NOLINT(hicpp-vararg)
    if (::pipe(inPipe_.data()) != 0 || ::pipe(outPipe_.data()) != 0)
    {
      cleanup();
      return;
    }
    if (::dup2(inPipe_[0], STDIN_FILENO) < 0 || ::dup2(outPipe_[1], STDOUT_FILENO) < 0)
    {
      cleanup();
      return;
    }
    ready_ = true;
  }

  ~ScopedPipeStreams() { cleanup(); }

  ScopedPipeStreams(const ScopedPipeStreams&) = delete;
  ScopedPipeStreams& operator=(const ScopedPipeStreams&) = delete;
  ScopedPipeStreams(ScopedPipeStreams&&) = delete;
  ScopedPipeStreams& operator=(ScopedPipeStreams&&) = delete;

  [[nodiscard]] bool isReady() const noexcept { return ready_; }

private:
  void cleanup()
  {
    if (savedStdin_ >= 0)
    {
      std::ignore = ::dup2(savedStdin_, STDIN_FILENO);
      ::close(savedStdin_);
      savedStdin_ = -1;
    }
    if (savedStdout_ >= 0)
    {
      std::ignore = ::dup2(savedStdout_, STDOUT_FILENO);
      ::close(savedStdout_);
      savedStdout_ = -1;
    }
    for (int& fd: inPipe_)
    {
      if (fd >= 0)
      {
        ::close(fd);
        fd = -1;
      }
    }
    for (int& fd: outPipe_)
    {
      if (fd >= 0)
      {
        ::close(fd);
        fd = -1;
      }
    }
    ready_ = false;
  }

  int savedStdin_ = -1;
  int savedStdout_ = -1;
  std::array<int, 2> inPipe_ {-1, -1};
  std::array<int, 2> outPipe_ {-1, -1};
  bool ready_ = false;
};

/// @test
/// restoreAltStackOnFatalHandlers sets SA_ONSTACK on a fatal handler installed without it, and leaves
/// the handler function unchanged.
TEST(SignalStack, PutsTheAltStackFlagBackWithoutChangingTheHandler)
{
  // The control is the first assertion: a handler installed the way FTXUI installs its own really does
  // arrive without SA_ONSTACK, which is what silently disables stack-overflow reporting.
  FtxuiStyleHandler installed(SIGSEGV);
  ASSERT_FALSE(FtxuiStyleHandler::altStackFlagIsSet(SIGSEGV))
    << "the premise is wrong: this handler already had SA_ONSTACK, so the fix could not be measured";
  void* before = FtxuiStyleHandler::handlerOf(SIGSEGV);

  EXPECT_GT(restoreAltStackOnFatalHandlers(), 0) << "nothing was changed";

  EXPECT_TRUE(FtxuiStyleHandler::altStackFlagIsSet(SIGSEGV)) << "the flag was not put back";
  EXPECT_EQ(FtxuiStyleHandler::handlerOf(SIGSEGV), before)
    << "the handler itself changed; FTXUI's terminal restore and its uninstall depend on it";
}

/// @test
/// A second call succeeds and leaves SA_ONSTACK set.
TEST(SignalStack, IsIdempotent)
{
  // Called once per init(), and a component can be loaded more than once in a process.
  FtxuiStyleHandler installed(SIGSEGV);
  std::ignore = restoreAltStackOnFatalHandlers();
  const int secondPass = restoreAltStackOnFatalHandlers();
  EXPECT_TRUE(FtxuiStyleHandler::altStackFlagIsSet(SIGSEGV));
  EXPECT_GE(secondPass, 0) << "a second call must not fail";
}

/// @test
/// The terminal guard installs SA_ONSTACK|SA_SIGINFO handlers, keeps SIG_IGN intact, recovers from a displaced handler
/// on reassert, and puts handlers and cooked termios back on uninstall.
TEST(SignalStack, TerminalGuardInstallsReassertsAndRestores)
{
  FtxuiStyleHandler preFtxuiSegv(SIGSEGV);
  ScopedIgnoreSignal ignoredHup(SIGHUP);
  const std::terminate_handler initialTerminate = std::get_terminate();

  ScopedPtyStreams pty;
  ASSERT_TRUE(pty.isReady());

  ScopedUninstallGuard cleanup;

  void* const preCaptureSegv = FtxuiStyleHandler::handlerOf(SIGSEGV);
  captureTerminalState();
  const bool rawOk = pty.enterRawMode();
  installTerminalGuard();

  const bool installedAltStack = FtxuiStyleHandler::altStackFlagIsSet(SIGSEGV);
  const bool installedSigInfo = FtxuiStyleHandler::sigInfoFlagIsSet(SIGSEGV);
  void* const guardSegv = FtxuiStyleHandler::handlerOf(SIGSEGV);
  const bool hupStillIgnored = FtxuiStyleHandler::isIgnored(SIGHUP);
  const std::terminate_handler guardedTerminate = std::get_terminate();

  struct sigaction clobber {};
  clobber.sa_handler = noopHandler;
  clobber.sa_flags = SA_RESTART;
  sigemptyset(&clobber.sa_mask);
  const int clobberRc = ::sigaction(SIGSEGV, &clobber, nullptr);

  reassertTerminalGuard();
  const bool reassertedAltStack = FtxuiStyleHandler::altStackFlagIsSet(SIGSEGV);
  const bool reassertedSigInfo = FtxuiStyleHandler::sigInfoFlagIsSet(SIGSEGV);
  void* const reassertedSegv = FtxuiStyleHandler::handlerOf(SIGSEGV);

  uninstallTerminalGuard();

  termios restored {};
  const int tcgetattrRc = ::tcgetattr(STDIN_FILENO, &restored);
  void* const segvAfter = FtxuiStyleHandler::handlerOf(SIGSEGV);
  const std::terminate_handler terminateAfter = std::get_terminate();

  pty.restoreStandardStreams();

  EXPECT_TRUE(rawOk);
  EXPECT_EQ(clobberRc, 0);
  EXPECT_TRUE(installedAltStack);
  EXPECT_TRUE(installedSigInfo);
  EXPECT_NE(guardSegv, preCaptureSegv);
  EXPECT_TRUE(hupStillIgnored);
  EXPECT_NE(guardedTerminate, initialTerminate);

  EXPECT_TRUE(reassertedAltStack);
  EXPECT_TRUE(reassertedSigInfo);
  EXPECT_EQ(reassertedSegv, guardSegv);

  EXPECT_EQ(tcgetattrRc, 0);
  EXPECT_NE((restored.c_lflag & static_cast<tcflag_t>(ECHO)), 0U);
  EXPECT_NE((restored.c_lflag & static_cast<tcflag_t>(ICANON)), 0U);
  EXPECT_EQ(segvAfter, preCaptureSegv);
  EXPECT_EQ(terminateAfter, initialTerminate);
}

/// @test
/// Uninstalling the terminal guard preserves SIG_IGN when another component ignores a signal while active.
TEST(SignalStack, TerminalGuardDoesNotClobberLaterSigIgn)
{
  FtxuiStyleHandler installedPipe(SIGPIPE);

  ScopedPtyStreams pty;
  ASSERT_TRUE(pty.isReady());

  ScopedUninstallGuard cleanup;
  captureTerminalState();
  installTerminalGuard();

  struct sigaction ignore {};
  ignore.sa_handler = SIG_IGN;
  sigemptyset(&ignore.sa_mask);
  ASSERT_EQ(::sigaction(SIGPIPE, &ignore, nullptr), 0);

  uninstallTerminalGuard();
  const bool stillIgnored = FtxuiStyleHandler::isIgnored(SIGPIPE);
  pty.restoreStandardStreams();

  EXPECT_TRUE(stillIgnored);
}

/// @test
/// Reasserting and uninstalling the guard concurrently with a guarded signal delivery must not race on the saved tty
/// descriptor or active flags, and must still emit the emergency reset sequences.
TEST(SignalStack, TerminalGuardReassertDoesNotRaceWithSignalHandler)
{
  relaxedPipeHandled.store(false, std::memory_order_relaxed);
  FtxuiStyleHandler customPipe(SIGPIPE, relaxedPipeHandler);

  ScopedPtyStreams pty;
  ASSERT_TRUE(pty.isReady());

  ScopedUninstallGuard cleanup;
  captureTerminalState();
  const bool rawOk = pty.enterRawMode();
  installTerminalGuard();

  std::thread worker(
    []()
    {
      sigset_t unblock {};  // NOLINT(misc-include-cleaner)
      sigemptyset(&unblock);
      sigaddset(&unblock, SIGPIPE);
      std::ignore = ::pthread_sigmask(SIG_UNBLOCK, &unblock, nullptr);
      std::ignore = ::raise(SIGPIPE);
    });

  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!relaxedPipeHandled.load(std::memory_order_relaxed) && std::chrono::steady_clock::now() < deadline)
  {
    std::this_thread::yield();
  }

  struct sigaction ignore {};
  ignore.sa_handler = SIG_IGN;
  sigemptyset(&ignore.sa_mask);
  ASSERT_EQ(::sigaction(SIGPIPE, &ignore, nullptr), 0);

  reassertTerminalGuard();
  uninstallTerminalGuard();
  worker.join();

  const bool stillIgnored = FtxuiStyleHandler::isIgnored(SIGPIPE);
  const std::string emitted = pty.readMasterAvailable();
  pty.restoreStandardStreams();

  EXPECT_TRUE(rawOk);
  EXPECT_TRUE(relaxedPipeHandled.load(std::memory_order_relaxed));
  EXPECT_TRUE(stillIgnored);
  EXPECT_NE(emitted.find("\x1b[?2004l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?1006l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?1049l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?25h"), std::string::npos);
}

/// @test
/// Disabling terminal input modes writes the mouse-off and bracketed-paste-off sequences to the saved tty.
TEST(SignalStack, DisableInputModesWritesResetSequences)
{
  ScopedPtyStreams pty;
  ASSERT_TRUE(pty.isReady());

  ScopedUninstallGuard cleanup;
  captureTerminalState();

  const bool disabled = disableTerminalInputModes();
  const std::string emitted = pty.readMasterAvailable();

  uninstallTerminalGuard();
  pty.restoreStandardStreams();

  EXPECT_TRUE(disabled);
  EXPECT_NE(emitted.find("\x1b[?2004l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?1003l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?1015l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?1000l"), std::string::npos);
  EXPECT_NE(emitted.find("\x1b[?1006l"), std::string::npos);
}

/// @test
/// Flushing terminal input discards unread bytes queued on stdin.
TEST(SignalStack, FlushTerminalInputDropsQueuedBytes)
{
  ScopedPtyStreams pty;
  ASSERT_TRUE(pty.isReady());

  ScopedUninstallGuard cleanup;
  captureTerminalState();
  const bool rawOk = pty.enterRawMode();

  constexpr std::string_view mouseReport = "\x1b[<35;42;15M";
  const ssize_t written = ::write(pty.masterFd(), mouseReport.data(), mouseReport.size());
  const bool readableBefore = waitReadable(STDIN_FILENO, 500);

  flushTerminalInput();
  const bool readableAfter = waitReadable(STDIN_FILENO, 0);

  uninstallTerminalGuard();
  pty.restoreStandardStreams();

  EXPECT_TRUE(rawOk);
  EXPECT_EQ(written, static_cast<ssize_t>(mouseReport.size()));
  EXPECT_TRUE(readableBefore);
  EXPECT_FALSE(readableAfter);
}

/// @test
/// The terminal guard stays inactive when standard streams are pipes.
TEST(SignalStack, TerminalGuardNoOpsOnPipes)
{
  FtxuiStyleHandler installedSegv(SIGSEGV);
  void* const segvBefore = FtxuiStyleHandler::handlerOf(SIGSEGV);
  const std::terminate_handler terminateBefore = std::get_terminate();

  bool disabled = true;
  void* segvDuring = nullptr;
  std::terminate_handler terminateDuring = nullptr;

  {
    ScopedPipeStreams pipes;
    ASSERT_TRUE(pipes.isReady());
    ScopedUninstallGuard cleanup;

    captureTerminalState();
    installTerminalGuard();
    reassertTerminalGuard();
    disabled = disableTerminalInputModes();
    flushTerminalInput();

    segvDuring = FtxuiStyleHandler::handlerOf(SIGSEGV);
    terminateDuring = std::get_terminate();
  }

  EXPECT_FALSE(disabled);
  EXPECT_EQ(segvDuring, segvBefore);
  EXPECT_EQ(terminateDuring, terminateBefore);
  EXPECT_EQ(FtxuiStyleHandler::handlerOf(SIGSEGV), segvBefore);
  EXPECT_EQ(std::get_terminate(), terminateBefore);
}

#else

/// @test
/// On Windows restoreAltStackOnFatalHandlers changes nothing and returns zero.
TEST(SignalStack, IsANoOpOnWindows) { EXPECT_EQ(restoreAltStackOnFatalHandlers(), 0); }

/// @test
/// On Windows the terminal guard leaves the terminate handler intact after uninstall.
TEST(SignalStack, TerminalGuardLifecycleOnWindows)
{
  const std::terminate_handler before = std::get_terminate();
  captureTerminalState();
  installTerminalGuard();
  reassertTerminalGuard();
  flushTerminalInput();
  uninstallTerminalGuard();
  EXPECT_EQ(std::get_terminate(), before);
}

#endif

}  // namespace
}  // namespace sen::components::term
