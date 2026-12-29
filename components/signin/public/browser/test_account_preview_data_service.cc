// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/test_account_preview_data_service.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "components/signin/public/base/signin_buildflags.h"

namespace signin {

struct TestAccountPreviewDataService::PendingSwitchingAccountRequest {
  explicit PendingSwitchingAccountRequest(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback)
      : callback(std::move(callback)) {}
  PendingSwitchingAccountRequest(const PendingSwitchingAccountRequest&) =
      delete;
  PendingSwitchingAccountRequest& operator=(
      const PendingSwitchingAccountRequest&) = delete;
  ~PendingSwitchingAccountRequest() = default;

  base::OnceCallback<void(std::optional<AccountPreviewPreference>)> callback;
  base::OneShotTimer timeout_timer;
};

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
struct TestAccountPreviewDataService::PendingBestCrossDeviceAccountRequest {
  explicit PendingBestCrossDeviceAccountRequest(
      base::OnceCallback<void(std::optional<GaiaId>)> callback)
      : callback(std::move(callback)) {}
  PendingBestCrossDeviceAccountRequest(
      const PendingBestCrossDeviceAccountRequest&) = delete;
  PendingBestCrossDeviceAccountRequest& operator=(
      const PendingBestCrossDeviceAccountRequest&) = delete;
  ~PendingBestCrossDeviceAccountRequest() = default;

  base::OnceCallback<void(std::optional<GaiaId>)> callback;
  base::OneShotTimer timeout_timer;
};
#endif

TestAccountPreviewDataService::TestAccountPreviewDataService() = default;

TestAccountPreviewDataService::~TestAccountPreviewDataService() = default;

std::optional<AccountPreviewDataService::AccountPreviewPreference>
TestAccountPreviewDataService::GetPreferredAccountForSignin() const {
  return preferred_account_for_signin_;
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
TestAccountPreviewDataService::GetPreferredAccountForSwitching() const {
  return preferred_account_for_switching_;
}

void TestAccountPreviewDataService::GetPreferredAccountForSwitchingWhenReady(
    base::OnceCallback<void(std::optional<AccountPreviewPreference>)> callback,
    base::TimeDelta timeout) {
  last_switching_account_request_timeout_ = timeout;
  if (!defer_switching_account_requests_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), preferred_account_for_switching_));
    return;
  }
  if (!timeout.is_positive()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }
  auto request =
      std::make_unique<PendingSwitchingAccountRequest>(std::move(callback));
  request->timeout_timer.Start(
      FROM_HERE, timeout,
      base::BindOnce(&TestAccountPreviewDataService::
                         OnPendingSwitchingAccountRequestTimedOut,
                     base::Unretained(this), request.get()));
  pending_switching_account_requests_.push_back(std::move(request));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void TestAccountPreviewDataService::GetBestCrossDeviceAccountWhenReady(
    base::OnceCallback<void(std::optional<GaiaId>)> callback,
    base::TimeDelta timeout) {
  last_best_cross_device_account_request_timeout_ = timeout;
  if (!defer_best_cross_device_account_requests_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), best_cross_device_account_));
    return;
  }
  if (!timeout.is_positive()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }
  auto request = std::make_unique<PendingBestCrossDeviceAccountRequest>(
      std::move(callback));
  request->timeout_timer.Start(
      FROM_HERE, timeout,
      base::BindOnce(&TestAccountPreviewDataService::
                         OnPendingBestCrossDeviceAccountRequestTimedOut,
                     base::Unretained(this), request.get()));
  pending_best_cross_device_account_requests_.push_back(std::move(request));
}
#endif

void TestAccountPreviewDataService::GetPreviewPreferenceForAccount(
    const GaiaId& gaia_id,
    base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
        callback) {
  if (defer_callbacks_) {
    pending_callback_ = std::move(callback);
    return;
  }
  std::move(callback).Run(preference_);
}

void TestAccountPreviewDataService::GetPreviewDataForAccount(
    const GaiaId& gaia_id,
    base::OnceCallback<void(std::optional<AccountPreviewData>)> callback) {
  if (defer_preview_data_callbacks_) {
    pending_preview_data_callbacks_[gaia_id].push_back(std::move(callback));
    return;
  }
  auto it = preview_data_.find(gaia_id);
  if (it != preview_data_.end()) {
    std::move(callback).Run(it->second);
    return;
  }
  std::move(callback).Run(std::nullopt);
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
void TestAccountPreviewDataService::GetPreferredAccountForSigninAsync(
    base::OnceCallback<void(std::optional<AccountPreviewPreference>)> callback,
    base::TimeDelta timeout) {
  last_preferred_account_request_timeout_ = timeout;
  if (defer_preferred_account_requests_) {
    pending_preferred_account_requests_.push_back(std::move(callback));
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(callback), preferred_account_for_signin_));
}
#endif

