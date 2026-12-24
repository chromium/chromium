// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/filling/form_filler.h"

#include <stddef.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/stack_allocated.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "base/types/optional_ref.h"
#include "base/types/pass_key.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/autofill_trigger_source.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/addresses/field_filling_address_util.h"
#include "components/autofill/core/browser/filling/autofill_ai/field_filling_entity_util.h"
#include "components/autofill/core/browser/filling/field_filling_skip_reason.h"
#include "components/autofill/core/browser/filling/field_filling_util.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/filling/form_autofill_history.h"
#include "components/autofill/core/browser/filling/payments/field_filling_payments_util.h"
#include "components/autofill/core/browser/form_processing/autofill_ai/determine_attribute_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_driver.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/integrators/actor/field_redaction.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/otp_suggestion.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/metrics/form_interactions_ukm_logger.h"
#include "components/autofill/core/browser/metrics/log_event.h"
#include "components/autofill/core/browser/metrics/per_fill_metrics.h"
#include "components/autofill/core/browser/suggestions/suggestion_util.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_internals/log_message.h"
#include "components/autofill/core/common/autofill_internals/logging_scope.h"
#include "components/autofill/core/common/autofill_regexes.h"
#include "components/autofill/core/common/autofill_util.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/logging/log_buffer.h"
#include "components/autofill/core/common/logging/log_macros.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "third_party/abseil-cpp/absl/cleanup/cleanup.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/libphonenumber/phonenumber_api.h"

namespace autofill {

namespace {

// Time to wait after a dynamic form change before triggering a refill.
// This is used for sites that change multiple things consecutively.
constexpr base::TimeDelta kWaitTimeForDynamicForms = base::Milliseconds(200);

constexpr bool SupportsRefills(FillingProduct filling_product) {
  switch (filling_product) {
    case FillingProduct::kAddress:
    case FillingProduct::kCreditCard:
      return true;
    case FillingProduct::kAutocomplete:
    case FillingProduct::kAutofillAi:
    case FillingProduct::kCompose:
    case FillingProduct::kIban:
    case FillingProduct::kLoyaltyCard:
    case FillingProduct::kMerchantPromoCode:
    case FillingProduct::kIdentityCredential:
    case FillingProduct::kOneTimePassword:
    case FillingProduct::kPasskey:
    case FillingProduct::kPassword:
    case FillingProduct::kDataList:
    case FillingProduct::kNone:
      return false;
  }
  NOTREACHED();
}

// Returns the `FieldType`s of which at least one must have been filled
// initially to permit refilling `field_type`, or an empty set if `field_type`
// must never be refilled.
//
// Refills handle forms that dynamically reveal or re-render fields after an
// initial fill (e.g., a country selector revealing city/state, or a credit card
// number revealing CVC). Allowing any type in the same `FieldTypeGroup` to
// refill would let filling a broad field (like country or cardholder name)
// silently fill much more specific data (like a street address or card number).
//
// Credit card rules are directional:
// - `CREDIT_CARD_NUMBER` may only be refilled if `CREDIT_CARD_NUMBER` itself
//   was filled initially (filling a CVC does not allow refilling the card
//   number).
// - `CREDIT_CARD_VERIFICATION_CODE` may be refilled if either
//   `CREDIT_CARD_NUMBER` or `CREDIT_CARD_VERIFICATION_CODE` was filled
//   initially.
// - Non-sensitive credit card fields (name, expiration date, card type) may be
//   refilled whenever any credit card field was filled initially.
//
// Groups whose `FillingProduct` does not support refills (e.g.,
// `FieldTypeGroup::kAutofillAi`, `FieldTypeGroup::kIban`,
// `FieldTypeGroup::kPasswordField`, `FieldTypeGroup::kOneTimePassword`) are
// never refillable.
constexpr FieldTypeSet GetRequiredInitialTypesForRefill(FieldType field_type) {
  const FieldTypeGroup group = GroupTypeOfFieldType(field_type);
  // Returns which fields must have been filled in order to fill `field_type` in
  // a refill (just like `GetRequiredInitialTypesForRefill`). But to improve
  // readability, we express the set of `sensitive` fields for a group as the
  // complement to the `non_sensitive` fields: All field types associated with
  // `group` are considered sensitive unless they are listed in `non_sensitive`.
  auto required_if_sensitive = [&](FieldTypeSet non_sensitive) {
    const FieldTypeSet all_types = FieldTypesOfGroup(group);
    FieldTypeSet sensitive = all_types;
    sensitive.erase_all(non_sensitive);
    // If a sensitive field needs to be filled in the refill, at least one
    // sensitive field of the same field type group must have been filled in the
    // original fill; otherwise any field of the group is sufficient.
    return sensitive.contains(field_type) ? sensitive : all_types;
  };
  switch (group) {
    case FieldTypeGroup::kCreditCard:
      if (field_type == CREDIT_CARD_NUMBER) {
        return {CREDIT_CARD_NUMBER};
      }
      if (field_type == CREDIT_CARD_VERIFICATION_CODE) {
        return {CREDIT_CARD_NUMBER, CREDIT_CARD_VERIFICATION_CODE};
      }
      return FieldTypesOfGroup(FieldTypeGroup::kCreditCard);
    case FieldTypeGroup::kStandaloneCvcField:
      // `CREDIT_CARD_STANDALONE_VERIFICATION_CODE` is the sole type in this
      // group, so group membership already requires it to have been filled
      // initially.
      return {CREDIT_CARD_STANDALONE_VERIFICATION_CODE};
    case FieldTypeGroup::kAddress: {
      // Broad geographic areas are non-sensitive; anything more specific
      // (street address, postal code, apartment, etc.) is sensitive.
      constexpr FieldTypeSet kNonSensitiveAddressTypes = {
          ADDRESS_HOME_COUNTRY, ADDRESS_HOME_STATE, ADDRESS_HOME_ADMIN_LEVEL2,
          ADDRESS_HOME_CITY};
      return required_if_sensitive(kNonSensitiveAddressTypes);
    }
    case FieldTypeGroup::kPhone: {
      // Country/area codes and extensions are non-sensitive; subscriber/local
      // number types are sensitive.
      constexpr FieldTypeSet kNonSensitivePhoneTypes = {
          PHONE_HOME_COUNTRY_CODE, PHONE_HOME_CITY_CODE,
          PHONE_HOME_CITY_CODE_WITH_TRUNK_PREFIX, PHONE_HOME_EXTENSION};
      return required_if_sensitive(kNonSensitivePhoneTypes);
    }
    case FieldTypeGroup::kName: {
      // First name, initials, prefixes/suffixes, and conjunctions are
      // non-sensitive; full, middle, and last names are sensitive.
      constexpr FieldTypeSet kNonSensitiveNameTypes = {
          NAME_HONORIFIC_PREFIX, NAME_SUFFIX,
          NAME_MIDDLE_INITIAL,   NAME_FIRST,
          NAME_LAST_CONJUNCTION, ALTERNATIVE_GIVEN_NAME};
      return required_if_sensitive(kNonSensitiveNameTypes);
    }
    case FieldTypeGroup::kEmail:
    case FieldTypeGroup::kCompany:
      return FieldTypesOfGroup(group);
    case FieldTypeGroup::kNoGroup:
    case FieldTypeGroup::kPasswordField:
    case FieldTypeGroup::kTransaction:
    case FieldTypeGroup::kUsernameField:
    case FieldTypeGroup::kUnfillable:
    case FieldTypeGroup::kIban:
    case FieldTypeGroup::kAutofillAi:
    case FieldTypeGroup::kLoyaltyCard:
    case FieldTypeGroup::kOneTimePassword:
      return {};
  }
  NOTREACHED();
}

// Owning counterpart of `FillingPayload`.
// LINT.IfChange(OwnedFillingPayload)
using OwnedFillingPayload = std::variant<AutofillProfile,
                                         CreditCard,
                                         EntityInstance,
                                         VerifiedProfile,
                                         OtpFillData>;
// LINT.ThenChange(components/autofill/core/browser/filling/form_filler.h:FillingPayload)

// Deep-copies the object that `filling_payload` points to, so that it can
// outlive the call of `FormFiller::FillOrPreviewForm()` until the
// post-`ApplyFormAction()` bookkeeping has run. This happens on every fill
// (but not on previews, which do not need the payload after
// `FormFiller::FillOrPreviewForm()` returns). For full server cards, this
// creates another short-lived copy of the unmasked card number and CVC, which
// is destroyed together with the `PendingFillData` that owns it.
OwnedFillingPayload ToOwnedFillingPayload(
    const FillingPayload& filling_payload) {
  return std::visit(
      [](const auto* payload) -> OwnedFillingPayload {
        return CHECK_DEREF(payload);
      },
      filling_payload);
}

// Returns a non-owning `FillingPayload` that points into
// `owned_filling_payload`.
FillingPayload AsFillingPayload(
    const OwnedFillingPayload& owned_filling_payload LIFETIME_BOUND) {
  return std::visit(
      [](const auto& payload) -> FillingPayload { return &payload; },
      owned_filling_payload);
}

FillDataType GetFillDataTypeFromFillingPayload(
    const FillingPayload& filling_payload) {
  return std::visit(
      absl::Overload{
          [](const AutofillProfile*) { return FillDataType::kAutofillProfile; },
          [](const CreditCard*) { return FillDataType::kCreditCard; },
          [](const EntityInstance*) { return FillDataType::kAutofillAi; },
          [](const VerifiedProfile*) { return FillDataType::kAutofillProfile; },
          [](const OtpFillData*) {
            return FillDataType::kOneTimePasswordValue;
          },
      },
      filling_payload);
}

// Returns how many fields with type |field_type| may be filled in a form at
// maximum.
size_t TypeValueFormFillingLimit(FieldType field_type) {
  switch (field_type) {
    case CREDIT_CARD_NUMBER:
      return kCreditCardTypeValueFormFillingLimit;
    case ADDRESS_HOME_STATE:
      return kStateTypeValueFormFillingLimit;
    default:
      return kTypeValueFormFillingLimit;
  }
}

std::string_view ActionPersistenceToString(
    mojom::ActionPersistence action_persistence) {
  switch (action_persistence) {
    case mojom::ActionPersistence::kFill:
      return "fill";
    case mojom::ActionPersistence::kPreview:
      return "preview";
  }
}

// Returns true iff `field` should be skipped during filling because its
// non-empty initial value is considered to be meaningful.
bool ShouldSkipFieldBecauseOfMeaningfulInitialValue(const AutofillField& field,
                                                    bool is_trigger_field) {
  // Assume that the trigger field can always be overwritten.
  if (is_trigger_field) {
    return false;
  }
  // Select (list) elements are currently not supported.
  if (field.IsSelectElement()) {
    return false;
  }
  // By default, empty initial values are not considered to be meaningful. A
  // value only consisting of whitespace is considered empty.
  if (base::TrimWhitespace(field.initial_value(), base::TrimPositions::TRIM_ALL)
          .empty()) {
    return false;
  }
  // Since this function is about analyzing the initial value, we should not
  // process fields that were modified, since those fields do not have their
  // initial values anymore.
  if (field.value() != field.initial_value() &&
      base::FeatureList::IsEnabled(
          features::kAutofillAllowFillingModifiedInitialValues)) {
    return false;
  }
  // If the field's initial value coincides with the value of its placeholder
  // attribute, don't consider the initial value to be meaningful.
  if (field.initial_value() == field.placeholder()) {
    return false;
  }

  // Pre-filled country calling codes (e.g., "+1" or "+49") may be overwritten.
  if (field.Type().GetGroups().contains(FieldTypeGroup::kPhone)) {
    int maybe_country_calling_code = 0;
    if (base::StringToInt(
            base::TrimWhitespace(field.value(), base::TrimPositions::TRIM_ALL),
            &maybe_country_calling_code)) {
      std::set<int> country_codes;
      ::i18n::phonenumbers::PhoneNumberUtil::GetInstance()
          ->GetSupportedCallingCodes(&country_codes);
      if (country_codes.contains(maybe_country_calling_code)) {
        return false;
      }
    }
  }

  // Fields that are non-empty on page load are not meant to be overwritten.
  //
  // At this point the field is known to contain a non-empty initial value at
  // page load.
  return true;
}

// Called by `FormFiller::MaybeScheduleAutomaticRefill()` and constructs a
// refill value in case the website used JavaScript to reformat an expiration
// date like "05/2023" into "05 / 20" (i.e. it broke the year by cutting the
// last two digits instead of stripping the first two digits).
std::optional<FillingValueAndType> GetRefillValueForExpirationDate(
    const FormFieldData& field,
    const std::u16string& old_value) {
  // We currently support a single case of refilling credit card expiration
  // dates: If we filled the expiration date in a format "05/2023" and the
  // website turned it into "05 / 20" (i.e. it broke the year by cutting the
  // last two digits instead of stripping the first two digits).
  constexpr size_t kSupportedLength = std::string_view("MM/YYYY").size();
  if (old_value.length() != kSupportedLength) {
    return std::nullopt;
  }
  if (old_value == field.value()) {
    return std::nullopt;
  }
  if (field.IsSelectElement()) {
    return std::nullopt;
  }
  static constexpr char16_t kFormatRegEx[] =
      uR"(^(\d\d)(\s?[/-]?\s?)?(\d\d|\d\d\d\d)$)";
  std::vector<std::u16string> old_groups;
  if (!MatchesRegex<kFormatRegEx>(old_value, &old_groups)) {
    return std::nullopt;
  }
  DCHECK_EQ(old_groups.size(), 4u);

  std::vector<std::u16string> new_groups;
  if (!MatchesRegex<kFormatRegEx>(field.value(), &new_groups)) {
    return std::nullopt;
  }
  DCHECK_EQ(new_groups.size(), 4u);

  int old_month, old_year, new_month, new_year;
  if (!base::StringToInt(old_groups[1], &old_month) ||
      !base::StringToInt(old_groups[3], &old_year) ||
      !base::StringToInt(new_groups[1], &new_month) ||
      !base::StringToInt(new_groups[3], &new_year) ||
      old_groups[3].size() != 4 || new_groups[3].size() != 2 ||
      old_month != new_month ||
      // We need to refill if the first two digits of the year were preserved.
      old_year / 100 != new_year) {
    return std::nullopt;
  }
  std::u16string refill_value = field.value();
  CHECK(refill_value.size() >= 2);
  refill_value[refill_value.size() - 1] = '0' + (old_year % 10);
  refill_value[refill_value.size() - 2] = '0' + ((old_year % 100) / 10);
  return FillingValueAndType(refill_value, CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR);
}

// During filling operations, each field gets assigned a set of
// `FieldFillingSkipReason` values, and only fields for which that set is empty
// are considered for filling, and the rest are skipped. This function returns
// reasons that can be ignored, which means that even if a field qualifies for
// it, it does not get added to the set.
DenseSet<FieldFillingSkipReason> GetIgnorableSkipReasons(
    AutofillTriggerSource trigger_source) {
  switch (trigger_source) {
    case AutofillTriggerSource::kGlic:
      // Note that `kUnrecognizedAutocompleteAttribute` is also governed by
      // AutofillField::ShouldSuppressSuggestionsAndFillingByDefault.
      return {FieldFillingSkipReason::kUnrecognizedAutocompleteAttribute,
              FieldFillingSkipReason::kUserFilledFields,
              FieldFillingSkipReason::kValuePrefilled};
    case AutofillTriggerSource::kNone:
    case AutofillTriggerSource::kPopup:
    case AutofillTriggerSource::kKeyboardAccessoryOrBottomSheet:
    case AutofillTriggerSource::kFormsSeen:
    case AutofillTriggerSource::kSelectOptionsChanged:
    case AutofillTriggerSource::kJavaScriptChangedAutofilledValue:
    case AutofillTriggerSource::kManualFallback:
    case AutofillTriggerSource::kDevtools:
    case AutofillTriggerSource::kScanCreditCard:
    case AutofillTriggerSource::kProactivePasswordRecovery:
    case AutofillTriggerSource::kGmailOneTimePasswordAvailable:
    case AutofillTriggerSource::kCreditCardSaveAndFill:
    case AutofillTriggerSource::kProgrammaticRefill:
    case AutofillTriggerSource::kOmniboxAutofill:
      return {};
  }
  NOTREACHED();
}

}  // namespace

// Like FillingPayload, but may carry additional data needed for filling.
struct FormFiller::AugmentedFillingPayload {
  STACK_ALLOCATED();

