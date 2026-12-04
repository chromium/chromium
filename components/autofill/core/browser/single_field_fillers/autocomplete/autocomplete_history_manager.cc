// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/single_field_fillers/autocomplete/autocomplete_history_manager.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/version_info/version_info.h"
#include "components/autofill/core/browser/autofill_type.h"
#include "components/autofill/core/browser/data_model/payments/iban.h"
#include "components/autofill/core/browser/data_quality/validation.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/heuristic_source.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/permissions/autofill_policy_service.h"
#include "components/autofill/core/browser/single_field_fillers/single_field_fill_router.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/browser/suggestions/autocomplete_suggestion_generator.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_generator.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_entry.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_table_label_sensitive.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_regexes.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/credit_card_number_validation.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/html_field_types.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/prefs/pref_service.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata/common/web_data_service_base.h"
#include "url/gurl.h"

namespace autofill {

namespace {
// Returns true if `field_type` is eligible to be saved in the autocomplete
// history. Some types (promo codes, IBANs, CCs, CVCs, passwords, one-time
// codes) are excluded.
bool IsFieldTypeSaveable(FieldType field_type) {
  switch (field_type) {
    case MERCHANT_PROMO_CODE:
    case IBAN_VALUE:
    case CREDIT_CARD_VERIFICATION_CODE:
    case CREDIT_CARD_STANDALONE_VERIFICATION_CODE:
    case CREDIT_CARD_NUMBER:
    case PASSWORD:
    case ACCOUNT_CREATION_PASSWORD:
    case NEW_PASSWORD:
    case PROBABLY_NEW_PASSWORD:
    case CONFIRMATION_PASSWORD:
    case ONE_TIME_CODE:
      return false;
    case NO_SERVER_DATA:
    case UNKNOWN_TYPE:
    case EMPTY_TYPE:
    case NAME_FIRST:
    case NAME_MIDDLE:
    case NAME_LAST:
    case NAME_MIDDLE_INITIAL:
    case NAME_FULL:
    case NAME_SUFFIX:
    case EMAIL_ADDRESS:
    case PHONE_HOME_NUMBER:
    case PHONE_HOME_CITY_CODE:
    case PHONE_HOME_COUNTRY_CODE:
    case PHONE_HOME_CITY_AND_NUMBER:
    case PHONE_HOME_WHOLE_NUMBER:
    case ADDRESS_HOME_LINE1:
    case ADDRESS_HOME_LINE2:
    case ADDRESS_HOME_APT_NUM:
    case ADDRESS_HOME_CITY:
    case ADDRESS_HOME_STATE:
    case ADDRESS_HOME_ZIP:
    case ADDRESS_HOME_COUNTRY:
    case CREDIT_CARD_NAME_FULL:
    case CREDIT_CARD_EXP_MONTH:
    case CREDIT_CARD_EXP_2_DIGIT_YEAR:
    case CREDIT_CARD_EXP_4_DIGIT_YEAR:
    case CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR:
    case CREDIT_CARD_EXP_DATE_4_DIGIT_YEAR:
    case CREDIT_CARD_TYPE:
    case COMPANY_NAME:
    case MERCHANT_EMAIL_SIGNUP:
    case ADDRESS_HOME_STREET_ADDRESS:
    case ADDRESS_HOME_SORTING_CODE:
    case ADDRESS_HOME_DEPENDENT_LOCALITY:
    case ADDRESS_HOME_DEPENDENT_SUB_LOCALITY:
    case ADDRESS_HOME_LINE3:
    case NOT_ACCOUNT_CREATION_PASSWORD:
    case USERNAME:
    case USERNAME_AND_EMAIL_ADDRESS:
    case NOT_NEW_PASSWORD:
    case CREDIT_CARD_NAME_FIRST:
    case CREDIT_CARD_NAME_LAST:
    case PHONE_HOME_EXTENSION:
    case AMBIGUOUS_TYPE:
    case SEARCH_TERM:
    case PRICE:
    case NOT_PASSWORD:
    case SINGLE_USERNAME:
    case NOT_USERNAME:
    case ADDRESS_HOME_STREET_NAME:
    case ADDRESS_HOME_HOUSE_NUMBER:
    case ADDRESS_HOME_SUBPREMISE:
    case ADDRESS_HOME_OTHER_SUBUNIT:
    case NAME_LAST_FIRST:
    case NAME_LAST_CONJUNCTION:
    case NAME_LAST_SECOND:
    case NAME_HONORIFIC_PREFIX:
    case ADDRESS_HOME_ADDRESS:
    case ADDRESS_HOME_ADDRESS_WITH_NAME:
    case ADDRESS_HOME_FLOOR:
    case PHONE_HOME_CITY_CODE_WITH_TRUNK_PREFIX:
    case PHONE_HOME_CITY_AND_NUMBER_WITHOUT_TRUNK_PREFIX:
    case PHONE_HOME_NUMBER_PREFIX:
    case PHONE_HOME_NUMBER_SUFFIX:
    case NUMERIC_QUANTITY:
    case DELIVERY_INSTRUCTIONS:
    case ADDRESS_HOME_OVERFLOW:
    case ADDRESS_HOME_LANDMARK:
    case ADDRESS_HOME_OVERFLOW_AND_LANDMARK:
    case ADDRESS_HOME_ADMIN_LEVEL2:
    case ADDRESS_HOME_STREET_LOCATION:
    case ADDRESS_HOME_BETWEEN_STREETS:
    case ADDRESS_HOME_BETWEEN_STREETS_OR_LANDMARK:
    case ADDRESS_HOME_STREET_LOCATION_AND_LOCALITY:
    case ADDRESS_HOME_STREET_LOCATION_AND_LANDMARK:
    case ADDRESS_HOME_DEPENDENT_LOCALITY_AND_LANDMARK:
    case ADDRESS_HOME_BETWEEN_STREETS_1:
    case ADDRESS_HOME_BETWEEN_STREETS_2:
    case ADDRESS_HOME_HOUSE_NUMBER_AND_APT:
    case SINGLE_USERNAME_FORGOT_PASSWORD:
    case ADDRESS_HOME_APT:
    case ADDRESS_HOME_APT_TYPE:
    case SINGLE_USERNAME_WITH_INTERMEDIATE_VALUES:
    case ALTERNATIVE_FULL_NAME:
    case ALTERNATIVE_GIVEN_NAME:
    case ALTERNATIVE_FAMILY_NAME:
    case PASSPORT_NUMBER:
    case PASSPORT_ISSUING_COUNTRY:
    case PASSPORT_EXPIRATION_DATE:
    case PASSPORT_ISSUE_DATE:
    case LOYALTY_MEMBERSHIP_ID:
    case LOYALTY_MEMBERSHIP_PROGRAM:
    case LOYALTY_MEMBERSHIP_PROVIDER:
    case VEHICLE_LICENSE_PLATE:
    case VEHICLE_VIN:
    case VEHICLE_MAKE:
    case VEHICLE_MODEL:
    case DRIVERS_LICENSE_REGION:
    case DRIVERS_LICENSE_NUMBER:
    case DRIVERS_LICENSE_EXPIRATION_DATE:
    case DRIVERS_LICENSE_ISSUE_DATE:
    case VEHICLE_YEAR:
    case VEHICLE_PLATE_STATE:
    case EMAIL_OR_LOYALTY_MEMBERSHIP_ID:
    case NATIONAL_ID_CARD_NUMBER:
    case NATIONAL_ID_CARD_EXPIRATION_DATE:
    case NATIONAL_ID_CARD_ISSUE_DATE:
    case NATIONAL_ID_CARD_ISSUING_COUNTRY:
    case KNOWN_TRAVELER_NUMBER:
    case KNOWN_TRAVELER_NUMBER_EXPIRATION_DATE:
    case REDRESS_NUMBER:
    case ADDRESS_HOME_ZIP_PREFIX:
    case ADDRESS_HOME_ZIP_SUFFIX:
    case FLIGHT_RESERVATION_FLIGHT_NUMBER:
    case FLIGHT_RESERVATION_CONFIRMATION_CODE:
    case FLIGHT_RESERVATION_TICKET_NUMBER:
    case FLIGHT_RESERVATION_DEPARTURE_AIRPORT:
    case FLIGHT_RESERVATION_ARRIVAL_AIRPORT:
    case FLIGHT_RESERVATION_DEPARTURE_DATE:
    case ADDRESS_HOME_ZIP_AND_CITY:
    case ORDER_ID:
    case ORDER_DATE:
    case ORDER_MERCHANT_NAME:
    case SHIPMENT_TRACKING_NUMBER:
    case MAX_VALID_FIELD_TYPE:
      return true;
  }
  NOTREACHED();
}

// Returns true if the predicted field types on `field` are eligible to be saved
// in autocomplete history. Checks the overall computed type, all server
// predictions (since Password Manager inspects every entry in
// `server_predictions()`, not only index 0), and on-device Password Manager ML
// predictions (which `AutofillField::GetComputedPredictionResult()` only
// surfaces for `ONE_TIME_CODE`).
bool IsPredictedFieldTypeSaveable(const AutofillField* field) {
  if (!field) {
    return true;
  }
  if (!std::ranges::all_of(field->Type().GetTypes(), IsFieldTypeSaveable)) {
    return false;
  }
  if (!IsFieldTypeSaveable(field->heuristic_type(
          HeuristicSource::kPasswordManagerMachineLearning))) {
    return false;
  }
  return std::ranges::all_of(
      field->server_predictions(), [](const FieldPrediction& prediction) {
        return IsFieldTypeSaveable(
            ToSafeFieldType(prediction.type()).value_or(NO_SERVER_DATA));
      });
}

// An equivalent of `IsPredictedFieldTypeSaveable` that operates on the values
// of the HTML autocomplete attribute. It serves as an additional validation
// e.g. for cases when predicted type is `UNKNOWN_TYPE` or when the submitted
// form is not cached.
bool IsHtmlFieldTypeSaveable(HtmlFieldType field_type) {
  switch (field_type) {
    case HtmlFieldType::kCreditCardVerificationCode:
    case HtmlFieldType::kCreditCardNumber:
    case HtmlFieldType::kIban:
    case HtmlFieldType::kMerchantPromoCode:
    case HtmlFieldType::kOneTimeCode:
      return false;
    case HtmlFieldType::kUnspecified:
    case HtmlFieldType::kName:
    case HtmlFieldType::kHonorificPrefix:
    case HtmlFieldType::kGivenName:
    case HtmlFieldType::kAdditionalName:
    case HtmlFieldType::kFamilyName:
    case HtmlFieldType::kOrganization:
    case HtmlFieldType::kStreetAddress:
    case HtmlFieldType::kAddressLine1:
    case HtmlFieldType::kAddressLine2:
    case HtmlFieldType::kAddressLine3:
    case HtmlFieldType::kAddressLevel1:
    case HtmlFieldType::kAddressLevel2:
    case HtmlFieldType::kAddressLevel3:
    case HtmlFieldType::kCountryCode:
    case HtmlFieldType::kCountryName:
    case HtmlFieldType::kPostalCode:
    case HtmlFieldType::kCreditCardNameFull:
    case HtmlFieldType::kCreditCardNameFirst:
    case HtmlFieldType::kCreditCardNameLast:
    case HtmlFieldType::kCreditCardExp:
    case HtmlFieldType::kCreditCardExpMonth:
    case HtmlFieldType::kCreditCardExpYear:
    case HtmlFieldType::kCreditCardType:
    case HtmlFieldType::kTel:
    case HtmlFieldType::kTelCountryCode:
    case HtmlFieldType::kTelNational:
    case HtmlFieldType::kTelAreaCode:
    case HtmlFieldType::kTelLocal:
    case HtmlFieldType::kTelLocalPrefix:
    case HtmlFieldType::kTelLocalSuffix:
    case HtmlFieldType::kTelExtension:
    case HtmlFieldType::kEmail:
    case HtmlFieldType::kBirthdateDay:
    case HtmlFieldType::kBirthdateMonth:
    case HtmlFieldType::kBirthdateYear:
    case HtmlFieldType::kTransactionAmount:
    case HtmlFieldType::kTransactionCurrency:
    case HtmlFieldType::kAdditionalNameInitial:
    case HtmlFieldType::kCreditCardExpDate2DigitYear:
    case HtmlFieldType::kCreditCardExpDate4DigitYear:
    case HtmlFieldType::kCreditCardExp2DigitYear:
    case HtmlFieldType::kCreditCardExp4DigitYear:
    case HtmlFieldType::kUnrecognized:
      return true;
  }
  NOTREACHED();
}

// Checks the live `field.autocomplete_attribute()` and the cached
// `autofill_field->html_type()`:
// - `field.autocomplete_attribute()` covers uncached form submissions (`form`
//   is null), dynamically injected fields (`autofill_field` is null) and
//   malformed attributes (by tokenizing and checking for sensitive parts).
// - `autofill_field->html_type()` covers cached fields whose `autocomplete`
//   attribute was dynamically removed by JavaScript before submission
//   (`FormStructure::UpdateFormData()` preserves the previously seen
//   `html_type()` when the new attribute is empty).
bool IsHtmlFieldTypeSaveable(const FormFieldData& field,
                             const AutofillField* autofill_field) {
  if (autofill_field && !IsHtmlFieldTypeSaveable(autofill_field->html_type())) {
    return false;
  }

  // Tokenizing to prevent Autocomplete from saving on fields with a malformed
  // `autocomplete` attribute containing sensitive tokens, like
  // `trash one-time-code trash`.
  auto is_token_saveable = [](const std::string& token) {
    // Autofill does not parse password-related autocomplete attributes into
    // `HtmlFieldType` (they map to `HtmlFieldType::kUnrecognized`), so check
    // for them directly on the lowercased attribute token.
    if (token == "current-password" || token == "new-password") {
      return false;
    }
    return IsHtmlFieldTypeSaveable(
        FieldTypeFromAutocompleteAttributeValue(token));
  };
  return std::ranges::all_of(
      LowercaseAndTokenizeAttributeString(field.autocomplete_attribute()),
      is_token_saveable);
}

// Collects all policy data categories associated with `field` and
// `autofill_field`. Including HTML autocomplete types ensures that category
// toggles (e.g., `kAutofillCreditCardEnabled`) and `AutofillTypesBlocked`
// enterprise policies are enforced even when `form` or `autofill_field` is
// null, or when `autofill_field->Type()` was rationalized to `UNKNOWN_TYPE`.
DenseSet<AutofillClient::AutofillPolicyDataCategory>
GetPolicyDataCategoriesForField(const FormFieldData& field,
                                const AutofillField* autofill_field) {
  DenseSet<AutofillClient::AutofillPolicyDataCategory> categories;
  auto add_type = [&](const AutofillType& type) {
    categories.insert_all(
        AutofillPolicyService::GetAutofillPolicyDataCategoriesForType(type));
  };
  auto add_html_type = [&](HtmlFieldType html_type) {
    add_type(
        AutofillType(HtmlFieldTypeToBestCorrespondingFieldType(html_type)));
  };
  if (autofill_field) {
    add_type(autofill_field->Type());
    add_html_type(autofill_field->html_type());
  }
  if (field.parsed_autocomplete()) {
    add_html_type(field.parsed_autocomplete()->field_type);
  }
  return categories;
}

// Returns true if the given `field` in `form` and its value are valid to be
// saved as a new or updated Autocomplete entry.
// We put the following restriction on stored FormFields:
//  - non-empty name
//  - neither empty nor whitespace-only value
//  - text field
//  - autocomplete is not disabled
//  - field data category is not blocked by policy for the form's or field's URL
//  - field type is eligible (e.g. not a CVC or promo code)
//  - field was not autofilled by a structured product (e.g., Address,
//    Payments)
//  - value is not a credit card number, IBAN, or Social Security Number (SSN)
//  - field has user-typed input or is focusable (this is a mild criterion but
//    this way it is consistent for all platforms)
//  - not a presentation field
bool IsFieldValueSaveable(const FormFieldData& field,
                          const FormStructure* form,
                          const PrefService* pref_service) {
  // Only save values from text-like input elements that are not password
  // or number inputs.
  if (!field.IsTextInputElement() || field.IsPasswordInputElement() ||
      field.form_control_type() == FormControlType::kInputNumber) {
    return false;
  }

  // Only save values if the page allows autocomplete for the field.
  if (!field.should_autocomplete()) {
    return false;
  }

  // Reject fields with empty names or names that are not meaningful for
  // autocomplete (e.g., placeholder names generated by frameworks).
  if (!AutocompleteHistoryManager::IsFieldNameMeaningfulForAutocomplete(
          field.name()) ||
      field.name().empty()) {
    return false;
  }

  // We don't want to save a trimmed string, but we want to make sure that the
  // value is neither empty nor only whitespaces.
  if (std::ranges::none_of(field.value(),
                           std::not_fn(base::IsUnicodeWhitespace<char16_t>))) {
    return false;
  }

  const AutofillField* autofill_field =
      form ? form->GetFieldById(field.global_id()) : nullptr;

  if (pref_service) {
    const auto is_category_blocked_for_url =
        [&](const GURL& url,
            AutofillClient::AutofillPolicyDataCategory category) {
          return AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
              *pref_service, url, category);
        };
    const GURL field_url = field.origin().GetURL();
    const GURL main_frame_url =
        form ? form->main_frame_origin().GetURL() : GURL();
    if (std::ranges::any_of(
            GetPolicyDataCategoriesForField(field, autofill_field),
            [&](AutofillClient::AutofillPolicyDataCategory category) {
              return is_category_blocked_for_url(field_url, category) ||
                     (form && main_frame_url != field_url &&
                      is_category_blocked_for_url(main_frame_url, category));
            })) {
      return false;
    }
  }

