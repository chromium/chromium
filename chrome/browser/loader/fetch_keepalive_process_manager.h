// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_LOADER_FETCH_KEEPALIVE_PROCESS_MANAGER_H_
#define CHROME_BROWSER_LOADER_FETCH_KEEPALIVE_PROCESS_MANAGER_H_

#include <stdint.h>

#include <map>
#include <memory>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"

namespace base {
class ScopedClosureRunner;
}  // namespace base

class BrowserWindowInterface;
class GlobalBrowserCollection;
class Profile;

// Keeps the browser process alive while browser-side fetch keepalive /
// fetchLater loaders are in flight.
//
// The in-browser migration (blink::features::kKeepAliveInBrowserMigration)
// moves fetch keepalive request handling into the browser-side
// KeepAliveURLLoader so requests survive renderer and page teardown, but the
// loader still dies with the browser process: on desktop the process may exit
// once the last window closes, aborting in-flight keepalive/fetchLater
// requests. This holds a restartable ScopedKeepAlive while any eligible profile
// has in-flight loaders, drops holds on explicit quit, skips Off-the-Record
// profiles, and enforces FetchKeepaliveDurationSecondsOnShutdown (0 disables
// holds; 1 to 5 seconds caps holds after a profile's last window closes).
//
// Each held Profile also holds a ScopedProfileKeepAlive so its StoragePartition
// is not torn down while its loaders are in flight. `ScopedKeepAlive` release
// is posted asynchronously to the UI thread (matching `ScopedProfileKeepAlive`)
// so loader teardown cannot synchronously re-enter shutdown/flush paths. On
// Windows, a `WM_ENDSESSION` listener runs while a hold is active so windowless
// holds still allow clean session shutdown.
//
// Desktop only; not built on Android.
class FetchKeepAliveProcessManager : public BrowserCollectionObserver {
 public:
  FetchKeepAliveProcessManager();
  ~FetchKeepAliveProcessManager() override;

  FetchKeepAliveProcessManager(const FetchKeepAliveProcessManager&) = delete;
  FetchKeepAliveProcessManager& operator=(const FetchKeepAliveProcessManager&) =
      delete;

  // Acquires a hold for a fetch keepalive loader on `profile`. Returns a token
  // that releases this loader's hold when destroyed or reset, or an empty
  // runner if skipped (off-the-record profile, explicit quit/shutdown in
  // progress, or managed FetchKeepaliveDurationSecondsOnShutdown set to 0).
  base::ScopedClosureRunner AcquireHoldForRequest(Profile& profile);

#if BUILDFLAG(IS_WIN)
  void SetSessionEndingCallbackForTesting(base::RepeatingClosure callback);
#endif  // BUILDFLAG(IS_WIN)

 private:
  // Active process-wide hold (`ScopedKeepAlive` plus any platform session-end
  // listener).
  struct ProcessHold;

  // Active per-Profile hold. Keyed by `uintptr_t` (never dereferenced) rather
  // than `raw_ptr<Profile>` so teardown paths where `ScopedProfileKeepAlive`
  // cannot keep the Profile alive never dangle. `process_hold_` is held iff
  // `profile_holds_` is non-empty.
  struct ProfileHold;

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // Releases one loader's hold for `profile_key` when `generation` still
  // matches the active `ProfileHold`, ignoring stale tokens from holds already
  // dropped by explicit quit or the shutdown policy timer.
  void ReleaseHoldForRequest(uintptr_t profile_key, uint64_t generation);

  // Updates `closing_all_browsers_` and drops all active holds when an
  // explicit browser quit begins.
  void OnClosingAllBrowsersChanged(bool closing);

  // Enforces `FetchKeepaliveDurationSecondsOnShutdown` once `profile` has no
  // open browser windows: releases immediately for 0, or starts `hold`'s
  // policy timer to cap the hold to the configured 1 to 5 second duration.
  void ApplyManagedShutdownDuration(Profile& profile,
                                    uintptr_t profile_key,
                                    ProfileHold& hold);

  // Drops `profile_key`'s active hold and releases `process_hold_` if no held
  // profiles remain.
  void ReleaseProfileHold(uintptr_t profile_key);

  // Records hold metrics, stops observing browsers, and releases
  // `process_hold_`.
  void ReleaseProcessKeepAlive();

  uint64_t num_loaders_ = 0;
  uint64_t next_generation_ = 0;
  std::unique_ptr<ProcessHold> process_hold_;
  std::map<uintptr_t, ProfileHold> profile_holds_;
  base::TimeTicks hold_started_;
  uint64_t max_concurrent_ = 0;
  bool closing_all_browsers_ = false;

  // Destroyed before `process_hold_` and `profile_holds_` so observations
  // unsubscribe first.
  base::CallbackListSubscription closing_all_browsers_subscription_;
  base::RepeatingClosure session_ending_callback_for_testing_;
  base::ScopedObservation<GlobalBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};

  base::WeakPtrFactory<FetchKeepAliveProcessManager> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_LOADER_FETCH_KEEPALIVE_PROCESS_MANAGER_H_
