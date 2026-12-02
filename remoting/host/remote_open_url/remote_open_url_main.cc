// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/remote_open_url/remote_open_url_main.h"

#include <stdio.h>

#include "base/at_exit.h"
#include "base/command_line.h"
#include "base/i18n/icu_util.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/single_thread_task_runner.h"
#include "mojo/core/embedder/embedder.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "remoting/base/host_settings.h"
#include "remoting/base/logging.h"
#include "remoting/host/base/host_exit_codes.h"
#include "remoting/host/remote_open_url/remote_open_url_client.h"
#include "remoting/host/resources.h"
#include "remoting/host/usage_stats_consent.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
#include "remoting/base/crash/crash_reporting_crashpad.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

namespace remoting {

int RemoteOpenUrlMain(int argc, char** argv) {
  base::AtExitManager exit_manager;
  base::CommandLine::Init(argc, argv);

  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  const base::CommandLine::StringVector args = command_line->GetArgs();
  if (args.size() > 1) {
    printf("Usage: %s [URL]\n",
           command_line->GetProgram().AsUTF8Unsafe().c_str());
    fflush(stdout);
    return -1;
  }

  base::SingleThreadTaskExecutor io_task_executor(base::MessagePumpType::IO);

  InitHostLogging();

#if defined(REMOTING_ENABLE_CRASH_REPORTING)
  if (IsUsageStatsAllowed()) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
    InitializeCrashpadReporting();
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  }
#endif  // defined(REMOTING_ENABLE_CRASH_REPORTING)

  base::i18n::InitializeICU();
  LoadResources("");

  mojo::core::Init();
  mojo::core::ScopedIPCSupport ipc_support(
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      mojo::core::ScopedIPCSupport::ShutdownPolicy::FAST);
  HostSettings::Initialize();

  RemoteOpenUrlClient client_;
  if (args.empty()) {
    // remote_open_url will be called with no arguments when the user opens
    // "Web Browser" from the desktop environment (e.g. from XFCE's dock). If we
    // don't fallback to the previous default browser then the user will see
    // nothing in that case.
    HOST_LOG << "No argument. Fallback browser will be opened.";
    client_.OpenFallbackBrowser();
  } else {
    base::RunLoop run_loop;
    // We don't pass argv[1] here since its encoding is unknown. GetArgs()[0]
    // returns the argument in the right string type.
    client_.Open(args[0], run_loop.QuitClosure());
    run_loop.Run();
  }

  return kSuccessExitCode;
}

}  // namespace remoting