  // Reject fields with types that are ineligible for autocomplete such as
  // credit card numbers, CVCs, IBANs, or promo codes.
  if (!IsPredictedFieldTypeSaveable(autofill_field)) {
    return false;
  }

  // Reject fields with HTML types that are ineligible for autocomplete.
  if (!IsHtmlFieldTypeSaveable(field, autofill_field)) {
    return false;
  }

  // Fall back to `field.is_autofilled_according_to_renderer()` when
  // `autofill_field` is unavailable or lost its modifier history (e.g. uncached
  // form submission, dynamically injected field, or cache eviction). Blink and
  // iOS set this flag on autofill and clear it if the user edits the field.
  const bool was_autofilled =
      (autofill_field &&
       autofill_field->all_modifiers().contains(FieldModifier::kAutofill)) ||
      field.is_autofilled_according_to_renderer();
  const bool was_autocompleted_and_later_modified =
      autofill_field &&
      autofill_field->filling_product() == FillingProduct::kAutocomplete &&
      autofill_field->last_modifier() == FieldModifier::kUser;

  // Reject a field if it was autofilled by a structured product (e.g. Address,
  // Payments, Autofill AI). The exception is when the user used Autocomplete
  // and modified the value afterwards.
  if (was_autofilled && !was_autocompleted_and_later_modified) {
    return false;
  }

