// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/loader/fetch_keepalive_process_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/pref_names.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_main_runner.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "ui/gfx/win/singleton_hwnd.h"
#endif  // BUILDFLAG(IS_WIN)

namespace {

std::optional<base::TimeDelta> GetManagedShutdownDuration(
    const Profile& profile) {
  const PrefService* prefs = profile.GetPrefs();
  if (!prefs ||
      !prefs->IsManagedPreference(prefs::kFetchKeepaliveDurationOnShutdown)) {
    return std::nullopt;
  }
  return base::Seconds(std::clamp(
      prefs->GetInteger(prefs::kFetchKeepaliveDurationOnShutdown), 0, 5));
}

GlobalBrowserCollection* GetGlobalBrowserCollection() {
  return g_browser_process && g_browser_process->GetFeatures()
             ? g_browser_process->GetFeatures()->global_browser_collection()
             : nullptr;
}

bool HasOpenBrowsersForProfile(Profile& profile) {
  auto* collection = ProfileBrowserCollection::GetForProfile(&profile);
  return collection && !collection->IsEmpty();
}

#if BUILDFLAG(IS_WIN)
base::CallbackListSubscription RegisterSessionEndListener(
    base::RepeatingClosure on_session_ending) {
  return gfx::SingletonHwnd::GetInstance()->RegisterCallback(
      base::BindRepeating(
          [](const base::RepeatingClosure& on_session_ending, HWND hwnd,
             UINT message, WPARAM wparam, LPARAM lparam) {
            if (message == WM_ENDSESSION && wparam) {
              on_session_ending.Run();
            }
          },
          std::move(on_session_ending)));
}
#else
base::CallbackListSubscription RegisterSessionEndListener(
    base::RepeatingClosure) {
  return {};
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

struct FetchKeepAliveProcessManager::ProcessHold {
  explicit ProcessHold(base::CallbackListSubscription session_end_subscription)
      : session_end_subscription(std::move(session_end_subscription)) {}

  // Declared before `keep_alive` so `keep_alive` is destroyed first, keeping
  // any platform session-end listener active if `BrowserProcessImpl::Unpin()`
  // pumps a nested run loop.
  base::CallbackListSubscription session_end_subscription;
  ScopedKeepAlive keep_alive{KeepAliveOrigin::FETCH_KEEPALIVE_REQUEST,
                             KeepAliveRestartOption::ENABLED};
};

struct FetchKeepAliveProcessManager::ProfileHold {
  uint64_t generation = 0;
  uint64_t num_loaders = 0;
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive;
  base::OneShotTimer policy_timer;
};

FetchKeepAliveProcessManager::FetchKeepAliveProcessManager() {
  closing_all_browsers_subscription_ =
      chrome::AddClosingAllBrowsersCallback(base::BindRepeating(
          &FetchKeepAliveProcessManager::OnClosingAllBrowsersChanged,
          base::Unretained(this)));
}

FetchKeepAliveProcessManager::~FetchKeepAliveProcessManager() = default;

base::ScopedClosureRunner FetchKeepAliveProcessManager::AcquireHoldForRequest(
    Profile& profile) {
  if (profile.IsOffTheRecord() || closing_all_browsers_ ||
      browser_shutdown::HasShutdownStarted() ||
      browser_shutdown::IsTryingToQuit() ||
      KeepAliveRegistry::GetInstance()->IsShuttingDown()) {
    return base::ScopedClosureRunner();
  }

  if (const std::optional<base::TimeDelta> duration =
          GetManagedShutdownDuration(profile);
      duration.has_value() && duration->is_zero()) {
    return base::ScopedClosureRunner();
  }

  if (++num_loaders_ > max_concurrent_) {
    max_concurrent_ = num_loaders_;
  }
  if (!process_hold_) {
    auto on_session_ending = base::BindRepeating(
        [](base::WeakPtr<FetchKeepAliveProcessManager> manager) {
          if (!manager) {
            return;
          }
          if (manager->session_ending_callback_for_testing_) {
            manager->session_ending_callback_for_testing_.Run();
            return;
          }
          chrome::SessionEnding();
        },
        weak_ptr_factory_.GetWeakPtr());
    process_hold_ = std::make_unique<ProcessHold>(
        RegisterSessionEndListener(std::move(on_session_ending)));
    hold_started_ = base::TimeTicks::Now();
    if (auto* collection = GetGlobalBrowserCollection();
        collection && !browser_collection_observation_.IsObserving()) {
      browser_collection_observation_.Observe(collection);
    }
  }

  const uintptr_t profile_key = reinterpret_cast<uintptr_t>(&profile);
  auto [it, inserted] = profile_holds_.try_emplace(profile_key);
  ProfileHold& hold = it->second;
  if (inserted) {
    hold.generation = ++next_generation_;
    hold.profile_keep_alive = ScopedProfileKeepAlive::TryAcquire(
        &profile, ProfileKeepAliveOrigin::kFetchKeepAlive);
  }
  ++hold.num_loaders;
  const uint64_t generation = hold.generation;
  ApplyManagedShutdownDuration(profile, profile_key, hold);
  return base::ScopedClosureRunner(
      base::BindOnce(&FetchKeepAliveProcessManager::ReleaseHoldForRequest,
                     weak_ptr_factory_.GetWeakPtr(), profile_key, generation));
}

void FetchKeepAliveProcessManager::ReleaseHoldForRequest(uintptr_t profile_key,
                                                         uint64_t generation) {
  auto it = profile_holds_.find(profile_key);
  if (it == profile_holds_.end() || it->second.generation != generation) {
    return;
  }
  CHECK_GT(num_loaders_, 0u);
  --num_loaders_;
  CHECK_GT(it->second.num_loaders, 0u);
  if (--it->second.num_loaders == 0) {
    profile_holds_.erase(it);
  }
  if (profile_holds_.empty()) {
    ReleaseProcessKeepAlive();
  }
}

void FetchKeepAliveProcessManager::OnClosingAllBrowsersChanged(bool closing) {
  closing_all_browsers_ = closing;
  if (!closing) {
    return;
  }
  num_loaders_ = 0;
  profile_holds_.clear();
  ReleaseProcessKeepAlive();
}

void FetchKeepAliveProcessManager::OnBrowserCreated(
    BrowserWindowInterface* browser) {
  if (!browser || !browser->GetProfile()) {
    return;
  }
  if (auto it = profile_holds_.find(
          reinterpret_cast<uintptr_t>(browser->GetProfile()));
      it != profile_holds_.end()) {
    it->second.policy_timer.Stop();
  }
}

void FetchKeepAliveProcessManager::OnBrowserClosed(
    BrowserWindowInterface* browser) {
  if (!browser || !browser->GetProfile()) {
    return;
  }
  const uintptr_t profile_key =
      reinterpret_cast<uintptr_t>(browser->GetProfile());
  if (auto it = profile_holds_.find(profile_key); it != profile_holds_.end()) {
    ApplyManagedShutdownDuration(*browser->GetProfile(), profile_key,
                                 it->second);
  }
}

void FetchKeepAliveProcessManager::ApplyManagedShutdownDuration(
    Profile& profile,
    uintptr_t profile_key,
    ProfileHold& hold) {
  if (HasOpenBrowsersForProfile(profile)) {
    return;
  }
  const std::optional<base::TimeDelta> duration =
      GetManagedShutdownDuration(profile);
  if (!duration.has_value()) {
    return;
  }
  if (duration->is_zero()) {
    ReleaseProfileHold(profile_key);
    return;
  }
  if (!hold.policy_timer.IsRunning()) {
    hold.policy_timer.Start(
        FROM_HERE, *duration,
        base::BindOnce(&FetchKeepAliveProcessManager::ReleaseProfileHold,
                       base::Unretained(this), profile_key));
  }
}

void FetchKeepAliveProcessManager::ReleaseProfileHold(uintptr_t profile_key) {
  auto it = profile_holds_.find(profile_key);
  if (it == profile_holds_.end()) {
    return;
  }
  CHECK_GE(num_loaders_, it->second.num_loaders);
  num_loaders_ -= it->second.num_loaders;
  profile_holds_.erase(it);
  if (profile_holds_.empty()) {
    ReleaseProcessKeepAlive();
  }
}

void FetchKeepAliveProcessManager::ReleaseProcessKeepAlive() {
  if (!process_hold_) {
    return;
  }
  auto* collection = GetGlobalBrowserCollection();
  base::UmaHistogramBoolean(
      "Chrome.FetchKeepAlive.ProcessAlive.HeldPastLastWindowClose",
      collection && collection->IsEmpty());
  base::UmaHistogramMediumTimes(
      "Chrome.FetchKeepAlive.ProcessAlive.HoldDuration",
      base::TimeTicks::Now() - hold_started_);
  base::UmaHistogramCounts100(
      "Chrome.FetchKeepAlive.ProcessAlive.MaxConcurrentLoaders",
      static_cast<int>(max_concurrent_));
  hold_started_ = base::TimeTicks();
  max_concurrent_ = 0;
  browser_collection_observation_.Reset();
  if (content::BrowserThread::IsThreadInitialized(content::BrowserThread::UI) &&
      !content::BrowserMainRunner::ExitedMainMessageLoop()) {
    // Defer releasing `process_hold_` to a UI task while the main loop is
    // running, matching `ScopedProfileKeepAlive`, so dropping the last
    // `ScopedKeepAlive` cannot synchronously re-enter `~KeepAliveURLLoader()`
    // or run `BrowserProcessImpl::Unpin()` during `chrome::SessionEnding()`.
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::DoNothingWithBoundArgs(std::move(process_hold_)));
  } else {
    // Once the main loop has exited (or in tests without a UI thread), a
    // posted UI task will not run, so release synchronously.
    process_hold_.reset();
  }
}

#if BUILDFLAG(IS_WIN)
void FetchKeepAliveProcessManager::SetSessionEndingCallbackForTesting(
    base::RepeatingClosure callback) {
  session_ending_callback_for_testing_ = std::move(callback);
}
#endif  // BUILDFLAG(IS_WIN)
