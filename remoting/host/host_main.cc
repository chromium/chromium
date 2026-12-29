// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file implements the common entry point shared by all Chromoting Host
// processes.

#include "remoting/host/host_main.h"

#include <stdio.h>

#include <string>

#include "base/at_exit.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/i18n/icu_util.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringize_macros.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_executor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "mojo/core/embedder/embedder.h"
#include "mojo/core/embedder/scoped_ipc_support.h"
#include "remoting/base/buildflags.h"
#include "remoting/base/crash/crash_reporting_crashpad.h"
#include "remoting/base/logging.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "remoting/host/chromoting_host_services_client.h"
#include "remoting/host/mojom/chromoting_host_services.mojom.h"
#include "remoting/proto/terminal.pb.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_POSIX)
#include <signal.h>
#endif  // BUILDFLAG(IS_POSIX)

#if BUILDFLAG(IS_LINUX)
#include <sys/prctl.h>
#include <unistd.h>

#include "base/files/file_util.h"
#include "base/strings/string_number_conversions.h"
#include "remoting/base/file_path_util_linux.h"
#include "remoting/base/root_home_env_linux.h"
#endif  // BUILDFLAG(IS_LINUX)

#include "base/memory_coordinator/dummy_memory_consumer_registry.h"
#include "remoting/host/base/host_exit_codes.h"
#include "remoting/host/base/switches.h"
#include "remoting/host/evaluate_capability.h"
#include "remoting/host/resources.h"
#include "remoting/host/setup/me2me_native_messaging_host.h"
#include "remoting/host/usage_stats_consent.h"

#if BUILDFLAG(IS_APPLE)
#include "base/apple/scoped_nsautorelease_pool.h"
#endif  // BUILDFLAG(IS_APPLE)

#if BUILDFLAG(IS_MAC)
#include <cstdlib>
#include <vector>

#include "remoting/host/audio_capturer_mac.h"
#include "remoting/host/mac/permission_utils.h"
#include "remoting/host/mac/sandbox_mac.h"
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include <commctrl.h>
#include <shellapi.h>
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)
#include <iostream>
#endif  // BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)