  // Do not save sensitive values like credit card numbers, IBANs, or Social
  // Security Numbers.
  if (IsValidCreditCardNumber(field.value()) || Iban::IsValid(field.value()) ||
      IsSSN(field.value())) {
    return false;
  }

  // Reject fields that the user did not type into and are not currently
  // focusable, or fields that have a presentation role (ARIA
  // role="presentation").
  if ((!(field.properties_mask() & kUserTyped) && !field.is_focusable()) ||
      field.role() == FormFieldData::RoleAttribute::kPresentation) {
    return false;
  }

  return true;
}

}  // namespace

AutocompleteHistoryManager::AutocompleteHistoryManager(
    scoped_refptr<AutofillWebDataService> profile_database,
    PrefService* pref_service)
    : profile_database_(std::move(profile_database)),
      pref_service_(pref_service) {
  if (!profile_database_ || !pref_service_) {
    // In some tests, there is no database or pref service.
    return;
  }

  // Upon successful cleanup, the last cleaned-up major version is being
  // stored in this pref.
  int last_cleaned_version =
      pref_service_->GetInteger(prefs::kAutocompleteLastVersionRetentionPolicy);
  if (version_info::GetMajorVersionNumberAsInt() > last_cleaned_version) {
    // Trigger the cleanup.
    profile_database_->RemoveExpiredAutocompleteEntries(
        base::BindOnce(&AutocompleteHistoryManager::OnAutofillCleanupReturned,
                       weak_ptr_factory_.GetWeakPtr()));
  }

  // TODO(crbug.com/346507576): After full launch, migrate unconditionally from
  // the legacy `autofill` table and remove generation checks. Keep that logic
  // for `kAutocompleteRetentionPolicyPeriod` days, then remove migration logic
  // completely.
  if (base::FeatureList::IsEnabled(
          features::kAutofillLabelSensitiveAutocomplete)) {
    int current_migration_generation = pref_service_->GetInteger(
        prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration);
    int expected_migration_generation =
        features::kAutofillLabelSensitiveAutocompleteMigrationGeneration.Get();

    if (current_migration_generation < expected_migration_generation) {
      profile_database_->MigrateDataFromLegacyTable(base::BindOnce(
          &AutocompleteHistoryManager::OnLegacyTableDataMigrationReturned,
          weak_ptr_factory_.GetWeakPtr(),
          /*new_migration_generation=*/expected_migration_generation));
    }
  }

  if (base::FeatureList::IsEnabled(
          features::kAutofillRecordAutocompleteTableStats)) {
    // Delay the query to avoid impact on startup.
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&AutocompleteHistoryManager::QueryAutocompleteTableStats,
                       weak_ptr_factory_.GetWeakPtr()),
        kTableStatsRecordingDelay);
  }
}

