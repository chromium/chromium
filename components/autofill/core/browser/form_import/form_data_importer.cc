// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/form_import/form_data_importer.h"

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <vector>

#include "base/check_deref.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/form_import/addresses/address_form_data_importer.h"
#include "components/autofill/core/browser/form_import/form_data_importer_util.h"
#include "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/form_types.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/integrators/autofill_ai/autofill_ai_manager.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/metrics/payments/wallet_reminder_notice_metrics.h"
#include "components/autofill/core/browser/payments/credit_card_save_manager.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/virtual_card_enrollment_manager.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/signatures.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

namespace autofill {

FormDataImporter::ExtractedFormData::ExtractedFormData() = default;

FormDataImporter::ExtractedFormData::ExtractedFormData(
    const ExtractedFormData& extracted_form_data) = default;

FormDataImporter::ExtractedFormData&
FormDataImporter::ExtractedFormData::operator=(
    const ExtractedFormData& extracted_form_data) = default;

FormDataImporter::ExtractedFormData::~ExtractedFormData() = default;

FormDataImporter::FormDataImporter(AutofillClient* client,
                                   history::HistoryService* history_service)
    : client_(CHECK_DEREF(client)),
      address_form_data_importer_(client),
      payments_form_data_importer_(client) {
  if (history_service) {
    history_service_observation_.Observe(history_service);
  }
}

FormDataImporter::~FormDataImporter() = default;

void FormDataImporter::ImportAndProcessFormData(
    const FormStructure& submitted_form,
    bool profile_autofill_enabled,
    bool payment_methods_autofill_enabled,
    ukm::SourceId ukm_source_id) {
  ExtractedFormData extracted_data =
      ExtractFormData(submitted_form, profile_autofill_enabled,
                      payment_methods_autofill_enabled);

  // Create a vector of extracted address profiles.
  // This is used to make preliminarily imported profiles available
  // to the credit card import logic.
  std::vector<AutofillProfile> preliminary_imported_address_profiles;
  for (const auto& candidate : extracted_data.extracted_address_profiles) {
    preliminary_imported_address_profiles.push_back(candidate.profile);
  }

  // TODO(crbug.com/481379161): Figure out a way to move this into
  // PaymentsFormDataImporter (potentially by passing
  // `preliminary_imported_address_profiles` into
  // PaymentsFormDataImporter::ProcessExtractedCreditCard()).
  GetPaymentsFormDataImporter()
      .GetCreditCardSaveManager()
      ->SetPreliminarilyImportedAutofillProfile(
          preliminary_imported_address_profiles);

  using CreditCardImportOutcome =
      payments::PaymentsFormDataImporter::CreditCardImportOutcome;
  CreditCardImportOutcome credit_card_outcome =
      CreditCardImportOutcome::kNoPrompt;
  if (GetPaymentsFormDataImporter().ShouldProcessExtractedCreditCard()) {
    // Only check IsCreditCardUploadEnabled() if conditions that enable
    // processing of the extracted credit card are true, in order to prevent
    // the metrics it logs from being diluted by cases where extracted credit
    // cards should not be processed or there was no credit card to process.
    // TODO(crbug.com/481379161): Figure out a way to do this in
    // PaymentsFormDataImporter (potentially by moving it into
    // PaymentsFormDataImporter::ProcessExtractedCreditCard()).
    bool credit_card_upload_enabled = GetPaymentsFormDataImporter()
                                          .GetCreditCardSaveManager()
                                          ->IsCreditCardUploadEnabled();
    credit_card_outcome =
        GetPaymentsFormDataImporter().ProcessExtractedCreditCard(
            submitted_form, extracted_data.extracted_credit_card,
            credit_card_upload_enabled, ukm_source_id);
  }
  const bool payments_prompt_potentially_shown =
      credit_card_outcome == CreditCardImportOutcome::kPromptPotentiallyShown;

  bool iban_prompt_potentially_shown = false;
  if (extracted_data.extracted_iban.has_value() &&
      payment_methods_autofill_enabled) {
    iban_prompt_potentially_shown =
        payments_form_data_importer_.ProcessIbanImportCandidate(
            *extracted_data.extracted_iban);
  }

  // Reset last fetch payments method metadata after all payments related form
  // data processing logic is finished.
  GetPaymentsFormDataImporter().fetched_payments_data_context() =
      payments::PaymentsFormDataImporter::FetchedPaymentsDataContext();

  const bool prioritize_payments_over_autofill_ai =
      base::FeatureList::IsEnabled(
          features::kAutofillPrioritizePaymentsSaveOverAutofillAi);
  // TODO(crbug.com/592164165): Move Autofill AI import logic into an
  // `AutofillAiFormDataImporter` under `form_import/autofill_ai/`.
  AutofillAiManager* const ai_manager = client_->GetAutofillAiManager();
  const bool autofill_ai_prompt_potentially_shown =
      prioritize_payments_over_autofill_ai && ai_manager &&
      ai_manager->OnFormSubmitted(
          submitted_form, ukm_source_id,
          /*allow_prompt=*/!payments_prompt_potentially_shown &&
              !iban_prompt_potentially_shown);

  // Record the prompt status iff at least one prompt could have been displayed.
  // Recording that status isn't pertinent otherwise. When there is a full
  // profile candidate available for import, it is reasonable to think that
  // either the save or update prompt would have been displayed, which guess is
  // probably not 100% reliable but that's good enough for this metric.
  bool has_full_profile_candidate =
      !preliminary_imported_address_profiles.empty();
  if (has_full_profile_candidate && payments_prompt_potentially_shown) {
    AutofillMetrics::LogAutofillPromptStatus(
        AutofillMetrics::AutofillPromptStatus::kAddressAndCreditCardShown);
  } else if (has_full_profile_candidate &&
             !autofill_ai_prompt_potentially_shown) {
    // Autofill AI prompts take precedence over address prompts, so only record
    // `kAddressShown` when Autofill AI did not show a prompt.
    AutofillMetrics::LogAutofillPromptStatus(
        AutofillMetrics::AutofillPromptStatus::kAddressShown);
  } else if (payments_prompt_potentially_shown) {
    AutofillMetrics::LogAutofillPromptStatus(
        AutofillMetrics::AutofillPromptStatus::kCreditCardShown);
  }

  base::flat_set<std::string> unedited_autofilled_profile_guids =
      GetAddressFormDataImporter().ExtractGUIDsOfProfilesWithoutManualEdits(
          submitted_form);

  for (auto& candidate : extracted_data.extracted_address_profiles) {
    candidate.import_metadata.unedited_autofilled_profile_guids =
        unedited_autofilled_profile_guids;
  }

  const bool address_prompt_shown =
      GetAddressFormDataImporter().ProcessExtractedAddressProfiles(
          extracted_data.extracted_address_profiles,
          // If a payments or Autofill AI prompt is potentially shown, do not
          // allow for a second address profile import dialog.
          /*allow_prompt=*/!payments_prompt_potentially_shown &&
              !iban_prompt_potentially_shown &&
              !autofill_ai_prompt_potentially_shown,
          ukm_source_id);

  // When `kAutofillPrioritizePaymentsSaveOverAutofillAi` is enabled, trigger
  // the lowest-priority Wallet reminder notice (Payments > Autofill AI) only if
  // no higher-priority save/update/migrate prompt was initiated for this
  // submission.
  using ShowResult = autofill_metrics::WalletReminderNoticeShowResult;
  const auto get_wallet_reminder_notice_suppression_reason =
      [&]() -> std::optional<ShowResult> {
    if (iban_prompt_potentially_shown) {
      return ShowResult::kNotShownDueToIbanSave;
    }
    if (autofill_ai_prompt_potentially_shown) {
      return ShowResult::kNotShownDueToAutofillAi;
    }
    if (address_prompt_shown) {
      return ShowResult::kNotShownDueToAddressSave;
    }
    return std::nullopt;
  };

  if (credit_card_outcome ==
      CreditCardImportOutcome::kWalletReminderNoticeEligible) {
    if (prioritize_payments_over_autofill_ai) {
      if (std::optional<ShowResult> suppression_reason =
              get_wallet_reminder_notice_suppression_reason()) {
        autofill_metrics::LogWalletReminderNoticeShowResult(
            *suppression_reason,
            payments::WalletReminderNoticeManager::FlowType::kChromeDownstream);
        return;
      }
    }
    GetPaymentsFormDataImporter().ShowWalletReminderNotice();
    return;
  }

  // Only show an Autofill AI Wallet reminder if no higher-priority save/update
  // prompt was shown and no Payments Wallet reminder was eligible.
  if (prioritize_payments_over_autofill_ai && ai_manager &&
      !payments_prompt_potentially_shown &&
      !get_wallet_reminder_notice_suppression_reason()) {
    ai_manager->MaybeShowWalletReminderNotice(submitted_form);
  }
}

FormDataImporter::ExtractedFormData FormDataImporter::ExtractFormData(
    const FormStructure& submitted_form,
    bool profile_autofill_enabled,
    bool payment_methods_autofill_enabled) {
  ExtractedFormData extracted_form_data;
  // We try the same `form` for both credit card and address import/update.
  // - `ExtractCreditCard()` may update an existing card, or fill
  //   `extracted_credit_card` contained in `extracted_form_data` with an
  //   extracted card.
  // - `ExtractAddressProfiles()` collects all importable
  // profiles, but currently
  //   at most one import prompt is shown.
  // Reset `credit_card_import_type_` every time we extract
  // data from form no matter whether `ExtractCreditCard()` is
  // called or not.
  // TODO(crbug.com/481379161): See if this can be moved into
  // PaymentsFormDataImporter::ExtractCreditCard().
  GetPaymentsFormDataImporter().credit_card_import_type_ =
      payments::PaymentsFormDataImporter::CreditCardImportType::kNoCard;
  if (payment_methods_autofill_enabled) {
    extracted_form_data.extracted_credit_card =
        GetPaymentsFormDataImporter().ExtractCreditCard(submitted_form);
  }

#if !BUILDFLAG(IS_IOS)
  if (payment_methods_autofill_enabled) {
    extracted_form_data.extracted_iban =
        GetPaymentsFormDataImporter().ExtractIban(submitted_form);
  }
#endif  // !BUILDFLAG(IS_IOS)

  if (profile_autofill_enabled &&
      !base::FeatureList::IsEnabled(features::kAutofillDisableAddressImport)) {
    extracted_form_data.extracted_address_profiles =
        GetAddressFormDataImporter().ExtractAddressProfiles(submitted_form);
  }

  if (profile_autofill_enabled && payment_methods_autofill_enabled) {
    const url::Origin origin = submitted_form.main_frame_origin();
    FormSignature form_signature = submitted_form.form_signature();
    // If multiple complete address profiles were extracted, this most likely
    // corresponds to billing and shipping sections within the same form.
    for (size_t i = 0;
         i < extracted_form_data.extracted_address_profiles.size(); ++i) {
      form_associator_.TrackFormAssociations(
          origin, form_signature, FormAssociator::FormType::kAddressForm);
    }
    if (extracted_form_data.extracted_credit_card) {
      form_associator_.TrackFormAssociations(
          origin, form_signature, FormAssociator::FormType::kCreditCardForm);
    }
  }

  return extracted_form_data;
}

void FormDataImporter::OnHistoryDeletions(
    history::HistoryService* history_service,
    const history::DeletionInfo& deletion_info) {
  GetAddressFormDataImporter()
      .multi_step_import_merger()
      .OnBrowsingHistoryCleared(deletion_info);
  form_associator_.OnBrowsingHistoryCleared(deletion_info);
}

AddressFormDataImporter& FormDataImporter::GetAddressFormDataImporter() {
  return address_form_data_importer_;
}

payments::PaymentsFormDataImporter&
FormDataImporter::GetPaymentsFormDataImporter() {
  return payments_form_data_importer_;
}

PaymentsDataManager& FormDataImporter::payments_data_manager() {
  return client_->GetPersonalDataManager().payments_data_manager();
}

}  // namespace autofill
