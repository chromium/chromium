// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LIFETIME_BROWSER_SHUTDOWN_H_
#define CHROME_BROWSER_LIFETIME_BROWSER_SHUTDOWN_H_

#include <stdint.h>

#include <optional>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include <string>
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

class PrefRegistrySimple;

namespace base {
class CommandLine;
}  // namespace base

namespace chrome {
enum class RestartReason;
}  // namespace chrome

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
namespace base {
class DictValue;
}  // namespace base

namespace features {

// Controls recording pending restart reasons, shutdown snapshots, and
// Startup.RestartReason telemetry on Desktop. Enabled by default once startup
// classification is wired; serves as a server-side kill switch.
BASE_DECLARE_FEATURE(kRecordStartupRestartReason);

}  // namespace features
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace browser_shutdown {

#if !BUILDFLAG(IS_ANDROID)

// The type of restart to perform during shutdown; see ShutdownPostThreadsStop.
enum class RestartMode {
  // Do not restart the browser.
  kNoRestart,

  // Restart the browser. This is typically used in conjunction with the
  // prefs::kWasRestarted Local State preference to restore the user's browsing
  // session. Regardless of whether or not prefs::kWasRestarted is used,
  // single-use switches (e.g., --app) and any URLs are stripped from the
  // command line.
  kRestartLastSession,

  // Restart the browser into the background. The browser will appear in the
  // system tray without opening any browser windows. This has no effect if
  // |RESTART| is not also set.
  kRestartInBackground,

  // Restart the browser using the original command line. This is useful in
  // cases where startup was interrupted and will continue in the new process.
  // Restart loops are prevented by adding switches::kRelaunched to the command
  // line of the new process.
  kRestartThisSession,
};

#endif  // !BUILDFLAG(IS_ANDROID)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ShutdownType {
  // An uninitialized value.
  kNotValid = 0,
  // The last browser window was closed.
  kWindowClose = 1,
  // The user clicked on the Exit menu item.
  kBrowserExit = 2,
  // User logoff or system shutdown.
  kEndSession = 3,
  // Exit without onbeforeunload or in-progress download prompts.
  kSilentExit = 4,
  // The browser process is exiting but not by a user action. These exit paths
  // can happen with early exit paths where the browser main is not executed.
  kOtherExit = 5,
  kMaxValue = kOtherExit
};

void RegisterPrefs(PrefRegistrySimple* registry);

// Called when the browser starts shutting down so that we can measure shutdown
// time.
void OnShutdownStarting(ShutdownType type);

// Returns true if OnShutdownStarting has been called to note that shutdown has
// started.
// TODO (crbug.com/40160014): Make this work in sync with
// BrowserProcessImpl::IsShuttingDown.
bool HasShutdownStarted();

// Returns true if OnShutdownStarting has been called and unload handlers (e.g.,
// an in-progress download or a page's beforeunload handler) should be ignored.
// This is true for kEndSession and kSilentExit shutdown types.
bool ShouldIgnoreUnloadHandlers();

// Returns true if OnShutdownStarting has been called and renderer processes
// should be fast-killed without waiting for unload handlers, workers, or
// keep-alive requests. This is only enabled on ChromeOS, where session_manager
// enforces a 3 s SIGTERM timeout across both ShouldIgnoreUnloadHandlers() and
// kBrowserExit (reached from ExitIgnoreUnloadHandlers() when all browsers are
// closeable).
bool ShouldFastShutdownRenderers();

// Get the current shutdown type.
ShutdownType GetShutdownType();

#if !BUILDFLAG(IS_ANDROID)
// Performs the shutdown tasks that need to be done before
// BrowserProcess and the various threads go away.
//
// Returns the type of restart to perform.
RestartMode ShutdownPreThreadsStop();

// Records the shutdown retrics.
void RecordShutdownMetrics();

// Records the shutdown related prefs, and returns the type of restart to
// perform on exit.
RestartMode RecordShutdownInfoPrefs();

// Performs the remaining shutdown tasks after all threads but the
// main thread have been stopped.  This includes deleting g_browser_process.
void ShutdownPostThreadsStop(RestartMode restart_mode);
#endif

#if BUILDFLAG(IS_CHROMEOS)
// Ordered browser shutdown phases on ChromeOS, used for the
// `cros-shutdown-phase` crash key and `Shutdown.ChromeOS.PhaseDuration.*`
// histograms.
enum class ShutdownPhase {
  kNotStarted = 0,
  kClosingBrowsers = 1,
  kAshPreShell = 2,
  kAshShell = 3,
  kBrowserProcess = 4,
  kAshPostProfile = 5,
  kStoppingThreads = 6,
  kPostDestroyThreads = 7,
  kDone = 8,
};

// Records the duration of the previous shutdown phase (if any), updates the
// `cros-shutdown-phase` crash key to `phase`, and records the cumulative
// milliseconds elapsed since the first phase transition in
// `cros-shutdown-elapsed-ms`.
void SetShutdownPhase(ShutdownPhase phase);

ShutdownPhase GetShutdownPhaseForTesting();

