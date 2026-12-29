// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_preview_data_service_impl.h"

#include <absl/container/flat_hash_set.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/barrier_closure.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/dcheck_is_on.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/persistent_repeating_timer.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_list_utils.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_data_fetcher.h"
#include "components/signin/public/browser/account_preview_heuristic.h"
#include "components/signin/public/browser/account_preview_metrics_recorder.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/sync/base/data_type.h"
#include "components/sync/service/sync_service.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/network_anonymization_key.h"
#include "net/base/schemeful_site.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/connection_change_observer_client.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/network_context.mojom.h"

namespace signin {

namespace {
constexpr char kPreferredAccountDictGaiaIdKey[] = "gaia_id";
constexpr char kPreferredAccountDictDataTypesKey[] = "data_types";
constexpr char kPreferredAccountDictDataTypeKey[] = "data_type";
constexpr char kPreferredAccountDictQuartileKey[] = "quartile";
constexpr char kPreferredAccountDictOtherDeviceFormFactorKey[] =
    "other_device_form_factor";
constexpr char kPreferredAccountDictOtherDeviceEnabledDataTypesKey[] =
    "other_device_enabled_data_types";
#if BUILDFLAG(IS_ANDROID)
constexpr char kExternalAppAccountDictGaiaIdKey[] = "gaia_id";
constexpr char kExternalAppAccountDictTimestampKey[] = "timestamp";
#endif
#if BUILDFLAG(IS_IOS)
// TODO(crbug.com/424385780): Share `BrowserSigninMode` from
// //components/signin/public/base/ instead of duplicating the disabled value.
constexpr int kBrowserSigninModeDisabled = 0;
#endif

constexpr base::TimeDelta kMinPeriodicRefreshInterval = base::Hours(12);

// Returns whether preferred account selection is enabled.
bool IsPreferredAccountSelectionEnabled() {
  if (base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewPreferredAccount)) {
    return true;
  }
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(
      switches::kEnableAccountPreviewPreferredAccountFRE);
#else
  return false;
#endif
}

// Compares the newly set primary account to the stored preferred account.
AccountPreviewMetricsRecorder::BlessedAccountStatus ComputeBlessedAccountStatus(
    base::span<const AccountPreviewHeuristicContext> contexts,
    const std::optional<AccountPreviewDataService::AccountPreviewPreference>&
        preferred,
    const GaiaId& primary_gaia_id) {
  using Status = AccountPreviewMetricsRecorder::BlessedAccountStatus;
  if (contexts.size() <= 1) {
    return Status::kSingleAccount;
  }
  // Managed, child, and unknown-type defaults are kept by the heuristic for
  // UI, not recommended as blessed accounts.
  const bool has_blessed_account =
      preferred.has_value() &&
      std::ranges::any_of(contexts, [&](const auto& context) {
        return context.gaia_id == preferred->gaia_id &&
               context.is_regular_account();
      });
  if (!has_blessed_account) {
    return Status::kNoBlessedAccount;
  }
  return primary_gaia_id == preferred->gaia_id
             ? Status::kBlessedAccount
             : Status::kOtherAccountWithBlessedAvailable;
}

void RecordNonPeriodicFetchesUntilNextPeriodicRefresh(int count) {
  base::UmaHistogramCounts100(
      "Signin.AccountPreview.NonPeriodicFetchesUntilNextPeriodicRefresh",
      count);
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
void RecordAsyncPreferredAccountResult(
    AccountPreviewDataServiceImpl::AsyncPreferredAccountResult result) {
  base::UmaHistogramEnumeration(
      "Signin.AccountPreview.AsyncPreferredAccountResult", result);
}
#endif

void RecordSuccessfulFetchingMetrics(
    PrefService* pref_service,
    size_t account_count_total,
    size_t account_count_to_fetch,
    AccountPreviewDataServiceImpl::FetchTriggerCause cause) {
  base::UmaHistogramEnumeration(
      "Signin.AccountPreview.SuccessfulFetchTriggerCause", cause);

  CHECK_NE(account_count_total, 0u);
  CHECK_NE(account_count_to_fetch, 0u);

  int percent = (account_count_to_fetch * 100) / account_count_total;
  base::UmaHistogramPercentage("Signin.AccountPreview.PercentAccountsToFetch",
                               percent);

  switch (cause) {
    case AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenUpdated:
    case AccountPreviewDataServiceImpl::FetchTriggerCause::kRefreshTokenRemoved:
    case AccountPreviewDataServiceImpl::FetchTriggerCause::
        kRefreshTokenInvalidated:
    case AccountPreviewDataServiceImpl::FetchTriggerCause::
        kExternalAppAccountUpdated:
    case AccountPreviewDataServiceImpl::FetchTriggerCause::kPrimaryAccountSet:
    case AccountPreviewDataServiceImpl::FetchTriggerCause::
        kPrimaryAccountCleared:
    case AccountPreviewDataServiceImpl::FetchTriggerCause::
        kPreferredAccountMissingForAsyncFetch: {
      int count = pref_service->GetInteger(
          prefs::kAccountPreviewNonPeriodicFetchCountPref);
      pref_service->SetInteger(prefs::kAccountPreviewNonPeriodicFetchCountPref,
                               count + 1);
      break;
    }
    case AccountPreviewDataServiceImpl::FetchTriggerCause::kPeriodicRefresh: {
      int count = pref_service->GetInteger(
          prefs::kAccountPreviewNonPeriodicFetchCountPref);
      RecordNonPeriodicFetchesUntilNextPeriodicRefresh(count);
      pref_service->ClearPref(prefs::kAccountPreviewNonPeriodicFetchCountPref);
      break;
    }
  }
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
ReadAccountPreviewPreferenceFromPrefs(const PrefService& profile_prefs,
                                      std::string_view pref_name) {
  const base::DictValue& dict = profile_prefs.GetDict(pref_name);
  const std::string* gaia_id_str =
      dict.FindString(kPreferredAccountDictGaiaIdKey);
  if (!gaia_id_str || gaia_id_str->empty()) {
    return std::nullopt;
  }

  AccountPreviewDataService::AccountPreviewPreference preference;
  preference.gaia_id = GaiaId(*gaia_id_str);

  const base::ListValue* data_types_list =
      dict.FindList(kPreferredAccountDictDataTypesKey);
  if (data_types_list) {
    for (const base::Value& val : *data_types_list) {
      if (val.is_dict()) {
        const base::DictValue& info_dict = val.GetDict();
        const std::optional<int> dt_int =
            info_dict.FindInt(kPreferredAccountDictDataTypeKey);
        const std::optional<int> q_int =
            info_dict.FindInt(kPreferredAccountDictQuartileKey);
        if (dt_int.has_value() && q_int.has_value()) {
          syncer::DataType data_type =
              syncer::GetDataTypeFromStableIdentifier(*dt_int);
          std::optional<SyncDataQuartile> quartile =
              SyncDataQuartileFromValue(*q_int);
          if (syncer::IsRealDataType(data_type) && quartile.has_value()) {
            preference.preferred_data_types.push_back({
                .data_type = data_type,
                .quartile = *quartile,
            });
          }
        }
      }
    }
  }

  std::optional<int> form_factor_int =
      dict.FindInt(kPreferredAccountDictOtherDeviceFormFactorKey);
  if (form_factor_int.has_value() &&
      sync_pb::SyncEnums::DeviceFormFactor_IsValid(*form_factor_int)) {
    preference.other_device_info.form_factor =
        static_cast<sync_pb::SyncEnums_DeviceFormFactor>(*form_factor_int);
  }

  if (const base::ListValue* other_device_data_types_list =
          dict.FindList(kPreferredAccountDictOtherDeviceEnabledDataTypesKey)) {
    for (const base::Value& val : *other_device_data_types_list) {
      if (std::optional<int> dt_int = val.GetIfInt()) {
        syncer::DataType data_type =
            syncer::GetDataTypeFromStableIdentifier(*dt_int);
        if (syncer::IsRealDataType(data_type)) {
          preference.other_device_info.enabled_data_types.Put(data_type);
        }
      }
    }
  }

  return preference;
}

void WriteAccountPreviewPreferenceToPrefs(
    PrefService& profile_prefs,
    std::string_view pref_name,
    std::optional<AccountPreviewDataService::AccountPreviewPreference>
        preference) {
  if (!preference.has_value()) {
    profile_prefs.ClearPref(pref_name);
    return;
  }

  base::DictValue dict;
  dict.Set(kPreferredAccountDictGaiaIdKey, preference->gaia_id.ToString());
  base::ListValue data_types_list;
  for (const PreferredDataTypeInfo& info : preference->preferred_data_types) {
    base::DictValue info_dict;
    info_dict.Set(kPreferredAccountDictDataTypeKey,
                  syncer::DataTypeToStableIdentifier(info.data_type));
    info_dict.Set(kPreferredAccountDictQuartileKey,
                  SyncDataQuartileToValue(info.quartile));
    data_types_list.Append(std::move(info_dict));
  }
  dict.Set(kPreferredAccountDictDataTypesKey, std::move(data_types_list));
  dict.Set(kPreferredAccountDictOtherDeviceFormFactorKey,
           static_cast<int>(preference->other_device_info.form_factor));
  base::ListValue other_device_data_types_list;
  for (syncer::DataType data_type :
       preference->other_device_info.enabled_data_types) {
    other_device_data_types_list.Append(
        syncer::DataTypeToStableIdentifier(data_type));
  }
  dict.Set(kPreferredAccountDictOtherDeviceEnabledDataTypesKey,
           std::move(other_device_data_types_list));
  profile_prefs.SetDict(pref_name, std::move(dict));
}

}  // namespace

struct AccountPreviewDataServiceImpl::PendingPreferenceRequest {
  explicit PendingPreferenceRequest(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback)
      : callback(std::move(callback)) {}
  PendingPreferenceRequest(const PendingPreferenceRequest&) = delete;
  PendingPreferenceRequest& operator=(const PendingPreferenceRequest&) = delete;
  ~PendingPreferenceRequest() = default;

  base::OnceCallback<void(std::optional<AccountPreviewPreference>)> callback;
  base::OneShotTimer timeout_timer;
};

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
struct AccountPreviewDataServiceImpl::PendingBestCrossDeviceAccountRequest {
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

AccountPreviewDataServiceImpl::AccountPreviewDataServiceImpl(
    SigninClient* signin_client,
    IdentityManager* identity_manager,
    syncer::SyncService* sync_service,
    PrefService* local_state,
    PrefService* profile_prefs,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    std::unique_ptr<WaitForNetworkCallbackHelper> network_delay_helper,
    version_info::Channel channel,
    const metrics::ProfileMetricsService* profile_metrics_service)
    : signin_client_(signin_client),
      identity_manager_(identity_manager),
      sync_service_(sync_service),
      local_state_(local_state),
      profile_prefs_(profile_prefs),
      url_loader_factory_(std::move(url_loader_factory)),
      network_delay_helper_(std::move(network_delay_helper)),
      channel_(channel),
      metrics_recorder_(*profile_prefs,
                        *identity_manager,
                        *profile_metrics_service) {
  CHECK(signin_client_);
  CHECK(local_state_);
  CHECK(network_delay_helper_);
  pref_change_registrar_.Init(profile_prefs_);
  pref_change_registrar_.Add(
      prefs::kSigninAllowed,
      base::BindRepeating(
          &AccountPreviewDataServiceImpl::OnSigninAllowedPrefChanged,
          base::Unretained(this)));
#if BUILDFLAG(IS_IOS)
  local_state_pref_change_registrar_.Init(local_state_);
  local_state_pref_change_registrar_.Add(
      prefs::kBrowserSigninPolicy,
      base::BindRepeating(
          &AccountPreviewDataServiceImpl::OnSigninAllowedPrefChanged,
          base::Unretained(this)));
#endif

  OnSigninAllowedPrefChanged();
}

AccountPreviewDataServiceImpl::~AccountPreviewDataServiceImpl() = default;

bool AccountPreviewDataServiceImpl::IsRateLimited() const {
  base::TimeDelta rate_limit_duration =
      switches::kAccountPreviewData429RateLimitDuration.Get();
  if (!rate_limit_duration.is_positive()) {
    return false;
  }

  base::Time last_429_time =
      profile_prefs_->GetTime(prefs::kAccountPreviewDataLast429TimePref);
  if (last_429_time.is_null()) {
    return false;
  }

  base::Time now = base::Time::Now();
  if (now < last_429_time) {
    return false;
  }

  return (now - last_429_time) < rate_limit_duration;
}

bool AccountPreviewDataServiceImpl::IsBatchFetchInProgress() const {
  return !all_accounts_fetched_barrier_.is_null() ||
         !deferred_fetch_on_loaded_tokens_callback_.is_null();
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
AccountPreviewDataServiceImpl::GetPreferredAccountForSignin() const {
  return ReadPreferredAccountFromPrefs();
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
AccountPreviewDataServiceImpl::GetPreferredAccountForSwitching() const {
  return ReadSwitchingAccountFromPrefs();
}

void AccountPreviewDataServiceImpl::GetPreferredAccountForSwitchingWhenReady(
    base::OnceCallback<void(std::optional<AccountPreviewPreference>)> callback,
    base::TimeDelta timeout) {
  auto post_result = [&](std::optional<AccountPreviewPreference> result) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
  };

  if (!base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewSwitchingAccount) ||
      !identity_manager_ || !IsSigninAllowed()) {
    post_result(std::nullopt);
    return;
  }

  if (std::optional<AccountPreviewPreference> result =
          GetPreferredAccountForSwitching()) {
    post_result(std::move(result));
    return;
  }

  if (!IsBatchFetchInProgress() || !timeout.is_positive()) {
    post_result(std::nullopt);
    return;
  }

  auto request =
      std::make_unique<PendingPreferenceRequest>(std::move(callback));
  request->timeout_timer.Start(
      FROM_HERE, timeout,
      base::BindOnce(&AccountPreviewDataServiceImpl::
                         OnPendingSwitchingAccountRequestTimedOut,
                     weak_ptr_factory_.GetWeakPtr(), request.get()));
  pending_switching_account_requests_.push_back(std::move(request));
}

void AccountPreviewDataServiceImpl::OnPendingSwitchingAccountRequestTimedOut(
    PendingPreferenceRequest* request) {
  auto it = std::ranges::find_if(pending_switching_account_requests_,
                                 base::MatchesUniquePtr(request));
  CHECK(it != pending_switching_account_requests_.end());
  auto pending_request = std::move(*it);
  pending_switching_account_requests_.erase(it);
  std::move(pending_request->callback).Run(std::nullopt);
}

void AccountPreviewDataServiceImpl::ResolvePendingSwitchingAccountRequests(
    std::optional<AccountPreviewPreference> preference) {
  auto requests = std::exchange(pending_switching_account_requests_, {});
  for (auto& request : requests) {
    request->timeout_timer.Stop();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(request->callback), preference));
  }
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
void AccountPreviewDataServiceImpl::GetBestCrossDeviceAccountWhenReady(
    base::OnceCallback<void(std::optional<GaiaId>)> callback,
    base::TimeDelta timeout) {
  auto post_result = [&](std::optional<GaiaId> result) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
  };

  if (!base::FeatureList::IsEnabled(
          switches::kMeasureGoogleWebAccountAlignment) ||
      !identity_manager_ || !IsSigninAllowed()) {
    post_result(std::nullopt);
    return;
  }

  if (std::optional<GaiaId> result = ReadBestCrossDeviceAccountFromPrefs()) {
    post_result(std::move(result));
    return;
  }

  if (!IsBatchFetchInProgress() || !timeout.is_positive()) {
    post_result(std::nullopt);
    return;
  }

  auto request = std::make_unique<PendingBestCrossDeviceAccountRequest>(
      std::move(callback));
  request->timeout_timer.Start(
      FROM_HERE, timeout,
      base::BindOnce(&AccountPreviewDataServiceImpl::
                         OnPendingBestCrossDeviceAccountRequestTimedOut,
                     weak_ptr_factory_.GetWeakPtr(), request.get()));
  pending_best_cross_device_account_requests_.push_back(std::move(request));
}

void AccountPreviewDataServiceImpl::
    OnPendingBestCrossDeviceAccountRequestTimedOut(
        PendingBestCrossDeviceAccountRequest* request) {
  auto it = std::ranges::find_if(pending_best_cross_device_account_requests_,
                                 base::MatchesUniquePtr(request));
  CHECK(it != pending_best_cross_device_account_requests_.end());
  auto pending_request = std::move(*it);
  pending_best_cross_device_account_requests_.erase(it);
  std::move(pending_request->callback).Run(std::nullopt);
}

void AccountPreviewDataServiceImpl::
    ResolvePendingBestCrossDeviceAccountRequests(
        std::optional<GaiaId> gaia_id) {
  auto requests =
      std::exchange(pending_best_cross_device_account_requests_, {});
  for (auto& request : requests) {
    request->timeout_timer.Stop();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(request->callback), gaia_id));
  }
}
#endif

