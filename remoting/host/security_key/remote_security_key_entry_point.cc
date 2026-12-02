// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "build/build_config.h"
#include "remoting/host/host_entry_point_buildflags.h"
#include "remoting/host/security_key/remote_security_key_main.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) && BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)
// In order to be really small the app doesn't link against the CRT.
void HostEntryPoint() {
  // CommandLine::Init() ignores the passed parameters on Windows, so it is
  // safe to pass nullptr here.
  int exit_code = remoting::RemoteSecurityKeyMain(0, nullptr);
  ExitProcess(exit_code);
}
#else
int main(int argc, char** argv) {
  return remoting::RemoteSecurityKeyMain(argc, argv);
}
#endif
