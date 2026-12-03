// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_HOST_MAIN_H_
#define REMOTING_HOST_HOST_MAIN_H_

#include "remoting/base/remoting_export.h"
#include "remoting/host/host_entry_point_buildflags.h"

namespace remoting {

// The common entry point exported from remoting_core.dll. It uses
// "--type==<type>" command line parameter to determine the kind of process it
// needs to run.
REMOTING_EXPORT int HostMain(int argc, char** argv);

#if BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)
// Common entry-point runner for CRT-free Windows wrapper executables
// (/ENTRY:HostEntryPoint). Invokes `main_fn(0, nullptr)` inside
// remoting_core.dll, flushes C/C++ stdio streams owned by remoting_core.dll,
// and terminates the process via ExitProcess().
[[noreturn]] REMOTING_EXPORT void RunHostMainAndExit(int (*main_fn)(int,
                                                                    char**));
#endif  // BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)

}  // namespace remoting

#endif  // REMOTING_HOST_HOST_MAIN_H_
