// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_WEBDATA_ADDRESSES_CONTACT_INFO_DATA_TYPE_CONTROLLER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_WEBDATA_ADDRESSES_CONTACT_INFO_DATA_TYPE_CONTROLLER_H_

#include <memory>

#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "components/sync/base/sync_mode.h"
#include "components/sync/base/sync_stop_metadata_fate.h"
#include "components/sync/service/data_type_controller.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_observer.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <string>

#include "base/functional/callback.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace signin {
enum class AccountManagedStatusFinderOutcome;
}  // namespace signin

namespace syncer {
class DataTypeControllerDelegate;
class DataTypeLocalDataBatchUploader;
}  // namespace syncer

namespace autofill {

#if BUILDFLAG(IS_CHROMEOS)
// Precondition evaluation outcome for non-Google enterprise (Dasher) accounts
// on ChromeOS.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(ContactInfoDasherPreconditionOutcome)
enum class ContactInfoDasherPreconditionOutcome {
  kAllowed = 0,
  kBlockedByChromeOsDpmCountry = 1,
  kBlockedByChromeOsUnknownCountry = 2,
  kBlockedByChromeOsUnknownEnrollment = 3,
  kMaxValue = kBlockedByChromeOsUnknownEnrollment,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/autofill/enums.xml:ContactInfoDasherPreconditionOutcome)

// Embedder-supplied ChromeOS device attributes used to evaluate Data Processor
// Mode (DPM) eligibility for Dasher accounts. Kept at namespace scope so
// embedders (e.g. `CommonControllerBuilder`) can forward-declare it without
// including this header.
struct ContactInfoChromeOsDeviceInfo {
  // `std::nullopt` if device enrollment state is unavailable.
  std::optional<bool> is_enterprise_managed;
  // ISO 3166-1 alpha-2 country code (case-insensitive), or empty if
  // unavailable.
  std::string country_code;
};

// Returns `std::nullopt` if device info cannot be queried safely (e.g. during
// browser shutdown).
using ContactInfoChromeOsDeviceInfoGetter =
    base::RepeatingCallback<std::optional<ContactInfoChromeOsDeviceInfo>()>;
#endif  // BUILDFLAG(IS_CHROMEOS)

class ContactInfoDataTypeController : public syncer::DataTypeController,
                                      public syncer::SyncServiceObserver {
 public:
  // On ChromeOS, `chromeos_device_info_getter` must be non-null so ChromeOS
  // Data Processor Mode restrictions are always evaluated for Dasher accounts.
  ContactInfoDataTypeController(
      std::unique_ptr<syncer::DataTypeControllerDelegate>
          delegate_for_full_sync_mode,
      std::unique_ptr<syncer::DataTypeControllerDelegate>
          delegate_for_transport_mode,
      syncer::SyncService* sync_service,
      std::unique_ptr<syncer::DataTypeLocalDataBatchUploader> batch_uploader
#if BUILDFLAG(IS_CHROMEOS)
      ,
      ContactInfoChromeOsDeviceInfoGetter chromeos_device_info_getter
#endif  // BUILDFLAG(IS_CHROMEOS)
  );
  ~ContactInfoDataTypeController() override;

  ContactInfoDataTypeController(const ContactInfoDataTypeController&) = delete;
  ContactInfoDataTypeController& operator=(
      const ContactInfoDataTypeController&) = delete;

 private:
  // DataTypeController overrides.
  void LoadModels(const syncer::ConfigureContext& configure_context,
                  const ModelLoadCallback& model_load_callback) override;
  PreconditionState GetPreconditionState(
      const PreconditionContext& context) const override;
  void Stop(syncer::SyncStopMetadataFate fate, StopCallback callback) override;

  // syncer::SyncServiceObserver overrides.
  void OnStateChanged(syncer::SyncService* sync) override;
  void OnSyncShutdown(syncer::SyncService* sync) override;

  // Evaluates `CONTACT_INFO` eligibility from `account_managed_status`.
  PreconditionState GetPreconditionStateFromAccountManagedStatus(
      signin::AccountManagedStatusFinderOutcome account_managed_status) const;
  // Evaluates Dasher `CONTACT_INFO` eligibility, returning `disallowed_state`
  // when blocked (or `kMustStopAndKeepData` on ChromeOS if device info is
  // temporarily unavailable, e.g. during shutdown). On ChromeOS, records the
  // precondition outcome to UMA when `record_outcome` is true and the Dasher
  // flag is enabled.
  PreconditionState GetDasherPreconditionState(
      PreconditionState disallowed_state,
      bool record_outcome) const;
#if BUILDFLAG(IS_CHROMEOS)
  void MaybeRecordDasherPreconditionOutcome(
      ContactInfoDasherPreconditionOutcome outcome) const;
#endif  // BUILDFLAG(IS_CHROMEOS)

  syncer::SyncMode sync_mode_ = syncer::SyncMode::kFull;
  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};
#if BUILDFLAG(IS_CHROMEOS)
  ContactInfoChromeOsDeviceInfoGetter chromeos_device_info_getter_;
  mutable std::optional<ContactInfoDasherPreconditionOutcome>
      last_logged_dasher_precondition_outcome_;
#endif  // BUILDFLAG(IS_CHROMEOS)
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_WEBDATA_ADDRESSES_CONTACT_INFO_DATA_TYPE_CONTROLLER_H_
