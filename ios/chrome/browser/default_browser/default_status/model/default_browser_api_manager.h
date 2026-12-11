// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_MANAGER_H_
#define IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_MANAGER_H_

#import <memory>
#import <optional>

#import "base/sequence_checker.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"
#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_monitor.h"

class PrefRegistrySimple;
class PrefService;

// Coordinates queries to the default browser system API. Owns the call tracker
// and periodic monitor, registers their Local State prefs, and runs the
// scheduled startup check. Where the system API is unavailable, the call
// tracker and monitor are never created, so the manager can safely exist on
// every OS version without writing default status prefs.
//
// Must be created, used, and destroyed on the main thread, as `UIApplication`
// may only be queried there.
class DefaultBrowserAPIManager {
 public:
  // Creates a manager whose call tracker invokes `system_call` instead of
  // querying `UIApplication`, regardless of the OS version. `local_state` must
  // outlive the returned manager, and `system_call` must be non-null.
  static std::unique_ptr<DefaultBrowserAPIManager> CreateForTesting(
      PrefService& local_state,
      DefaultBrowserAPISystemCall system_call);

  // Creates a manager that behaves as it does where the system API is
  // unavailable, owning no call tracker or monitor, so tests can exercise that
  // path on every OS version. `local_state` must outlive the returned manager.
  static std::unique_ptr<DefaultBrowserAPIManager> CreateUnavailableForTesting(
      PrefService& local_state);

  // `local_state` must outlive this object.
  explicit DefaultBrowserAPIManager(PrefService& local_state);
  DefaultBrowserAPIManager(const DefaultBrowserAPIManager&) = delete;
  DefaultBrowserAPIManager& operator=(const DefaultBrowserAPIManager&) = delete;
  ~DefaultBrowserAPIManager();

  // Registers the Local State prefs used by the manager and its components.
  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

  // Runs the periodic metrics check if one is due. Does nothing where the
  // system API is unavailable. Intended to be called at app startup; feature
  // code must not call this method directly.
  void RunCohortCheckIfDue();

 private:
  // Constructs a manager owning `call_tracker`, which is null where the system
  // API is unavailable. `local_state` must outlive this object.
  DefaultBrowserAPIManager(
      PrefService& local_state,
      std::unique_ptr<DefaultBrowserAPICallTracker> call_tracker);

  SEQUENCE_CHECKER(sequence_checker_);

  // `call_tracker_` is null and `monitor_` is empty where the system API is
  // unavailable. `monitor_` references `*call_tracker_`, so it is declared
  // after it to be destroyed first.
  const std::unique_ptr<DefaultBrowserAPICallTracker> call_tracker_;
  std::optional<DefaultBrowserAPIMonitor> monitor_;
};

// Queries the system API to determine whether Chrome is the default browser,
// and logs the result. This is NOT meant to be used by feature code, as the
// system call is rate limited. Instead, use the helpers in default browser
// utils to check whether Chrome is likely the default browser.
void TriggerDefaultStatusCheck();

#endif  // IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_MANAGER_H_