void AccountPreviewDataServiceImpl::GetPreviewPreferenceForAccount(
    const GaiaId& gaia_id,
    base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
        callback) {
  if (!IsPreferredAccountSelectionEnabled() || !IsSigninAllowed()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (auto it = cached_data_.find(gaia_id); it != cached_data_.end()) {
    std::move(callback).Run(
        ComputeAccountPreviewPreference(gaia_id, it->second));
    return;
  }

  std::optional<CoreAccountId> account_id =
      GetValidAccountIdForSingleRequest(gaia_id);
  if (!account_id.has_value()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (std::optional<AccountPreviewPreference> preference =
          FindMatchingStoredPreviewPreferenceForAccount(gaia_id)) {
    std::move(callback).Run(std::move(preference));
    return;
  }

  EnqueueSinglePreviewDataRequest(
      *account_id, gaia_id,
      base::BindOnce(
          [](const GaiaId& gaia_id, std::optional<AccountPreviewData> data)
              -> std::optional<AccountPreviewPreference> {
            if (!data.has_value()) {
              return std::nullopt;
            }
            return ComputeAccountPreviewPreference(gaia_id, *data);
          },
          gaia_id)
          .Then(std::move(callback)));
}

void AccountPreviewDataServiceImpl::GetPreviewDataForAccount(
    const GaiaId& gaia_id,
    base::OnceCallback<void(std::optional<AccountPreviewData>)> callback) {
  if (!IsSigninAllowed()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  if (auto it = cached_data_.find(gaia_id); it != cached_data_.end()) {
    std::move(callback).Run(it->second);
    return;
  }

  std::optional<CoreAccountId> account_id =
      GetValidAccountIdForSingleRequest(gaia_id);
  if (!account_id.has_value()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  EnqueueSinglePreviewDataRequest(*account_id, gaia_id, std::move(callback));
}

std::optional<CoreAccountId>
AccountPreviewDataServiceImpl::GetValidAccountIdForSingleRequest(
    const GaiaId& gaia_id) const {
  if (!identity_manager_ || !identity_manager_->AreRefreshTokensLoaded()) {
    return std::nullopt;
  }

  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByGaiaId(gaia_id);
  if (account_info.IsEmpty() ||
      !identity_manager_->HasAccountWithRefreshToken(
          account_info.GetAccountId()) ||
      identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          account_info.GetAccountId())) {
    return std::nullopt;
  }

  return account_info.GetAccountId();
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
AccountPreviewDataServiceImpl::FindMatchingStoredPreviewPreferenceForAccount(
    const GaiaId& gaia_id) const {
  if (std::optional<AccountPreviewPreference> preferred =
          ReadPreferredAccountFromPrefs();
      preferred.has_value() && preferred->gaia_id == gaia_id) {
    return preferred;
  }

  if (base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewSwitchingAccount)) {
    if (std::optional<AccountPreviewPreference> switching =
            ReadSwitchingAccountFromPrefs();
        switching.has_value() && switching->gaia_id == gaia_id) {
      return switching;
    }
  }

  return std::nullopt;
}

void AccountPreviewDataServiceImpl::EnqueueSinglePreviewDataRequest(
    const CoreAccountId& account_id,
    const GaiaId& gaia_id,
    base::OnceCallback<void(std::optional<AccountPreviewData>)> callback) {
  if (IsRateLimited()) {
    base::UmaHistogramBoolean("Signin.AccountPreview.SingleRequestRateLimited",
                              true);
    std::move(callback).Run(std::nullopt);
    return;
  }

  account_id_to_gaia_id_[account_id] = gaia_id;
  single_pending_requests_[gaia_id].push_back(std::move(callback));

  if (!active_fetchers_.contains(gaia_id)) {
    FetchAccountPreviewData(gaia_id);
  }
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
void AccountPreviewDataServiceImpl::GetPreferredAccountForSigninAsync(
    base::OnceCallback<void(std::optional<AccountPreviewPreference>)> callback,
    base::TimeDelta timeout) {
  if (!base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewPreferredAccountFRE) ||
      !identity_manager_ || !IsSigninAllowed()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::nullopt));
    return;
  }

  if (std::optional<AccountPreviewPreference> result =
          GetPreferredAccountForSignin()) {
    RecordAsyncPreferredAccountResult(AsyncPreferredAccountResult::kCached);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(result)));
    return;
  }

  auto request =
      std::make_unique<PendingPreferenceRequest>(std::move(callback));
  request->timeout_timer.Start(
      FROM_HERE, timeout,
      base::BindOnce(&AccountPreviewDataServiceImpl::
                         OnPendingPreferredAccountRequestTimedOut,
                     weak_ptr_factory_.GetWeakPtr(), request.get()));
  pending_preferred_account_requests_.push_back(std::move(request));
  EnsureAllAccountsFetched(
      FetchTriggerCause::kPreferredAccountMissingForAsyncFetch);
}

