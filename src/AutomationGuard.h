#pragma once

#include <chrono>
#include <cstdio>
#include <thread>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

namespace cave {

// Only finite automated runs use this watchdog. Never terminate an interactive
// editing session. The monitor must not depend on SDL, logging locks or GPU progress.
class AutomationGuard {
public:
  static constexpr int MaxFrames = 60;
  // --bench runs uncapped so the GPU keeps its full clocks. The time and
  // memory limits below still apply.
  static constexpr int MaxBenchFrames = 3000;

  // Only the supervisor owns the job handle. Launch the same executable
  // suspended and assign it to the job before it can initialize SDL.
  // A negative result means this process is the verified child.
  static int Supervise()
  {
#ifdef _WIN32
    constexpr auto marker = L"CARVER_AUTOMATION_JOB";
    wchar_t inherited[128]{};
    const DWORD length = GetEnvironmentVariableW(marker, inherited, 128);
    if (length) {
      if (length >= 128) return 25;
      HANDLE job = OpenJobObjectW(JOB_OBJECT_QUERY, FALSE, inherited);
      if (!job) return 25;
      BOOL member = FALSE;
      const bool verified = IsProcessInJob(GetCurrentProcess(), job, &member) && member;
      CloseHandle(job);
      SetEnvironmentVariableW(marker, nullptr);
      return verified ? -1 : 25;
    }

    wchar_t path[32768]{};
    const auto size = GetModuleFileNameW(nullptr, path, 32768);
    if (!size || size >= 32768) return 25;
    const auto name = LR"(Local\CarverAutomation-)" + std::to_wstring(GetCurrentProcessId());
    HANDLE job = CreateJobObjectW(nullptr, name.c_str());
    if (!job) return 25;
    const bool unique = GetLastError() != ERROR_ALREADY_EXISTS;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
                                              JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = 1024ull * 1024 * 1024;
    if (!unique || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))
        || !SetEnvironmentVariableW(marker, name.c_str())) {
      CloseHandle(job);
      return 25;
    }
    std::wstring command(GetCommandLineW());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    // What the child prints, above all the reason of a failure, reaches whoever started the run.
    const auto passOn = [](DWORD which) {
      const HANDLE handle = GetStdHandle(which);
      return handle && handle != INVALID_HANDLE_VALUE && SetHandleInformation(handle, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ? handle : nullptr;
    };
    startup.hStdOutput = passOn(STD_OUTPUT_HANDLE);
    startup.hStdError = passOn(STD_ERROR_HANDLE);
    const bool inherit = startup.hStdOutput || startup.hStdError;
    if (inherit) startup.dwFlags |= STARTF_USESTDHANDLES;
    PROCESS_INFORMATION child{};
    const bool launched = CreateProcessW(path, command.data(), nullptr, nullptr, inherit,
                                        CREATE_SUSPENDED | CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child);
    SetEnvironmentVariableW(marker, nullptr);
    DWORD code = 25;
    if (launched) {
      if (!AssignProcessToJobObject(job, child.hProcess) || ResumeThread(child.hThread) == DWORD(-1)) {
        TerminateProcess(child.hProcess, 25);
      } else if (WaitForSingleObject(child.hProcess, 15000) == WAIT_OBJECT_0) {
        if (!GetExitCodeProcess(child.hProcess, &code)) code = 25;
      } else {
        TerminateJobObject(job, 24);
        code = 24;
      }
      CloseHandle(child.hThread);
      CloseHandle(child.hProcess);
    }
    CloseHandle(job);
    if (code) std::fprintf(stderr, "Automated child stopped (%lu).\n", code);
    return code == DWORD(-1) ? 25 : static_cast<int>(code);
#else
    return 25;
#endif
  }

  bool Start()
  {
#ifdef _WIN32
    if (const int failure = CheckMemory()) {
      std::fprintf(stderr, "Automation refused: memory check failed (%d).\n", failure);
      return false;
    }
    worker_ = std::jthread([](std::stop_token stop) {
      using namespace std::chrono_literals;
      const auto deadline = std::chrono::steady_clock::now() + 15s;
      while (!stop.stop_requested()) {
        if (const int failure = CheckMemory()) TerminateProcess(GetCurrentProcess(), failure);
        if (std::chrono::steady_clock::now() >= deadline) TerminateProcess(GetCurrentProcess(), 24);
        std::this_thread::sleep_for(50ms);
      }
    });
    return true;
#else
    std::fprintf(stderr, "Automated runs require the Windows memory guard.\n");
    return false;
#endif
  }

private:
#ifdef _WIN32
  static int CheckMemory()
  {
    constexpr unsigned long long GiB = 1ull << 30;
    MEMORYSTATUSEX system{};
    system.dwLength = sizeof(system);
    PROCESS_MEMORY_COUNTERS_EX process{};
    if (!GlobalMemoryStatusEx(&system) ||
        !K32GetProcessMemoryInfo(GetCurrentProcess(),
                                 reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), sizeof(process)))
      return 21;
    if (process.PrivateUsage >= 768ull * 1024 * 1024) return 22;
    if (system.ullAvailPhys < 2 * GiB || system.ullAvailPageFile < 2 * GiB) return 23;
    return 0;
  }
  std::jthread worker_;
#endif
};

}  // namespace cave