AutocompleteHistoryManager::~AutocompleteHistoryManager() = default;

void AutocompleteHistoryManager::OnGetSingleFieldSuggestions(
    const FormData& form,
    const FormStructure* form_structure,
    const FormFieldData& trigger_field,
    const AutofillField* trigger_autofill_field,
    AutofillClient& client,
    SingleFieldFillRouter::OnSuggestionsReturnedCallback
        on_suggestions_returned) {
  // Cancel the pending query if there is one.
  suggestion_generator_ = nullptr;
  if (!profile_database_) {
    std::move(on_suggestions_returned).Run(trigger_field.global_id(), {});
    return;
  }
  suggestion_generator_ =
      std::make_unique<AutocompleteSuggestionGenerator>(profile_database_);

  auto on_suggestions_generated = base::BindOnce(
      [](SingleFieldFillRouter::OnSuggestionsReturnedCallback callback,
         FieldGlobalId field_id,
         SuggestionGenerator::ReturnedSuggestions returned_suggestions) {
        std::move(callback).Run(field_id,
                                std::move(returned_suggestions.second));
      },
      std::move(on_suggestions_returned), trigger_field.global_id());

  suggestion_generator_->GenerateSuggestions(
      form, trigger_field, form_structure, trigger_autofill_field, client,
      std::move(on_suggestions_generated));
}

