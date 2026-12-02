// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <windows.h>

#include "remoting/host/host_entry_point_buildflags.h"
#include "remoting/host/host_main.h"

#if BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)
// The common entry point for remoting_host.exe and remoting_desktop.exe. In
// order to be really small the app doesn't link against the CRT.
void HostEntryPoint() {
  // CommandLine::Init() ignores the passed parameters on Windows, so it is safe
  // to pass nullptr here.
  int exit_code = remoting::HostMain(0, nullptr);
  ExitProcess(exit_code);
}
#else
// Executables instrumented with a sanitizer or Clang profiling need CRT
// initialization and clean CRT teardown (atexit handlers). We do not use the
// /ENTRY switch in those builds and return directly from wWinMain.
int WINAPI wWinMain(HINSTANCE hInstance,
                    HINSTANCE hPrevInstance,
                    LPWSTR lpCmdLine,
                    int nCmdShow) {
  // CommandLine::Init() ignores the passed parameters on Windows, so it is safe
  // to pass nullptr here.
  return remoting::HostMain(0, nullptr);
}
#endif
