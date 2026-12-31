// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_TEST_ACCOUNT_PREVIEW_SERVICE_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_TEST_ACCOUNT_PREVIEW_SERVICE_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "google_apis/gaia/gaia_id.h"

namespace signin {

class TestAccountPreviewService : public AccountPreviewService {
 public:
  TestAccountPreviewService();
  TestAccountPreviewService(const TestAccountPreviewService&) = delete;
  TestAccountPreviewService& operator=(const TestAccountPreviewService&) =
      delete;
  ~TestAccountPreviewService() override;

  // AccountPreviewService:
  std::optional<AccountPreviewPreference> GetPreferredAccountForSignin()
      const override;
  std::optional<AccountPreviewPreference> GetPreferredAccountForSwitching()
      const override;
  void GetPreferredAccountForSwitchingWhenReady(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback,
      base::TimeDelta timeout) override;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  void GetBestCrossDeviceAccountWhenReady(
      base::OnceCallback<void(std::optional<GaiaId>)> callback,
      base::TimeDelta timeout) override;
#endif
  void GetPreviewPreferenceForAccount(
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback) override;
  void GetPreviewDataForAccount(
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewData>)> callback)
      override;
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  void GetPreferredAccountForSigninAsync(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback,
      base::TimeDelta timeout) override;
#endif
#if BUILDFLAG(IS_ANDROID)
  void UpdateExternalAppAccount(
      const std::optional<std::string>& email) override;
#endif

  // If `set_defer_callbacks(true)` is set, `GetPreviewPreferenceForAccount`
  // stores the callback instead of immediately invoking it with `preference_`.
  void set_defer_callbacks(bool defer) { defer_callbacks_ = defer; }

  void SetPreviewPreference(
      std::optional<AccountPreviewPreference> preference) {
    preference_ = std::move(preference);
  }

  void SetPreferredAccountForSignin(
      std::optional<AccountPreviewPreference> preference) {
    preferred_account_for_signin_ = std::move(preference);
  }

  void SetPreferredAccountForSwitching(
      std::optional<AccountPreviewPreference> preference) {
    preferred_account_for_switching_ = std::move(preference);
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  void SetBestCrossDeviceAccount(std::optional<GaiaId> gaia_id) {
    best_cross_device_account_ = std::move(gaia_id);
  }
#endif

  void TriggerCallback(std::optional<AccountPreviewPreference> pref);
  bool has_pending_callback() const { return !pending_callback_.is_null(); }
  base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
  TakePendingCallback() {
    return std::move(pending_callback_);
  }

  // If `set_defer_preview_data_callbacks(true)` is set,
  // `GetPreviewDataForAccount()` stores callbacks per `gaia_id` instead of
  // immediately invoking them with the configured preview data.
  void set_defer_preview_data_callbacks(bool defer) {
    defer_preview_data_callbacks_ = defer;
  }

  void SetPreviewDataForAccount(const GaiaId& gaia_id,
                                std::optional<AccountPreviewData> data);

  void TriggerPreviewDataCallbacks(const GaiaId& gaia_id,
                                   std::optional<AccountPreviewData> data);
  bool HasPendingPreviewDataCallbacks(const GaiaId& gaia_id) const;

  // If `set_defer_switching_account_requests(true)` is set,
  // `GetPreferredAccountForSwitchingWhenReady()` simulates an in-flight batch
  // fetch by storing callbacks and applying `timeout` until
  // `RunPendingSwitchingAccountRequests()` is called or `timeout` elapses.
  void set_defer_switching_account_requests(bool defer) {
    defer_switching_account_requests_ = defer;
  }
  void RunPendingSwitchingAccountRequests(
      std::optional<AccountPreviewPreference> preference);
  bool HasPendingSwitchingAccountRequests() const;
  std::optional<base::TimeDelta> last_switching_account_request_timeout()
      const {
    return last_switching_account_request_timeout_;
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // If `set_defer_best_cross_device_account_requests(true)` is set,
  // `GetBestCrossDeviceAccountWhenReady()` simulates an in-flight batch fetch
  // by storing callbacks and applying `timeout` until
  // `RunPendingBestCrossDeviceAccountRequests()` is called or `timeout`
  // elapses.
  void set_defer_best_cross_device_account_requests(bool defer) {
    defer_best_cross_device_account_requests_ = defer;
  }
  void RunPendingBestCrossDeviceAccountRequests(std::optional<GaiaId> gaia_id);
  bool HasPendingBestCrossDeviceAccountRequests() const;
  std::optional<base::TimeDelta>
  last_best_cross_device_account_request_timeout() const {
    return last_best_cross_device_account_request_timeout_;
  }
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // If `set_defer_preferred_account_requests(true)` is set,
  // `GetPreferredAccountForSigninAsync()` stores the callbacks instead of
  // posting them with `preferred_account_for_signin_`, which simulates an
  // ongoing preferred account computation (ignoring `timeout`).
  // Call `RunPendingPreferredAccountRequests(std::nullopt)` to simulate a
  // timeout.
  void set_defer_preferred_account_requests(bool defer) {
    defer_preferred_account_requests_ = defer;
  }

  // Updates `preferred_account_for_signin_` to `preference` and runs the
  // callbacks stored by `GetPreferredAccountForSigninAsync()`, which
  // simulates the completion of the preferred account computation.
  void RunPendingPreferredAccountRequests(
      std::optional<AccountPreviewPreference> preference);

  std::optional<base::TimeDelta> last_preferred_account_request_timeout()
      const {
    return last_preferred_account_request_timeout_;
  }
#endif

 private:
  struct PendingSwitchingAccountRequest;

  void OnPendingSwitchingAccountRequestTimedOut(
      PendingSwitchingAccountRequest* request);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  struct PendingBestCrossDeviceAccountRequest;

  void OnPendingBestCrossDeviceAccountRequestTimedOut(
      PendingBestCrossDeviceAccountRequest* request);
#endif

  bool defer_callbacks_ = false;
  std::optional<AccountPreviewPreference> preference_;
  std::optional<AccountPreviewPreference> preferred_account_for_signin_;
  std::optional<AccountPreviewPreference> preferred_account_for_switching_;
  base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
      pending_callback_;
  bool defer_preview_data_callbacks_ = false;
  base::flat_map<GaiaId, AccountPreviewData> preview_data_;
  base::flat_map<
      GaiaId,
      std::vector<base::OnceCallback<void(std::optional<AccountPreviewData>)>>>
      pending_preview_data_callbacks_;
  bool defer_switching_account_requests_ = false;
  std::optional<base::TimeDelta> last_switching_account_request_timeout_;
  std::vector<std::unique_ptr<PendingSwitchingAccountRequest>>
      pending_switching_account_requests_;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::optional<GaiaId> best_cross_device_account_;
  bool defer_best_cross_device_account_requests_ = false;
  std::optional<base::TimeDelta>
      last_best_cross_device_account_request_timeout_;
  std::vector<std::unique_ptr<PendingBestCrossDeviceAccountRequest>>
      pending_best_cross_device_account_requests_;
#endif
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  bool defer_preferred_account_requests_ = false;
  std::optional<base::TimeDelta> last_preferred_account_request_timeout_;
  std::vector<base::OnceCallback<void(std::optional<AccountPreviewPreference>)>>
      pending_preferred_account_requests_;
#endif
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_TEST_ACCOUNT_PREVIEW_SERVICE_H_