void AccountPreviewDataServiceImpl::OnPendingPreferredAccountRequestTimedOut(
    PendingPreferenceRequest* request) {
  auto it = std::ranges::find_if(pending_preferred_account_requests_,
                                 base::MatchesUniquePtr(request));
  CHECK(it != pending_preferred_account_requests_.end());
  auto pending_request = std::move(*it);
  pending_preferred_account_requests_.erase(it);
  RecordAsyncPreferredAccountResult(AsyncPreferredAccountResult::kTimeout);
  std::move(pending_request->callback).Run(std::nullopt);
}

void AccountPreviewDataServiceImpl::ResolvePendingPreferredAccountRequests(
    std::optional<AccountPreviewPreference> preference,
    AsyncPreferredAccountResult result) {
  auto requests = std::exchange(pending_preferred_account_requests_, {});
  for (auto& request : requests) {
    request->timeout_timer.Stop();
    RecordAsyncPreferredAccountResult(result);
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(request->callback), preference));
  }
}
#endif

std::optional<AccountPreviewData>
AccountPreviewDataServiceImpl::GetAccountPreviewData(
    const GaiaId& gaia_id) const {
  auto it = cached_data_.find(gaia_id);
  if (it != cached_data_.end()) {
    return it->second;
  }
  return std::nullopt;
}