 public:
  using EntityPayload = std::pair<const EntityInstance*,
                                  std::vector<AutofillFieldWithAttributeType>>;
  using Variant = std::variant<const AutofillProfile*,
                               const CreditCard*,
                               EntityPayload,
                               const VerifiedProfile*,
                               const OtpFillData*>;

  AugmentedFillingPayload(const FillingPayload& filling_payload,
                          FormStructure& form,
                          AutofillField& trigger_field)
      : variant(std::visit(
            absl::Overload{
                [](const AutofillProfile* autofill_profile) -> Variant {
                  return autofill_profile;
                },
                [](const CreditCard* credit_card) -> Variant {
                  return credit_card;
                },
                [&](const EntityInstance* entity) -> Variant {
                  return std::pair(entity,
                                   RationalizeAndDetermineAttributeTypes(
                                       form.fields(), trigger_field.section(),
                                       entity->type()));
                },
                [](const VerifiedProfile* verified_profile) -> Variant {
                  return verified_profile;
                },
                [](const OtpFillData* otp_filling_payload) -> Variant {
                  return otp_filling_payload;
                }},
            filling_payload)) {}

  Variant variant;
};

// Bundles the in-flight state of a form fill operation so that the
// post-`ApplyFormAction()` bookkeeping (`OnAfterFillForm()`) can execute
// without holding raw references to `FormStructure`, `AutofillField`, or
// caller-owned payload objects.
struct FormFiller::PendingFillData {
  // Returns whether the operation is a refill.
  bool is_refill() const { return refill_trigger_reason.has_value(); }

  FillingProduct filling_product;
  OwnedFillingPayload filling_payload;
  FormGlobalId form_id;
  FieldGlobalId trigger_field_id;
  FillId fill_id;
  AutofillTriggerSource trigger_source;
  // Set if and only if the operation is a refill.
  std::optional<RefillTriggerReason> refill_trigger_reason;
  // The fields that were sent to the renderer with an empty value, e.g.,
  // because payments swapping cleared them.
  base::flat_set<FieldGlobalId> emptied_field_ids;
  absl::flat_hash_map<FieldGlobalId, FieldType> filled_field_types;
  base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>> skip_reasons;
  FieldSnapshots field_snapshots;
};

// Keeps track of the filling context for a form, used to make refill
// attempts.
struct FormFiller::RefillContext {
  // |filling_payload| contains the data used to perform the initial filling
  // operation.
  RefillContext(const FillId& fill_id,
                FormData form,
                const AutofillField& field,
                const AugmentedFillingPayload& filling_payload,
                FieldTypeSet filled_types,
                base::flat_set<FieldGlobalId> blocked_fields)
      : fill_id(fill_id),
        filled_form(std::move(form)),
        filled_field_id(field.global_id()),
        filled_field_signature(field.GetFieldSignature()),
        filled_origin(field.origin()),
        original_fill_time(base::TimeTicks::Now()),
        types_originally_filled(std::move(filled_types)),
        blocked_fields(std::move(blocked_fields)),
        profile_or_credit_card(std::visit(
            absl::Overload{// Autofill with AI doesn't support refills.
                           [](const AugmentedFillingPayload::EntityPayload&)
                               -> std::variant<CreditCard, AutofillProfile> {
                             // Beware that `EntityPayload::second` holds
                             // raw_refs to AutofillFields. These references
                             // must not be stored in a RefillContext because
                             // they would dangle.
                             NOTREACHED();
                           },
                           // Verified Profiles doesn't support refills.
                           [](const VerifiedProfile*)
                               -> std::variant<CreditCard, AutofillProfile> {
                             NOTREACHED();
                           },
                           // OTP filling doesn't support refills.
                           [](const OtpFillData*)
                               -> std::variant<CreditCard, AutofillProfile> {
                             NOTREACHED();
                           },
                           [](const auto* x) {
                             return std::variant<CreditCard, AutofillProfile>(
                                 *x);
                           }},
            filling_payload.variant)) {}

