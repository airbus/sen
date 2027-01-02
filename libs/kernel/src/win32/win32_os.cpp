// === win32_os.cpp ====================================================================================================
//                                               Sen Infrastructure
//                   Released under the Apache License v2.0 (SPDX-License-Identifier Apache-2.0).
//                                    See the LICENSE.txt file for more information.
//                   © Airbus SAS, Airbus Helicopters, and Airbus Defence and Space SAU/GmbH/SAS.
// =====================================================================================================================

#ifdef _WIN32

#  include "./win32_os.h"

// sen
#  include "sen/core/base/assert.h"

// std
#  include <algorithm>
#  include <array>
#  include <cctype>
#  include <cstdlib>
#  include <filesystem>
#  include <sstream>
#  include <string>
#  include <system_error>
#  include <vector>

namespace sen::kernel
{

Win32OS::Win32OS(std::shared_ptr<Win32API> api) noexcept: api_(std::move(api)) {}

void Win32OS::closeSharedLibrary(SharedLibrary& library) noexcept
{
  if (library.nativeHandle == nullptr)
  {
    return;
  }

  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  std::ignore = api_->FreeLibrary(reinterpret_cast<HMODULE>(library.nativeHandle));  // NOSONAR
  library.nativeHandle = nullptr;
}

SharedLibrary Win32OS::openSharedLibrary(std::string_view path)
{
  auto libraryPath = std::filesystem::path(path);

  // any ending but a library's is part of the name
  auto ending = libraryPath.extension().string();
  std::transform(
    ending.begin(), ending.end(), ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  if (ending != ".dll" && ending != ".so" && ending != ".dylib")
  {
    libraryPath += ".dll";
  }

  const auto name = libraryPath.string();
  const auto found = findLibrary(name);
  const auto& file = found.empty() ? name : found;

  // what it needs is looked for beside it before Windows's own folders, and beside the program only where that fails
  void* handle = found.empty() ? nullptr : api_->LoadLibraryExA(file.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
  if (handle == nullptr)
  {
    handle = api_->LoadLibraryExA(file.c_str(), nullptr, 0U);
  }
  if (!handle)
  {
    std::string err;
    err.append("could not open shared library ");
    err.append(libraryPath.string());
    ::sen::throwRuntimeError(err);
  }

  return {handle};
}

std::string Win32OS::findLibrary(const std::string& name) const
{
  namespace fs = std::filesystem;
  std::error_code failure;
  if (const fs::path asked(name); asked.has_parent_path())
  {
    const auto file = fs::absolute(asked, failure).make_preferred();
    return fs::is_regular_file(file, failure) ? file.string() : std::string();
  }

  std::array<char, 4096U> buffer {};
  const auto written = [&buffer](DWORD length)
  { return fs::path(length < buffer.size() ? std::string(buffer.data(), length) : std::string()); };
  const auto fileOf = [this, &buffer, &written](HMODULE library)
  { return written(api_->GetModuleFileNameA(library, buffer.data(), static_cast<DWORD>(buffer.size()))); };
  const auto size = static_cast<UINT>(buffer.size());
  const auto system = written(api_->GetSystemDirectoryA(buffer.data(), size));
  const auto windows = written(api_->GetWindowsDirectoryA(buffer.data(), size));
  if (system.empty() || windows.empty())
  {
    return {};
  }
  const auto isOurs = [&system, &windows](const fs::path& file)
  {
    std::error_code none;
    const auto folder = file.parent_path();
    return fs::is_regular_file(file, none) && !fs::equivalent(folder, system, none) &&
           !fs::equivalent(folder, windows, none);
  };

  if (auto* loaded = api_->GetModuleHandleA(name.c_str()); loaded != nullptr)
  {
    if (const auto file = fileOf(loaded); isOurs(file))
    {
      return file.string();
    }
  }

  std::vector<fs::path> folders {fileOf(nullptr).parent_path()};
  // Windows's own come before the current folder
  if (!fs::is_regular_file(system / name, failure) && !fs::is_regular_file(windows / name, failure))
  {
    folders.push_back(fs::current_path(failure));
  }
  if (const char* path = std::getenv("PATH"); path != nullptr)  // NOLINT(concurrency-mt-unsafe)
  {
    std::istringstream entries(path);
    for (std::string entry; std::getline(entries, entry, ';');)
    {
      folders.emplace_back(entry);
    }
  }
  for (const auto& folder: folders)
  {
    if (folder.empty())  // it would be the current folder
    {
      continue;
    }
    if (const auto file = fs::absolute(folder / name, failure).make_preferred(); isOurs(file))
    {
      return file.string();
    }
  }
  return {};
}

void* Win32OS::getSymbol(SharedLibrary library, std::string_view symbolName)
{
  if (library.nativeHandle == nullptr)
  {
    return nullptr;
  }

  // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
  return static_cast<void*>(
    api_->GetProcAddress(reinterpret_cast<HMODULE>(library.nativeHandle), symbolName.data()));  // NOSONAR
}

Result<Thread, ThreadCreateErr> Win32OS::createThread(const ThreadConfig& config)
{
  if (config.function == nullptr)
  {
    return Err(ThreadCreateErr::invalidThreadFunction);
  }

  if (config.arg == nullptr)
  {
    return Err(ThreadCreateErr::invalidThreadFunctionArgument);
  }

  threads_.push_back(std::make_unique<ThreadImpl>(config, api_));
  auto runResult = threads_.back()->run();
  if (runResult.isError())
  {
    return Err(runResult.getError());
  }

  return Ok(Thread {threads_.back().get(), threads_.back()->priorityApplied(), threads_.back()->affinityApplied()});
}

bool Win32OS::isCurrentThread(Thread thread) const noexcept
{
  if (thread.nativeHandle == nullptr)
  {
    return false;
  }
  // From the handle, so nothing has to be recorded when the thread starts.
  const auto* threadImpl = static_cast<const ThreadImpl*>(thread.nativeHandle);
  return ::GetThreadId(threadImpl->nativeThread()) == ::GetCurrentThreadId();
}

bool Win32OS::joinThread(Thread thread) noexcept
{
  if (thread.nativeHandle == nullptr)
  {
    return false;
  }

  auto threadImpl = static_cast<ThreadImpl*>(thread.nativeHandle);
  auto result = threadImpl->join();
  destroyThread(thread);
  return result;
}

bool Win32OS::killThread(Thread thread) noexcept
{
  if (thread.nativeHandle == nullptr)
  {
    return false;
  }

  auto threadImpl = static_cast<ThreadImpl*>(thread.nativeHandle);
  auto result = threadImpl->kill();
  destroyThread(thread);
  return result;
}

bool Win32OS::detachThread(Thread& thread) noexcept
{
  if (thread.nativeHandle == nullptr)
  {
    return false;
  }

  auto threadImpl = static_cast<ThreadImpl*>(thread.nativeHandle);
  auto result = threadImpl->detach();
  destroyThread(thread);
  return result;
}

void Win32OS::destroyThread(Thread& thread) noexcept
{
  auto threadImpl = static_cast<ThreadImpl*>(thread.nativeHandle);
  for (auto itr = threads_.begin(); itr != threads_.end(); ++itr)
  {
    if (itr->get() == threadImpl)
    {
      threads_.erase(itr);
      break;
    }
  }
  thread.nativeHandle = nullptr;
}

std::shared_ptr<OperatingSystem> makeNativeOS()
{
  return std::make_shared<Win32OS>(std::make_shared<NativeWin32API>());
}

}  // namespace sen::kernel

#endif