#if BUILDFLAG(IS_ANDROID)
void AccountPreviewDataServiceImpl::UpdateExternalAppAccount(
    const std::optional<std::string>& email) {
  if (!base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewUseAppAccount)) {
    ClearExternalAppAccount();
    return;
  }

  if (!IsSigninAllowed()) {
    ClearExternalAppAccount();
    return;
  }

  CHECK(identity_manager_);
  if (!identity_manager_->AreRefreshTokensLoaded()) {
    deferred_external_app_account_update_callback_ =
        base::BindOnce(&AccountPreviewDataServiceImpl::UpdateExternalAppAccount,
                       weak_ptr_factory_.GetWeakPtr(), email);
    return;
  }

  std::optional<GaiaId> current_external_account =
      ReadExternalAppAccountFromPrefs();
  std::optional<GaiaId> new_external_account;

  if (email.has_value() && !email->empty()) {
    AccountInfo account_info =
        identity_manager_->FindExtendedAccountInfoByEmailAddress(*email);
    if (!account_info.IsEmpty() && !account_info.GetGaiaId().empty()) {
      new_external_account = account_info.GetGaiaId();
    }
  }

  if (current_external_account == new_external_account) {
    if (new_external_account.has_value()) {
      // Refresh the timestamp for the existing account without re-triggering
      // preferred account computation.
      WriteExternalAppAccountToPrefs(*new_external_account, base::Time::Now());
    }
    return;
  }

  if (new_external_account.has_value()) {
    WriteExternalAppAccountToPrefs(*new_external_account, base::Time::Now());
  } else {
    ClearExternalAppAccount();
  }

  // TODO(crbug.com/547785656): Consider triggering fetches for less accounts,
  // as this account may have priority over other accounts, regardless of their
  // sync preview data.
  EnsureAllAccountsFetched(FetchTriggerCause::kExternalAppAccountUpdated);
}

std::optional<GaiaId>
AccountPreviewDataServiceImpl::GetExternalAppAccountForTesting() const {
  return ReadExternalAppAccountFromPrefs();
}
#endif

void AccountPreviewDataServiceImpl::OnPrimaryAccountChanged(
    const PrimaryAccountChangeEvent& event_details) {
  PrimaryAccountChangeEvent::Type event_type =
      event_details.GetEventTypeFor(ConsentLevel::kSignin);
  if (event_type == PrimaryAccountChangeEvent::Type::kNone) {
    return;
  }

  WriteSwitchingAccountToPrefs(/*preference=*/std::nullopt);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  WriteBestCrossDeviceAccountToPrefs(/*gaia_id=*/std::nullopt);
#endif

  switch (event_type) {
    case PrimaryAccountChangeEvent::Type::kNone:
      NOTREACHED();
    case PrimaryAccountChangeEvent::Type::kCleared:
      waiting_for_primary_account_token_ = false;
      EnsureAllAccountsFetched(FetchTriggerCause::kPrimaryAccountCleared);
      return;
    case PrimaryAccountChangeEvent::Type::kSet: {
      MaybeRecordBlessedAccountStatus(event_details);
      // On sign-in, the ordering between `OnPrimaryAccountChanged()` and
      // `OnRefreshTokenUpdatedForAccount()` is not guaranteed. If refresh
      // tokens are already loaded and the token for the primary account is not
      // available yet, wait for `OnRefreshTokenUpdatedForAccount()` to trigger
      // the fetch with `kPrimaryAccountSet`. If refresh tokens are not loaded
      // yet, `EnsureAllAccountsFetched()` will defer the fetch until
      // `OnRefreshTokensLoaded()`.
      const CoreAccountId& primary_account_id =
          event_details.GetCurrentState().primary_account.account_id;
      if (identity_manager_->AreRefreshTokensLoaded() &&
          !identity_manager_->HasAccountWithRefreshToken(primary_account_id)) {
        waiting_for_primary_account_token_ = true;
        return;
      }
      EnsureAllAccountsFetched(FetchTriggerCause::kPrimaryAccountSet);
      return;
    }
  }
}

void AccountPreviewDataServiceImpl::MaybeRecordBlessedAccountStatus(
    const PrimaryAccountChangeEvent& event_details) {
  // Other accounts are not known until refresh tokens are loaded.
  if (!IsPreferredAccountSelectionEnabled() ||
      !identity_manager_->AreRefreshTokensLoaded()) {
    return;
  }
  std::optional<signin_metrics::AccessPoint> access_point =
      event_details.GetSetPrimaryAccountAccessPoint();
  if (!access_point.has_value()) {
    return;
  }

  metrics_recorder_.RecordBlessedAccountStatus(
      ComputeBlessedAccountStatus(
          GetHeuristicContexts(), GetPreferredAccountForSignin(),
          event_details.GetCurrentState().primary_account.gaia),
      *access_point);
}

void AccountPreviewDataServiceImpl::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {
  // This prevents startup refresh token updates from triggering unexpected
  // fetching requests. Startup should only rely on the repeating timer and
  // refresh all accounts preview data.
  if (!identity_manager_->AreRefreshTokensLoaded()) {
    return;
  }

  if (identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          account_info.account_id)) {
    // Treated in `OnErrorStateOfRefreshTokenUpdatedForAccount()`.
    return;
  }

  FetchTriggerCause cause = FetchTriggerCause::kRefreshTokenUpdated;
  if (waiting_for_primary_account_token_ &&
      account_info.account_id ==
          identity_manager_->GetPrimaryAccountId(ConsentLevel::kSignin)) {
    waiting_for_primary_account_token_ = false;
    cause = FetchTriggerCause::kPrimaryAccountSet;
  }

  EnsureAllAccountsFetched(cause);
}

void AccountPreviewDataServiceImpl::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  auto it = account_id_to_gaia_id_.find(account_id);
  if (it == account_id_to_gaia_id_.end()) {
    return;
  }

  GaiaId gaia_id = it->second;
  ProcessAccountRemoval(account_id, gaia_id,
                        FetchTriggerCause::kRefreshTokenRemoved);
}

void AccountPreviewDataServiceImpl::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  if (error.IsPersistentError()) {
    // An account with persistent error / refresh token errors is considered a
    // removed account.
    ProcessAccountRemoval(account_info.account_id, account_info.gaia,
                          FetchTriggerCause::kRefreshTokenInvalidated);
  }
}

bool AccountPreviewDataServiceImpl::HasActiveFetcherForTesting(
    const GaiaId& gaia_id) const {
  AccountPreviewDataFetcher* fetcher =
      GetFetcherForTesting(gaia_id);  // IN-TEST
  return fetcher && fetcher->is_started();
}

AccountPreviewDataFetcher* AccountPreviewDataServiceImpl::GetFetcherForTesting(
    const GaiaId& gaia_id) const {
  auto it = active_fetchers_.find(gaia_id);
  return it != active_fetchers_.end() ? it->second.get() : nullptr;
}

void AccountPreviewDataServiceImpl::SetFetchCompleteCallbackForTesting(
    base::OnceClosure callback) {
  fetch_complete_callback_for_testing_ = std::move(callback);
}

void AccountPreviewDataServiceImpl::SetAllDataAvailableCallbackForTesting(
    base::OnceClosure callback) {
  all_data_available_callback_for_testing_ = std::move(callback);
}