  ~RefillContext() = default;

  // Uniquely identifies the initial fill operation.
  const FillId fill_id;
  // The form filled in the first attempt for filling. Used to check whether
  // a refill should be attempted upon parsing an updated FormData.
  const FormData filled_form;
  // Possible identifiers of the field that was focused when the form was
  // initially filled. A refill shall be triggered from the same field.
  const FieldGlobalId filled_field_id;
  const FieldSignature filled_field_signature;
  // The security origin from which the field was filled.
  const url::Origin filled_origin;
  // The time at which the initial fill occurred.
  // TODO(crbug.com/41490871): Remove in favor of
  // FormStructure::last_filling_timestamp_.
  const base::TimeTicks original_fill_time;
  // The initial fill's bookkeeping (`OnAfterFillForm()`) has not run yet and
  // no refill was triggered in the meantime.
  struct InitialFillInProgress {};
  // The latest refill trigger that `ScheduleRefill()` received before the
  // initial fill's bookkeeping ran. `OnAfterFillForm()` passes the trigger to
  // `ScheduleRefill()` once the initial fill is complete.
  struct DeferredRefillTrigger {
    AutofillTriggerSource trigger_source;
    RefillTriggerReason refill_trigger_reason;
  };
  // Refills must not run before the initial fill's bookkeeping because the
  // refill's bookkeeping would otherwise be ordered before the initial
  // fill's. Until `OnAfterFillForm()` of the initial fill has completed the
  // bookkeeping (or found that the form is gone), `refill_state` is
  // `InitialFillInProgress` or `DeferredRefillTrigger`. Afterwards,
  // `refill_state` holds the timer used to trigger a refill. The timer is
  // neither movable nor copyable, so `refill_state` only enters the timer
  // state via `emplace<base::OneShotTimer>()`.
  std::variant<InitialFillInProgress, DeferredRefillTrigger, base::OneShotTimer>
      refill_state;
  // Whether refills caused by DOM changes are allowed.
  bool allows_automatic_refill = true;
  // The field types that were initially filled with a non-empty value.
  const FieldTypeSet types_originally_filled;
  // If populated, this map determines which values will be filled into a
  // field (it does not matter whether the field already contains a value).
  std::map<FieldGlobalId, FillingValueAndType> forced_fill_values;
  // Fields that should not be re-filled because another filling operation or
  // product of higher priority claims them.
  //
  // TODO(crbug.com/489280538): There are cases where the set of FieldGlobalIds
  // can change between original fill and refill, for example if a field has
  // been added to the form. A refill will currently fail to block those fields
  // even if it should.
  const base::flat_set<FieldGlobalId> blocked_fields;
  // The profile or credit card that was used for the initial fill. This is
  // slightly different from `filling_payload` that is used by the filling
  // function: This contains actual objects because this needs to survive
  // potential storage mutation, and this only contains payloads that support
  // refills.
  const std::variant<CreditCard, AutofillProfile> profile_or_credit_card;
};

FormFiller::RefillOptions::RefillOptions() = default;

FormFiller::RefillOptions FormFiller::RefillOptions::NotRefill() {
  return {};
}

FormFiller::RefillOptions FormFiller::RefillOptions::Refill(
    FieldTypeSet originally_filled,
    RefillTriggerReason reason) {
  RefillOptions r;
  r.originally_filled_ = std::move(originally_filled);
  r.reason_ = reason;
  return r;
}

bool FormFiller::RefillOptions::is_refill() const {
  return originally_filled_.has_value();
}

bool FormFiller::RefillOptions::may_refill(
    const FieldTypeSet& field_types_of_field) const {
  CHECK(is_refill());
  if (field_types_of_field.empty()) {
    return false;
  }

  // A field can hold multiple types (e.g., from both address and payments
  // predictions); every type must satisfy its group's refill rule.
  return std::ranges::all_of(field_types_of_field, [&](FieldType field_type) {
    // TODO(crbug.com/41482260): Temporary kill switch to disable the filtering
    // of address, phone, and name fields.
    if (IsAddressType(field_type) &&
        !base::FeatureList::IsEnabled(
            features::kAutofillRestrictRefillFieldTypes)) {
      return originally_filled_->contains_any(
          FieldTypesOfGroup(GroupTypeOfFieldType(field_type)));
    }
    return originally_filled_->contains_any(
        GetRequiredInitialTypesForRefill(field_type));
  });
}

DenseSet<FieldFillingSkipReason> FormFiller::GetFillingSkipReasonsForField(
    const AutofillField& field,
    const AutofillField& trigger_field,
    const RefillOptions& refill_options,
    base::flat_map<FieldType, size_t>& type_count,
    const base::flat_set<FieldGlobalId>& blocked_fields,
    FillingProduct filling_product,
    AutofillTriggerSource trigger_source) {
  DenseSet<FieldFillingSkipReason> skip_reasons;
  const bool is_trigger_field = field.global_id() == trigger_field.global_id();

  auto add_if = [&skip_reasons,
                 ignorable_reasons = GetIgnorableSkipReasons(trigger_source)](
                    bool condition, FieldFillingSkipReason reason) {
    if (condition && !ignorable_reasons.contains(reason)) {
      skip_reasons.insert(reason);
    }
  };

  // Do not fill fields that are not part of the filled section, as this has
  // higher probability to be inaccurate (a second full name field probably
  // exists not to be filled with the same info as the first full name field).
  add_if(field.section() != trigger_field.section(),
         FieldFillingSkipReason::kNotInFilledSection);

  // Some fields are rationalized so that they are only filled when focuses
  // (since we allow for example multiple phone number fields to exist in the
  // same section). Therefore we skip those fields if they're not focused.
  add_if(field.only_fill_when_focused() && !is_trigger_field,
         FieldFillingSkipReason::kNotFocused);

  // An address fields with unrecognized autocomplete attribute is only filled
  // when it is the field triggering the filling operation.
  add_if(
      !is_trigger_field && field.ShouldSuppressSuggestionsAndFillingByDefault(),
      FieldFillingSkipReason::kUnrecognizedAutocompleteAttribute);

  // Don't fill unfocusable fields, with the exception of native <select>
  // elements. Custom JS dropdowns often hide a backing native <select> element
  // and keep its selected option in sync with the visible DOM elements.
  // `kSyntheticSelectOne` elements are not exempted because their
  // `is_focusable()` property reflects whether they are active.
  add_if(!field.is_focusable() &&
             field.form_control_type() != FormControlType::kSelectOne,
         FieldFillingSkipReason::kInvisibleField);

  // Do not fill fields that have been edited by the user, except if the field
  // is empty and its initial value (= cached value) was empty as well. A
  // similar check is done in ForEachMatchingFormFieldCommon(), which
  // frequently has false negatives.
  add_if((field.properties_mask() & kUserTyped) &&
             !(field.value().empty() && field.initial_value().empty()) &&
             !is_trigger_field,
         FieldFillingSkipReason::kUserFilledFields);

  // Don't fill previously autofilled fields except the initiating field or
  // when it's a refill or when payments field swapping replaces a previously
  // autofilled credit card (see `AllowPaymentsSwappingFill()`).
  //
  // Also exclude the case of empty fields, because sometimes autofilled fields
  // can be cleared without the modifiers being reset (e.g. if the form is reset
  // by JS).
  add_if(
      field.last_modifier() == FieldModifier::kAutofill &&
          !field.value().empty() && !is_trigger_field &&
          !refill_options.is_refill() &&
          !(AllowPaymentsSwappingFill(trigger_field, refill_options.is_refill(),
                                      filling_product) &&
            AllowPaymentsSwappingOnField(field)),
      FieldFillingSkipReason::kAlreadyAutofilled);

  AutofillType autofill_type = field.Type();
  FieldTypeSet field_types = autofill_type.GetTypes();

  // On a refill, only fill fields permitted based on the initially filled
  // field types.
  add_if(refill_options.is_refill() && !refill_options.may_refill(field_types),
         FieldFillingSkipReason::kRefillNotInInitialFill);

  // A field with a specific type is only allowed to be filled a limited
  // number of times given by |TypeValueFormFillingLimit(field_type)|.
  for (FieldType field_type : field_types) {
    add_if(++type_count[field_type] > TypeValueFormFillingLimit(field_type),
           FieldFillingSkipReason::kFillingLimitReachedType);
  }

  // Don't fill meaningfully pre-filled fields but overwrite placeholders.
  add_if(
      ShouldSkipFieldBecauseOfMeaningfulInitialValue(field, is_trigger_field),
      FieldFillingSkipReason::kValuePrefilled);

  // Do not fill fields that are blocked by another filling operation or
  // product.
  add_if(blocked_fields.contains(field.global_id()),
         FieldFillingSkipReason::kBlockedByOtherFillingOperationOrProduct);

  return skip_reasons;
}

FormFiller::FormFiller(BrowserAutofillManager& manager) : manager_(manager) {}

FormFiller::~FormFiller() = default;

LogManager* FormFiller::log_manager() {
  return manager_->client().GetCurrentLogManager();
}

void FormFiller::Reset() {
  refill_context_.clear();
  form_autofill_history_.Reset();
  // Drop pending `OnAfterFillForm()` tasks. `FormFiller::Reset()` is called by
  // `BrowserAutofillManager::Reset()`, which also clears the form cache, so
  // their bookkeeping could not complete anyway. As
  // `BrowserAutofillManager::Reset()` processes the field log events before,
  // the field log events, metrics and use counts of a fill that is pending at
  // that time are lost.
  post_fill_weak_ptr_factory_.InvalidateWeakPtrs();
}

// static
base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>
FormFiller::GetFieldFillingSkipReasons(
    const FormStructure& form,
    const AutofillField& trigger_field,
    const RefillOptions& refill_options,
    FillingProduct filling_product,
    AutofillTriggerSource trigger_source,
    const AutofillClient& client,
    base::flat_set<FieldGlobalId> blocked_fields) {
  // Counts the number of times a type was seen in the section to be filled.
  // This is used to limit the maximum number of fills per value.
  base::flat_map<FieldType, size_t> type_count;
  type_count.reserve(form.fields().size());

  if (filling_product == FillingProduct::kAddress) {
    // If an address fill is triggered on `trigger_field`, Autofill AI did not
    // claim this operation on `trigger_field` (e.g., it had no matching
    // suggestions), so `trigger_field` itself must remain fillable while other
    // AI-fillable fields in the form stay blocked.
    base::flat_set<FieldGlobalId> ai_fields =
        GetFieldsFillableByAutofillAi(form, client);
    ai_fields.erase(trigger_field.global_id());
    blocked_fields.insert_range(ai_fields);
  }

  auto skip_reasons =
      base::MakeFlatMap<FieldGlobalId, DenseSet<FieldFillingSkipReason>>(
          form, {}, [](const std::unique_ptr<AutofillField>& field) {
            return std::make_pair(field->global_id(),
                                  DenseSet<FieldFillingSkipReason>{});
          });
  for (const std::unique_ptr<AutofillField>& field : form.fields()) {
    // Log events when the fields on the form are filled by autofill
    // suggestion.
    DenseSet<FieldFillingSkipReason> field_skip_reasons =
        GetFillingSkipReasonsForField(*field, trigger_field, refill_options,
                                      type_count, blocked_fields,
                                      filling_product, trigger_source);

    // Usually, `skip_reasons[field_id].empty()` before executing the line
    // below. It may not be the case though because FieldGlobalIds may not be
    // unique among `FormData::fields_` (see crbug.com/41496988), so a previous
    // iteration may have added skip reasons for `field_id`. To err on the side
    // of caution we accumulate all skip reasons found in any iteration.
    skip_reasons[field->global_id()].insert_all(field_skip_reasons);
  }
  return skip_reasons;
}

base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>
FormFiller::GetFieldFillingSkipReasons(
    const FormStructure& form,
    const AutofillField& trigger_field,
    const RefillOptions& refill_options,
    FillingProduct filling_product,
    AutofillTriggerSource trigger_source,
    const AutofillClient& client,
    base::flat_set<FieldGlobalId> blocked_fields,
    const base::flat_map<FieldGlobalId,
                         base::expected<ValueAndTypeAndOverride, std::string>>&
        filling_content) {
  base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>> skip_reasons =
      GetFieldFillingSkipReasons(form, trigger_field, refill_options,
                                 filling_product, trigger_source, client,
                                 std::move(blocked_fields));

  for (const std::unique_ptr<AutofillField>& field : form.fields()) {
    const base::expected<ValueAndTypeAndOverride, std::string>
        expected_content = filling_content.at(field->global_id());

    // Denotes whether an autofilled field is eligible for filling (no prior
    // `FieldFillingSkipReasons`), a value to fill is found by
    // `GetFieldFillingData()`, but that value is the same as the one already
    // autofilled in the field.
    const bool autofilled_value_did_not_change =
        expected_content.has_value() &&
        field->is_autofilled_according_to_renderer() &&
        field->value() == expected_content->value &&
        field->selected_option_text() == expected_content->select_text;

    if (!expected_content.has_value()) {
      skip_reasons[field->global_id()].insert(
          FieldFillingSkipReason::kNoValueToFill);
    }
    if (autofilled_value_did_not_change) {
      skip_reasons[field->global_id()].insert(
          FieldFillingSkipReason::kAutofilledValueDidNotChange);
    }
    if (expected_content.has_value() &&
        !manager_->driver().IsSafeToFill(
            *field, expected_content->filling_type,
            client.GetLastCommittedPrimaryMainFrameOrigin(),
            trigger_field.origin())) {
      skip_reasons[field->global_id()].insert(
          FieldFillingSkipReason::kIframeSecurityPolicy);
    }
  }
  return skip_reasons;
}

void FormFiller::UndoAutofill(mojom::ActionPersistence action_persistence,
                              FormStructure& form,
                              const FieldGlobalId& trigger_field_id,
                              FillingProduct filling_product) {
  if (!form_autofill_history_.HasHistory(trigger_field_id)) {
    LOG_AF(log_manager())
        << "Could not undo the filling operation on field " << trigger_field_id
        << " because history was dropped upon reaching history limit of "
        << kMaxStorableFieldFillHistory;
    return;
  }

  const auto fill_operation_it =
      form_autofill_history_.GetLastFormFillingEntryForField(trigger_field_id);

  std::vector<FormFieldData> result_fields = base::ToVector(
      form.fields(), [](const std::unique_ptr<AutofillField>& field) {
        return FormFieldData(*field);
      });
  base::flat_map<FieldGlobalId, AutofillField*> cached_fields =
      base::MakeFlatMap<FieldGlobalId, AutofillField*>(
          form.fields(), {}, [](const std::unique_ptr<AutofillField>& field) {
            return std::make_pair(field->global_id(), field.get());
          });

  // Remove the fields to be skipped so that we only pass fields to be modified
  // by the renderer.
  std::erase_if(result_fields, [&](const FormFieldData& field) {
    const auto field_fill_operation_it =
        form_autofill_history_.GetLastFormFillingEntryForField(
            field.global_id());
    return
        // Skip fields whose last autofill operation is different
        // than the one of the trigger field.
        field_fill_operation_it != fill_operation_it ||
        // Skip not-autofilled fields as undo only acts on autofilled
        // fields. Only exception is the fields that were emptied due to
        // suggestion swapping (and remain empty).
        // Note that `field_fill_operation_it` is guaranteed to have an entry
        // for `field.global_id()` because of the condition right above.
        // TODO(crbug.com/393114125): Change to use
        // `AutofillField::field_modifiers_`.
        (!field.is_autofilled_according_to_renderer() &&
         !(field.value().empty() &&
           field_fill_operation_it->at(field.global_id())
               .ignore_is_autofilled)) ||
        // Skip fields that are not cached to avoid unexpected outcomes.
        !cached_fields.contains(field.global_id()) ||
        // Skip fields which have a different filling product than the trigger
        // field. This is to avoid modifying a field that was autofilled later
        // with a filling product that doesn't support Undo (e.g.,
        // Autocomplete).
        cached_fields[field.global_id()]->filling_product() != filling_product;
  });

  absl::flat_hash_map<FieldGlobalId, FieldType> field_type_map;
  for (FormFieldData& field : result_fields) {
    AutofillField& autofill_field =
        CHECK_DEREF(cached_fields[field.global_id()]);
    auto it = fill_operation_it->find(field.global_id());
    // See comments in the `erase_if` block for why this is guaranteed.
    CHECK(it != fill_operation_it->end());
    const FormAutofillHistory::FieldFillingEntry& previous_state = it->second;

    // Update the FormFieldData to be sent for the renderer.
    field.set_value(previous_state.value);

    // This is an abuse of naming. `is_autofilled_according_to_renderer` is
    // being set here so that the form is sent to the renderer and the renderer
    // is able to fill them and update the background accordingly.
    field.set_is_autofilled_according_to_renderer(
        previous_state.is_autofilled_according_to_renderer);

    // If Undo restores a previously autofilled sensitive value (including one
    // the user partially edited, which cleared `is_autofilled` in Blink while
    // keeping `sensitive_value_filled_` set), keep its type in `field_type_map`
    // so the renderer preserves sensitivity tracking.
    if (previous_state.autofilled_type.has_value() &&
        !previous_state.value.empty()) {
      field_type_map[field.global_id()] = *previous_state.autofilled_type;
    }

    // Update the cached AutofillField in the browser if the operation isn't a
    // preview.
    if (action_persistence == mojom::ActionPersistence::kFill) {
      autofill_field.set_field_modifiers(previous_state.field_modifiers,
                                         /*pass_key=*/{});
      autofill_field.set_autofill_source_profile_guid(
          previous_state.autofill_source_profile_guid);
      autofill_field.set_autofilled_type(previous_state.autofilled_type);
      autofill_field.set_filling_product(previous_state.filling_product);
      autofill_field.set_filled_entity_record_type(
          previous_state.filled_entity_record_type);
    }
  }

  if (action_persistence == mojom::ActionPersistence::kFill) {
    // The filling history is not cleared on previews as it might be used for
    // future previews or for the filling. It is also cleared field by field
    // because some fields in the current entry might not be used now but
    // could still be valuable (see crbug.com/416019464).
    form_autofill_history_.EraseFieldFillingEntries(
        fill_operation_it,
        base::ToVector(result_fields, &FormFieldData::global_id));
  }

  // Do not attempt a refill after an Undo operation.
  if (GetRefillContext(form.global_id())) {
    SetRefillContext(form.global_id(), nullptr);
  }

  // Since Undo only affects fields that were already filled, and only sets
  // values to fields to something that already existed in it prior to the
  // filling, it is okay to bypass the filling security checks and hence passing
  // a dummy `triggered_origin`. `field_type_map` carries the restored type of
  // previously autofilled fields so sensitivity tracking is preserved or
  // cleared accurately.
  manager_->driver().ApplyFormAction(
      mojom::FormActionType::kUndo, action_persistence, result_fields,
      FillId::Create(), /*supports_refill=*/false, url::Origin(),
      field_type_map);
}

void FormFiller::FillOrPreviewField(mojom::ActionPersistence action_persistence,
                                    mojom::FieldActionType action_type,
                                    const FieldGlobalId& field_id,
                                    AutofillField* field,
                                    const std::u16string& value,
                                    FillingProduct filling_product,
                                    std::optional<FieldType> field_type_used) {
  CHECK(!field || field->global_id() == field_id);
  if ((filling_product == FillingProduct::kCreditCard ||
       filling_product == FillingProduct::kIban ||
       filling_product == FillingProduct::kOneTimePassword) &&
      !manager_->client().IsContextSecure()) {
    return;
  }
  if (field && action_persistence == mojom::ActionPersistence::kFill) {
    if (ShouldRecordFillingHistory(filling_product)) {
      form_autofill_history_.AddFormFillingEntry(
          /*filled_fields=*/{{field->global_id(),
                              FormAutofillHistory::FieldFillingEntry(*field)}},
          /*emptied_field_ids=*/{}, filling_product, /*is_refill=*/false);
    }
    field->AddFieldModifier(FieldModifier::kAutofill);
    field->set_autofilled_type(field_type_used);
    field->set_filling_product(filling_product);
    field->set_filled_entity_record_type(std::nullopt);
    field->AppendLogEventIfNotRepeated(FillFieldLogEvent{
        .fill_event_id = GetNextFillEventId(),
        .had_value_before_filling = ToOptionalBoolean(!field->value().empty()),
        .autofill_skipped_status = FieldFillingSkipReason::kNotSkipped,
        .was_autofilled_before_security_policy = ToOptionalBoolean(true),
        .had_value_after_filling = ToOptionalBoolean(true)});
  }
  const IsSensitiveValue is_sensitive(
      action_persistence == mojom::ActionPersistence::kFill && !value.empty() &&
      field_type_used.has_value() &&
      ShouldRedactFilledValueForAgents(*field_type_used));
  manager_->driver().ApplyFieldAction(action_type, action_persistence, field_id,
                                      value, is_sensitive);
  manager_->OnDidFillOrPreviewField(action_persistence, field_type_used);
}

void FormFiller::FillOrPreviewForm(
    mojom::ActionPersistence action_persistence,
    FillingProduct filling_product,
    const FillingPayload& filling_payload,
    FormStructure& form,
    AutofillField& trigger_field,
    AutofillTriggerSource trigger_source,
    const base::flat_set<FieldGlobalId>& blocked_fields,
    FillId fill_id,
    const std::map<FieldGlobalId, FillingValueAndType>& forced_fill_values,
    RefillOptions refill_options) {
  if (((filling_product == FillingProduct::kCreditCard &&
        trigger_source != AutofillTriggerSource::kDevtools) ||
       filling_product == FillingProduct::kOneTimePassword) &&
      !manager_->client().IsContextSecure()) {
    return;
  }

  const AugmentedFillingPayload augmented_filling_payload =
      AugmentedFillingPayload(filling_payload, form, trigger_field);
  // Whether this fill replaces a credit card that Autofill filled earlier. If
  // so, fields holding that card's values are overwritten with the new card's
  // values, or cleared where the new card has no value, so that the form does
  // not mix data from two cards.
  const bool allow_payments_swapping_fill = AllowPaymentsSwappingFill(
      trigger_field, refill_options.is_refill(), filling_product);

  const auto filling_content = base::MakeFlatMap<
      FieldGlobalId, base::expected<ValueAndTypeAndOverride, std::string>>(
      form.fields(), {}, [&](const std::unique_ptr<AutofillField>& field) {
        using Pair =
            std::pair<const FieldGlobalId,
                      base::expected<ValueAndTypeAndOverride, std::string>>;

        std::string failure_to_fill;
        if (std::optional<ValueAndTypeAndOverride> filling_content =
                GetFieldFillingData(*field, augmented_filling_payload,
                                    forced_fill_values, action_persistence,
                                    /*allow_suggestion_swapping=*/
                                    allow_payments_swapping_fill &&
                                        AllowPaymentsSwappingOnField(*field),
                                    &failure_to_fill)) {
          return Pair(field->global_id(), std::move(*filling_content));
        }
        return Pair(field->global_id(), base::unexpected(failure_to_fill));
      });

  base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>> skip_reasons =
      GetFieldFillingSkipReasons(
          form, trigger_field, refill_options, filling_product, trigger_source,
          manager_->client(), blocked_fields, filling_content);

  // These are the fields that will be sent to the renderer so that the
  // corresponding `blink::WebFormControlElement`s can be filled.
  std::vector<FormFieldData> result_fields = base::ToVector(
      form.fields(), [](const std::unique_ptr<AutofillField>& field) {
        return FormFieldData(*field);
      });
  absl::flat_hash_map<FieldGlobalId, FieldType> filled_field_types;
  FieldTypeSet types_originally_filled;

  for (auto [result_field, field] :
       std::views::zip(result_fields, form.fields())) {
    if (!skip_reasons[field->global_id()].empty()) {
      continue;
    }

    const base::expected<ValueAndTypeAndOverride, std::string>&
        expected_content = filling_content.at(field->global_id());
    CHECK(expected_content.has_value());

    FillField(expected_content.value(), result_field, action_persistence,
              trigger_source,
              /*allow_suggestion_swapping=*/allow_payments_swapping_fill &&
                  AllowPaymentsSwappingOnField(*field));
    filled_field_types.emplace(field->global_id(),
                               expected_content->filling_type);
    // Only record fields filled with a non-empty value for refill eligibility.
    // Fields cleared during payments field swapping do not carry the new card's
    // data and must not satisfy sensitive refill requirements.
    if (!expected_content->value.empty()) {
      types_originally_filled.insert(expected_content->filling_type);
    }
  }

  const bool may_refill_in_future = MaybeInitializeRefillContext(
      action_persistence, form, trigger_field, filling_product,
      augmented_filling_payload, blocked_fields, fill_id, result_fields,
      types_originally_filled, refill_options);

  // Fields with at least one skip reason must not be filled.
  std::erase_if(result_fields, [&skip_reasons](const FormFieldData& field) {
    return !skip_reasons[field.global_id()].empty();
  });

  LogFillingInternal(action_persistence, form, refill_options, filling_product,
                     filling_content, skip_reasons);

  // Snapshot the fields before `ApplyFormAction()`, as cached
  // `AutofillField`s may be updated with post-fill values before post-fill
  // bookkeeping runs. Only fills need the snapshot (for the fill log events,
  // the undo history and to detect fields modified before the bookkeeping).
  FieldSnapshots field_snapshots;
  if (action_persistence == mojom::ActionPersistence::kFill) {
    field_snapshots = base::MakeFlatMap<FieldGlobalId, FieldSnapshot>(
        form.fields(), {}, [](const std::unique_ptr<AutofillField>& field) {
          return std::pair(
              field->global_id(),
              FieldSnapshot{.filling_entry =
                                FormAutofillHistory::FieldFillingEntry(*field),
                            .field_modifiers_generation =
                                field->field_modifiers_generation()});
        });
    // Set `last_filling_timestamp` before `ApplyFormAction()` (rather than in
    // `OnAfterFillForm()`) so that
    // `BrowserAutofillManager::AnalyzeJavaScriptChangedAutofilledValue()` can
    // detect JavaScript clearing an autofilled field even before the post-fill
    // bookkeeping has run.
    form.set_last_filling_timestamp(base::TimeTicks::Now());
  }

  base::flat_set<FieldGlobalId> safe_filled_field_ids =
      manager_->driver().ApplyFormAction(
          mojom::FormActionType::kFill, action_persistence, result_fields,
          fill_id, /*supports_refill=*/may_refill_in_future,
          trigger_field.origin(), filled_field_types);

  // Notify observers that the values were sent to the renderer. For previews,
  // the notification happens before `OnDidFillOrPreviewForm()`. For fills, the
  // notification happens before the post-fill bookkeeping
  // (`OnAfterFillForm()`), which may run in a later task. Because `form` and
  // `trigger_field` are still used after the notification, observers must not
  // synchronously modify the form cache.
  manager_->OnFillOrPreviewFormSentToRenderer(
      action_persistence, form.global_id(), trigger_field.global_id(),
      safe_filled_field_ids);

  if (action_persistence == mojom::ActionPersistence::kPreview) {
    // Previews only notify observers, which happens synchronously.
    std::vector<const AutofillField*> safe_previewed_fields =
        base::ToVector(safe_filled_field_ids,
                       [&](FieldGlobalId field_id) -> const AutofillField* {
                         return form.GetFieldById(field_id);
                       });
    manager_->OnDidFillOrPreviewForm(
        action_persistence, form, trigger_field, safe_previewed_fields,
        skip_reasons, filling_payload, trigger_source, refill_options.reason());
    return;
  }

  // The bookkeeping of fills (`OnAfterFillForm()`) may run in a later task. By
  // then, the form cache may have changed and the caller may have destroyed
  // `filling_payload`, so it refers to the form and the trigger field by ID and
  // owns a copy of the payload.
  base::flat_set<FieldGlobalId> emptied_field_ids;
  for (const FormFieldData& result_field : result_fields) {
    if (result_field.value().empty()) {
      emptied_field_ids.insert(result_field.global_id());
    }
  }
  PendingFillData pending_fill_data{
      .filling_product = filling_product,
      .filling_payload = ToOwnedFillingPayload(filling_payload),
      .form_id = form.global_id(),
      .trigger_field_id = trigger_field.global_id(),
      .fill_id = fill_id,
      .trigger_source = trigger_source,
      .refill_trigger_reason = refill_options.reason(),
      .emptied_field_ids = std::move(emptied_field_ids),
      .filled_field_types = std::move(filled_field_types),
      .skip_reasons = std::move(skip_reasons),
      .field_snapshots = std::move(field_snapshots),
  };
  if (base::FeatureList::IsEnabled(
          features::kAutofillPostTaskAfterFillOrPreviewForm)) {
    // Note that other tasks (e.g., renderer messages on task queues of higher
    // priority) may run before this task.
    //
    // TODO(crbug.com/582269824): Some race conditions may occur:
    // 1) Another fill of the same form while this task is pending computes its
    // skip reasons from the not yet updated cache (e.g., it does not skip the
    // fields filled by this operation as `kAlreadyAutofilled`). Once this task
    // has run, the other fill's bookkeeping treats the fields updated by this
    // task as modified and skips them. Besides the user,
    // `ActorFormFillingServiceImpl` fills forms in a synchronous loop; its
    // fills normally don't overlap because they target different sections or
    // are kept apart by `blocked_fields`. Consider queuing the pending
    // bookkeeping and running it before the next operation on the form.
    // 2) A form submission may occur while `OnAfterFillForm()` is pending.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&FormFiller::OnAfterFillForm,
                                  post_fill_weak_ptr_factory_.GetWeakPtr(),
                                  std::move(pending_fill_data),
                                  std::move(safe_filled_field_ids)));
  } else {
    OnAfterFillForm(std::move(pending_fill_data),
                    std::move(safe_filled_field_ids));
  }
}

