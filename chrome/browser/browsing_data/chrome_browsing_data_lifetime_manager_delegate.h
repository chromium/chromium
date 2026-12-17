// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSING_DATA_CHROME_BROWSING_DATA_LIFETIME_MANAGER_DELEGATE_H_
#define CHROME_BROWSER_BROWSING_DATA_CHROME_BROWSING_DATA_LIFETIME_MANAGER_DELEGATE_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "base/feature_list.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace browsing_data {

#if BUILDFLAG(IS_CHROMEOS)
// Defers `ClearBrowsingDataOnExitList` deletions during ChromeOS browser
// shutdown so `session_manager` does not SIGABRT Chrome at its 3 s SIGTERM
// timeout. Disabled by default until startup deletion waits for async backends
// (crbug.com/596310951).
BASE_DECLARE_FEATURE(kDeferClearBrowsingDataOnExitDuringChromeOSShutdown);
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace browsing_data

// Platform-specific hooks for `ChromeBrowsingDataLifetimeManager`'s on-exit
// browsing data deletion lifecycle.
class ChromeBrowsingDataLifetimeManagerDelegate {
 public:
  // Opaque per-deletion handle owned by the removal observer until deletion
  // completes. May hold a browser `ScopedKeepAlive` and platform shutdown
  // watchers, and must not depend on the lifetime of
  // `ChromeBrowsingDataLifetimeManager` or its delegate.
  class OnExitDeletionHandle {
   public:
    OnExitDeletionHandle(const OnExitDeletionHandle&) = delete;
    OnExitDeletionHandle& operator=(const OnExitDeletionHandle&) = delete;
    virtual ~OnExitDeletionHandle();

    // Returns true while a browser keep-alive is actively held for this
    // deletion.
    virtual bool IsHoldingKeepAlive() const = 0;

    // Called when `BrowsingDataRemover::Observer::OnBrowsingDataRemoverDone()`
    // runs for this deletion.
    virtual void OnCompleted() = 0;

   protected:
    OnExitDeletionHandle() = default;
  };

  static std::unique_ptr<ChromeBrowsingDataLifetimeManagerDelegate> Create();

  ChromeBrowsingDataLifetimeManagerDelegate(
      const ChromeBrowsingDataLifetimeManagerDelegate&) = delete;
  ChromeBrowsingDataLifetimeManagerDelegate& operator=(
      const ChromeBrowsingDataLifetimeManagerDelegate&) = delete;
  virtual ~ChromeBrowsingDataLifetimeManagerDelegate();

  // Called when `kClearBrowsingDataOnExitList` is non-empty (at profile load or
  // when the policy pref updates) so platform experiments can activate
  // symmetrically across Control and Enabled arms before any deferred startup
  // retry runs.
  virtual void OnClearBrowsingDataOnExitPolicyConfigured() = 0;

  // Returns true if an on-exit deletion should be deferred to the next profile
  // load instead of starting now. `keep_browser_alive` distinguishes on-exit
  // deletions (last window close / sign-out) from next-login startup retries.
  virtual bool ShouldDeferOnExitDeletion(bool keep_browser_alive) const = 0;

  // Creates a handle for an on-exit deletion (or returns nullptr when the
  // platform needs neither a keep-alive nor completion tracking). When
  // `keep_browser_alive` is true, the handle holds a keep-alive until destroyed
  // or released early for shutdown, in which case `on_keep_alive_released` is
  // invoked before destroying the keep-alive.
  virtual std::unique_ptr<OnExitDeletionHandle> CreateOnExitDeletionHandle(
      bool keep_browser_alive,
      base::OnceClosure on_keep_alive_released) = 0;

 protected:
  ChromeBrowsingDataLifetimeManagerDelegate() = default;
};

#endif  // CHROME_BROWSER_BROWSING_DATA_CHROME_BROWSING_DATA_LIFETIME_MANAGER_DELEGATE_H_
