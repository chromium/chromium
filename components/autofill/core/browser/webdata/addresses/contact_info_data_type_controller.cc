// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/webdata/addresses/contact_info_data_type_controller.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "components/signin/public/identity_manager/account_managed_status_finder_outcome.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync/base/sync_mode.h"
#include "components/sync/base/sync_stop_metadata_fate.h"
#include "components/sync/service/configure_context.h"
#include "components/sync/service/data_type_controller.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"

#if BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/fixed_flat_set.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/geo/country_data.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace autofill {

#if BUILDFLAG(IS_CHROMEOS)
namespace {

ContactInfoDasherPreconditionOutcome EvaluateChromeOsDpmCountry(
    std::string_view country_code) {
  // ChromeOS Data Processor Mode (DPM) country codes.
  static constexpr auto kChromeOsDpmCountries =
      base::MakeFixedFlatSet<FixedCountryCode>({
          "AC",  // Ascension Island
          "AI",  // Anguilla
          "AT",  // Austria
          "AX",  // Åland Islands
          "BE",  // Belgium
          "BG",  // Bulgaria
          "BL",  // St. Barthélemy
          "BM",  // Bermuda
          "CH",  // Switzerland
          "CY",  // Cyprus
          "CZ",  // Czech Republic
          "DE",  // Germany
          "EA",  // Ceuta & Melilla
          "EE",  // Estonia
          "ES",  // Spain
          "FI",  // Finland
          "FK",  // Falkland Islands
          "FR",  // France
          "GB",  // United Kingdom
          "GF",  // French Guiana
          "GG",  // Guernsey
          "GI",  // Gibraltar
          "GP",  // Guadeloupe
          "GR",  // Greece
          "GS",  // South Georgia & South Sandwich Islands
          "HR",  // Croatia
          "HU",  // Hungary
          "IC",  // Canary Islands
          "IE",  // Ireland
          "IM",  // Isle of Man
          "IO",  // British Indian Ocean Territory
          "IS",  // Iceland
          "IT",  // Italy
          "JE",  // Jersey
          "KY",  // Cayman Islands
          "LI",  // Liechtenstein
          "LT",  // Lithuania
          "LU",  // Luxembourg
          "LV",  // Latvia
          "MF",  // St. Martin
          "MQ",  // Martinique
          "MS",  // Montserrat
          "MT",  // Malta
          "NC",  // New Caledonia
          "NL",  // Netherlands
          "NO",  // Norway
          "PF",  // French Polynesia
          "PL",  // Poland
          "PM",  // St. Pierre & Miquelon
          "PN",  // Pitcairn Islands
          "PT",  // Portugal
          "RE",  // Réunion
          "RO",  // Romania
          "SE",  // Sweden
          "SH",  // St. Helena, Ascension & Tristan da Cunha
          "SI",  // Slovenia
          "SJ",  // Svalbard & Jan Mayen
          "SK",  // Slovakia
          "TA",  // Tristan da Cunha
          "TC",  // Turks & Caicos Islands
          "TF",  // French Southern Territories
          "VA",  // Vatican City
          "VG",  // British Virgin Islands
          "WF",  // Wallis & Futuna
          "YT",  // Mayotte
      });

  const std::string upper_country = base::ToUpperASCII(country_code);
  if (kChromeOsDpmCountries.contains(upper_country)) {
    return ContactInfoDasherPreconditionOutcome::kBlockedByChromeOsDpmCountry;
  }
  if (!data_util::IsValidCountryCode(upper_country)) {
    return ContactInfoDasherPreconditionOutcome::
        kBlockedByChromeOsUnknownCountry;
  }
  return ContactInfoDasherPreconditionOutcome::kAllowed;
}

ContactInfoDasherPreconditionOutcome EvaluateChromeOsDasherPrecondition(
    const ContactInfoChromeOsDeviceInfo& device_info) {
  if (!device_info.is_enterprise_managed.has_value()) {
    return ContactInfoDasherPreconditionOutcome::
        kBlockedByChromeOsUnknownEnrollment;
  }
  if (!*device_info.is_enterprise_managed) {
    return ContactInfoDasherPreconditionOutcome::kAllowed;
  }
  return EvaluateChromeOsDpmCountry(device_info.country_code);
}

}  // namespace
#endif  // BUILDFLAG(IS_CHROMEOS)

ContactInfoDataTypeController::ContactInfoDataTypeController(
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
    )
    : DataTypeController(syncer::CONTACT_INFO,
                         std::move(delegate_for_full_sync_mode),
                         std::move(delegate_for_transport_mode),
                         std::move(batch_uploader))
#if BUILDFLAG(IS_CHROMEOS)
      ,
      chromeos_device_info_getter_(std::move(chromeos_device_info_getter))
#endif  // BUILDFLAG(IS_CHROMEOS)
{
  CHECK(sync_service);
#if BUILDFLAG(IS_CHROMEOS)
  CHECK(chromeos_device_info_getter_);
#endif  // BUILDFLAG(IS_CHROMEOS)
  sync_service_observation_.Observe(sync_service);
}

ContactInfoDataTypeController::~ContactInfoDataTypeController() = default;