void FormFiller::OnAfterFillForm(
    PendingFillData pending_fill_data,
    base::flat_set<FieldGlobalId> safe_filled_field_ids) {
  // Once the bookkeeping of an initial fill is done, `complete_initial_fill`
  // unblocks refills and schedules any refill that was triggered in the
  // meantime.
  absl::Cleanup complete_initial_fill = [&] {
    // `pending_fill_data.is_refill()` is true only if the fill whose
    // bookkeeping is running is itself a refill. (A refill that was deferred
    // while the initial fill was in progress is stored in
    // `RefillContext::refill_state` instead.) Only the bookkeeping of the
    // initial fill completes the initial fill; a refill only starts after
    // that has happened.
    if (pending_fill_data.is_refill()) {
      return;
    }
    // No `RefillContext` exists for `fill_id` if the fill does not support
    // refills (see `MaybeInitializeRefillContext()`) or if a newer fill of the
    // same form replaced it.
    RefillContext* refill_context = GetRefillContext(pending_fill_data.fill_id);
    if (!refill_context) {
      return;
    }
    // Copy the deferred refill trigger (if any) before replacing the
    // `DeferredRefillTrigger` in `refill_state` with the timer.
    std::optional<RefillContext::DeferredRefillTrigger> trigger;
    if (const RefillContext::DeferredRefillTrigger* deferred_trigger =
            std::get_if<RefillContext::DeferredRefillTrigger>(
                &refill_context->refill_state)) {
      trigger = *deferred_trigger;
    }
    refill_context->refill_state.emplace<base::OneShotTimer>();
    if (trigger) {
      // `ScheduleRefill()` may destroy `refill_context` if
      // `StartRefillTimer()` refills synchronously (as in `TestFormFiller`).
      ScheduleRefill(refill_context->filled_form.global_id(), *refill_context,
                     trigger->trigger_source, trigger->refill_trigger_reason);
    }
  };

  FormStructure* form =
      manager_->FindCachedFormById(pending_fill_data.form_id, /*pass_key=*/{});
  if (!form) {
    return;
  }

  // The trigger field may have been removed from `form` while other fields were
  // filled. In that case, the bookkeeping below still runs, and only the
  // trigger field's fill log event and `OnDidFillOrPreviewForm()` are skipped.
  AutofillField* trigger_field =
      form->GetFieldById(pending_fill_data.trigger_field_id);

  // Drop the IDs of fields that were removed from `form` since filling
  // started.
  base::EraseIf(safe_filled_field_ids, [&](FieldGlobalId field_id) {
    return !form->GetFieldById(field_id);
  });
  // Also drop the IDs of fields that were modified in the meantime, e.g.,
  // because the user edited them or another filling operation filled them. All
  // bookkeeping below (fill log events, undo history, cache update, observers
  // and metrics) treats them as not filled by this operation, so that the
  // bookkeeping neither overwrites their newer state nor supersedes a newer
  // undo entry.
  base::flat_set<FieldGlobalId> field_ids_modified_before_bookkeeping;
  for (FieldGlobalId field_id : safe_filled_field_ids) {
    // `safe_filled_field_ids` is a subset of the snapshotted fields.
    if (pending_fill_data.field_snapshots.at(field_id)
            .field_modifiers_generation !=
        CHECK_DEREF(form->GetFieldById(field_id))
            .field_modifiers_generation()) {
      field_ids_modified_before_bookkeeping.insert(
          field_ids_modified_before_bookkeeping.end(), field_id);
    }
  }
  base::EraseIf(safe_filled_field_ids, [&](FieldGlobalId field_id) {
    return field_ids_modified_before_bookkeeping.contains(field_id);
  });
  const FillingPayload filling_payload =
      AsFillingPayload(pending_fill_data.filling_payload);
  const bool is_refill = pending_fill_data.is_refill();

  AppendFillLogEvents(
      *form, trigger_field, safe_filled_field_ids,
      field_ids_modified_before_bookkeeping, pending_fill_data.field_snapshots,
      pending_fill_data.skip_reasons, filling_payload, is_refill);

  // Save filling history to support undoing it later if needed.
  if (ShouldRecordFillingHistory(pending_fill_data.filling_product)) {
    form_autofill_history_.AddFormFillingEntry(
        base::MakeFlatMap<FieldGlobalId,
                          FormAutofillHistory::FieldFillingEntry>(
            safe_filled_field_ids, {},
            [&](FieldGlobalId field_id) {
              return std::pair(
                  field_id,
                  std::move(pending_fill_data.field_snapshots.at(field_id)
                                .filling_entry));
            }),
        pending_fill_data.emptied_field_ids, pending_fill_data.filling_product,
        is_refill);
  }

  // Update the cache with the information changed during the fill operation.
  UpdateCacheOnFill(*form, safe_filled_field_ids,
                    pending_fill_data.emptied_field_ids,
                    pending_fill_data.filled_field_types,
                    pending_fill_data.filling_product, filling_payload);

  // `OnDidFillOrPreviewForm()` (observers, key metrics, use counts) requires
  // the trigger field.
  if (trigger_field) {
    // This holds the cached versions of the fields in `safe_filled_field_ids`.
    // The `CHECK_DEREF` cannot fail because the IDs of removed fields were
    // dropped from `safe_filled_field_ids` above.
    std::vector<const AutofillField*> safe_filled_fields =
        base::ToVector(safe_filled_field_ids,
                       [&](FieldGlobalId field_id) -> const AutofillField* {
                         return &CHECK_DEREF(form->GetFieldById(field_id));
                       });
    manager_->OnDidFillOrPreviewForm(
        mojom::ActionPersistence::kFill, *form, *trigger_field,
        safe_filled_fields, pending_fill_data.skip_reasons, filling_payload,
        pending_fill_data.trigger_source,
        pending_fill_data.refill_trigger_reason);
  }
}