void AccountPreviewDataServiceImpl::OnSingleFetchCompleted(
    const GaiaId& gaia_id,
    std::optional<AccountPreviewData> data,
    bool hit_429) {
  if (hit_429) {
    profile_prefs_->SetTime(prefs::kAccountPreviewDataLast429TimePref,
                            base::Time::Now());
  }

  if (data.has_value()) {
    auto [it, inserted] =
        cached_data_.insert_or_assign(gaia_id, std::move(*data));
    metrics_recorder_.RecordMetrics(gaia_id, it->second);
  }

  MaybeNotifySinglePendingRequests(gaia_id);
  NotifyBatchBarrierOnFetchCompleted(gaia_id);

  active_fetchers_.erase(gaia_id);
  // `gaia_id` is owned by the fetcher and should not be used beyond this point.

  if (fetch_complete_callback_for_testing_) {
    std::move(fetch_complete_callback_for_testing_).Run();
  }
}

void AccountPreviewDataServiceImpl::OnRefreshTokensLoaded() {
  RefreshAccountIdToGaiaIdMapping();
#if BUILDFLAG(IS_ANDROID)
  CleanUpExternalAppAccountIfExpired();
  CleanUpExternalAppAccountIfNotOnDevice();
#endif
  if (deferred_fetch_on_loaded_tokens_callback_) {
    std::move(deferred_fetch_on_loaded_tokens_callback_).Run();
  }
#if BUILDFLAG(IS_ANDROID)
  if (deferred_external_app_account_update_callback_) {
    std::move(deferred_external_app_account_update_callback_).Run();
  }
#endif
}

void AccountPreviewDataServiceImpl::OnIdentityManagerShutdown(
    IdentityManager* identity_manager) {
  CHECK_EQ(identity_manager_, identity_manager);
  identity_manager_observation_.Reset();
  identity_manager_ = nullptr;
  pref_change_registrar_.RemoveAll();
#if BUILDFLAG(IS_IOS)
  local_state_pref_change_registrar_.RemoveAll();
#endif
  repeating_timer_.reset();
  ClearMemoryData();
}

void AccountPreviewDataServiceImpl::RefreshAllAccountPreviewData() {
  // Clear data to ensure a new fresh fetch and preferred data computation is
  // performed.
  ClearAllDataAndResults();
#if BUILDFLAG(IS_ANDROID)
  CleanUpExternalAppAccountIfExpired();
  CleanUpExternalAppAccountIfNotOnDevice();
#endif
  EnsureAllAccountsFetched(FetchTriggerCause::kPeriodicRefresh);
}

void AccountPreviewDataServiceImpl::EnsureAllAccountsFetched(
    FetchTriggerCause cause) {
  CHECK(identity_manager_);
  if (!identity_manager_->AreRefreshTokensLoaded()) {
    deferred_fetch_on_loaded_tokens_callback_ =
        base::BindOnce(&AccountPreviewDataServiceImpl::EnsureAllAccountsFetched,
                       weak_ptr_factory_.GetWeakPtr(), cause);
    return;
  }

  if (IsRateLimited()) {
    base::UmaHistogramEnumeration(
        "Signin.AccountPreview.TriggerCauseRateLimited", cause);
    OnAllAccountsFetchCanceled();
    return;
  }

  const std::vector<CoreAccountInfo> accounts =
      GetAccountsWithValidRefreshTokens();
  // If there are no accounts, there is no need to fetch any data.
  if (accounts.empty()) {
    ClearAllDataAndResults();
    if (cause == FetchTriggerCause::kPeriodicRefresh) {
      // Treat `prefs::kAccountPreviewNonPeriodicFetchCountPref` pref.
      int count = profile_prefs_->GetInteger(
          prefs::kAccountPreviewNonPeriodicFetchCountPref);
      // Only record when previous non-periodic fetches occurred (meaning there
      // were some valid accounts) to ensure we do not record when a profile
      // remains with no accounts for a long time.
      if (count > 0) {
        RecordNonPeriodicFetchesUntilNextPeriodicRefresh(count);
      }
      profile_prefs_->ClearPref(
          prefs::kAccountPreviewNonPeriodicFetchCountPref);
    }
    OnAllAccountsFetchCanceled();
    return;
  }

  base::UmaHistogramEnumeration("Signin.AccountPreview.AllFetchTriggerCause",
                                cause);

  RefreshAccountIdToGaiaIdMapping();

  // Do not perform any fetch in case the previous list used to compute the
  // preferred data is exactly equivalent to the current list of accounts. This
  // will directly be false for all periodic refreshes since the previous list
  // and results are cleared during periodic refreshes.
  // In case the external app account or primary account was updated, or the
  // preferred account was missing when requested asynchronously, we want to
  // trigger a new account computation, so we need to bypass this optimization.
  if (cause != FetchTriggerCause::kExternalAppAccountUpdated &&
      cause != FetchTriggerCause::kPrimaryAccountSet &&
      cause != FetchTriggerCause::kPrimaryAccountCleared &&
      cause != FetchTriggerCause::kPreferredAccountMissingForAsyncFetch &&
      switches::kAccountPreviewDataPersistAccounts.Get() &&
      !HaveAccountsMutatedSinceLastFetch(accounts)) {
    base::UmaHistogramEnumeration(
        "Signin.AccountPreview.TriggerCauseAccountsUnchangedSinceLastFetch",
        cause);
    if (!all_accounts_fetched_barrier_) {
      OnAllAccountsFetchCanceled();
    }
    return;
  }

  std::vector<GaiaId> gaia_ids_to_fetch;
  for (const auto& account : accounts) {
    if (!cached_data_.contains(account.gaia)) {
      gaia_ids_to_fetch.push_back(account.gaia);
    }
  }

  if (gaia_ids_to_fetch.empty()) {
    // This scenario may happen if an account was removed/invalidated, which
    // would cause changes to the account list used (bypassing the optimization
    // above in `HaveAccountsMutatedSinceLastFetch()`) while potentially still
    // having the previous cached used in the initial computation. So a
    // preferred account computation is needed.

    base::UmaHistogramEnumeration(
        "Signin.AccountPreview.TriggerCauseWithAllCachesAvailable", cause);

    // If there are on-going active fetches, they will complete the barrier
    // and finalize the batch when done. Otherwise, all caches are already
    // available, so immediately finalize and recompute the preferred account.
    if (active_fetchers_.empty()) {
      OnAllFetchesCompleted(/*should_reset_periodic_timer=*/false);
    }
    return;
  }

  RecordSuccessfulFetchingMetrics(profile_prefs_, accounts.size(),
                                  gaia_ids_to_fetch.size(), cause);

  // Reset the periodic timer if all data was fetched and this refresh was not
  // triggered by the periodic timer.
  bool should_reset_periodic_timer =
      (cause != FetchTriggerCause::kPeriodicRefresh) &&
      (gaia_ids_to_fetch.size() == accounts.size());

  // The barrier count must match the total number of active fetchers that will
  // exist in `active_fetchers_` (including pre-existing in-flight fetchers that
  // are not in `gaia_ids_to_fetch`), ensuring `all_accounts_fetched_barrier_`
  // remains valid until all active fetchers complete or are removed.
  size_t target_fetcher_count = active_fetchers_.size();
  for (const auto& gaia_id : gaia_ids_to_fetch) {
    if (!active_fetchers_.contains(gaia_id)) {
      target_fetcher_count++;
    }
  }

  CHECK_GT(target_fetcher_count, 0u);
  batch_gaia_ids_.clear();
  for (const auto& [id, fetcher] : active_fetchers_) {
    batch_gaia_ids_.insert(id);
  }
  for (const auto& id : gaia_ids_to_fetch) {
    batch_gaia_ids_.insert(id);
  }

  all_accounts_fetched_barrier_ = base::BarrierClosure(
      target_fetcher_count,
      base::BindOnce(&AccountPreviewDataServiceImpl::OnAllFetchesCompleted,
                     weak_ptr_factory_.GetWeakPtr(),
                     should_reset_periodic_timer));

  for (const auto& gaia_id : gaia_ids_to_fetch) {
    FetchAccountPreviewData(gaia_id);
  }
}

