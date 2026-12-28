// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WIN_TASKBAR_MANAGER_H_
#define CHROME_BROWSER_WIN_TASKBAR_MANAGER_H_

#include <string>

#include "base/feature_list.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"

namespace browser_util {

using PinResultCallback = base::OnceCallback<void(bool)>;

// LINT.IfChange(PinAppToTaskbarChannel)
enum class PinAppToTaskbarChannel {
  kDefaultBrowserInfoBar,
  kPinToTaskbarInfoBar,
  kFirstRunExperience,
  kSettingsPage,
  kPinWebApp,
  kDefaultBrowserBubbleDialog,
  kDefaultBrowserModalDialogWithSettingsImage,
  kDefaultBrowserModalDialogWithoutSettingsImage,
  kDefaultBrowserVisualGuidedSetter,
  kOmniboxEverywhere,
  kMaxValue = kOmniboxEverywhere,
};
// LINT.ThenChange(//chrome/browser/win/taskbar_manager.cc:PinAppToTaskbarChannel)

// Functions to pin an icon for a Chrome window to the Windows taskbar, and to
// check if Chrome should offer to pin. These functions do their work on a
// dedicated background sequence, because the shell APIs they use issue
// blocking cross-process RPCs; they hop to the UI thread only for the part that
// displays the Windows pin confirmation dialog.
// The result callback is always run on the sequence that called them, however
// far the flow got before producing a result.

// Returns true if the com.microsoft.windows.taskbar.pin feature can be used.
bool PinLimitedAccessFeatureAvailable();

// When enabled, Windows 10 falls back to the legacy `IPinnedList3` shell API to
// pin a browser shortcut if `ITaskbarManager` is unavailable. This does not
// show the Windows confirmation dialog.
BASE_DECLARE_FEATURE(kWin10TaskbarPinFallback);

// When enabled, Windows 10 falls back to the legacy `IPinnedList3` shell API to
// pin a browser shortcut when `ITaskbarManager` fails with a retryable WinRT
// API error (`kCOMError` or `kTaskbarManagerError`). Kept separate from
// `kWin10TaskbarPinFallback` so it can be rolled out independently without
// activating that study on Limited-Access-Feature-enabled clients. Does not
// show the Windows confirmation dialog.
BASE_DECLARE_FEATURE(kWin10TaskbarPinFallbackOnError);

// `callback` is called with true if:
// * pinning is supported
// * the app is not currently pinned to the taskbar
// * the app's profiles are not currently pinned to the taskbar
//   (if `check_if_profiles_pinned` is true);
// false otherwise. There must be a shortcut with `app_user_model_id` in
// the start menu for pinning to be supported.
void ShouldOfferToPin(const std::wstring& app_user_model_id,
                      PinAppToTaskbarChannel channel,
                      bool check_if_profiles_pinned,
                      PinResultCallback callback);

// Pins a Chrome window to the taskbar. `app_user_model_id` is the AUMI for
// the window to pin. The user should have requested this window be pinned,
// per the Microsoft limited feature access request form.
// There must be a shortcut in the Start Menu folder with the same AUMI.
// It uses the Windows TaskbarManager method `RequestPinCurrentAppAsync`, which
// will confirm that the user wishes to pin the window to the taskbar.
void PinAppToTaskbar(const std::wstring& app_user_model_id,
                     PinAppToTaskbarChannel channel,
                     PinResultCallback callback);

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused. These values are recorded both for
// determining if Chrome can be pinned to the taskbar, and if an attempt was
// made to pin Chrome to the taskbar. Public for testing.
enum class PinResultMetric {
  // Shortcut was pinned, or we successfully determined if we should pin.
  kSuccess = 0,

  // `PinLimitedAccessFeatureAvailable` returned false and the `IPinnedList3`
  // fallback was not used.
  kFeatureNotAvailable = 1,

  // There are a number of COM calls that can fail. This is unexpected.
  kCOMError = 2,

  // Error calling ITaskbarManager method or `IPinnedList3` pin fallback.
  kTaskbarManagerError = 3,

  // Error posting async results.
  kPostAsyncResultsFailed = 4,

  // `get_IsPinningAllowed` false, or the `IPinnedList3` fallback found pinning
  // disabled by Group Policy or no matching browser shortcut.
  kPinningNotAllowed = 5,

  // Chrome already pinned to taskbar.
  kAlreadyPinned = 6,

  // Successfully called RequestPinCurrentAppAsync and the request failed.
  // This could be because the user rejected the Windows confirmation, or some
  // other internal failure.
  kPinCurrentAppFailed = 7,
  kMaxValue = kPinCurrentAppFailed,
};

namespace internal {

// Callback run once a taskbar pin flow exclusively owns the process-wide App
// User Model ID. Destroying the `base::ScopedClosureRunner` it is passed
// releases that ownership, so the flow must keep the runner alive until it is
// done with the App User Model ID.
using PinFlowCallback = base::OnceCallback<void(base::ScopedClosureRunner)>;

// Sets the process-wide App User Model ID to `app_user_model_id` and runs
// `flow` once it exclusively owns that ID.
//
// The process-wide App User Model ID is global mutable state:
// `::SetCurrentProcessExplicitAppUserModelID()` replaces a string owned by the
// shell without any internal synchronization, so overlapping updates from two
// threads corrupt the process heap. It also has to remain set for the entire
// duration of a pin flow, which spans several thread hops, because it gates
// both `ITaskbarManager::get_IsPinningAllowed()` and
// `ITaskbarManager::RequestPinCurrentAppAsync()`.
//
// This function therefore serializes pin flows: every update of the process
// App User Model ID happens on a single dedicated sequence, `flow` runs on that
// same sequence, and a flow requested while another one still owns the ID is
// queued until the other one releases it.
//
// Exposed for testing; production code should use the functions above.
void RunWithProcessAppUserModelId(const std::wstring& app_user_model_id,
                                  PinFlowCallback flow);

// Returns true if Chrome or any Chrome profile (i.e., a badged Chrome icon) is
// already pinned to the taskbar. Returns false if not pinned or upon failure.
// Must run in a COM STA.
//
// Exposed for testing; production code should use the functions above.
bool IsAnyProfilePinnedToTaskbar();

// Handles the result of `PinWithLimitedAccessFeature()`. On retryable WinRT API
// errors (`kCOMError` or `kTaskbarManagerError`), posts a retry via
// `IPinnedList3` on the pin sequence when `kWin10TaskbarPinFallbackOnError` is
// enabled for an eligible Windows 10 browser request. Otherwise runs `callback`
// with `result`.
//
// Exposed for testing; production code should use the functions above.
void OnLimitedAccessFeatureResult(
    const std::wstring& app_user_model_id,
    bool check_only,
    bool check_if_profiles_pinned,
    base::OnceCallback<void(PinResultMetric)> callback,
    PinResultMetric result);

// Returns true if the on-demand dedicated COM STA pin task runner is currently
// active.
//
// Exposed for testing; production code should use the functions above.
bool HasActivePinTaskRunnerForTesting();

}  // namespace internal

}  // namespace browser_util

#endif  // CHROME_BROWSER_WIN_TASKBAR_MANAGER_H_