namespace remoting {

// Known entry points.
int SingleProcessHostProcessMain();
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
int NetworkProcessMain();
int DaemonProcessMain();
int DesktopProcessMain();
int PeerConnectionProcessMain();
#endif
#if BUILDFLAG(IS_WIN)
int FileChooserMain();
bool LowerRdpProcessIntegrityLevel();
int RdpDesktopSessionMain();
int UrlForwarderConfiguratorMain();
#endif  // BUILDFLAG(IS_WIN)
#if BUILDFLAG(IS_LINUX)
int XSessionChooserMain();
#endif  // BUILDFLAG(IS_LINUX)

namespace {

#if BUILDFLAG(IS_LINUX)
// Creates `dir`, replacing any non-directory at that path, and sets its mode
// to `mode`, deleting `dir` if that fails. Only does this in the daemon
// process, which is always run as root, so a new `dir` is owned by root.
void EnsureRootOwnedDirectory(const base::FilePath& dir, int mode) {
  if (getuid() != 0) {
    return;
  }

  if (base::PathExists(dir) && !base::DirectoryExists(dir)) {
    if (!base::DeletePathRecursively(dir)) {
      PLOG(FATAL) << "Failed to delete non-directory " << dir;
    }
  }
  base::File::Error error;
  if (!base::CreateDirectoryAndGetError(dir, &error)) {
    LOG(FATAL) << "Failed to create " << dir << ": "
               << base::File::ErrorToString(error);
  }
  if (!base::SetPosixFilePermissions(dir, mode)) {
    PLOG(ERROR) << "Failed to set permissions of " << dir;
    if (!base::DeletePathRecursively(dir)) {
      PLOG(FATAL) << "Failed to delete " << dir;
    }
  }
}
#endif  // BUILDFLAG(IS_LINUX)

typedef int (*MainRoutineFn)();

void Usage(const base::FilePath& program_name) {
  printf(
      "Usage: %s [options]\n"
      "\n"
      "Options:\n"

#if BUILDFLAG(IS_APPLE)
      "  --list-audio-devices     - List all audio devices and their device "
      "UID.\n"
#endif  // BUILDFLAG(IS_APPLE)

      "  --elevate=<binary>       - Runs <binary> elevated.\n"
      "  --host-config=<config>   - Specifies the host configuration.\n"
      "  --help, -?               - Prints this message.\n"
      "  --type                   - Specifies process type.\n"
      "  --version                - Prints the host version and exits.\n"
      "  --evaluate-type=<type>   - Evaluates the capability of the host.\n"
      "  --enable-wtmpdb          - Enables recording to wtmpdb on Linux.\n"
      "  --webrtc-trace-event-file=<path> - Enables logging webrtc trace events"
      " to a file.\n"
      "  --agent-status=<state>   - Reports the AI agent state to the running "
      "host.\n"
      "  --terminal-title=<title> - Sets the title for the terminal tab.\n"
      "  --terminal-id=<id>       - Specifies the terminal ID for "
      "--agent-status or --terminal-title.\n",
      program_name.MaybeAsASCII().c_str());
}

#if BUILDFLAG(IS_WIN)

// Runs the binary specified by the command line, elevated.
int RunElevated() {
  const base::CommandLine::SwitchMap& switches =
      base::CommandLine::ForCurrentProcess()->GetSwitches();
  base::CommandLine::StringVector args =
      base::CommandLine::ForCurrentProcess()->GetArgs();

  // Create the child process command line by copying switches from the current
  // command line.
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  for (base::CommandLine::SwitchMap::const_iterator i = switches.begin();
       i != switches.end(); ++i) {
    if (i->first != kElevateSwitchName) {
      command_line.AppendSwitchNative(i->first, i->second);
    }
  }
  for (base::CommandLine::StringVector::const_iterator i = args.begin();
       i != args.end(); ++i) {
    command_line.AppendArgNative(*i);
  }

  // Get the name of the binary to launch.
  base::FilePath binary =
      base::CommandLine::ForCurrentProcess()->GetSwitchValuePath(
          kElevateSwitchName);
  base::CommandLine::StringType parameters =
      command_line.GetCommandLineString();

  // Launch the child process requesting elevation.
  SHELLEXECUTEINFO info = {};
  info.cbSize = sizeof(info);
  info.lpVerb = L"runas";
  info.lpFile = binary.value().c_str();
  info.lpParameters = parameters.c_str();
  info.nShow = SW_SHOWNORMAL;

  if (!ShellExecuteEx(&info)) {
    DWORD exit_code = GetLastError();
    PLOG(ERROR) << "Unable to launch '" << binary.value() << "'";
    return exit_code;
  }

  return kSuccessExitCode;
}

#endif  // !BUILDFLAG(IS_WIN)

// Select the entry point corresponding to the process type.
MainRoutineFn SelectMainRoutine(const std::string& process_type) {
  MainRoutineFn main_routine = nullptr;

  if (process_type == kProcessTypeSingleProcessHost) {
    main_routine = &SingleProcessHostProcessMain;
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  } else if (process_type == kProcessTypeNetwork) {
    main_routine = &NetworkProcessMain;
  } else if (process_type == kProcessTypeDaemon) {
    main_routine = &DaemonProcessMain;
  } else if (process_type == kProcessTypeDesktop) {
    main_routine = &DesktopProcessMain;
  } else if (process_type == kProcessTypePeerConnection) {
    main_routine = &PeerConnectionProcessMain;
#endif
#if BUILDFLAG(IS_WIN)
  } else if (process_type == kProcessTypeFileChooser) {
    main_routine = &FileChooserMain;
  } else if (process_type == kProcessTypeRdpDesktopSession) {
    main_routine = &RdpDesktopSessionMain;
  } else if (process_type == kProcessTypeUrlForwarderConfigurator) {
    main_routine = &UrlForwarderConfiguratorMain;
#endif  // BUILDFLAG(IS_WIN)
#if BUILDFLAG(IS_LINUX)
  } else if (process_type == kProcessTypeXSessionChooser) {
    main_routine = &XSessionChooserMain;
#endif  // BUILDFLAG(IS_LINUX)
  }

  return main_routine;
}

#if !BUILDFLAG(IS_CHROMEOS)
constexpr base::TimeDelta kAgentStatusTimeout = base::Seconds(5);

int SendAgentStatusMain(const base::CommandLine* command_line) {
  auto parsed_args =
      ChromotingHostServicesClient::ParseAgentStatusArgs(command_line);
  if (!parsed_args.has_value()) {
    Usage(command_line->GetProgram());
    return kInvalidCommandLineExitCode;
  }

  base::SingleThreadTaskExecutor io_task_executor(base::MessagePumpType::IO);
  mojo::core::Init();
  mojo::core::ScopedIPCSupport ipc_support(
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      mojo::core::ScopedIPCSupport::ShutdownPolicy::FAST);

  ChromotingHostServicesClient client;
  base::RunLoop run_loop;
  bool succeeded = false;
  client.set_disconnect_handler(run_loop.QuitClosure());

  mojom::ChromotingSessionServices* session_services =
      client.GetSessionServices();
  if (!session_services) {
    LOG(ERROR) << "Failed to connect to ChromotingSessionServices.";
    return kInitializationFailed;
  }

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, run_loop.QuitClosure(), kAgentStatusTimeout);
  session_services->SetAgentStatus(
      parsed_args->terminal_id, std::move(parsed_args->status),
      base::BindOnce(
          [](bool* succeeded, base::OnceClosure quit_closure) {
            *succeeded = true;
            std::move(quit_closure).Run();
          },
          &succeeded, run_loop.QuitClosure()));
  run_loop.Run();

