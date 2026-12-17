// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browsing_data/chrome_browsing_data_lifetime_manager_delegate.h"

#include <memory>
#include <tuple>
#include <utility>

#include "base/callback_list.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/lifetime/termination_notification.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"

namespace browsing_data {

BASE_FEATURE(kDeferClearBrowsingDataOnExitDuringChromeOSShutdown,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace browsing_data

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(BrowsingDataLifetimeChromeOSShutdownDeferral)
enum class ChromeOSShutdownDeferral {
  kNotDeferred = 0,
  kDeferredAtShutdown = 1,
  kKeepAliveReleasedAtShutdown = 2,
  kMaxValue = kKeepAliveReleasedAtShutdown,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/history/enums.xml:BrowsingDataLifetimeChromeOSShutdownDeferral)

// Returns true once ChromeOS browser shutdown or session termination has
// started. `chrome::AttemptUserExit()`, `AttemptRestartInternal()` (when an
// update is pending), and direct `SessionTerminationManager::StopSession()` or
// `Reboot()` callers begin termination before `session_manager` sends SIGTERM,
// while `HasShutdownStarted()` and `IsTryingToQuit()` are still false.
bool IsChromeOSShutdownInProgress() {
  if (browser_shutdown::HasShutdownStarted() ||
      browser_shutdown::IsTryingToQuit() ||
      ash::SessionTerminationManager::IsSendingStopRequestToSessionManager()) {
    return true;
  }
  const auto* termination_manager = ash::SessionTerminationManager::Get();
  return termination_manager && (termination_manager->IsAppTerminating() ||
                                 termination_manager->IsSessionStopping());
}

class ChromeOSOnExitDeletionHandle
    : public ChromeBrowsingDataLifetimeManagerDelegate::OnExitDeletionHandle {
 public:
  explicit ChromeOSOnExitDeletionHandle(
      base::OnceClosure on_keep_alive_released)
      : keep_alive_(std::make_unique<ScopedKeepAlive>(
            KeepAliveOrigin::BROWSING_DATA_LIFETIME_MANAGER,
            KeepAliveRestartOption::DISABLED)) {
    if (base::FeatureList::IsEnabled(
            browsing_data::
                kDeferClearBrowsingDataOnExitDuringChromeOSShutdown)) {
      on_keep_alive_released_ = std::move(on_keep_alive_released);
      // Release the keep-alive if ChromeOS shutdown begins while deletion is in
      // flight, leaving `kClearBrowsingDataOnExitDeletionPending` set so
      // `ProfileManager` redoes the deletion on next profile load.
      closing_all_browsers_subscription_ =
          chrome::AddClosingAllBrowsersCallback(base::BindRepeating(
              &ChromeOSOnExitDeletionHandle::OnClosingAllBrowsers,
              base::Unretained(this)));
      app_terminating_subscription_ =
          browser_shutdown::AddAppTerminatingCallback(base::BindOnce(
              &ChromeOSOnExitDeletionHandle::ReleaseKeepAliveForShutdown,
              base::Unretained(this)));
    }
  }

  ~ChromeOSOnExitDeletionHandle() override = default;

  bool IsHoldingKeepAlive() const override { return keep_alive_ != nullptr; }

  void OnCompleted() override {
    if (!keep_alive_released_for_shutdown_) {
      base::UmaHistogramEnumeration(
          "History.BrowsingDataLifetime.ChromeOSShutdownDeferral",
          ChromeOSShutdownDeferral::kNotDeferred);
    }
  }

 private:
  void OnClosingAllBrowsers(bool closing) {
    if (closing) {
      ReleaseKeepAliveForShutdown();
    }
  }

  void ReleaseKeepAliveForShutdown() {
    if (!keep_alive_) {
      return;
    }
    keep_alive_released_for_shutdown_ = true;
    closing_all_browsers_subscription_ = {};
    app_terminating_subscription_ = {};
    base::UmaHistogramEnumeration(
        "History.BrowsingDataLifetime.ChromeOSShutdownDeferral",
        ChromeOSShutdownDeferral::kKeepAliveReleasedAtShutdown);
    if (on_keep_alive_released_) {
      std::move(on_keep_alive_released_).Run();
    }
    // Move `keep_alive_` out before destroying it so re-entrant teardown during
    // `~ScopedKeepAlive()` sees `IsHoldingKeepAlive() == false` and cannot
    // touch `this` through `keep_alive_.reset()`.
    std::unique_ptr<ScopedKeepAlive> keep_alive = std::move(keep_alive_);
  }

  bool keep_alive_released_for_shutdown_ = false;
  base::OnceClosure on_keep_alive_released_;
  // Declared before both callback subscriptions so they unregister before
  // `~ScopedKeepAlive()` can trigger nested shutdown work.
  std::unique_ptr<ScopedKeepAlive> keep_alive_;
  base::CallbackListSubscription closing_all_browsers_subscription_;
  base::CallbackListSubscription app_terminating_subscription_;
};

class ChromeOSBrowsingDataLifetimeManagerDelegate
    : public ChromeBrowsingDataLifetimeManagerDelegate {
 public:
  ChromeOSBrowsingDataLifetimeManagerDelegate() = default;
  ~ChromeOSBrowsingDataLifetimeManagerDelegate() override = default;

  void OnClearBrowsingDataOnExitPolicyConfigured() override {
    // Activate the field trial symmetrically across Control and Enabled arms at
    // profile load whenever `ClearBrowsingDataOnExitList` is configured, so
    // next-login startup retries and startup metrics attribute cleanly.
    std::ignore = base::FeatureList::IsEnabled(
        browsing_data::kDeferClearBrowsingDataOnExitDuringChromeOSShutdown);
  }

  bool ShouldDeferOnExitDeletion(bool keep_browser_alive) const override {
    // ChromeOS enforces a 3 s SIGTERM timeout during shutdown. Avoid holding
    // shutdown or starting disk-heavy deletions mid-shutdown; the caller
    // commits the pending pref so `ProfileManager` deletes the data at the next
    // profile load.
    if (IsChromeOSShutdownInProgress() &&
        base::FeatureList::IsEnabled(
            browsing_data::
                kDeferClearBrowsingDataOnExitDuringChromeOSShutdown)) {
      if (keep_browser_alive) {
        base::UmaHistogramEnumeration(
            "History.BrowsingDataLifetime.ChromeOSShutdownDeferral",
            ChromeOSShutdownDeferral::kDeferredAtShutdown);
      }
      return true;
    }
    return false;
  }

  std::unique_ptr<OnExitDeletionHandle> CreateOnExitDeletionHandle(
      bool keep_browser_alive,
      base::OnceClosure on_keep_alive_released) override {
    if (!keep_browser_alive) {
      return nullptr;
    }
    return std::make_unique<ChromeOSOnExitDeletionHandle>(
        std::move(on_keep_alive_released));
  }
};

}  // namespace

ChromeBrowsingDataLifetimeManagerDelegate::OnExitDeletionHandle::
    ~OnExitDeletionHandle() = default;

// static
std::unique_ptr<ChromeBrowsingDataLifetimeManagerDelegate>
ChromeBrowsingDataLifetimeManagerDelegate::Create() {
  return std::make_unique<ChromeOSBrowsingDataLifetimeManagerDelegate>();
}

ChromeBrowsingDataLifetimeManagerDelegate::
    ~ChromeBrowsingDataLifetimeManagerDelegate() = default;