void AutocompleteHistoryManager::OnWillSubmitFormWithFields(
    const std::vector<FormFieldData>& fields,
    const FormStructure* form) {
  if (!pref_service_ || !prefs::IsAutocompleteEnabled(pref_service_)) {
    return;
  }
  std::vector<FormFieldData> autocomplete_saveable_fields;
  autocomplete_saveable_fields.reserve(fields.size());
  for (const FormFieldData& field : fields) {
    if (IsFieldValueSaveable(field, form, pref_service_)) {
      autocomplete_saveable_fields.push_back(field);
    }
  }
  if (!autocomplete_saveable_fields.empty() && profile_database_.get()) {
    profile_database_->AddFormFields(autocomplete_saveable_fields);
  }
}

void AutocompleteHistoryManager::CancelPendingQuery() {
  if (suggestion_generator_) {
    suggestion_generator_->CancelPendingQuery();
  }
}

void AutocompleteHistoryManager::OnRemoveCurrentSingleFieldSuggestion(
    const std::u16string& field_name,
    const std::u16string& field_label,
    const std::u16string& value,
    SuggestionType type) {
  if (profile_database_) {
    profile_database_->RemoveFormValueForElementNameAndLabel(
        field_name, field_label, value);
  }
}

void AutocompleteHistoryManager::OnSingleFieldSuggestionSelected(
    const Suggestion& suggestion) {
  CHECK_EQ(suggestion.type, SuggestionType::kAutocompleteEntry);
  if (base::FeatureList::IsEnabled(
          features::kAutofillLabelSensitiveAutocomplete)) {
    const AutocompleteSearchResultLabelSensitive& entry =
        CHECK_DEREF(std::get_if<AutocompleteSearchResultLabelSensitive>(
            &suggestion.payload));
    base::TimeDelta time_delta = base::Time::Now() - entry.date_last_used();
    AutofillMetrics::LogAutocompleteDaysSinceLastUse(time_delta.InDays());

    if (profile_database_) {
      // Form submission will skip saving any fields that were autofilled.
      // Therefore, we must update the autocomplete entry's metadata immediately
      // when the suggestion is selected.
      FormFieldData field;
      field.set_name(entry.query_name());
      field.set_label(entry.query_label());
      field.set_value(entry.value());
      profile_database_->AddFormFields({field});
    }
  } else {
    const AutocompleteEntry& entry =
        CHECK_DEREF(std::get_if<AutocompleteEntry>(&suggestion.payload));
    // The AutocompleteEntry was found, use it to log the DaysSinceLastUsed.
    base::TimeDelta time_delta = base::Time::Now() - entry.date_last_used();
    AutofillMetrics::LogAutocompleteDaysSinceLastUse(time_delta.InDays());

    if (profile_database_) {
      // Form submission will skip saving any fields that were autofilled.
      // Therefore, we must update the autocomplete entry's metadata immediately
      // when the suggestion is selected.
      FormFieldData field;
      field.set_name(entry.key().name());
      field.set_value(entry.key().value());
      profile_database_->AddFormFields({field});
    }
  }
}