void FormFiller::SuppressAutomaticRefills(const FillId& fill_id) {
  RefillContext* refill_context = GetRefillContext(fill_id);
  if (!refill_context) {
    return;
  }
  if (base::OneShotTimer* timer =
          std::get_if<base::OneShotTimer>(&refill_context->refill_state)) {
    timer->Stop();
  } else if (std::holds_alternative<RefillContext::DeferredRefillTrigger>(
                 refill_context->refill_state)) {
    // Like the timer, drop a refill trigger that waits for the initial fill to
    // complete.
    refill_context->refill_state
        .emplace<RefillContext::InitialFillInProgress>();
  }
  refill_context->allows_automatic_refill = false;
}

void FormFiller::MaybeScheduleProgrammaticRefill(const FillId& fill_id) {
  RefillContext* refill_context = GetRefillContext(fill_id);
  if (!refill_context) {
    return;
  }

  if (base::TimeDelta delta =
          base::TimeTicks::Now() - refill_context->original_fill_time;
      delta > limit_before_programmatic_refill_) {
    return;
  }

  // Another `RequestRefill()` message may have arrived before, perhaps from
  // another frame. `ScheduleRefill()` then replaces the earlier pending refill.
  // `TriggerRefill()` takes the form from the cache, which is not entirely
  // correct until the AutofillField::is_autofilled() semantics is fixed:
  // crbug.com/393114125.
  // TODO(crbug.com/466333215): Make sure crbug.com/393114125 is fixed
  // before programmatic refills move beyond prototyping.
  ScheduleRefill(refill_context->filled_form.global_id(), *refill_context,
                 AutofillTriggerSource::kProgrammaticRefill,
                 RefillTriggerReason::kProgrammaticRefill);
}