  return succeeded ? kSuccessExitCode : kInitializationFailed;
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace

int HostMain(int argc, char** argv) {
#if BUILDFLAG(IS_POSIX)
  // Always ignore SIGPIPE. Networking, IPC, and logging code check write()
  // return values and expect EPIPE rather than process termination.
  PCHECK(signal(SIGPIPE, SIG_IGN) != SIG_ERR);
#endif  // BUILDFLAG(IS_POSIX)

  base::ScopedMemoryConsumerRegistry<base::DummyMemoryConsumerRegistry>
      memory_consumer_registry;

#if BUILDFLAG(IS_APPLE)
  // Needed so we don't leak objects when threads are created.
  base::apple::ScopedNSAutoreleasePool pool;
#endif

  base::CommandLine::Init(argc, argv);

  // Parse the command line.
  const base::CommandLine* command_line =
      base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(kHelpSwitchName) ||
      command_line->HasSwitch(kQuestionSwitchName)) {
    Usage(command_line->GetProgram());
    return kSuccessExitCode;
  }

  if (command_line->HasSwitch(kVersionSwitchName)) {
    printf("%s\n", STRINGIZE(VERSION));
    return kSuccessExitCode;
  }

#if BUILDFLAG(IS_WIN)
  if (command_line->HasSwitch(kElevateSwitchName)) {
    return RunElevated();
  }
#endif  // BUILDFLAG(IS_WIN)

  // Assume the single-process host process by default.
  std::string process_type = kProcessTypeSingleProcessHost;
  if (command_line->HasSwitch(kProcessTypeSwitchName)) {
    process_type = command_line->GetSwitchValueASCII(kProcessTypeSwitchName);
  }

#if BUILDFLAG(IS_MAC)
  const bool is_sandboxed_worker = process_type == kProcessTypeNetwork ||
                                   process_type == kProcessTypePeerConnection;
  if (is_sandboxed_worker) {
    // Unlike Linux (`fork()` + `LaunchOptions::PreExecDelegate` in
    // `LinuxWorkerProcessLauncherDelegate`), `base::LaunchProcess()` on macOS
    // uses `posix_spawn()`, which has no `PreExecDelegate`
    // (`!BUILDFLAG(IS_APPLE)`) and no public macOS `posix_spawn` API to switch
    // to an arbitrary UID/GID before `exec`. Drop `root -> nobody` (-2) here at
    // the start of `HostMain()`.
    mac::DropRootPrivilegesAndAcquireBootstrapPort();
  }
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_LINUX)
  if (process_type == kProcessTypePeerConnection) {
    // The peer connection process handles untrusted network traffic, and all
    // peer connection processes run as the same user. Make this process
    // non-dumpable as early as possible in HostMain(), so that other processes
    // running as the same user cannot inspect or modify it via ptrace or
    // procfs. Note that execve() resets the dumpable flag, so this process is
    // briefly dumpable before reaching this point; the sandbox restrictions
    // applied to every peer connection process prevent them from exploiting
    // that window. The Crashpad handler is launched by the root daemon process
    // and keeps CAP_SYS_PTRACE, so it can still collect crash dumps.
    PCHECK(prctl(PR_SET_DUMPABLE, 0) == 0) << "prctl(PR_SET_DUMPABLE) failed";
  }
#endif  // BUILDFLAG(IS_LINUX)