bool AutocompleteHistoryManager::IsFieldNameMeaningfulForAutocomplete(
    const std::u16string& name) {
  static constexpr char16_t kRegex[] =
      // Full matches.
      u"^(?:(?:field|input|mat-input)[-_]?\\d+|title|tan|mfa_text_box|pw|pin)$"
      // Prefix and suffix matches.
      u"|^otp|otp$"
      // Infix matches.
      u"|\\botp\\b|captcha|passw|pass2|passcode|pwd|senha|pincode|"
      // Suppress flight verification fields.
      u"flight[-_]?verification|"
      // Suppress CVC fields.
      u"csc|cvd|ccv|cvc|cvn|cvv|card[-_]?verification|verification[-_]?code|"
      u"verify[-_]?(?:card|code)|security[-_]?(?:code|value|number)";
  return !MatchesRegex<kRegex>(name);
}

void AutocompleteHistoryManager::OnAutofillCleanupReturned(
    WebDataServiceBase::Handle current_handle,
    std::unique_ptr<WDTypedResult> result) {
  if (!result) {
    return;
  }
  DCHECK_EQ(AUTOFILL_CLEANUP_RESULT, result->GetType());
  if (!static_cast<const WDResult<bool>*>(result.get())->GetValue()) {
    DLOG(WARNING) << "Autofill cleanup returned false. This should not happen.";
  }

  // Cleanup was successful, update the latest run milestone.
  pref_service_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy,
                            version_info::GetMajorVersionNumberAsInt());
}

