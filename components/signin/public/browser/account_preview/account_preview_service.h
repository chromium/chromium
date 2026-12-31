// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_SERVICE_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_SERVICE_H_

#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/account_preview/account_preview_data.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "google_apis/gaia/gaia_id.h"

class PrefRegistrySimple;

namespace signin {

// Represents the quartile tier classification of sync data count relative to
// thresholds.
// These values are persisted to logs/prefs. Entries should not be renumbered
// and numeric values should never be reused.
enum class SyncDataQuartile {
  kZero = 0,
  kBelowQ1 = 1,     // 0 < count < Q1
  kQ1ToMedian = 2,  // Q1 <= count < Median
  kMedianToQ3 = 3,  // Median <= count < Q3
  kAboveQ3 = 4,     // count >= Q3

  kMaxValue = kAboveQ3,
};

// Functions used to persist/retrieve SyncDataQuartile from/to prefs.
std::optional<SyncDataQuartile> SyncDataQuartileFromValue(int value);
int SyncDataQuartileToValue(SyncDataQuartile quartile);

struct PreferredDataTypeInfo {
  syncer::DataType data_type = syncer::UNSPECIFIED;
  SyncDataQuartile quartile = SyncDataQuartile::kZero;

  bool is_above_or_at_median() const {
    return quartile >= SyncDataQuartile::kMedianToQ3;
  }

  bool operator==(const PreferredDataTypeInfo&) const = default;
};

struct PreferredDeviceInfo {
  sync_pb::SyncEnums_DeviceFormFactor form_factor =
      sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED;
  syncer::DataTypeSet enabled_data_types;

  bool operator==(const PreferredDeviceInfo&) const = default;
};

// A keyed service that provides preview data and usage metrics for the
// signed-in accounts in the profile.
class AccountPreviewService : public KeyedService {
 public:
  struct AccountPreviewPreference {
    GaiaId gaia_id;
    std::vector<PreferredDataTypeInfo> preferred_data_types;
    // Most recently used other device where `gaia_id` is signed in.
    PreferredDeviceInfo other_device_info;

    bool operator==(const AccountPreviewPreference&) const = default;
  };

  AccountPreviewService() = default;
  AccountPreviewService(const AccountPreviewService&) = delete;
  AccountPreviewService& operator=(const AccountPreviewService&) = delete;
  ~AccountPreviewService() override = default;

  // Registers the preferences used by this service.
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // Returns the account with refresh tokens that has the most interesting
  // preview data when offering signed-out users to sign in. If preview data
  // for accounts is not fetched yet, the first account is returned by default.
  // Returns `std::nullopt` if no accounts with refresh tokens exist.
  virtual std::optional<AccountPreviewPreference> GetPreferredAccountForSignin()
      const = 0;

  // Returns the secondary account with refresh tokens that has significantly
  // more sync data than the primary account when offering signed-in users to
  // switch accounts. Returns `std::nullopt` if no account qualifies, if there
  // is no primary account, or if preview data is not fetched yet.
  virtual std::optional<AccountPreviewPreference>
  GetPreferredAccountForSwitching() const = 0;

  // Asynchronously returns the preferred account for switching. Unlike
  // `GetPreferredAccountForSigninAsync()`, this never triggers a new network
  // fetch: if a preference is already stored, it is returned via a posted task;
  // otherwise, if a batch fetch is in progress, waits up to `timeout` for it to
  // finish before returning the result (or `std::nullopt` on timeout,
  // cancellation, or shutdown).
  virtual void GetPreferredAccountForSwitchingWhenReady(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback,
      base::TimeDelta timeout) = 0;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // Asynchronously returns the GaiaId of the best cross-device secondary
  // account for switching analysis, using a relaxed version of the selection
  // rules used in `GetPreferredAccountForSwitching()` (see
  // `ComputeBestCrossDeviceAccount()` for the full rules). Never use this to
  // gate switching promo UI; use `GetPreferredAccountForSwitching()` instead.
  //
  // Same waiting semantics as `GetPreferredAccountForSwitchingWhenReady()`.
  virtual void GetBestCrossDeviceAccountWhenReady(
      base::OnceCallback<void(std::optional<GaiaId>)> callback,
      base::TimeDelta timeout) = 0;
#endif

  // Retrieves the preview preference for a single account specified by
  // `gaia_id`. If data is already cached in memory or stored in prefs (as the
  // preferred signin or switching account), or if sign-in is disallowed/the
  // feature is disabled/the account is invalid/tokens are
  // unloaded/rate-limited, `callback` is invoked synchronously with the result.
  // Otherwise, attaches to an ongoing fetch if one exists or starts a new
  // network fetch (without computing preferred/switching accounts), and invokes
  // `callback` asynchronously upon completion.
  virtual void GetPreviewPreferenceForAccount(
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback) = 0;

  // Retrieves the preview data (including exact counts per data type and device
  // previews) for a single account specified by `gaia_id`. If data is already
  // cached or sign-in is disallowed/the account is invalid/tokens are
  // unloaded/rate-limited, `callback` is invoked synchronously with the result.
  // Otherwise, attaches to an ongoing fetch if one exists or starts a new
  // network fetch (without computing preferred/switching accounts), and invokes
  // `callback` asynchronously upon completion.
  virtual void GetPreviewDataForAccount(
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewData>)> callback) = 0;

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // Asynchronous version of `GetPreferredAccountForSignin()`, which returns the
  // stored preferred account if available, or triggers a fetch and waits for
  // the preferred account computation to complete.
  //
  // Note: This method is currently FRE-specific (for feature flag gating), but
  // is ready to be easily reused for other callers if needed.
  //
  // `callback` is always run asynchronously once, with the value of
  // `GetPreferredAccountForSignin()` at the time it is resolved:
  // - without triggering a fetch, if `GetPreferredAccountForSignin()` already
  //   has a value,
  // - once the triggered preferred account fetch and computation complete (or
  //   are canceled, e.g. when rate-limited or no accounts exist).
  //
  // `callback` is run with `std::nullopt` if
  // `kEnableAccountPreviewPreferredAccountFRE` is disabled, if sign-in is
  // disallowed, if the computation does not complete within `timeout`, or when
  // the service shuts down.
  virtual void GetPreferredAccountForSigninAsync(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback,
      base::TimeDelta timeout) = 0;
#endif

#if BUILDFLAG(IS_ANDROID)
  // Updates the account currently used by the external 1P app. A null/empty
  // value means that no account is signed-in in the app.
  virtual void UpdateExternalAppAccount(
      const std::optional<std::string>& email) = 0;
#endif
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_SERVICE_H_