void ContactInfoDataTypeController::LoadModels(
    const syncer::ConfigureContext& configure_context,
    const ModelLoadCallback& model_load_callback) {
  sync_mode_ = configure_context.sync_mode;
  DataTypeController::LoadModels(configure_context, model_load_callback);
}

syncer::DataTypeController::PreconditionState
ContactInfoDataTypeController::GetPreconditionState(
    const PreconditionContext& context) const {
  DCHECK(CalledOnValidSequence());
  // Can happen if this gets called after `OnSyncShutdown()` - in that case,
  // "stop and keep data" is a safe default.
  if (!sync_service_observation_.IsObserving()) {
    return PreconditionState::kMustStopAndKeepData;
  }
  const syncer::SyncService* sync_service =
      sync_service_observation_.GetSource();
  // Exclude explicit passphrase users.
  if (sync_service->GetUserSettings()->IsUsingExplicitPassphrase() &&
      !syncer::IsContactInfoDataTypeForCustomPassphraseUsersEnabled()) {
    return PreconditionState::kMustStopAndClearData;
  }
  // Exclude Dasher accounts when disallowed.
  return GetPreconditionStateFromAccountManagedStatus(
      context.account_managed_status);
}

void ContactInfoDataTypeController::Stop(syncer::SyncStopMetadataFate fate,
                                         StopCallback callback) {
  // In transport-only mode, storage is scoped to the Gaia account. That means
  // it should be cleared if Sync is stopped for any reason (other than browser
  // shutdown).
  // In particular the data should be removed when the user is in pending state.
  // This behavior is specific to autofill, and does not apply to other data
  // types.
  if (sync_mode_ == syncer::SyncMode::kTransportOnly) {
    fate = syncer::SyncStopMetadataFate::CLEAR_METADATA;
  }
  DataTypeController::Stop(fate, std::move(callback));
}

void ContactInfoDataTypeController::OnStateChanged(syncer::SyncService* sync) {
  CHECK_EQ(sync, sync_service_observation_.GetSource());
  // The explicit passphrase state might have changed.
  sync->DataTypePreconditionChanged(type());
}

void ContactInfoDataTypeController::OnSyncShutdown(syncer::SyncService* sync) {
  sync_service_observation_.Reset();
}

syncer::DataTypeController::PreconditionState
ContactInfoDataTypeController::GetPreconditionStateFromAccountManagedStatus(
    signin::AccountManagedStatusFinderOutcome account_managed_status) const {
  switch (account_managed_status) {
    case signin::AccountManagedStatusFinderOutcome::kConsumerGmail:
    case signin::AccountManagedStatusFinderOutcome::kConsumerWellKnown:
    case signin::AccountManagedStatusFinderOutcome::kConsumerNotWellKnown:
    case signin::AccountManagedStatusFinderOutcome::kEnterpriseGoogleDotCom:
      return PreconditionState::kPreconditionsMet;
    case signin::AccountManagedStatusFinderOutcome::kEnterprise:
      return GetDasherPreconditionState(
          PreconditionState::kMustStopAndClearData, /*record_outcome=*/true);
    case signin::AccountManagedStatusFinderOutcome::kPending:
    case signin::AccountManagedStatusFinderOutcome::kError:
    case signin::AccountManagedStatusFinderOutcome::kTimeout:
      // If the account status cannot be determined (immediately), keep the data
      // to prevent redownloading once the status is determined.
      return GetDasherPreconditionState(PreconditionState::kMustStopAndKeepData,
                                        /*record_outcome=*/false);
  }
  NOTREACHED();
}

syncer::DataTypeController::PreconditionState
ContactInfoDataTypeController::GetDasherPreconditionState(
    PreconditionState disallowed_state,
    bool record_outcome) const {
  if (!base::FeatureList::IsEnabled(
          syncer::kSyncEnableContactInfoDataTypeForDasherUsers)) {
    return disallowed_state;
  }
#if BUILDFLAG(IS_CHROMEOS)
  const std::optional<ContactInfoChromeOsDeviceInfo> device_info =
      chromeos_device_info_getter_.Run();
  if (!device_info.has_value()) {
    // Device info is temporarily unavailable (e.g. during browser shutdown);
    // keep data and skip UMA logging.
    return PreconditionState::kMustStopAndKeepData;
  }
  const ContactInfoDasherPreconditionOutcome outcome =
      EvaluateChromeOsDasherPrecondition(*device_info);
  if (record_outcome) {
    MaybeRecordDasherPreconditionOutcome(outcome);
  }
  return outcome == ContactInfoDasherPreconditionOutcome::kAllowed
             ? PreconditionState::kPreconditionsMet
             : disallowed_state;
#else
  return PreconditionState::kPreconditionsMet;
#endif  // BUILDFLAG(IS_CHROMEOS)
}

#if BUILDFLAG(IS_CHROMEOS)
void ContactInfoDataTypeController::MaybeRecordDasherPreconditionOutcome(
    ContactInfoDasherPreconditionOutcome outcome) const {
  if (last_logged_dasher_precondition_outcome_ == outcome) {
    return;
  }
  last_logged_dasher_precondition_outcome_ = outcome;
  base::UmaHistogramEnumeration(
      "Autofill.ContactInfo.DasherPreconditionOutcome", outcome);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace autofill