void AutocompleteHistoryManager::OnLegacyTableDataMigrationReturned(
    int new_migration_generation,
    WebDataServiceBase::Handle current_handle,
    std::unique_ptr<WDTypedResult> migration_result) {
  if (!migration_result) {
    return;
  }
  DCHECK_EQ(BOOL_RESULT, migration_result->GetType());
  const WDResult<bool>* bool_result =
      static_cast<const WDResult<bool>*>(migration_result.get());
  if (bool_result->GetValue()) {
    pref_service_->SetInteger(
        prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration,
        new_migration_generation);
  }
}

void AutocompleteHistoryManager::QueryAutocompleteTableStats() {
  profile_database_->GetAutocompleteTableStats(base::BindOnce(
      &AutocompleteHistoryManager::OnAutocompleteTableStatsReturned,
      weak_ptr_factory_.GetWeakPtr()));
}

void AutocompleteHistoryManager::OnAutocompleteTableStatsReturned(
    WebDataServiceBase::Handle current_handle,
    std::unique_ptr<WDTypedResult> result) {
  if (!result) {
    return;
  }
  DCHECK_EQ(AUTOCOMPLETE_TABLE_STATS, result->GetType());
  const auto* stats_result =
      static_cast<const WDResult<AutocompleteTableStats>*>(result.get());
  AutofillMetrics::LogAutocompleteTableStats(stats_result->GetValue());
}

}  // namespace autofill