// Trigger that initiated browser shutdown on ChromeOS, recorded in the
// `cros-shutdown-trigger` crash key. Unlike `shutdown-type` (which reflects
// whether browsers were closeable when `ExitIgnoreUnloadHandlers` ran), this
// distinguishes user logout, restart-to-apply-flags, external SIGTERM, and
// other shutdown paths (such as last-window close or DevTools Browser.close).
enum class ShutdownTrigger {
  kNotSet = 0,
  kLogout = 1,
  kSigterm = 2,
  kRestartFlags = 3,
  kOther = 4,
};

// Sets the `cros-shutdown-trigger` crash key on the first call during a
// shutdown sequence; subsequent calls are ignored so an earlier explicit
// trigger (`kLogout` or `kRestartFlags`) is not overwritten when
// `session_manager` follows up with SIGTERM.
void SetShutdownTrigger(ShutdownTrigger trigger);

ShutdownTrigger GetShutdownTriggerForTesting();

// Returns true when `ChromeBrowserMainPartsAsh::PostDestroyThreads()` can
// terminate the process immediately after `ShutdownPhase::kDone`, skipping
// `AtExitManager`, `exit()` handlers, and static destructors. Must be called
// while `MetricsService` is still active so `kExitAtShutdownDone` activates in
// UMA.
bool ShouldTerminateAtShutdownDone(bool is_integration_test,
                                   int result_code,
                                   const base::CommandLine& command_line);
#endif  // BUILDFLAG(IS_CHROMEOS)

// There are various situations where the browser process should continue to
// run after the last browser window has closed - the Mac always continues
// running until the user explicitly quits, and on Windows/Linux the application
// should not shutdown when the last browser window closes if there are any
// BackgroundContents running.
// When the user explicitly chooses to shutdown the app (via the "Exit" or
// "Quit" menu items) BrowserList will call SetTryingToQuit() to tell itself to
// initiate a shutdown when the last window closes.
// If the quit is aborted, then the flag should be reset.

// This is a low-level mutator; in general, don't call SetTryingToQuit(true),
// except from appropriate places in BrowserList. To quit, use usual means,
// e.g., using |chrome_browser_application_mac::Terminate()| on the Mac, or
// |BrowserList::CloseAllWindowsAndExit()| on other platforms. To stop quitting,
// use |chrome_browser_application_mac::CancelTerminate()| on the Mac; other
// platforms can call SetTryingToQuit(false) directly.
void SetTryingToQuit(bool quitting);

// General accessor.
bool IsTryingToQuit();

// Stages the reason for an in-flight restart in memory; it is only committed
// to Local State in `RecordShutdownInfoPrefs()` so aborted restarts never
// dirty Local State on disk. No-op outside Windows, macOS, and Linux.
void SetPendingRestartReason(chrome::RestartReason reason);

// Clears any pending restart reason stored in memory. Persisted Local State
// cleanup is handled in `RecordShutdownInfoPrefs()`. No-op outside Windows,
// macOS, and Linux.
void ClearPendingRestartReason();

// Returns the currently pending restart reason stored in memory for testing.
// Always returns `std::nullopt` outside Windows, macOS, and Linux.
std::optional<chrome::RestartReason> GetPendingRestartReasonForTesting();

// Records that the OS session is ending so shutdown metadata reflects the
// session end instead of an in-flight restart or clean quit. No-op outside
// Windows, macOS, and Linux.
void OnSessionEnding();

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Minimal metadata captured when Desktop Chrome commits to shutting down,
// persisted in Local State (`prefs::kShutdownSnapshot`) and consumed on the
// next startup to classify the restart.
struct ShutdownSnapshot {
  std::string previous_version;
  bool clean_quit = false;
  bool is_os_shutdown = false;
};

// Serializes `snapshot` into a Local State dictionary.
base::DictValue ShutdownSnapshotToDict(const ShutdownSnapshot& snapshot);

// Deserializes a Local State dictionary into a `ShutdownSnapshot`, falling back
// to defaults for missing or malformed fields.
ShutdownSnapshot ShutdownSnapshotFromDict(const base::DictValue& dict);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
// Marks whether termination is driven by GUI macOS logout or reboot. Needed
// because `NSWorkspaceWillPowerOffNotification` routes through
// `CloseAllBrowsersAndQuit()` instead of `chrome::SessionEnding()`, whereas
// `launchd` `SIGTERM` still flows through `chrome::SessionEnding()`.
void SetIsOsShutdown(bool is_os_shutdown);

// Returns whether macOS OS shutdown state is currently set for testing.
bool IsOsShutdownForTesting();
#endif  // BUILDFLAG(IS_MAC)

// Allows setting a fake shutdown type for testing purposes.
base::AutoReset<ShutdownType> SetShutdownTypeForTesting(
    ShutdownType shutdown_type);

// Allows resetting the shutdown globals for testing purposes.
void ResetShutdownGlobalsForTesting();

}  // namespace browser_shutdown

#endif  // CHROME_BROWSER_LIFETIME_BROWSER_SHUTDOWN_H_