void AccountPreviewDataServiceImpl::FetchAccountPreviewData(
    const GaiaId& gaia_id) {
  CHECK(identity_manager_);
  CHECK(identity_manager_->AreRefreshTokensLoaded());

  if (active_fetchers_.contains(gaia_id)) {
    return;
  }

  active_fetchers_[gaia_id] = std::make_unique<AccountPreviewDataFetcher>(
      gaia_id, identity_manager_, url_loader_factory_, channel_,
      sync_service_ ? sync_service_->GetCurrentDeviceCacheGuidsForAllGaiaIds()
                    : base::flat_set<std::string>(),
      base::BindOnce(&AccountPreviewDataServiceImpl::OnSingleFetchCompleted,
                     weak_ptr_factory_.GetWeakPtr()));

  // TODO(crbug.com/510760810): Consider adding the retry logic while an active
  // fetch is already in flight and the connection is lost.
  network_delay_helper_->DelayNetworkCall(
      base::BindOnce(&AccountPreviewDataServiceImpl::StartFetch,
                     weak_ptr_factory_.GetWeakPtr(), gaia_id));
}

void AccountPreviewDataServiceImpl::StartFetch(const GaiaId& gaia_id) {
  // If the account's refresh token was removed while waiting for network delay,
  // `OnRefreshTokenRemovedForAccount()` ran synchronously, notified the
  // barrier, and erased the fetcher from `active_fetchers_`.
  auto it = active_fetchers_.find(gaia_id);
  if (it == active_fetchers_.end()) {
    return;
  }

  if (IsRateLimited()) {
    OnSingleFetchCompleted(gaia_id, /*data=*/std::nullopt, /*hit_429=*/false);
    return;
  }

  // Preconnect to the Sync Preview server before starting the fetcher (which
  // first requests an OAuth access token) so the connection handshake runs in
  // parallel with token acquisition.
  MaybePreconnectSockets();
  it->second->Start();
}

void AccountPreviewDataServiceImpl::MaybePreconnectSockets() {
  if (!base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewDataFetchOptimizations) ||
      !switches::kAccountPreviewDataPreconnect.Get()) {
    return;
  }

  // Only preconnect if no other fetcher in the current batch has started yet,
  // avoiding redundant PreconnectSockets IPCs when fetching multiple accounts.
  if (std::ranges::any_of(active_fetchers_, [](const auto& pair) {
        return pair.second->is_started();
      })) {
    return;
  }

  // Preconnect the HTTPS socket to the Sync Preview server while the OAuth
  // token is being fetched, saving connection establishment round-trips.
  // Using the base URL is sufficient because socket pools are keyed by origin,
  // and both statistics and entity previews requests are multiplexed over the
  // same HTTP/2 or HTTP/3 connection.
  // Note: `AccountPreviewDataFetcher::kCredentialsMode` (`kOmit` ->
  // `PRIVACY_MODE_ENABLED`) and the same-site `NetworkAnonymizationKey` must
  // match the `ResourceRequest`s created by `AccountPreviewDataFetcher` (which
  // get an automatically assigned same-site `IsolationInfo` from the browser
  // process `URLLoaderFactory`) so the preconnected socket is reused.
  const GURL base_url =
      AccountPreviewDataFetcher::GetBaseUrlForChannel(channel_);
  signin_client_->GetNetworkContext()->PreconnectSockets(
      /*num_streams=*/1, base_url, AccountPreviewDataFetcher::kCredentialsMode,
      net::NetworkAnonymizationKey::CreateSameSite(
          net::SchemefulSite(base_url)),
      network::GetNoOpNetworkRestrictionsId(),
      net::MutableNetworkTrafficAnnotationTag(
          AccountPreviewDataFetcher::GetTrafficAnnotation()),
      /*keepalive_config=*/std::nullopt, mojo::NullRemote());
}

std::vector<AccountPreviewHeuristicContext>
AccountPreviewDataServiceImpl::GetHeuristicContexts() const {
  // Get candidate accounts in platform display priority order (where index 0 is
  // the platform's default account for promos).
  std::vector<AccountInfo> ordered_accounts =
      GetOrderedAccountsForDisplay(identity_manager_, local_state_);
  CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(ConsentLevel::kSignin);

#if BUILDFLAG(IS_ANDROID)
  std::optional<GaiaId> external_app_account =
      ReadExternalAppAccountFromPrefs();
#endif
  std::vector<AccountPreviewHeuristicContext> contexts;
  for (const AccountInfo& account : ordered_accounts) {
    const bool is_primary = account.GetAccountId() == primary_account_id;
    if (!is_primary &&
        (!identity_manager_->HasAccountWithRefreshToken(
             account.GetAccountId()) ||
         identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
             account.GetAccountId()))) {
      continue;
    }

    auto cache_it = cached_data_.find(account.GetGaiaId());
    const AccountPreviewData* preview_data =
        cache_it != cached_data_.end() ? &cache_it->second : nullptr;

    contexts.push_back(AccountPreviewHeuristicContext{
        .gaia_id = account.GetGaiaId(),
#if DCHECK_IS_ON()
        .email = std::string(account.GetEmail()),
#endif
        .preview_data = preview_data,
        .is_primary = is_primary,
        // Treat unknown management or child status as managed/child until
        // confirmed otherwise so non-regular accounts are never offered before
        // their status is known.
        .is_managed = account.IsManaged() != signin::Tribool::kFalse,
        .is_child = account.IsChildAccount() != signin::Tribool::kFalse,
#if BUILDFLAG(IS_ANDROID)
        .is_external_app_primary = external_app_account.has_value() &&
                                   *external_app_account == account.GetGaiaId(),
#else
        .is_external_app_primary = false,
#endif
        .is_signed_in_on_other_profile =
            signin_client_->IsAccountSignedInOnOtherProfile(
                account.GetGaiaId()),
    });
  }
  return contexts;
}

AccountPreviewSelectionResult
AccountPreviewDataServiceImpl::ComputeAndStorePreferredAccount(
    base::span<const AccountPreviewHeuristicContext> contexts) {
  AccountPreviewSelectionResult result =
      ComputePreferredAccountForSignin(contexts);
  if (IsPreferredAccountSelectionEnabled()) {
    WritePreferredAccountToPrefs(result.preference);
  }
  metrics_recorder_.RecordSelectionHeuristicResult(contexts, result);
  return result;
}

AccountSwitchingSelectionResult
AccountPreviewDataServiceImpl::ComputeAndStoreSwitchingAccount(
    base::span<const AccountPreviewHeuristicContext> contexts) {
  AccountSwitchingSelectionResult result =
      ComputeAccountSwitchingSelection(contexts);
  if (base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewSwitchingAccount)) {
    WriteSwitchingAccountToPrefs(result.preference);
  }
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (base::FeatureList::IsEnabled(
          switches::kMeasureGoogleWebAccountAlignment)) {
    WriteBestCrossDeviceAccountToPrefs(ComputeBestCrossDeviceAccount(contexts));
  } else {
    WriteBestCrossDeviceAccountToPrefs(/*gaia_id=*/std::nullopt);
  }
#endif
  metrics_recorder_.RecordSwitchingHeuristicResult(result);
  return result;
}

std::vector<CoreAccountInfo>
AccountPreviewDataServiceImpl::GetAccountsWithValidRefreshTokens() const {
  CHECK(identity_manager_);
  std::vector<CoreAccountInfo> accounts;
  for (const auto& account :
       identity_manager_->GetAccountsWithRefreshTokens()) {
    if (!identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
            account.account_id)) {
      accounts.push_back(account);
    }
  }
  return accounts;
}

void AccountPreviewDataServiceImpl::RefreshAccountIdToGaiaIdMapping() {
  for (const auto& account : GetAccountsWithValidRefreshTokens()) {
    account_id_to_gaia_id_[account.account_id] = account.gaia;
  }
}

