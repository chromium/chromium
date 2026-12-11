// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_manager.h"

#import <memory>
#import <utility>

#import "base/check_deref.h"
#import "base/check_is_test.h"
#import "base/memory/ptr_util.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"

// static
std::unique_ptr<DefaultBrowserAPIManager>
DefaultBrowserAPIManager::CreateForTesting(
    PrefService& local_state,
    DefaultBrowserAPISystemCall system_call) {
  CHECK_IS_TEST();
  // `base::WrapUnique()` is needed because the constructor is private.
  return base::WrapUnique(new DefaultBrowserAPIManager(
      local_state, DefaultBrowserAPICallTracker::CreateForTesting(
                       local_state, std::move(system_call))));
}

// static
std::unique_ptr<DefaultBrowserAPIManager>
DefaultBrowserAPIManager::CreateUnavailableForTesting(
    PrefService& local_state) {
  CHECK_IS_TEST();
  // `base::WrapUnique()` is needed because the constructor is private.
  return base::WrapUnique(
      new DefaultBrowserAPIManager(local_state, /*call_tracker=*/nullptr));
}

DefaultBrowserAPIManager::DefaultBrowserAPIManager(PrefService& local_state)
    : DefaultBrowserAPIManager(
          local_state,
          DefaultBrowserAPICallTracker::CreateIfAvailable(local_state)) {}

DefaultBrowserAPIManager::DefaultBrowserAPIManager(
    PrefService& local_state,
    std::unique_ptr<DefaultBrowserAPICallTracker> call_tracker)
    : call_tracker_(std::move(call_tracker)) {
  if (call_tracker_) {
    monitor_.emplace(local_state, *call_tracker_);
  }
}

DefaultBrowserAPIManager::~DefaultBrowserAPIManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
void DefaultBrowserAPIManager::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  DefaultBrowserAPICallTracker::RegisterLocalStatePrefs(registry);
  DefaultBrowserAPIMonitor::RegisterLocalStatePrefs(registry);
}

void DefaultBrowserAPIManager::RunCohortCheckIfDue() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!monitor_) {
    return;
  }
  monitor_->RunCohortCheckIfDue();
}

void TriggerDefaultStatusCheck() {
  DefaultBrowserAPIManager manager(
      CHECK_DEREF(GetApplicationContext()->GetLocalState()));
  manager.RunCohortCheckIfDue();
}
