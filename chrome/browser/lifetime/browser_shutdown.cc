// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/browser_shutdown.h"

#include <stdint.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/clang_profiling_buildflags.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/thread_pool.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "build/config/compiler/compiler_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/buildflags.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "components/crash/core/common/crash_key.h"
#include "components/metrics/metrics_service.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/tracing/common/tracing_switches.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/tracing_controller.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_switches.h"
#include "printing/buildflags/buildflags.h"
#include "rlz/buildflags/buildflags.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/first_run/upgrade_util_win.h"
#include "chrome/browser/win/browser_util.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_result_codes.h"
#include "chrome/common/chrome_switches.h"
#include "content/public/browser/browser_main_runner.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include <string_view>

#include "base/values.h"
#include "chrome/browser/headless/headless_mode_util.h"  // nogncheck
#include "chrome/common/chrome_constants.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/first_run/upgrade_util.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "base/sanitizer_buildflags.h"
#include "chrome/browser/ash/boot_times_recorder/boot_times_recorder.h"
#include "chrome/browser/lifetime/application_lifetime_chromeos.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"  // nogncheck
#include "chrome/browser/ui/tabs/tab_strip_model.h"  // nogncheck
#include "content/public/common/result_codes.h"
#include "partition_alloc/buildflags.h"
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
#include "base/allocator/partition_alloc_features.h"
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_BACKGROUND_MODE)
#include "chrome/browser/background/extensions/background_mode_manager.h"
#endif

#if BUILDFLAG(ENABLE_RLZ)
#include "components/rlz/rlz_tracker.h"  // nogncheck crbug.com/40147906
#endif