bool AccountPreviewDataServiceImpl::HaveAccountsMutatedSinceLastFetch(
    const std::vector<CoreAccountInfo>& accounts) const {
  absl::flat_hash_set<std::string> last_used_gaia_ids;
  for (const auto& val :
       profile_prefs_->GetList(prefs::kAccountPreviewDataLastFetchAccounts)) {
    if (const std::string* str = val.GetIfString()) {
      last_used_gaia_ids.insert(*str);
    }
  }
  if (accounts.size() != last_used_gaia_ids.size()) {
    return true;
  }
  for (const auto& account : accounts) {
    if (!last_used_gaia_ids.contains(account.gaia.ToString())) {
      return true;
    }
  }
  return false;
}

void AccountPreviewDataServiceImpl::RecordAccountsUsedForLastFetch() {
  if (switches::kAccountPreviewDataPersistAccounts.Get()) {
    base::ListValue account_list;
    for (const auto& [account_id, gaia_id] : account_id_to_gaia_id_) {
      account_list.Append(gaia_id.ToString());
    }
    profile_prefs_->SetList(prefs::kAccountPreviewDataLastFetchAccounts,
                            std::move(account_list));
  } else {
    profile_prefs_->ClearPref(prefs::kAccountPreviewDataLastFetchAccounts);
  }
}

void AccountPreviewDataServiceImpl::OnAllFetchesCompleted(
    bool should_reset_periodic_timer) {
  all_accounts_fetched_barrier_.Reset();
  batch_gaia_ids_.clear();

  RecordAccountsUsedForLastFetch();

  std::vector<AccountPreviewHeuristicContext> contexts = GetHeuristicContexts();
  AccountPreviewSelectionResult selection_result =
      ComputeAndStorePreferredAccount(contexts);
  AccountSwitchingSelectionResult switching_result =
      ComputeAndStoreSwitchingAccount(contexts);
  metrics_recorder_.RecordDailyBlessedAccountState(contexts, selection_result,
                                                   switching_result);

  if (should_reset_periodic_timer) {
    ResetTimer();
  }

  FinalizeAllAccountsFetch(/*fetch_completed=*/true);
}

void AccountPreviewDataServiceImpl::OnAllAccountsFetchCanceled() {
  FinalizeAllAccountsFetch(/*fetch_completed=*/false);
}

