// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/process/process_handle.h"

#include <windows.h>
#include <winternl.h>

#include <optional>
#include <ostream>

#include "base/check.h"
#include "base/containers/heap_array.h"
#include "base/files/file_path.h"
#include "base/scoped_clear_last_error.h"
#include "base/strings/string_view_util.h"

namespace base {

ProcessId GetCurrentProcId() {
  return ::GetCurrentProcessId();
}

ProcessHandle GetCurrentProcessHandle() {
  return ::GetCurrentProcess();
}

ProcessId GetProcId(ProcessHandle process) {
  if (process == base::kNullProcessHandle) {
    return 0;
  }
  // This returns 0 if we have insufficient rights to query the process handle.
  // Invalid handles or non-process handles will cause a hard failure.
  ProcessId result = GetProcessId(process);
  CHECK(result != 0 || GetLastError() != ERROR_INVALID_HANDLE)
      << "process handle = " << process;
  return result;
}

// Local definition to include InheritedFromUniqueProcessId which contains a
// unique identifier for the parent process. See documentation at:
// https://learn.microsoft.com/en-us/windows/win32/api/winternl/nf-winternl-ntqueryinformationprocess
typedef struct _PROCESS_BASIC_INFORMATION {
  PVOID Reserved1;
  PPEB PebBaseAddress;
  PVOID Reserved2[2];
  ULONG_PTR UniqueProcessId;
  ULONG_PTR InheritedFromUniqueProcessId;
} PROCESS_BASIC_INFORMATION;

ProcessId GetParentProcessId(ProcessHandle process) {
  PROCESS_BASIC_INFORMATION pbi = {};
  // TODO(zijiehe): To match other platforms, -1 (UINT32_MAX) should be returned
  // if the parent process id cannot be found.
  ProcessId pid = 0u;
  if (NT_SUCCESS(::NtQueryInformationProcess(process, ProcessBasicInformation,
                                             &pbi, sizeof(pbi), nullptr))) {
    pid = static_cast<ProcessId>(pbi.InheritedFromUniqueProcessId);
  }

  return pid;
}

FilePath GetProcessExecutablePath(ProcessHandle process) {
  // On failure, restore the last error after destroying `path`.
  std::optional<ScopedClearLastError> preserve_error;
  DWORD path_length = MAX_PATH;
  auto path = HeapArray<wchar_t>::Uninit(path_length);
  if (!::QueryFullProcessImageNameW(process, 0, path.data(), &path_length)) {
    if (::GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
      preserve_error.emplace();
      return FilePath();
    }
    // The path is longer than MAX_PATH. Retry with the longest path Windows
    // supports.
    // https://learn.microsoft.com/en-us/windows/win32/fileio/maximum-file-path-limitation
    path_length = UNICODE_STRING_MAX_CHARS + 1;
    path = HeapArray<wchar_t>::Uninit(path_length);
    if (!::QueryFullProcessImageNameW(process, 0, path.data(), &path_length)) {
      preserve_error.emplace();
      return FilePath();
    }
  }
  FilePath result(as_string_view(path.first(path_length)));
  // Avoid leaving a stale last error if the query succeeded with an empty path.
  if (result.empty()) {
    ::SetLastError(ERROR_FILE_NOT_FOUND);
    preserve_error.emplace();
  }
  return result;
}

}  // namespace base