void FormFiller::MaybeScheduleAutomaticRefill(
    const FormStructure& form,
    RefillTriggerReason refill_trigger_reason,
    AutofillTriggerSource trigger_source,
    base::optional_ref<const AutofillField> field,
    base::optional_ref<const std::u16string> old_value) {
  CHECK_NE(refill_trigger_reason, RefillTriggerReason::kProgrammaticRefill);

  // Should not refill if a form with the same FormGlobalId has not been filled
  // before or if it has been refilled before.
  RefillContext* refill_context = GetRefillContext(form.global_id());
  if (!refill_context || !refill_context->allows_automatic_refill) {
    return;
  }

  // Should not refill a form that has been filled a long time ago as the UX
  // would appear strange.
  // TODO(crbug.com/41490871): Use `FormStructure::last_filling_timestamp_`
  // instead of `RefillContext::original_fill_time`.
  if (base::TimeDelta delta =
          base::TimeTicks::Now() - refill_context->original_fill_time;
      delta > limit_before_automatic_refill_) {
    return;
  }

  switch (refill_trigger_reason) {
    case RefillTriggerReason::kFormChanged:
      // Only refill if the form actually changed since it was filled.
      // Since we won't schedule another refill, we should be cautious not to
      // prematurely schedule refills.
      // TODO(crbug.com/459458715): Compare overall types directly and get rid
      // of the field attributes comparison.
      if (std::ranges::equal(
              refill_context->filled_form.fields(), form.fields(),
              [](const FormFieldData& f,
                 const std::unique_ptr<AutofillField>& g) {
                return FormFieldData::IdenticalAndEquivalentDomElements(
                    f, *g,
                    DenseSet<FormFieldData::Exclusion>{
                        FormFieldData::Exclusion::kNotRefillRelated});
              })) {
        return;
      }
      break;
    case RefillTriggerReason::kSelectOptionsChanged:
      if (!field || !field->IsSelectElement() ||
          !RefillOptions::Refill(refill_context->types_originally_filled,
                                 refill_trigger_reason)
               .may_refill(field->Type().GetTypes())) {
        // The element in question is not fillable as a result of this signal.
        // Do not trigger a refill as it would most likely be a trivial one.
        return;
      }
      break;
    case RefillTriggerReason::kExpirationDateFormatted:
      CHECK(field && old_value);
      if (std::optional<FillingValueAndType> refill_value =
              GetRefillValueForExpirationDate(*field, *old_value)) {
        refill_context->forced_fill_values[field->global_id()] =
            *std::move(refill_value);
        break;
      }
      return;
    case RefillTriggerReason::kProgrammaticRefill:
      NOTREACHED();
  }
  ScheduleRefill(form.global_id(), CHECK_DEREF(refill_context), trigger_source,
                 refill_trigger_reason);
}

