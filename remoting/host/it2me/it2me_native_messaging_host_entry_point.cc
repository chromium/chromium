// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/clang_profiling_buildflags.h"
#include "build/build_config.h"
#include "remoting/host/it2me/it2me_native_messaging_host_main.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) && !defined(ADDRESS_SANITIZER) && \
    !BUILDFLAG(CLANG_PROFILING)
// In order to be really small the app doesn't link against the CRT.
void HostEntryPoint() {
  // CommandLine::Init() ignores the passed parameters on Windows, so it is
  // safe to pass nullptr here.
  int exit_code = remoting::It2MeNativeMessagingHostMain(0, nullptr);
  ExitProcess(exit_code);
}
#else
int main(int argc, char** argv) {
  return remoting::It2MeNativeMessagingHostMain(argc, argv);
}
#endif