#if BUILDFLAG(CLANG_PROFILING_INSIDE_SANDBOX) && BUILDFLAG(CLANG_PGO_PROFILING)
#include "base/run_loop.h"
#include "content/public/browser/profiling_utils.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
namespace features {

BASE_FEATURE(kRecordStartupRestartReason, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace features
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace browser_shutdown {
namespace {

// Whether the browser is trying to quit (e.g., Quit chosen from menu).
bool g_trying_to_quit = false;

base::Time* g_shutdown_started = nullptr;
ShutdownType g_shutdown_type = ShutdownType::kNotValid;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
constexpr char kShutdownSnapshotPreviousVersionKey[] = "previous_version";
constexpr char kShutdownSnapshotCleanQuitKey[] = "clean_quit";
constexpr char kShutdownSnapshotIsOsShutdownKey[] = "is_os_shutdown";

std::optional<chrome::RestartReason> g_pending_restart_reason;

// Tracks OS session-end intent separately from `g_shutdown_type` because:
// (1) `OnShutdownStarting()` ignores subsequent calls, so a late
// `SessionEnding()` interrupting an in-flight quit or restart cannot update
// `g_shutdown_type`; and
// (2) macOS GUI power-off routes through `NSWorkspaceWillPowerOffNotification`
// and `CloseAllBrowsersAndQuit()` (recorded via `SetIsOsShutdown()`), whereas
// `chrome::SessionEnding()` handles OS session-end signals across Windows,
// macOS, and Linux uniformly.
bool g_is_os_shutdown = false;

// Tracks what shutdown metadata has already been written in this process.
// `RecordShutdownInfoPrefs()` can run more than once during one shutdown (for
// example, normal teardown followed by an interrupting OS shutdown, or a
// repeated call after `kRestartLastSessionOnShutdown` was cleared), so this
// state prevents overwriting a recorded restart or OS-shutdown snapshot on
// repeated calls without reading the pref back from Local State.
enum class ShutdownMetadataState {
  kNotRecorded,
  kRecorded,
  kOsShutdownRecorded,
};
ShutdownMetadataState g_shutdown_metadata_state =
    ShutdownMetadataState::kNotRecorded;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_CHROMEOS)
ShutdownPhase g_shutdown_phase = ShutdownPhase::kNotStarted;
base::TimeTicks g_shutdown_phase_started;
base::TimeTicks g_shutdown_started_ticks;
ShutdownTrigger g_shutdown_trigger = ShutdownTrigger::kNotSet;
#endif  // BUILDFLAG(IS_CHROMEOS)

const char* ToShutdownTypeString(ShutdownType type) {
  switch (type) {
    case ShutdownType::kNotValid:
      NOTREACHED();
    case ShutdownType::kWindowClose:
      return "close";
    case ShutdownType::kBrowserExit:
      return "exit";
    case ShutdownType::kEndSession:
      return "end";
    case ShutdownType::kSilentExit:
      return "silent_exit";
    case ShutdownType::kOtherExit:
      return "other_exit";
  }
  return "";
}

#if BUILDFLAG(IS_CHROMEOS)
const char* ToShutdownPhaseCrashKeyString(ShutdownPhase phase) {
  switch (phase) {
    case ShutdownPhase::kNotStarted:
      NOTREACHED();
    case ShutdownPhase::kClosingBrowsers:
      return "closing-browsers";
    case ShutdownPhase::kAshPreShell:
      return "ash-pre-shell";
    case ShutdownPhase::kAshShell:
      return "ash-shell";
    case ShutdownPhase::kBrowserProcess:
      return "browser-process";
    case ShutdownPhase::kAshPostProfile:
      return "ash-post-profile";
    case ShutdownPhase::kStoppingThreads:
      return "stopping-threads";
    case ShutdownPhase::kPostDestroyThreads:
      return "post-destroy-threads";
    case ShutdownPhase::kDone:
      return "done";
  }
  NOTREACHED();
}

const char* GetShutdownPhaseHistogramName(ShutdownPhase phase) {
  switch (phase) {
    case ShutdownPhase::kNotStarted:
    case ShutdownPhase::kDone:
      return nullptr;
    case ShutdownPhase::kClosingBrowsers:
      return "Shutdown.ChromeOS.PhaseDuration.ClosingBrowsers";
    case ShutdownPhase::kAshPreShell:
      return "Shutdown.ChromeOS.PhaseDuration.AshPreShell";
    case ShutdownPhase::kAshShell:
      return "Shutdown.ChromeOS.PhaseDuration.AshShell";
    case ShutdownPhase::kBrowserProcess:
      return "Shutdown.ChromeOS.PhaseDuration.BrowserProcess";
    case ShutdownPhase::kAshPostProfile:
      return "Shutdown.ChromeOS.PhaseDuration.AshPostProfile";
    case ShutdownPhase::kStoppingThreads:
      return "Shutdown.ChromeOS.PhaseDuration.StoppingThreads";
    case ShutdownPhase::kPostDestroyThreads:
      return "Shutdown.ChromeOS.PhaseDuration.PostDestroyThreads";
  }
  NOTREACHED();
}

const char* ToShutdownTriggerCrashKeyString(ShutdownTrigger trigger) {
  switch (trigger) {
    case ShutdownTrigger::kNotSet:
      NOTREACHED();
    case ShutdownTrigger::kLogout:
      return "logout";
    case ShutdownTrigger::kSigterm:
      return "sigterm";
    case ShutdownTrigger::kRestartFlags:
      return "restart-flags";
    case ShutdownTrigger::kOther:
      return "other";
  }
  NOTREACHED();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

// Utility function to verify that globals are accessed on the UI/Main thread.
void CheckAccessedOnCorrectThread() {
  // Some APIs below are accessed after UI thread has been torn down, so cater
  // for both situations here.
  // TODO(crbug.com/584626681): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(
      content::BrowserThread::CurrentlyOn(content::BrowserThread::UI) ||
      !content::BrowserThread::IsThreadInitialized(content::BrowserThread::UI));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
bool IsOsShutdown() {
  return g_is_os_shutdown || g_shutdown_type == ShutdownType::kEndSession;
}

void UpdatePendingRestartReasonPref(PrefService* prefs,
                                    RestartMode restart_mode,
                                    bool is_os_shutdown,
                                    bool is_clean_quit) {
  if (is_os_shutdown) {
    g_pending_restart_reason.reset();
    prefs->ClearPref(prefs::kPendingRestartReason);
  } else if (restart_mode != RestartMode::kNoRestart) {
    if (base::FeatureList::IsEnabled(features::kRecordStartupRestartReason) &&
        g_pending_restart_reason.has_value()) {
      prefs->SetInteger(prefs::kPendingRestartReason,
                        static_cast<int>(*g_pending_restart_reason));
      g_pending_restart_reason.reset();
    } else {
      g_pending_restart_reason.reset();
      prefs->ClearPref(prefs::kPendingRestartReason);
    }
  } else if (g_shutdown_metadata_state == ShutdownMetadataState::kNotRecorded &&
             (is_clean_quit || g_shutdown_type == ShutdownType::kSilentExit)) {
    // Clear any stale pref on a normal non-restart browser exit so it cannot
    // leak into a future session.
    g_pending_restart_reason.reset();
    prefs->ClearPref(prefs::kPendingRestartReason);
  } else {
    // Only clear in-memory state on early non-browser exits (`kNotValid` /
    // `kOtherExit`) or repeated calls so an unconsumed or just-written pref is
    // preserved.
    g_pending_restart_reason.reset();
  }
}

void RecordShutdownSnapshotPref(PrefService* prefs,
                                RestartMode restart_mode,
                                bool is_os_shutdown,
                                bool is_clean_quit) {
  if (!base::FeatureList::IsEnabled(features::kRecordStartupRestartReason)) {
    return;
  }

  if (is_os_shutdown) {
    if (g_shutdown_metadata_state !=
        ShutdownMetadataState::kOsShutdownRecorded) {
      ShutdownSnapshot snapshot{
          .previous_version = chrome::kChromeVersion,
          .clean_quit = false,
          .is_os_shutdown = true,
      };
      prefs->SetDict(prefs::kShutdownSnapshot,
                     ShutdownSnapshotToDict(snapshot));
      g_shutdown_metadata_state = ShutdownMetadataState::kOsShutdownRecorded;
    }
    return;
  }

  if (g_shutdown_metadata_state == ShutdownMetadataState::kNotRecorded &&
      (restart_mode != RestartMode::kNoRestart || is_clean_quit)) {
    ShutdownSnapshot snapshot{
        .previous_version = chrome::kChromeVersion,
        .clean_quit = is_clean_quit,
        .is_os_shutdown = false,
    };
    prefs->SetDict(prefs::kShutdownSnapshot, ShutdownSnapshotToDict(snapshot));
    g_shutdown_metadata_state = ShutdownMetadataState::kRecorded;
  }
}

void RecordDesktopShutdownMetadata(PrefService* prefs,
                                   RestartMode restart_mode) {
  // `chrome --headless` runs the full browser process and Local State, so
  // automated headless runs sharing a user data directory must not overwrite
  // unconsumed shutdown state.
  if (headless::IsHeadlessMode()) {
    return;
  }

  const bool is_os_shutdown = IsOsShutdown();

  // Require an explicit quit or window-close signal so early startup exits
  // (such as `--list-apps` or EULA refusal) and silent exits do not record a
  // clean user quit.
  const bool is_user_or_window_exit =
      g_trying_to_quit || g_shutdown_type == ShutdownType::kWindowClose ||
      g_shutdown_type == ShutdownType::kBrowserExit;
  const bool is_clean_quit =
      !is_os_shutdown && restart_mode == RestartMode::kNoRestart &&
      g_shutdown_type != ShutdownType::kSilentExit && is_user_or_window_exit;

  UpdatePendingRestartReasonPref(prefs, restart_mode, is_os_shutdown,
                                 is_clean_quit);
  RecordShutdownSnapshotPref(prefs, restart_mode, is_os_shutdown,
                             is_clean_quit);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

}  // namespace

void RegisterPrefs(PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(prefs::kRestartLastSessionOnShutdown, false);
  registry->RegisterBooleanPref(prefs::kRestartInBackgroundOnShutdown, false);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  registry->RegisterIntegerPref(prefs::kPendingRestartReason, -1);
  registry->RegisterDictionaryPref(prefs::kShutdownSnapshot);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
}

void OnShutdownStarting(ShutdownType type) {
  CheckAccessedOnCorrectThread();
  if (g_shutdown_type != ShutdownType::kNotValid) {
    return;
  }

  static crash_reporter::CrashKeyString<11> shutdown_type_key("shutdown-type");
  shutdown_type_key.Set(ToShutdownTypeString(type));

#if BUILDFLAG(IS_CHROMEOS)
  SetShutdownTrigger(ShutdownTrigger::kOther);
  SetShutdownPhase(ShutdownPhase::kClosingBrowsers);
#endif  // BUILDFLAG(IS_CHROMEOS)

  g_shutdown_type = type;
  // For now, we're only counting the number of renderer processes
  // since we can't safely count the number of plugin processes from this
  // thread, and we'd really like to avoid anything which might add further
  // delays to shutdown time.
  CHECK(!g_shutdown_started, base::NotFatalUntil::M161);
  g_shutdown_started = new base::Time(base::Time::Now());

  // Start flushing cookies and storage partitions asynchronously so network
  // and DOMStorage persistence runs in parallel with browser and profile
  // teardown instead of blocking BrowserProcessIOThread::ProcessHostCleanUp().
  if (g_browser_process && g_browser_process->profile_manager()) {
    for (Profile* profile :
         g_browser_process->profile_manager()->GetLoadedProfiles()) {
      profile->ForEachLoadedStoragePartition(
          [](content::StoragePartition* partition) {
            partition->GetCookieManagerForBrowserProcess()->FlushCookieStore(
                base::NullCallback());
            partition->Flush();
          });
    }
  }

  // TODO(crbug.com/469788783):  Coverage builds appear to work without this. Check
  // if this is still needed for PGO.
#if BUILDFLAG(CLANG_PROFILING_INSIDE_SANDBOX) && BUILDFLAG(CLANG_PGO_PROFILING)
  // Wait for all the child processes to dump their profiling data without
  // blocking the main thread.
  if (base::SingleThreadTaskRunner::HasCurrentDefault()) {
    base::RunLoop nested_run_loop(base::RunLoop::Type::kNestableTasksAllowed);
    content::AskAllChildrenToDumpProfilingData(nested_run_loop.QuitClosure());
    nested_run_loop.Run();
  }
#endif

  // Call FastShutdown on all of the RenderProcessHosts.  This will be
  // a no-op in some cases, so we still need to go through the normal
  // shutdown path for the ones that didn't exit here.
  if (g_browser_process) {
#if BUILDFLAG(IS_CHROMEOS)
    int tab_count = 0;
    // GlobalFeatures is null in unit tests using a bare TestingBrowserProcess.
    if (g_browser_process->GetFeatures() &&
        GlobalBrowserCollection::GetInstance()) {
      GlobalBrowserCollection::GetInstance()->ForEach(
          [&tab_count](BrowserWindowInterface* browser) {
            if (const TabStripModel* tab_strip_model =
                    browser->GetTabStripModel()) {
              tab_count += tab_strip_model->count();
            }
            return true;
          });
    }
    base::UmaHistogramCounts1000("Shutdown.ChromeOS.TabsAtShutdown", tab_count);
    int renderer_count = 0;
#endif  // BUILDFLAG(IS_CHROMEOS)
    const bool fast_shutdown = ShouldFastShutdownRenderers();
    // `FastShutdownIfPossible()` runs observers synchronously, which may
    // create new RenderProcessHosts. Since that isn't allowed while iterating
    // over all hosts, collect their IDs first.
    std::vector<content::ChildProcessId> process_ids;
    for (content::RenderProcessHost::iterator i(
             content::RenderProcessHost::AllHostsIterator());
         !i.IsAtEnd(); i.Advance()) {
      process_ids.push_back(i.GetCurrentValue()->GetID());
    }
    for (content::ChildProcessId id : process_ids) {
      content::RenderProcessHost* rph = content::RenderProcessHost::FromID(id);
      if (!rph) {
        continue;
      }
#if BUILDFLAG(IS_CHROMEOS)
      if (rph->IsInitializedAndNotDead()) {
        ++renderer_count;
      }
#endif  // BUILDFLAG(IS_CHROMEOS)
      rph->FastShutdownIfPossible(
          /*page_count=*/0,
          /*skip_unload_handlers=*/fast_shutdown,
          /*ignore_workers=*/fast_shutdown,
          /*ignore_keep_alive=*/fast_shutdown,
          /*ignore_pending_reuse=*/fast_shutdown);
    }
#if BUILDFLAG(IS_CHROMEOS)
    base::UmaHistogramCounts100("Shutdown.ChromeOS.RenderersAtShutdown",
                                renderer_count);
#endif  // BUILDFLAG(IS_CHROMEOS)
  }
}

bool HasShutdownStarted() {
  CheckAccessedOnCorrectThread();
  return g_shutdown_type != ShutdownType::kNotValid;
}

bool ShouldIgnoreUnloadHandlers() {
  CheckAccessedOnCorrectThread();
  return g_shutdown_type == ShutdownType::kEndSession ||
         g_shutdown_type == ShutdownType::kSilentExit;
}

bool ShouldFastShutdownRenderers() {
  CheckAccessedOnCorrectThread();
#if BUILDFLAG(IS_CHROMEOS)
  return ShouldIgnoreUnloadHandlers() ||
         g_shutdown_type == ShutdownType::kBrowserExit;
#else
  return false;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

ShutdownType GetShutdownType() {
  CheckAccessedOnCorrectThread();
  return g_shutdown_type;
}

#if !BUILDFLAG(IS_ANDROID)
RestartMode ShutdownPreThreadsStop() {
#if BUILDFLAG(IS_CHROMEOS)
  SetShutdownPhase(ShutdownPhase::kBrowserProcess);
  ash::BootTimesRecorder::Get()->AddLogoutTimeMarker("BrowserShutdownStarted",
                                                     false);
#endif

  // WARNING: During logoff/shutdown (WM_ENDSESSION) we may not have enough
  // time to get here. If you have something that *must* happen on end session,
  // consider putting it in BrowserProcessImpl::EndSession.
  metrics::MetricsService* metrics = g_browser_process->metrics_service();
  if (metrics) {
    // TODO(crbug.com/40849295): LogCleanShutdown() is called earlier on in
    // shutdown. See whether this call can be removed.
    metrics->LogCleanShutdown();
  }

  RestartMode restart_mode = RecordShutdownInfoPrefs();
  g_browser_process->local_state()->CommitPendingWrite();

#if BUILDFLAG(ENABLE_RLZ)
  rlz::RLZTracker::CleanupRlz();
#endif

  return restart_mode;
}

void RecordShutdownMetrics() {
  base::UmaHistogramEnumeration("Shutdown.ShutdownType2", g_shutdown_type);

  const char* time_metric_name = nullptr;
  switch (g_shutdown_type) {
    case ShutdownType::kNotValid:
      time_metric_name = "Shutdown.NotValid.Time2";
      break;

    case ShutdownType::kSilentExit:
      time_metric_name = "Shutdown.SilentExit.Time2";
      break;

    case ShutdownType::kWindowClose:
      time_metric_name = "Shutdown.WindowClose.Time2";
      break;

    case ShutdownType::kBrowserExit:
      time_metric_name = "Shutdown.BrowserExit.Time2";
      break;

    case ShutdownType::kEndSession:
      time_metric_name = "Shutdown.EndSession.Time2";
      break;

    case ShutdownType::kOtherExit:
      time_metric_name = "Shutdown.OtherExit.Time2";
      break;
  }
  CHECK(time_metric_name, base::NotFatalUntil::M161);

  if (g_shutdown_started) {
    base::TimeDelta shutdown_delta = base::Time::Now() - *g_shutdown_started;
    base::UmaHistogramMediumTimes(time_metric_name, shutdown_delta);
  }
}

RestartMode RecordShutdownInfoPrefs() {
  CheckAccessedOnCorrectThread();
  PrefService* prefs = g_browser_process->local_state();

  // Check local state for the restart flag so we can restart the session later.
  RestartMode restart_mode = RestartMode::kNoRestart;
  if (prefs->GetBoolean(prefs::kRestartLastSessionOnShutdown)) {
    restart_mode = RestartMode::kRestartLastSession;
    prefs->ClearPref(prefs::kRestartLastSessionOnShutdown);
  }

  if (prefs->GetBoolean(prefs::kRestartInBackgroundOnShutdown)) {
    // kRestartInBackgroundOnShutdown is only supported if we are already
    // restarting the last session.
    if (restart_mode == RestartMode::kRestartLastSession) {
      restart_mode = RestartMode::kRestartInBackground;
    }
    prefs->ClearPref(prefs::kRestartInBackgroundOnShutdown);
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  RecordDesktopShutdownMetadata(prefs, restart_mode);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  return restart_mode;
}

void ShutdownPostThreadsStop(RestartMode restart_mode) {
  CheckAccessedOnCorrectThread();
  // At this point, no BrowserProcess instance should exist.
  CHECK(!g_browser_process);

  // crbug.com/40622231 - This needs to happen after the browser process object
  // goes away.
  NukeDeletedProfilesFromDisk();

#if BUILDFLAG(IS_CHROMEOS)
  ash::BootTimesRecorder::Get()->AddLogoutTimeMarker("BrowserDeleted",
                                                     /*send_to_uma=*/false);
#endif

#if BUILDFLAG(IS_WIN)
  if (!browser_util::IsBrowserAlreadyRunning() &&
      g_shutdown_type != ShutdownType::kEndSession) {
    upgrade_util::SwapNewChromeExeIfPresent();
  }
#endif

  if (restart_mode != RestartMode::kNoRestart) {
#if BUILDFLAG(IS_CHROMEOS)
    NOTIMPLEMENTED();
#else
    base::CommandLine new_cl = upgrade_util::GetRelaunchCommandLine(
        *base::CommandLine::ForCurrentProcess(), restart_mode);
#if BUILDFLAG(IS_WIN)
    // An isolated browser must communicate its need for a restart to the stub
    // via its process exit code. Select the exit code based on the flavor of
    // restart and tell the runner to return this value so that it bubbles up
    // and out of ChromeMain and is eventually returned from wWinMain.
    if (base::CommandLine::ForCurrentProcess()->HasSwitch(
            switches::kIsolated)) {
      content::BrowserMainRunner::SetOverrideResultCode(
          restart_mode == RestartMode::kRestartInBackground
              ? CHROME_RESULT_CODE_NORMAL_EXIT_RELAUNCH_BACKGROUND
              : CHROME_RESULT_CODE_NORMAL_EXIT_RELAUNCH_REQUESTED);
    }
    const bool wait_for_parent =
        base::FeatureList::IsEnabled(features::kRelaunchWaitForParentProcess);
    upgrade_util::RelaunchChromeBrowser(new_cl,
                                        /*force_breakaway_from_job=*/false,
                                        wait_for_parent);
#else
    upgrade_util::RelaunchChromeBrowser(new_cl);
#endif  // BUILDFLAG(IS_WIN)
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

#if BUILDFLAG(IS_CHROMEOS)
  chrome::StopSession();
#endif
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
void SetShutdownPhase(ShutdownPhase phase) {
  CheckAccessedOnCorrectThread();
  const base::TimeTicks now = base::TimeTicks::Now();
  if (const char* histogram_name =
          GetShutdownPhaseHistogramName(g_shutdown_phase)) {
    base::UmaHistogramMediumTimes(histogram_name,
                                  now - g_shutdown_phase_started);
  }

  g_shutdown_phase = phase;
  g_shutdown_phase_started = now;

  static crash_reporter::CrashKeyString<24> shutdown_phase_key(
      "cros-shutdown-phase");
  static crash_reporter::CrashKeyString<16> shutdown_elapsed_ms_key(
      "cros-shutdown-elapsed-ms");
  if (phase == ShutdownPhase::kNotStarted) {
    g_shutdown_started_ticks = base::TimeTicks();
    shutdown_phase_key.Clear();
    shutdown_elapsed_ms_key.Clear();
  } else {
    if (g_shutdown_started_ticks.is_null()) {
      g_shutdown_started_ticks = now;
    }
    shutdown_phase_key.Set(ToShutdownPhaseCrashKeyString(phase));
    shutdown_elapsed_ms_key.Set(base::NumberToString(
        (now - g_shutdown_started_ticks).InMilliseconds()));
  }
}

ShutdownPhase GetShutdownPhaseForTesting() {
  CheckAccessedOnCorrectThread();
  return g_shutdown_phase;
}

void SetShutdownTrigger(ShutdownTrigger trigger) {
  CheckAccessedOnCorrectThread();
  static crash_reporter::CrashKeyString<16> shutdown_trigger_key(
      "cros-shutdown-trigger");
  if (trigger == ShutdownTrigger::kNotSet) {
    g_shutdown_trigger = ShutdownTrigger::kNotSet;
    shutdown_trigger_key.Clear();
    return;
  }
  if (g_shutdown_trigger != ShutdownTrigger::kNotSet) {
    return;
  }
  g_shutdown_trigger = trigger;
  shutdown_trigger_key.Set(ToShutdownTriggerCrashKeyString(trigger));
}

ShutdownTrigger GetShutdownTriggerForTesting() {
  CheckAccessedOnCorrectThread();
  return g_shutdown_trigger;
}

bool ShouldTerminateAtShutdownDone(bool is_integration_test,
                                   int result_code,
                                   const base::CommandLine& command_line) {
  CheckAccessedOnCorrectThread();
  if constexpr (BUILDFLAG(USING_SANITIZER) || BUILDFLAG(USE_CLANG_COVERAGE)) {
    return false;
  }
  // Check `--test-type` in addition to `is_integration_test` because spawned
  // browser-test child processes pass `--test-type` with
  // `is_integration_test == false`.
  if (is_integration_test || command_line.HasSwitch(switches::kTestType) ||
      result_code != content::RESULT_CODE_NORMAL_EXIT ||
      !HasShutdownStarted()) {
    return false;
  }
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  // Stand down when DanglingPointerDetector is active so `AtExitManager` still
  // runs `CheckDanglingRawPtrBufferEmpty` (mirroring `MakeFreeNoOp()`).
  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocDanglingPtr)) {
    return false;
  }
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  return base::FeatureList::IsEnabled(ash::features::kExitAtShutdownDone);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void SetTryingToQuit(bool quitting) {
  CheckAccessedOnCorrectThread();
  g_trying_to_quit = quitting;

  if (quitting) {
    return;
  }

  // Reset the restart-related preferences. They get set unconditionally through
  // calls such as chrome::AttemptRestart(), and need to be reset if the restart
  // attempt is cancelled.
  PrefService* pref_service = g_browser_process->local_state();
  if (pref_service) {
#if !BUILDFLAG(IS_ANDROID)
    pref_service->ClearPref(prefs::kWasRestarted);
    pref_service->ClearPref(prefs::kRestartInBackgroundOnShutdown);
#endif  // !BUILDFLAG(IS_ANDROID)
    pref_service->ClearPref(prefs::kRestartLastSessionOnShutdown);
  }
#if BUILDFLAG(IS_MAC)
  SetIsOsShutdown(false);
#endif  // BUILDFLAG(IS_MAC)
  ClearPendingRestartReason();

#if BUILDFLAG(ENABLE_BACKGROUND_MODE)
  BackgroundModeManager::set_should_restart_in_background(false);
#endif  // BUILDFLAG(ENABLE_BACKGROUND_MODE)
}

bool IsTryingToQuit() {
  CheckAccessedOnCorrectThread();
  return g_trying_to_quit;
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
void SetPendingRestartReason(chrome::RestartReason reason) {
  CheckAccessedOnCorrectThread();
  g_pending_restart_reason = reason;
}

void ClearPendingRestartReason() {
  CheckAccessedOnCorrectThread();
  g_pending_restart_reason.reset();
}

std::optional<chrome::RestartReason> GetPendingRestartReasonForTesting() {
  CheckAccessedOnCorrectThread();
  return g_pending_restart_reason;
}

void OnSessionEnding() {
  CheckAccessedOnCorrectThread();
  g_is_os_shutdown = true;
  ClearPendingRestartReason();
}

base::DictValue ShutdownSnapshotToDict(const ShutdownSnapshot& snapshot) {
  base::DictValue dict;
  dict.Set(kShutdownSnapshotPreviousVersionKey, snapshot.previous_version);
  dict.Set(kShutdownSnapshotCleanQuitKey, snapshot.clean_quit);
  dict.Set(kShutdownSnapshotIsOsShutdownKey, snapshot.is_os_shutdown);
  return dict;
}

ShutdownSnapshot ShutdownSnapshotFromDict(const base::DictValue& dict) {
  ShutdownSnapshot snapshot;
  if (std::optional<std::string_view> version =
          dict.FindStr(kShutdownSnapshotPreviousVersionKey)) {
    snapshot.previous_version = std::string(*version);
  }
  snapshot.clean_quit =
      dict.FindBool(kShutdownSnapshotCleanQuitKey).value_or(false);
  snapshot.is_os_shutdown =
      dict.FindBool(kShutdownSnapshotIsOsShutdownKey).value_or(false);
  return snapshot;
}
#else
void SetPendingRestartReason(chrome::RestartReason /*reason*/) {
  CheckAccessedOnCorrectThread();
}

void ClearPendingRestartReason() {
  CheckAccessedOnCorrectThread();
}

std::optional<chrome::RestartReason> GetPendingRestartReasonForTesting() {
  CheckAccessedOnCorrectThread();
  return std::nullopt;
}

void OnSessionEnding() {
  CheckAccessedOnCorrectThread();
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC)
void SetIsOsShutdown(bool is_os_shutdown) {
  CheckAccessedOnCorrectThread();
  g_is_os_shutdown = is_os_shutdown;
}

bool IsOsShutdownForTesting() {
  CheckAccessedOnCorrectThread();
  return g_is_os_shutdown;
}
#endif  // BUILDFLAG(IS_MAC)

base::AutoReset<ShutdownType> SetShutdownTypeForTesting(
    ShutdownType shutdown_type) {
  CheckAccessedOnCorrectThread();
  return base::AutoReset<ShutdownType>(&g_shutdown_type, shutdown_type);
}

void ResetShutdownGlobalsForTesting() {
  CheckAccessedOnCorrectThread();
  if (g_shutdown_started) {
    delete g_shutdown_started;
    g_shutdown_started = nullptr;
  }

  g_trying_to_quit = false;
  g_shutdown_type = ShutdownType::kNotValid;
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  g_pending_restart_reason.reset();
  g_is_os_shutdown = false;
  g_shutdown_metadata_state = ShutdownMetadataState::kNotRecorded;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#if BUILDFLAG(IS_CHROMEOS)
  g_shutdown_phase = ShutdownPhase::kNotStarted;
  SetShutdownPhase(ShutdownPhase::kNotStarted);
  SetShutdownTrigger(ShutdownTrigger::kNotSet);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

}  // namespace browser_shutdown
