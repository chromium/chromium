// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/host/win/chromoting_module.h"

#include <wrl/client.h>

#include <optional>

#include "base/compiler_specific.h"
#include "base/debug/debugger.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/immediate_crash.h"
#include "base/lazy_instance.h"
#include "base/logging.h"
#include "base/message_loop/message_pump_type.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_executor.h"
#include "base/time/time.h"
#include "base/win/access_token.h"
#include "base/win/wrl_module.h"
#include "remoting/base/auto_thread_task_runner.h"
#include "remoting/host/base/host_exit_codes.h"
#include "remoting/host/win/hang_watchdog.h"
#include "remoting/host/win/rdp_desktop_session.h"
#include "remoting/host/win/rdp_desktop_session_class_factory.h"

namespace remoting {

namespace {

// If the main thread stops running tasks for about this long, e.g. because the
// RDP ActiveX control is hung, the process crashes itself.
constexpr base::TimeDelta kHangTimeout = base::Seconds(30);

// How often the main thread records a heartbeat and the watchdog thread checks
// it.
constexpr base::TimeDelta kHeartbeatInterval = base::Seconds(5);
static_assert(kHeartbeatInterval < kHangTimeout);

// Run on the watchdog thread. Crashes the process rather than terminating it,
// so that a crash dump captures the stack of the hung main thread.
void CrashHungProcess() {
  // Breaking into a debugger or stepping stops the main thread from running
  // tasks while `base::LiveTicks` keeps advancing, which looks like a hang.
  if (base::debug::BeingDebugged()) {
    return;
  }
  LOG(ERROR) << "The main thread has been hung for about " << kHangTimeout
             << ", crashing the RDP desktop session process.";
  base::ImmediateCrash();
}

// Holds a reference to the task runner used by the module.
base::LazyInstance<scoped_refptr<AutoThreadTaskRunner>>::Leaky
    g_module_task_runner = LAZY_INSTANCE_INITIALIZER;

std::optional<base::win::AccessToken> OpenCurrentProcessToken(
    ACCESS_MASK desired_access) {
  std::optional<base::win::AccessToken> token =
      base::win::AccessToken::FromCurrentProcess(/*impersonation=*/false,
                                                 desired_access);
  if (!token) {
    PLOG(ERROR) << "AccessToken::FromCurrentProcess("
                << base::StringPrintf("0x%lx", desired_access) << ") failed";
  }
  return token;
}

// Lowers the token integrity level such that it does not exceed `max_level`.
// `max_level` is expected to be one of SECURITY_MANDATORY_XXX constants.
bool LowerProcessIntegrityLevelWithOpener(
    DWORD max_level,
    const ProcessTokenOpener& open_token) {
  // Query the current integrity level with TOKEN_QUERY only first so this
  // function is idempotent when the process is already at or below `max_level`
  // (e.g., when called again in RdpDesktopSessionMain() after HostMain()
  // lowered IL, at which point opening the token for write access fails with
  // ERROR_ACCESS_DENIED under Mandatory Integrity Control).
  std::optional<base::win::AccessToken> query_token = open_token.Run(0);
  if (!query_token) {
    return false;
  }

  DWORD current_level = query_token->IntegrityLevel();
  if (current_level == MAXDWORD) {
    PLOG(ERROR) << "Failed to get the mandatory label";
    return false;
  }

  if (current_level <= max_level) {
    return true;
  }

  // Only request TOKEN_ADJUST_DEFAULT when lowering is actually needed.
  std::optional<base::win::AccessToken> adjust_token =
      open_token.Run(TOKEN_ADJUST_DEFAULT);
  if (!adjust_token) {
    return false;
  }

  if (!adjust_token->SetIntegrityLevel(max_level)) {
    PLOG(ERROR) << "Failed to set the mandatory label";
    return false;
  }

  return true;
}

bool LowerProcessIntegrityLevel(DWORD max_level) {
  return LowerProcessIntegrityLevelWithOpener(
      max_level, base::BindRepeating(&OpenCurrentProcessToken));
}

class WRLModule
    : public Microsoft::WRL::Module<Microsoft::WRL::OutOfProc, WRLModule> {
 public:
  STDMETHODIMP_(unsigned long) DecrementObjectCount() override {
    unsigned long count = Module::DecrementObjectCount();
    if (count == 0) {
      OnModuleReleased();
    }
    return count;
  }

 private:
  void OnModuleReleased() {
    // Stop accepting activations.
    HRESULT hr = CoSuspendClassObjects();
    CHECK(SUCCEEDED(hr));

    // Release the message loop reference, causing the message loop to exit.
    g_module_task_runner.Get() = nullptr;
  }
};

}  // namespace

ChromotingModule::ChromotingModule() {
  if (!com_initializer_.Succeeded()) {
    return;
  }

  WRLModule::Create();
}

ChromotingModule::~ChromotingModule() {
  if (!com_initializer_.Succeeded()) {
    return;
  }

  WRLModule::GetModule().Terminate();
}

// static
scoped_refptr<AutoThreadTaskRunner> ChromotingModule::task_runner() {
  return g_module_task_runner.Get();
}

bool ChromotingModule::Run() {
  // Don't do anything if COM initialization failed.
  if (!com_initializer_.Succeeded()) {
    return false;
  }

  Microsoft::WRL::ComPtr<IClassFactory> factory =
      Microsoft::WRL::Make<RdpDesktopSessionFactory>();
  if (!factory) {
    LOG(ERROR) << "Failed to create class factory.";
    return false;
  }

  // Arrange to run |main_task_executor| until no components depend on it.
  base::SingleThreadTaskExecutor main_task_executor(base::MessagePumpType::UI);
  base::RunLoop run_loop;
  g_module_task_runner.Get() = new AutoThreadTaskRunner(
      main_task_executor.task_runner(), run_loop.QuitClosure());

  auto& wrl_module = WRLModule::GetModule();
  IID class_id = __uuidof(RdpDesktopSession);
  IClassFactory* factory_ptr = factory.Get();
  DWORD cookie = 0;
  HRESULT hr = wrl_module.RegisterCOMObject(nullptr, &class_id, &factory_ptr,
                                            &cookie, 1);
  if (FAILED(hr)) {
    LOG(ERROR) << "Failed to register class objects, result=0x" << std::hex
               << hr << std::dec << ".";
    return false;
  }

  // Crash the process if the main thread stops running tasks, e.g. because the
  // RDP ActiveX control is hung. The heartbeat timer posts to
  // `main_task_executor`'s task runner rather than the module's
  // AutoThreadTaskRunner, so it doesn't keep the run loop alive.
  {
    HangWatchdog hang_watchdog(kHangTimeout, kHeartbeatInterval,
                               base::BindRepeating(&CrashHungProcess));

    // Run the loop until the module lock counter reaches zero.
    run_loop.Run();
  }

  // Unregister class objects.
  hr = wrl_module.UnregisterCOMObject(nullptr, &cookie, 1);
  if (FAILED(hr)) {
    LOG(ERROR) << "Failed to unregister class objects, result=0x" << std::hex
               << hr << std::dec << ".";
    return false;
  }

  return true;
}

bool LowerRdpProcessIntegrityLevel() {
  // Lower the integrity level to medium, which is the lowest level at which
  // the RDP ActiveX control can run.
  return LowerProcessIntegrityLevel(SECURITY_MANDATORY_MEDIUM_RID);
}

bool LowerProcessIntegrityLevelForTesting(DWORD max_level) {
  return LowerProcessIntegrityLevel(max_level);
}

bool LowerProcessIntegrityLevelForTesting(
    DWORD max_level,
    const ProcessTokenOpener& open_token) {
  return LowerProcessIntegrityLevelWithOpener(max_level, open_token);
}

// RdpClient entry point.
int RdpDesktopSessionMain() {
  // HostMain() lowers IL before Crashpad initialization; keep this idempotent
  // call as defense in depth.
  if (!LowerRdpProcessIntegrityLevel()) {
    return kInitializationFailed;
  }

  ChromotingModule chromoting_module;
  return chromoting_module.Run() ? kSuccessExitCode : kInitializationFailed;
}

}  // namespace remoting