#if BUILDFLAG(IS_ANDROID)
void TestAccountPreviewDataService::UpdateExternalAppAccount(
    const std::optional<std::string>& email) {}
#endif

void TestAccountPreviewDataService::TriggerCallback(
    std::optional<AccountPreviewPreference> pref) {
  if (pending_callback_) {
    std::move(pending_callback_).Run(std::move(pref));
  }
}

void TestAccountPreviewDataService::SetPreviewDataForAccount(
    const GaiaId& gaia_id,
    std::optional<AccountPreviewData> data) {
  if (data.has_value()) {
    preview_data_.insert_or_assign(gaia_id, std::move(*data));
  } else {
    preview_data_.erase(gaia_id);
  }
}

void TestAccountPreviewDataService::TriggerPreviewDataCallbacks(
    const GaiaId& gaia_id,
    std::optional<AccountPreviewData> data) {
  auto it = pending_preview_data_callbacks_.find(gaia_id);
  if (it == pending_preview_data_callbacks_.end()) {
    return;
  }
  auto callbacks = std::move(it->second);
  pending_preview_data_callbacks_.erase(it);
  for (auto& callback : callbacks) {
    std::move(callback).Run(data);
  }
}

bool TestAccountPreviewDataService::HasPendingPreviewDataCallbacks(
    const GaiaId& gaia_id) const {
  auto it = pending_preview_data_callbacks_.find(gaia_id);
  return it != pending_preview_data_callbacks_.end() && !it->second.empty();
}

void TestAccountPreviewDataService::RunPendingSwitchingAccountRequests(
    std::optional<AccountPreviewPreference> preference) {
  preferred_account_for_switching_ = std::move(preference);
  auto requests = std::exchange(pending_switching_account_requests_, {});
  for (auto& request : requests) {
    request->timeout_timer.Stop();
    std::move(request->callback).Run(preferred_account_for_switching_);
  }
}

bool TestAccountPreviewDataService::HasPendingSwitchingAccountRequests() const {
  return !pending_switching_account_requests_.empty();
}

void TestAccountPreviewDataService::OnPendingSwitchingAccountRequestTimedOut(
    PendingSwitchingAccountRequest* request) {
  auto it = std::ranges::find_if(pending_switching_account_requests_,
                                 base::MatchesUniquePtr(request));
  CHECK(it != pending_switching_account_requests_.end());
  auto pending_request = std::move(*it);
  pending_switching_account_requests_.erase(it);
  std::move(pending_request->callback).Run(std::nullopt);
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void TestAccountPreviewDataService::RunPendingBestCrossDeviceAccountRequests(
    std::optional<GaiaId> gaia_id) {
  best_cross_device_account_ = std::move(gaia_id);
  const std::optional<GaiaId> result = best_cross_device_account_;
  auto requests =
      std::exchange(pending_best_cross_device_account_requests_, {});
  for (auto& request : requests) {
    request->timeout_timer.Stop();
  }
  for (auto& request : requests) {
    std::move(request->callback).Run(result);
  }
}

bool TestAccountPreviewDataService::HasPendingBestCrossDeviceAccountRequests()
    const {
  return !pending_best_cross_device_account_requests_.empty();
}

void TestAccountPreviewDataService::
    OnPendingBestCrossDeviceAccountRequestTimedOut(
        PendingBestCrossDeviceAccountRequest* request) {
  auto it = std::ranges::find_if(pending_best_cross_device_account_requests_,
                                 base::MatchesUniquePtr(request));
  CHECK(it != pending_best_cross_device_account_requests_.end());
  auto pending_request = std::move(*it);
  pending_best_cross_device_account_requests_.erase(it);
  std::move(pending_request->callback).Run(std::nullopt);
}
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
void TestAccountPreviewDataService::RunPendingPreferredAccountRequests(
    std::optional<AccountPreviewPreference> preference) {
  preferred_account_for_signin_ = std::move(preference);
  std::vector<base::OnceCallback<void(std::optional<AccountPreviewPreference>)>>
      callbacks = std::exchange(pending_preferred_account_requests_, {});
  for (auto& callback : callbacks) {
    std::move(callback).Run(preferred_account_for_signin_);
  }
}
#endif

}  // namespace signin