void AccountPreviewDataServiceImpl::FinalizeAllAccountsFetch(
    bool fetch_completed) {
  ResolvePendingSwitchingAccountRequests(GetPreferredAccountForSwitching());
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  ResolvePendingBestCrossDeviceAccountRequests(
      ReadBestCrossDeviceAccountFromPrefs());
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  if (!pending_preferred_account_requests_.empty()) {
    std::optional<AccountPreviewPreference> preference =
        GetPreferredAccountForSignin();
    AsyncPreferredAccountResult result =
        fetch_completed
            ? (preference.has_value()
                   ? AsyncPreferredAccountResult::kFetchedWithResult
                   : AsyncPreferredAccountResult::kFetchedWithoutResult)
            : AsyncPreferredAccountResult::kCancelled;
    ResolvePendingPreferredAccountRequests(std::move(preference), result);
  }
#endif

  if (all_data_available_callback_for_testing_) {
    std::move(all_data_available_callback_for_testing_).Run();
  }
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
AccountPreviewDataServiceImpl::ReadPreferredAccountFromPrefs() const {
  return ReadAccountPreviewPreferenceFromPrefs(
      *profile_prefs_, prefs::kAccountPreviewPreference);
}

void AccountPreviewDataServiceImpl::WritePreferredAccountToPrefs(
    std::optional<AccountPreviewPreference> preference) {
  WriteAccountPreviewPreferenceToPrefs(
      *profile_prefs_, prefs::kAccountPreviewPreference, std::move(preference));
}

std::optional<AccountPreviewDataService::AccountPreviewPreference>
AccountPreviewDataServiceImpl::ReadSwitchingAccountFromPrefs() const {
  return ReadAccountPreviewPreferenceFromPrefs(
      *profile_prefs_, prefs::kAccountPreviewSwitchingPreference);
}

void AccountPreviewDataServiceImpl::WriteSwitchingAccountToPrefs(
    std::optional<AccountPreviewPreference> preference) {
  WriteAccountPreviewPreferenceToPrefs(
      *profile_prefs_, prefs::kAccountPreviewSwitchingPreference,
      std::move(preference));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
std::optional<GaiaId>
AccountPreviewDataServiceImpl::ReadBestCrossDeviceAccountFromPrefs() const {
  const std::string& gaia_id =
      profile_prefs_->GetString(prefs::kAccountPreviewBestCrossDeviceAccount);
  if (gaia_id.empty()) {
    return std::nullopt;
  }
  return GaiaId(gaia_id);
}

void AccountPreviewDataServiceImpl::WriteBestCrossDeviceAccountToPrefs(
    std::optional<GaiaId> gaia_id) {
  if (!gaia_id.has_value() || gaia_id->empty()) {
    profile_prefs_->ClearPref(prefs::kAccountPreviewBestCrossDeviceAccount);
    return;
  }
  profile_prefs_->SetString(prefs::kAccountPreviewBestCrossDeviceAccount,
                            gaia_id->ToString());
}
#endif

void AccountPreviewDataServiceImpl::ResetTimer() {
  profile_prefs_->SetTime(prefs::kAccountPreviewDataLastUpdatePref,
                          base::Time::Now());
  CreateAndStartRepeatingTimer();
}

bool AccountPreviewDataServiceImpl::IsSigninAllowed() const {
  if (!profile_prefs_->GetBoolean(prefs::kSigninAllowed)) {
    return false;
  }
#if BUILDFLAG(IS_IOS)
  if (local_state_->GetInteger(prefs::kBrowserSigninPolicy) ==
      kBrowserSigninModeDisabled) {
    return false;
  }
#endif
  return true;
}

void AccountPreviewDataServiceImpl::OnSigninAllowedPrefChanged() {
  if (IsSigninAllowed()) {
    if (!identity_manager_observation_.IsObserving()) {
      identity_manager_observation_.Observe(identity_manager_);
      CreateAndStartRepeatingTimer();
#if BUILDFLAG(IS_ANDROID)
      CleanUpExternalAppAccountIfExpired();
#endif
      if (identity_manager_->AreRefreshTokensLoaded()) {
        RefreshAccountIdToGaiaIdMapping();
#if BUILDFLAG(IS_ANDROID)
        CleanUpExternalAppAccountIfNotOnDevice();
#endif
      }
    }
    return;
  }

  identity_manager_observation_.Reset();
  repeating_timer_.reset();
#if BUILDFLAG(IS_ANDROID)
  ClearExternalAppAccount();
#endif
  ClearAllDataAndResults();
}

void AccountPreviewDataServiceImpl::CreateAndStartRepeatingTimer() {
  repeating_timer_ = std::make_unique<PersistentRepeatingTimer>(
      profile_prefs_, prefs::kAccountPreviewDataLastUpdatePref,
      std::max(switches::kAccountPreviewDataPeriodicRefreshTiming.Get(),
               kMinPeriodicRefreshInterval),
      base::BindRepeating(
          &AccountPreviewDataServiceImpl::RefreshAllAccountPreviewData,
          weak_ptr_factory_.GetWeakPtr()));
  repeating_timer_->Start();
}

void AccountPreviewDataServiceImpl::NotifyBatchBarrierOnFetchCompleted(
    const GaiaId& gaia_id) {
  if (batch_gaia_ids_.erase(gaia_id)) {
    CHECK(all_accounts_fetched_barrier_);
    all_accounts_fetched_barrier_.Run();
  }
}

void AccountPreviewDataServiceImpl::MaybeNotifySinglePendingRequests(
    const GaiaId& gaia_id) {
  auto it = single_pending_requests_.find(gaia_id);
  if (it == single_pending_requests_.end() || it->second.empty()) {
    return;
  }

  std::optional<AccountPreviewData> data;
  auto cache_it = cached_data_.find(gaia_id);
  if (cache_it != cached_data_.end()) {
    data = cache_it->second;
  }

  auto callbacks = std::move(it->second);
  single_pending_requests_.erase(it);
  for (auto& cb : callbacks) {
    std::move(cb).Run(data);
  }
}

void AccountPreviewDataServiceImpl::ClearAllSinglePendingRequests() {
  auto pending_requests = std::exchange(single_pending_requests_, {});
  for (auto& [gaia_id, callbacks] : pending_requests) {
    for (auto& cb : callbacks) {
      std::move(cb).Run(std::nullopt);
    }
  }
}

void AccountPreviewDataServiceImpl::ProcessAccountRemoval(
    const CoreAccountId& account_id,
    const GaiaId& gaia_id,
    FetchTriggerCause trigger_cause) {
  account_id_to_gaia_id_.erase(account_id);
  if (account_id_to_gaia_id_.empty()) {
    profile_prefs_->ClearPref(prefs::kAccountPreviewDataLastFetchAccounts);
  }

#if BUILDFLAG(IS_ANDROID)
  std::optional<GaiaId> external_app_account_gaia_id =
      ReadExternalAppAccountFromPrefs();
  if (external_app_account_gaia_id.has_value() &&
      *external_app_account_gaia_id == gaia_id) {
    ClearExternalAppAccount();
  }
#endif

  cached_data_.erase(gaia_id);
  if (active_fetchers_.contains(gaia_id)) {
    MaybeNotifySinglePendingRequests(gaia_id);
    // `all_accounts_fetched_barrier_` relies on fetcher results, so it should
    // be called before clearing the active fetcher.
    NotifyBatchBarrierOnFetchCompleted(gaia_id);
    active_fetchers_.erase(gaia_id);
  }

  bool should_recompute = false;
  auto preferred_account = GetPreferredAccountForSignin();
  if (preferred_account && preferred_account->gaia_id == gaia_id) {
    WritePreferredAccountToPrefs(/*preference=*/std::nullopt);
    should_recompute = true;
  }

  const bool is_primary = account_id == identity_manager_->GetPrimaryAccountId(
                                            ConsentLevel::kSignin);
  auto switching_account = GetPreferredAccountForSwitching();
  if (is_primary ||
      (switching_account && switching_account->gaia_id == gaia_id)) {
    WriteSwitchingAccountToPrefs(/*preference=*/std::nullopt);
    should_recompute = true;
  }

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::optional<GaiaId> best_cross_device_account =
      ReadBestCrossDeviceAccountFromPrefs();
  if (is_primary ||
      (best_cross_device_account && *best_cross_device_account == gaia_id)) {
    WriteBestCrossDeviceAccountToPrefs(/*gaia_id=*/std::nullopt);
    if (base::FeatureList::IsEnabled(
            switches::kMeasureGoogleWebAccountAlignment)) {
      should_recompute = true;
    }
  }
#endif

  if (should_recompute) {
    EnsureAllAccountsFetched(trigger_cause);
  }
}

void AccountPreviewDataServiceImpl::ClearMemoryData() {
  cached_data_.clear();
  active_fetchers_.clear();
  ClearAllSinglePendingRequests();
  all_accounts_fetched_barrier_.Reset();
  batch_gaia_ids_.clear();
  account_id_to_gaia_id_.clear();
  waiting_for_primary_account_token_ = false;
  deferred_fetch_on_loaded_tokens_callback_.Reset();
  ResolvePendingSwitchingAccountRequests(/*preference=*/std::nullopt);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  ResolvePendingBestCrossDeviceAccountRequests(/*gaia_id=*/std::nullopt);
#endif
#if BUILDFLAG(IS_ANDROID)
  deferred_external_app_account_update_callback_.Reset();
#endif
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  ResolvePendingPreferredAccountRequests(
      /*preference=*/std::nullopt, AsyncPreferredAccountResult::kCancelled);
#endif
}

void AccountPreviewDataServiceImpl::ClearStoredResults() {
  profile_prefs_->ClearPref(prefs::kAccountPreviewDataLastFetchAccounts);
  WritePreferredAccountToPrefs(/*preference=*/std::nullopt);
  WriteSwitchingAccountToPrefs(/*preference=*/std::nullopt);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  WriteBestCrossDeviceAccountToPrefs(/*gaia_id=*/std::nullopt);
#endif
}

void AccountPreviewDataServiceImpl::ClearAllDataAndResults() {
  ClearMemoryData();
  ClearStoredResults();
}

#if BUILDFLAG(IS_ANDROID)
std::optional<GaiaId>
AccountPreviewDataServiceImpl::ReadExternalAppAccountFromPrefs() const {
  if (!base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewUseAppAccount)) {
    return std::nullopt;
  }

  const base::DictValue& dict =
      profile_prefs_->GetDict(prefs::kAccountPreviewExternalAppAccount);
  const std::string* gaia_id_str =
      dict.FindString(kExternalAppAccountDictGaiaIdKey);
  if (!gaia_id_str || gaia_id_str->empty()) {
    return std::nullopt;
  }

  const base::Value* time_val = dict.Find(kExternalAppAccountDictTimestampKey);
  if (!time_val) {
    return std::nullopt;
  }

  std::optional<base::Time> last_update = base::ValueToTime(time_val);
  if (!last_update.has_value()) {
    return std::nullopt;
  }

  if (base::Time::Now() - *last_update >
      switches::kAccountPreviewAppAccountExpirationDuration.Get()) {
    return std::nullopt;
  }

  return GaiaId(*gaia_id_str);
}

void AccountPreviewDataServiceImpl::WriteExternalAppAccountToPrefs(
    const GaiaId& gaia_id,
    base::Time timestamp) {
  CHECK(!gaia_id.empty());
  base::DictValue dict;
  dict.Set(kExternalAppAccountDictGaiaIdKey, gaia_id.ToString());
  dict.Set(kExternalAppAccountDictTimestampKey, base::TimeToValue(timestamp));
  profile_prefs_->SetDict(prefs::kAccountPreviewExternalAppAccount,
                          std::move(dict));
}

void AccountPreviewDataServiceImpl::ClearExternalAppAccount() {
  profile_prefs_->ClearPref(prefs::kAccountPreviewExternalAppAccount);
}

void AccountPreviewDataServiceImpl::CleanUpExternalAppAccountIfExpired() {
  const base::DictValue& dict =
      profile_prefs_->GetDict(prefs::kAccountPreviewExternalAppAccount);
  if (dict.empty()) {
    return;
  }

  // Reading the pref contains the check for the expiration time. This avoid
  // creating a timer specifically for this purpose. Calling
  // `CleanUpExternalAppAccountIfExpired()` periodically/when appriorate
  // should allow to clear this pref based on expiry date accurately enough.
  if (!ReadExternalAppAccountFromPrefs().has_value()) {
    ClearExternalAppAccount();
  }
}

void AccountPreviewDataServiceImpl::CleanUpExternalAppAccountIfNotOnDevice() {
  std::optional<GaiaId> stored_gaia_id = ReadExternalAppAccountFromPrefs();
  if (!stored_gaia_id.has_value()) {
    return;
  }

  for (const CoreAccountInfo& account :
       identity_manager_->GetAccountsWithRefreshTokens()) {
    if (account.gaia == *stored_gaia_id) {
      return;
    }
  }

  ClearExternalAppAccount();
}
#endif

}  // namespace signin