void FormFiller::ScheduleRefill(const FormGlobalId& form_id,
                                RefillContext& refill_context,
                                AutofillTriggerSource trigger_source,
                                RefillTriggerReason refill_trigger_reason) {
  if (std::holds_alternative<base::OneShotTimer>(refill_context.refill_state)) {
    StartRefillTimer(form_id, refill_context, trigger_source,
                     refill_trigger_reason);
    return;
  }
  // A refill must not run before `OnAfterFillForm()` of the initial fill,
  // which may be delayed (e.g., by an asynchronous step between
  // `ApplyFormAction()` and the bookkeeping). Otherwise, the refill would
  // record its undo entry and cache updates before the initial fill's.
  // Therefore, store the trigger (replacing an older one);
  // `OnAfterFillForm()` passes the trigger to `ScheduleRefill()` once the
  // initial fill is complete.
  refill_context.refill_state.emplace<RefillContext::DeferredRefillTrigger>(
      RefillContext::DeferredRefillTrigger{
          .trigger_source = trigger_source,
          .refill_trigger_reason = refill_trigger_reason});
}

void FormFiller::StartRefillTimer(const FormGlobalId& form_id,
                                  RefillContext& refill_context,
                                  AutofillTriggerSource trigger_source,
                                  RefillTriggerReason refill_trigger_reason) {
  // If the timer was already running, the form changed again. Restarting
  // the timer makes the latest trigger win.
  std::get<base::OneShotTimer>(refill_context.refill_state)
      .Start(FROM_HERE, kWaitTimeForDynamicForms,
             base::BindRepeating(&FormFiller::TriggerRefill,
                                 weak_ptr_factory_.GetWeakPtr(), form_id,
                                 trigger_source, refill_trigger_reason));
}

void FormFiller::TriggerRefill(const FormGlobalId& form_id,
                               AutofillTriggerSource trigger_source,
                               RefillTriggerReason refill_trigger_reason) {
  FormStructure* form = manager_->FindCachedFormById(form_id, /*pass_key=*/{});
  if (!form) {
    return;
  }
  RefillContext* refill_context = GetRefillContext(form->global_id());
  if (!refill_context) {
    // The refill attempt can happen from different paths, some of which happen
    // after waiting for a while. Therefore, although this condition has been
    // checked prior to calling TriggerRefill, it may not hold, when we get
    // here.
    return;
  }
  // `TriggerRefill()` only runs through `StartRefillTimer()`, which requires
  // the timer state.
  CHECK(
      std::holds_alternative<base::OneShotTimer>(refill_context->refill_state));

  // Try to find the field from which the original fill originated.
  // The precedence for the look up is the following:
  //  - focusable `filled_field_id`
  //  - focusable `filled_field_signature`
  //  - non-focusable `filled_field_id`
  //  - non-focusable `filled_field_signature`
  // and prefer newer renderer ids.
  auto comparison_attributes =
      [&](const std::unique_ptr<AutofillField>& field) {
        return std::make_tuple(
            field->origin() == refill_context->filled_origin,
            field->is_focusable(),
            field->global_id() == refill_context->filled_field_id,
            field->GetFieldSignature() ==
                refill_context->filled_field_signature,
            field->renderer_id());
      };
  auto it = std::ranges::max_element(*form, {}, comparison_attributes);
  AutofillField* trigger_field = it != form->end() ? it->get() : nullptr;
  bool found_matching_element =
      trigger_field &&
      trigger_field->origin() == refill_context->filled_origin &&
      (trigger_field->global_id() == refill_context->filled_field_id ||
       trigger_field->GetFieldSignature() ==
           refill_context->filled_field_signature);
  if (!found_matching_element) {
    return;
  }

  autofill_metrics::LogRefillTriggerReason(refill_trigger_reason);

  auto refill_form = [&](const auto& profile_or_credit_card,
                         FillingProduct filling_product) {
    FillOrPreviewForm(
        mojom::ActionPersistence::kFill, filling_product,
        &profile_or_credit_card, *form, *trigger_field, trigger_source,
        refill_context->blocked_fields, refill_context->fill_id,
        refill_context->forced_fill_values,
        RefillOptions::Refill(refill_context->types_originally_filled,
                              refill_trigger_reason));
  };
  std::visit(absl::Overload{[&](const AutofillProfile& profile) {
                              refill_form(profile, FillingProduct::kAddress);
                            },
                            [&](const CreditCard& credit_card) {
                              refill_form(credit_card,
                                          FillingProduct::kCreditCard);
                            }},
             refill_context->profile_or_credit_card);

  // TODO(crbug.com/459458715): Consider only clearing the `RefillContext` after
  // making sure that the refill will fill at least one field.
  SetRefillContext(form->global_id(), nullptr);
}

void FormFiller::SetRefillContext(FormGlobalId form_id,
                                  std::unique_ptr<RefillContext> context) {
  if (context) {
    refill_context_.insert_or_assign(form_id, std::move(context));
  } else {
    refill_context_.erase(form_id);
  }
}

FormFiller::RefillContext* FormFiller::GetRefillContext(FormGlobalId form_id) {
  auto it = refill_context_.find(form_id);
  return it != refill_context_.end() ? it->second.get() : nullptr;
}

FormFiller::RefillContext* FormFiller::GetRefillContext(const FillId& fill_id) {
  auto it = std::ranges::find_if(refill_context_, [&](const auto& p) {
    return p.second && p.second->fill_id == fill_id;
  });
  return it != refill_context_.end() ? it->second.get() : nullptr;
}

bool FormFiller::MaybeInitializeRefillContext(
    mojom::ActionPersistence action_persistence,
    const FormStructure& form,
    const AutofillField& autofill_trigger_field,
    FillingProduct filling_product,
    const AugmentedFillingPayload& augmented_filling_payload,
    const base::flat_set<FieldGlobalId>& blocked_fields,
    FillId fill_id,
    const std::vector<FormFieldData>& result_fields,
    FieldTypeSet types_originally_filled,
    RefillOptions refill_options) {
  if (action_persistence != mojom::ActionPersistence::kFill ||
      !SupportsRefills(filling_product) || refill_options.is_refill()) {
    return false;
  }

  FormData refill_form = form.ToFormData();
  refill_form.set_fields(std::move(result_fields));

  SetRefillContext(
      form.global_id(),
      std::make_unique<RefillContext>(
          fill_id, std::move(refill_form), autofill_trigger_field,
          augmented_filling_payload, types_originally_filled, blocked_fields));

  return true;
}

std::optional<FormFiller::ValueAndTypeAndOverride>
FormFiller::GetFieldFillingData(
    const AutofillField& field,
    const AugmentedFillingPayload& filling_payload,
    const std::map<FieldGlobalId, FillingValueAndType>& forced_fill_values,
    mojom::ActionPersistence action_persistence,
    bool allow_suggestion_swapping,
    std::string* failure_to_fill) {
  if (auto it = forced_fill_values.find(field.global_id());
      it != forced_fill_values.end()) {
    return ValueAndTypeAndOverride{it->second, /*value_is_an_override=*/true};
  }
  FillingValueAndType filling_value_and_type = std::visit(
      absl::Overload{
          [&](const AutofillProfile* profile) {
            return GetFillingValueAndTypeForProfile(
                CHECK_DEREF(profile), manager_->client().GetAppLocale(),
                field.Type().GetAddressType(), field,
                manager_->client().GetAddressNormalizer(), failure_to_fill);
          },
          [&](const CreditCard* credit_card) {
            return GetFillingValueAndTypeForCreditCard(
                CHECK_DEREF(credit_card), manager_->client().GetAppLocale(),
                action_persistence, field,
                manager_->client().IsCvcSavingSupported(), failure_to_fill);
          },
          [&](const AugmentedFillingPayload::EntityPayload&
                  entity_and_fields_and_types) {
            const EntityInstance& entity =
                CHECK_DEREF(entity_and_fields_and_types.first);
            const std::vector<AutofillFieldWithAttributeType>& fields =
                entity_and_fields_and_types.second;
            return GetFillingValueAndTypeForEntity(
                entity, fields, field, action_persistence,
                manager_->client().GetAppLocale(),
                manager_->client().GetAddressNormalizer());
          },
          [&](const VerifiedProfile* profile) {
            const FieldType field_type =
                field.Type().GetIdentityCredentialType();
            auto it = profile->find(field_type);
            std::u16string value = it == profile->end() ? u"" : it->second;
            return FillingValueAndType(value, field_type);
          },
          [&](const OtpFillData* otp_fill_data) {
            const std::u16string* value =
                base::FindOrNull(*otp_fill_data, field.global_id());
            if (!value) {
              return FillingValueAndType(u"",
                                         field.Type().GetPasswordManagerType());
            }
            switch (action_persistence) {
              case mojom::ActionPersistence::kFill:
                return FillingValueAndType(
                    *value, field.Type().GetPasswordManagerType());
              case mojom::ActionPersistence::kPreview:
                // Mask OTP characters during preview so raw tokens are not
                // sent to the renderer before user acceptance. Preserve
                // character length so split multi-field OTP inputs show one
                // dot per box (unlike fixed-length `GetObfuscatedValue()`),
                // and return empty for select elements so they are skipped
                // rather than matched as masked text against `<option>` values.
                return FillingValueAndType(
                    field.IsSelectElement()
                        ? std::u16string()
                        : std::u16string(value->size(),
                                         kMidlineEllipsisPlainDot),
                    field.Type().GetPasswordManagerType());
            }
            NOTREACHED();
          }},
      filling_payload.variant);

  if (filling_value_and_type.value.empty() && !allow_suggestion_swapping) {
    if (failure_to_fill) {
      *failure_to_fill += "No value to fill available. ";
    }
    return std::nullopt;
  }
  return ValueAndTypeAndOverride{filling_value_and_type,
                                 /*value_is_an_override=*/false};
}