  if (process_type == kProcessTypeEvaluateCapability) {
    if (command_line->HasSwitch(kEvaluateCapabilitySwitchName)) {
      return EvaluateCapabilityLocally(
          command_line->GetSwitchValueASCII(kEvaluateCapabilitySwitchName));
    }
    Usage(command_line->GetProgram());
    return kSuccessExitCode;
  }

  // This object instance is required by Chrome code (for example,
  // LazyInstance, MessageLoop).
  base::AtExitManager exit_manager;

  // Enable debug logs.
  InitHostLogging();

#if BUILDFLAG(IS_LINUX)
  // Reset HOME and XDG_DATA_HOME before starting any background threads
  // (setenv/unsetenv are not thread-safe) so NSS and base::GetHomeDir() use
  // root's passwd home rather than /tmp or an inherited directory when running
  // as root (e.g. daemon).
  if ((getuid() == 0 || geteuid() == 0) && !EnsureSafeRootHomeEnvironment()) {
    return kInitializationFailed;
  }
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
  if (command_line->HasSwitch(kCheckAccessibilityPermissionSwitchName)) {
    return mac::CanInjectInput() ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (command_line->HasSwitch(kCheckScreenRecordingPermissionSwitchName)) {
    bool permission_granted = mac::CanRecordScreen();
    if (!permission_granted) {
      // This adds the host bundle to the list of apps under Security & Privacy
      // -> Screen Recording. This may also show a system prompt (if the bundle
      // was not previously in the list).
      mac::RequestScreenCapturePermission();
    }
    return permission_granted ? EXIT_SUCCESS : EXIT_FAILURE;
  }
  if (command_line->HasSwitch(kListAudioDevicesSwitchName)) {
    std::vector<AudioCapturerMac::AudioDeviceInfo> audio_devices =
        AudioCapturerMac::GetAudioDevices();
    printf("Audio devices:\n");
    for (const auto& audio_device : audio_devices) {
      printf("\n");
      printf("  Device name: %s\n", audio_device.device_name.c_str());
      printf("  Device UID: %s\n", audio_device.device_uid.c_str());
    }
    return kSuccessExitCode;
  }
#endif  // BUILDFLAG(IS_MAC)

#if !BUILDFLAG(IS_CHROMEOS)
  if (command_line->HasSwitch(kAgentStatusSwitchName) ||
      command_line->HasSwitch(kTerminalTitleSwitchName)) {
    return SendAgentStatusMain(command_line);
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX)
  // Allow other users to list and read files and directories, but not write to
  // it.
  EnsureRootOwnedDirectory(GetVarLibDir(), 0755);
  // Only allow root to access the runtime state.
  EnsureRootOwnedDirectory(GetRunDir(), 0700);
#endif  // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_WIN)
  if (process_type == kProcessTypeRdpDesktopSession) {
    // Lower the RDP session process (remoting_curtain.exe, COM-activated as
    // LocalService) to Medium IL before initializing Crashpad or other host
    // subsystems, so its Crashpad handler also runs at Medium IL rather than
    // System IL when operating on LocalService's Crashpad database.
    if (!LowerRdpProcessIntegrityLevel()) {
      return kInitializationFailed;
    }
  }
#endif  // BUILDFLAG(IS_WIN)

#if defined(REMOTING_ENABLE_CRASH_REPORTING)
  // Initialize crash reporting as early as possible. On Mac the command-line
  // needs to be initialized first, so that the preference for crash-reporting
  // can be looked up in the config file.
  // Note that we enable crash reporting only if the user has opted in to having
  // the crash reports uploaded.
  if (IsUsageStatsAllowed()) {
#if BUILDFLAG(IS_LINUX)
    if (command_line->HasSwitch(kCrashpadHandlerSocketFd)) {
      std::string fd_str =
          command_line->GetSwitchValueASCII(kCrashpadHandlerSocketFd);
      int fd = -1;
      if (base::StringToInt(fd_str, &fd) && fd >= 0) {
        pid_t pid = -1;
        if (command_line->HasSwitch(kCrashpadHandlerPid)) {
          std::string pid_str =
              command_line->GetSwitchValueASCII(kCrashpadHandlerPid);
          int pid_int = -1;
          if (base::StringToInt(pid_str, &pid_int)) {
            pid = static_cast<pid_t>(pid_int);
          }
        }
        if (!InitializeCrashpadClient(base::ScopedFD(fd), pid)) {
          LOG(ERROR) << "Failed to initialize Crashpad client.";
        }
      } else {
        LOG(ERROR) << "Invalid Crashpad handler socket switch values.";
      }
    } else if (process_type == kProcessTypePeerConnection) {
      // Never spawn a Crashpad handler from the peer connection process. The
      // handler would run unsandboxed as the same user as other peer
      // connection processes, and would outlive this process.
      LOG(WARNING) << "Crashpad handler socket not provided. Crash reporting "
                   << "is disabled for the peer connection process.";
    } else {
      InitializeCrashpadReporting();
    }
#elif BUILDFLAG(IS_WIN)
    if (command_line->HasSwitch(kCrashpadHandlerPipe)) {
      if (!InitializeCrashpadClient(
              command_line->GetSwitchValueNative(kCrashpadHandlerPipe))) {
        LOG(ERROR) << "Failed to initialize Crashpad client.";
      }
    } else if (process_type == kProcessTypeDaemon ||
               process_type == kProcessTypeRdpDesktopSession ||
               process_type == kProcessTypeSingleProcessHost) {
      // The RDP desktop session (remoting_curtain.exe) is COM-activated as
      // LocalService rather than spawned by the daemon, so it starts its own
      // Medium-IL Crashpad handler here (after LowerRdpProcessIntegrityLevel())
      // using LocalService's hardened Crashpad database.
      InitializeCrashpadReporting();
    } else if (process_type == kProcessTypeDesktop ||
               process_type == kProcessTypeNetwork ||
               process_type == kProcessTypePeerConnection) {
      // Multi-process worker processes never spawn their own Crashpad handler:
      // network and peer_connection run unprivileged/sandboxed, and desktop
      // runs inside WtsSessionProcessDelegate's 2-process Job Object (with
      // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) where StartHandler() does not pass
      // CREATE_BREAKAWAY_FROM_JOB.
      LOG(WARNING) << "Crashpad handler pipe not provided. Crash reporting is "
                   << "disabled for " << process_type << " process.";
    }
#endif
  }
#endif  // defined(REMOTING_ENABLE_CRASH_REPORTING)

#if BUILDFLAG(IS_WIN)
  // Register and initialize common controls.
  INITCOMMONCONTROLSEX info;
  info.dwSize = sizeof(info);
  info.dwICC = ICC_STANDARD_CLASSES;
  InitCommonControlsEx(&info);
#endif  // BUILDFLAG(IS_WIN)

  MainRoutineFn main_routine = SelectMainRoutine(process_type);
  if (!main_routine) {
    fprintf(stderr, "Unknown process type '%s' specified.",
            process_type.c_str());
    Usage(command_line->GetProgram());
    return kInvalidCommandLineExitCode;
  }

  // Required to find the ICU data file, used by some file_util routines.
  base::i18n::InitializeICU();

  remoting::LoadResources("");

#if BUILDFLAG(IS_MAC)
  if (is_sandboxed_worker) {
    mac::EnterSeatbeltSandbox(process_type);
  }
#endif  // BUILDFLAG(IS_MAC)

  bool is_broker_process = false;
#if !BUILDFLAG(IS_MAC)
  // The single-process host process should act as the mojo broker, except on
  // Mac, where the broker process is the agent process broker.
  is_broker_process |= main_routine == &SingleProcessHostProcessMain;
#endif
#if BUILDFLAG(REMOTING_MULTI_PROCESS)
  // For multi-process hosts, the daemon process acts as the broker.
  is_broker_process |= main_routine == &DaemonProcessMain;
#endif

  mojo::core::Init({.is_broker_process = is_broker_process});

  // Invoke the entry point.
  int exit_code = main_routine();
  if (exit_code == kInvalidCommandLineExitCode) {
    Usage(command_line->GetProgram());
  }

  return exit_code;
}

#if BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)
void RunHostMainAndExit(int (*main_fn)(int, char**)) {
  // CommandLine::Init() ignores the passed parameters on Windows, so it is
  // safe to pass (0, nullptr) here.
  int exit_code = main_fn(0, nullptr);
  // ExitProcess() bypasses remoting_core.dll CRT atexit stdio flushing, so
  // flush C++ and C output streams centrally before terminating.
  std::cout.flush();
  std::clog.flush();
  std::wcout.flush();
  std::wclog.flush();
  fflush(nullptr);
  ::ExitProcess(exit_code);
}
#endif  // BUILDFLAG(REMOTING_USE_HOST_ENTRY_POINT)

}  // namespace remoting
