// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/tracing/public/cpp/perfetto/perfetto_file_util.h"

#include "build/build_config.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include "base/check.h"
#include "base/win/scoped_handle.h"
#endif

namespace tracing {

perfetto::base::ScopedFile ToPerfettoScopedFile(base::File file) {
#if BUILDFLAG(IS_WIN)
  CHECK(!file.async());
  if (!file.IsValid()) {
    return perfetto::base::ScopedFile();
  }
  int fd = _open_osfhandle(reinterpret_cast<intptr_t>(file.GetPlatformFile()),
                           _O_BINARY);
  if (fd < 0) {
    return perfetto::base::ScopedFile();
  }
  // The descriptor now owns the HANDLE.
  file.TakePlatformFile();
  return perfetto::base::ScopedFile(fd);
#else
  return perfetto::base::ScopedFile(file.TakePlatformFile());
#endif
}

base::File FromPerfettoScopedFile(perfetto::base::ScopedFile file) {
#if BUILDFLAG(IS_WIN)
  if (!file) {
    return base::File();
  }
  HANDLE handle = reinterpret_cast<HANDLE>(_get_osfhandle(file.get()));
  if (!base::win::HandleTraits::IsHandleValid(handle)) {
    return base::File();
  }
  // `file` closes `handle` when it goes out of scope, so the returned
  // base::File owns a duplicate.
  HANDLE duplicate = nullptr;
  if (!::DuplicateHandle(::GetCurrentProcess(), handle, ::GetCurrentProcess(),
                         &duplicate, /*dwDesiredAccess=*/0,
                         /*bInheritHandle=*/FALSE, DUPLICATE_SAME_ACCESS)) {
    return base::File(base::File::GetLastFileError());
  }
  return base::File(base::ScopedPlatformFile(duplicate));
#else
  return base::File(file.release());
#endif
}

}  // namespace tracing