void FormFiller::FillField(const ValueAndTypeAndOverride& filling_content,
                           FormFieldData& field_data,
                           mojom::ActionPersistence action_persistence,
                           AutofillTriggerSource trigger_source,
                           bool allow_suggestion_swapping) {
  field_data.set_value(filling_content.value);
  field_data.set_force_override(filling_content.value_is_an_override ||
                                allow_suggestion_swapping);
  if (field_data.IsSelectElement() && filling_content.select_text) {
    field_data.set_selected_option_text(*filling_content.select_text);
  }

  // Sometimes the field can be cleared by Autofill instead of being filled
  // (e.g. payments swapping) and in those cases
  // `is_autofilled_according_to_renderer` is set to false.
  //
  // Moreover, Glic-triggered filling operations must be done without setting
  // a blue background.
  bool should_mark_as_autofilled =
      !filling_content.value.empty() &&
      (trigger_source != AutofillTriggerSource::kGlic ||
       action_persistence == mojom::ActionPersistence::kPreview);

  // This is an abuse of naming. `is_autofilled_according_to_renderer` is being
  // set here so that the form is sent to the renderer and the renderer is able
  // to fill them and update the background accordingly.
  field_data.set_is_autofilled_according_to_renderer(should_mark_as_autofilled);
}

void FormFiller::UpdateCacheOnFill(
    FormStructure& form,
    const base::flat_set<FieldGlobalId>& safe_filled_field_ids,
    const base::flat_set<FieldGlobalId>& emptied_field_ids,
    const absl::flat_hash_map<FieldGlobalId, FieldType>& filled_field_types,
    FillingProduct filling_product,
    const FillingPayload& filling_payload) const {
  for (const std::unique_ptr<AutofillField>& field : form) {
    if (!safe_filled_field_ids.contains(field->global_id())) {
      continue;
    }
    const FieldType& autofilled_type =
        CHECK_DEREF(base::FindOrNull(filled_field_types, field->global_id()));
    // FormFiller::FillField() does not always set
    // `field.is_autofilled_according_to_renderer()` to true, so we inspect
    // whether the field was sent with an empty value instead.
    const bool is_newly_autofilled =
        !emptied_field_ids.contains(field->global_id());

    if (is_newly_autofilled) {
      field->AddFieldModifier(FieldModifier::kAutofill);
    } else {
      field->RemoveFieldModifier(FieldModifier::kAutofill, /*pass_key=*/{});
    }
    field->set_filling_product(filling_product);
    field->set_autofilled_type(autofilled_type);
    if (filling_product == FillingProduct::kAddress) {
      field->set_autofill_source_profile_guid(
          std::get<const AutofillProfile*>(filling_payload)->guid());
    }
    if (filling_product == FillingProduct::kCreditCard &&
        std::get<const CreditCard*>(filling_payload)->is_bnpl_card()) {
      field->set_was_filled_with_bnpl(true);
    }
    field->set_filled_entity_record_type(
        filling_product == FillingProduct::kAutofillAi
            ? std::optional(std::get<const EntityInstance*>(filling_payload)
                                ->record_type())
            : std::nullopt);
  }
}

void FormFiller::AppendFillLogEvents(
    FormStructure& form,
    AutofillField* trigger_field,
    const base::flat_set<FieldGlobalId>& safe_field_ids,
    const base::flat_set<FieldGlobalId>& field_ids_modified_before_bookkeeping,
    const FieldSnapshots& field_snapshots,
    const base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>&
        skip_reasons,
    const FillingPayload& filling_payload,
    bool is_refill) {
  std::string country_code;
  if (const AutofillProfile* const* address =
          std::get_if<const AutofillProfile*>(&filling_payload)) {
    country_code =
        base::UTF16ToUTF8((*address)->GetRawInfo(ADDRESS_HOME_COUNTRY));
  }
  const FillEventId fill_event_id = GetNextFillEventId();
  if (trigger_field) {
    trigger_field->AppendLogEventIfNotRepeated(TriggerFillFieldLogEvent{
        .fill_event_id = fill_event_id,
        .data_type = GetFillDataTypeFromFillingPayload(filling_payload),
        .associated_country_code = country_code,
        .timestamp = base::Time::Now()});
  }

  for (const std::unique_ptr<AutofillField>& field : form.fields()) {
    const FieldGlobalId field_id = field->global_id();
    const FieldSnapshot* field_snapshot =
        base::FindOrNull(field_snapshots, field_id);
    if (!field_snapshot) {
      // `field` was added to `form` after the snapshot was taken, so `field`
      // was not part of this filling operation.
      continue;
    }
    if (field_ids_modified_before_bookkeeping.contains(field_id)) {
      // `field` was modified before the bookkeeping ran (see
      // `OnAfterFillForm()`), so this filling operation logs no event for
      // `field`.
      continue;
    }
    // `skip_reasons` was built from the same fields as `field_snapshots`.
    const DenseSet<FieldFillingSkipReason>& field_skip_reasons =
        CHECK_DEREF(base::FindOrNull(skip_reasons, field_id));
    const bool has_value_before = !field_snapshot->filling_entry.value.empty();
    const FieldFillingSkipReason skip_reason =
        field_skip_reasons.empty() ? FieldFillingSkipReason::kNotSkipped
                                   : *field_skip_reasons.begin();
    if (skip_reason == FieldFillingSkipReason::kNotSkipped) {
      field->AppendLogEventIfNotRepeated(FillFieldLogEvent{
          .fill_event_id = fill_event_id,
          .had_value_before_filling = ToOptionalBoolean(has_value_before),
          .autofill_skipped_status = skip_reason,
          .was_autofilled_before_security_policy = OptionalBoolean::kTrue,
          .had_value_after_filling =
              ToOptionalBoolean(safe_field_ids.contains(field_id)),
          .filling_prevented_by_iframe_security_policy =
              OptionalBoolean::kFalse,
          .was_refill = ToOptionalBoolean(is_refill),
      });
    } else {
      const bool skipped_because_of_security_policy =
          field_skip_reasons.size() == 1 &&
          skip_reason == FieldFillingSkipReason::kIframeSecurityPolicy;
      field->AppendLogEventIfNotRepeated(FillFieldLogEvent{
          .fill_event_id = fill_event_id,
          .had_value_before_filling = ToOptionalBoolean(has_value_before),
          .autofill_skipped_status = skip_reason,
          .was_autofilled_before_security_policy =
              skipped_because_of_security_policy ? OptionalBoolean::kTrue
                                                 : OptionalBoolean::kFalse,
          .had_value_after_filling = ToOptionalBoolean(has_value_before),
          .filling_prevented_by_iframe_security_policy =
              skipped_because_of_security_policy ? OptionalBoolean::kTrue
                                                 : OptionalBoolean::kUndefined,
          .was_refill = ToOptionalBoolean(is_refill),
      });
    }
  }
}

void FormFiller::LogFillingInternal(
    mojom::ActionPersistence action_persistence,
    const FormStructure& form,
    RefillOptions refill_options,
    FillingProduct filling_product,
    const base::flat_map<FieldGlobalId,
                         base::expected<FormFiller::ValueAndTypeAndOverride,
                                        std::string>>& filling_content,
    const base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>&
        skip_reasons) {
  LogBuffer buffer(IsLoggingActive(log_manager()));
  LOG_AF(buffer) << "action_persistence: "
                 << ActionPersistenceToString(action_persistence) << Br{};
  LOG_AF(buffer) << "filling product: "
                 << FillingProductToString(filling_product) << Br{};
  LOG_AF(buffer) << "is refill: " << refill_options.is_refill() << Br{};
  LOG_AF(buffer) << form << Br{};
  LOG_AF(buffer) << Tag{"table"};

  for (size_t i = 0; i < form.fields().size(); ++i) {
    const AutofillField& field = CHECK_DEREF(form.field(i));
    const base::expected<ValueAndTypeAndOverride, std::string>&
        expected_content = filling_content.at(field.global_id());
    if (!skip_reasons.at(field.global_id()).empty()) {
      const FieldFillingSkipReason skip_reason =
          *skip_reasons.at(field.global_id()).begin();
      LOG_AF(buffer) << Tr{} << base::StringPrintf("Field %zu", i)
                     << GetSkipFieldFillLogMessage(skip_reason) << " "
                     << expected_content.error_or("");
      continue;
    }
    CHECK(expected_content.has_value());

    const bool has_value_before = !field.value().empty();
    const bool has_value_after = !expected_content->value.empty();
    const bool is_autofilled_before =
        field.last_modifier() == FieldModifier::kAutofill;
    const bool is_autofilled_after = has_value_after;
    LOG_AF(buffer)
        << Tr{}
        << base::StringPrintf(
               "Field %zu Fillable - has value: %d->%d; autofilled: %d->%d.", i,
               has_value_before, has_value_after, is_autofilled_before,
               is_autofilled_after);
  }

  LOG_AF(buffer) << CTag{"table"};
  LOG_AF(log_manager()) << LoggingScope::kFilling
                        << LogMessage::kSendFillingData << Br{}
                        << std::move(buffer);
}

}  // namespace autofill
