// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/suggestions/addresses/address_suggestion_generator.h"

#include <stddef.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/extend.h"
#include "base/containers/flat_map.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/i18n/case_conversion.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_trigger_source.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_normalization_util.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_comparator.h"
#include "components/autofill/core/browser/data_model/transliterator.h"
#include "components/autofill/core/browser/data_quality/autofill_data_util.h"
#include "components/autofill/core/browser/field_type_util.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/addresses/field_filling_address_util.h"
#include "components/autofill/core/browser/filling/field_filling_skip_reason.h"
#include "components/autofill/core/browser/filling/form_filler.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/geo/address_i18n.h"
#include "components/autofill/core/browser/geo/phone_number_i18n.h"
#include "components/autofill/core/browser/logging/log_manager.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/strike_databases/addresses/address_on_typing_suggestion_strike_database.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/suggestions/suggestion_generator.h"
#include "components/autofill/core/browser/suggestions/suggestion_type.h"
#include "components/autofill/core/browser/suggestions/suggestion_util.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_debug_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_internals/log_message.h"
#include "components/autofill/core/common/autofill_internals/logging_scope.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/logging/log_macros.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/signin/public/base/consent_level.h"
#include "components/strings/grit/components_strings.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_data.h"
#include "third_party/libaddressinput/src/cpp/include/libaddressinput/address_formatter.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {

namespace {

// Used to hold the relevant data needed to generate address on typing
// suggestion.
struct AddressOnTypingSuggestionData {
  std::u16string suggestion_text;
  FieldType type;
  std::string guid;

  bool operator==(const AddressOnTypingSuggestionData& other) const = default;
};

// This method returns the set of field types that can be used to build Autofill
// on typing suggestions. If `kAutofillOnTypingFieldTypes` is not set (empty
// string), it returns a default set of field types. Otherwise, it uses the
// param providing, returning an empty set if it cannot be parsed.
FieldTypeSet GetAutofillOnTypingPossibleTypes() {
  // Return default list if the param is empty.
  if (features::kAutofillOnTypingFieldTypes.Get().empty()) {
    return {NAME_FULL,
            NAME_LAST,
            NAME_LAST_SECOND,
            COMPANY_NAME,
            ADDRESS_HOME_LINE1,
            ADDRESS_HOME_LINE2,
            ADDRESS_HOME_LINE3,
            ADDRESS_HOME_STREET_ADDRESS,
            ADDRESS_HOME_CITY,
            ADDRESS_HOME_STATE,
            ADDRESS_HOME_COUNTRY,
            ADDRESS_HOME_STREET_NAME,
            EMAIL_ADDRESS,
            EMAIL_OR_LOYALTY_MEMBERSHIP_ID,
            PHONE_HOME_CITY_AND_NUMBER,
            PHONE_HOME_WHOLE_NUMBER,
            ADDRESS_HOME_ZIP};
  }
  std::vector<std::string> parts =
      base::SplitString(features::kAutofillOnTypingFieldTypes.Get(), "-",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  FieldTypeSet types;
  for (const std::string& part : parts) {
    int current_value;
    if (!base::StringToInt(part, &current_value)) {
      return {};
    }
    std::optional<FieldType> type = ToSafeFieldType(current_value);
    if (!type || !IsAddressType(*type)) {
      return {};
    }
    types.insert(*type);
  }
  return types;
}

// Helper struct used to store the profile and the main text to be displayed in
// the suggestion bubble. It holds an autofill profile and the corresponding
// suggestion text generated by `GetProfileSuggestionMainText`.
struct ProfileWithText {
  raw_ptr<const AutofillProfile> profile;
  std::u16string text;
};

bool ShouldUseNationalFormatPhoneNumber(FieldType trigger_field_type) {
  return GroupTypeOfFieldType(trigger_field_type) == FieldTypeGroup::kPhone &&
         trigger_field_type != PHONE_HOME_WHOLE_NUMBER &&
         trigger_field_type != PHONE_HOME_COUNTRY_CODE;
}

std::u16string GetFormattedPhoneNumber(
    const AutofillProfile& profile,
    const base::i18n::LanguageTag& app_locale,
    FieldType trigger_field_type) {
  const std::string phone_home_whole_number =
      base::UTF16ToUTF8(profile.GetInfo(PHONE_HOME_WHOLE_NUMBER, app_locale));
  const std::string address_home_country =
      base::UTF16ToUTF8(profile.GetRawInfo(ADDRESS_HOME_COUNTRY));

  const std::string formatted_phone_number =
      ShouldUseNationalFormatPhoneNumber(trigger_field_type)
          ? i18n::FormatPhoneNationallyForDisplay(phone_home_whole_number,
                                                  address_home_country,
                                                  trigger_field_type)
          : i18n::FormatPhoneForDisplay(phone_home_whole_number,
                                        address_home_country);
  return base::UTF8ToUTF16(formatted_phone_number);
}

std::u16string GetFullSuggestionText(const Suggestion& suggestion) {
  std::vector<Suggestion::Text> all_text_parts;
  all_text_parts.push_back(suggestion.main_text);
  base::Extend(all_text_parts, suggestion.minor_texts);

  for (const std::vector<Suggestion::Text>& label : suggestion.labels) {
    base::Extend(all_text_parts, label);
  }

  return base::CollapseWhitespace(
      base::JoinString(base::ToVector(all_text_parts, &Suggestion::Text::value),
                       u" "),
      /*trim_sequences_with_line_breaks=*/true);
}

bool ShouldTransliterateMainTextToKatakana(
    const AutofillProfile& profile,
    const FormFieldData& trigger_field,
    const FieldType& trigger_field_type) {
  return IsAlternativeNameType(trigger_field_type) &&
         data_util::HasKatakanaCharacter(trigger_field.label());
}

// In addition to just getting the values out of the profile, this function
// handles type-specific formatting.
std::u16string GetProfileSuggestionMainText(
    const AutofillProfile& profile,
    const base::i18n::LanguageTag& app_locale,
    const FormFieldData& trigger_field,
    const FieldType trigger_field_type) {
  if (trigger_field_type == ADDRESS_HOME_STREET_ADDRESS) {
    std::string street_address_line;
    ::i18n::addressinput::GetStreetAddressLinesAsSingleLine(
        *i18n::CreateAddressDataFromAutofillProfile(profile, app_locale),
        &street_address_line);
    return base::UTF8ToUTF16(street_address_line);
  }
  if (ShouldTransliterateMainTextToKatakana(profile, trigger_field,
                                            trigger_field_type)) {
    return TransliterateAlternativeName(
        profile.GetInfo(trigger_field_type, app_locale),
        /*inverse_transliteration=*/true);
  }
  return profile.GetInfo(trigger_field_type, app_locale);
}

// Returns for each profile in `profiles` a differentiating label string to be
// used as a secondary text in the corresponding suggestion bubble.
// `field_types` the types of the fields that will be filled by the suggestion.
std::vector<std::u16string> GetProfileSuggestionLabels(
    const std::vector<AutofillProfile>& profiles,
    const FieldTypeSet& field_types,
    FieldType trigger_field_type,
    const base::i18n::LanguageTag& app_locale) {
  // Generate disambiguating labels based on the list of matches.
  std::vector<const AutofillProfile*> profile_ptrs = base::ToVector(
      profiles, [](const AutofillProfile& profile) { return &profile; });
  return AutofillProfile::CreateInferredLabels(
      profile_ptrs, field_types, {trigger_field_type},
      /*minimal_fields_shown=*/1, app_locale);
}

// For each profile in `profiles`, returns a vector of `Suggestion::labels` to
// be applied. Takes into account the `trigger_field_type` to add specific
// labels. Optionally adds a differentiating label if the Suggestion::main_text
// +  label is not unique.
std::vector<std::vector<Suggestion::Text>> CreateSuggestionLabels(
    const std::vector<AutofillProfile>& profiles,
    const FieldTypeSet& field_types,
    FieldType trigger_field_type,
    const base::i18n::LanguageTag& app_locale) {
  // Suggestions for filling only one field (field-by-field filling) should not
  // have labels because they are guaranteed to be unique, see
  // `DeduplicatedProfilesForSuggestions()`.
  if (field_types.size() == 1) {
    return std::vector<std::vector<Suggestion::Text>>(profiles.size());
  }
  const std::vector<std::u16string> suggestions_differentiating_labels =
      GetProfileSuggestionLabels(profiles, field_types, trigger_field_type,
                                 app_locale);
  return base::ToVector(
      suggestions_differentiating_labels, [](const std::u16string& label) {
        return std::vector<Suggestion::Text>{Suggestion::Text(label)};
      });
}

// Returns whether the `suggestion_canon` is a valid match given
// `field_contents_canon`. To be used for address suggestions
bool IsValidAddressSuggestionForFieldContents(
    std::u16string suggestion_canon,
    std::u16string field_contents_canon,
    FieldType trigger_field_type) {
  // Phones should do a substring match because they can be trimmed to remove
  // the first parts (e.g. country code or prefix).
  if (GroupTypeOfFieldType(trigger_field_type) == FieldTypeGroup::kPhone &&
      suggestion_canon.find(field_contents_canon) != std::u16string::npos) {
    return true;
  }
  return suggestion_canon.starts_with(field_contents_canon);
}

// Normalizes text for comparison based on the type of the field `text` was
// entered into.
std::u16string NormalizeForComparisonForType(const std::u16string& text,
                                             FieldType type) {
  if (GroupTypeOfFieldType(type) == FieldTypeGroup::kEmail) {
    // For emails, keep special characters so that if the user has two emails
    // `test@foo.xyz` and `test1@foo.xyz` saved, only the first one is suggested
    // upon entering `test@` into the email field.
    return RemoveDiacriticsAndConvertToLowerCase(text);
  }
  return normalization::NormalizeForComparison(text);
}

std::optional<Suggestion> GetSuggestionForTestAddresses(
    base::span<const AutofillProfile> test_addresses,
    const base::i18n::LanguageTag& locale) {
  if (test_addresses.empty()) {
    return std::nullopt;
  }
  Suggestion suggestion(l10n_util::GetStringUTF16(IDS_AUTOFILL_DEVELOPER_TOOLS),
                        SuggestionType::kDevtoolsTestAddresses);
  suggestion.main_text.is_primary = Suggestion::Text::IsPrimary(false);
  suggestion.icon = Suggestion::Icon::kCode;
  suggestion.acceptability =
      Suggestion::Acceptability::kSelectableButUnacceptable;
  suggestion.children.emplace_back(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_TEST_ADDRESS_BY_COUNTRY),
      SuggestionType::kDevtoolsTestAddressByCountry);
  suggestion.children.back().acceptability =
      Suggestion::Acceptability::kUnselectableAndUnacceptable;
  suggestion.children.emplace_back(SuggestionType::kSeparator);
  for (const AutofillProfile& test_address : test_addresses) {
    CHECK(test_address.is_devtools_testing_profile());
    const std::u16string test_address_country =
        test_address.GetInfo(ADDRESS_HOME_COUNTRY, locale);
    suggestion.children.emplace_back(test_address_country,
                                     SuggestionType::kDevtoolsTestAddressEntry);
    suggestion.children.back().payload = Suggestion::AutofillProfilePayload(
        Suggestion::Guid(test_address.guid()));
    suggestion.children.back().acceptance_a11y_announcement =
        l10n_util::GetStringFUTF16(IDS_AUTOFILL_TEST_ADDRESS_SELECTED_A11Y_HINT,
                                   test_address_country);
  }
  return suggestion;
}

// Dedupes the given profiles based on if one is a subset of the other for
// suggestions represented by `field_types`. The function returns at most
// `kMaxDeduplicatedProfilesForSuggestion` profiles. `field_types` stores all
// of the FieldTypes relevant for the current suggestions, including that of
// the field on which the user is currently focused.
std::vector<ProfileWithText> DeduplicatedProfilesForSuggestions(
    const std::vector<ProfileWithText>& matched_profiles,
    const FieldTypeSet& field_types,
    const AutofillProfileComparator& comparator) {
  SCOPED_UMA_HISTOGRAM_TIMER(
      "Autofill.Timing.DeduplicatedProfilesForSuggestions");
  std::vector<ProfileWithText> unique_matched_profiles;
  // Limit number of unique profiles as having too many makes the
  // browser hang due to drawing calculations (and is also not
  // very useful for the user).
  for (size_t a = 0;
       a < matched_profiles.size() &&
       unique_matched_profiles.size() < kMaxDeduplicatedProfilesForSuggestion;
       ++a) {
    bool include = true;
    const AutofillProfile* profile_a = matched_profiles[a].profile;
    for (size_t b = 0; b < matched_profiles.size(); ++b) {
      const AutofillProfile* profile_b = matched_profiles[b].profile;
      if (profile_a == profile_b) {
        continue;
      }
      if (!AutofillProfileComparator::Compare(
              matched_profiles[a].text, matched_profiles[b].text,
              normalization::WhitespaceSpec::kDiscard)) {
        // Skip obviously distinct profiles whose suggestion strings do not
        // match even when ignoring whitespace and punctuation. This avoids
        // checking all profile values via
        // `AutofillProfile::IsSubsetOfForFieldSet()`.
        continue;
      }
      if (!profile_a->IsSubsetOfForFieldSet(comparator, *profile_b,
                                            field_types)) {
        continue;
      }
      if (!profile_b->IsSubsetOfForFieldSet(comparator, *profile_a,
                                            field_types)) {
        // One-way subset. Don't include profile A.
        include = false;
        break;
      }
      // The profiles are identical and only one should be included.
      // Prefer account profiles over local ones. In case the profiles are of
      // the same type, prefer the earlier one (since the profiles are
      // pre-sorted by their relevance).
      const bool prefer_a_over_b =
          profile_a->IsAccountProfile() == profile_b->IsAccountProfile()
              ? a < b
              : profile_a->IsAccountProfile();
      if (!prefer_a_over_b) {
        include = false;
        break;
      }
    }
    if (include) {
      unique_matched_profiles.push_back(matched_profiles[a]);
    }
  }
  return unique_matched_profiles;
}

// Matches based on prefix search, and limits number of profiles.
// Returns the top matching profiles based on prefix search. At most
// `kMaxPrefixMatchedProfilesForSuggestion` are returned.
std::vector<ProfileWithText> GetPrefixMatchedProfiles(
    const std::vector<ProfileWithText>& profiles,
    FieldType trigger_field_type,
    const std::u16string& field_contents_canon) {
  std::vector<ProfileWithText> matched_profiles;
  for (const ProfileWithText& profile : profiles) {
    if (matched_profiles.size() == kMaxPrefixMatchedProfilesForSuggestion) {
      break;
    }
    std::u16string suggestion_canon =
        NormalizeForComparisonForType(profile.text, trigger_field_type);

    if (IsValidAddressSuggestionForFieldContents(
            suggestion_canon, field_contents_canon, trigger_field_type)) {
      matched_profiles.push_back(profile);
    }
  }
  return matched_profiles;
}

// Removes profiles that haven't been used after `kDisusedDataModelTimeDelta`
// from `profiles`. Note that the goal of this filtering strategy is only to
// reduce visual noise for users that have many profiles, and therefore in
// some cases, some disused profiles might be kept in the list, to avoid
// filtering out all profiles, leading to no suggestions being shown. The
// relative ordering of `profiles` is maintained.
void RemoveDisusedSuggestions(std::vector<ProfileWithText>& profiles) {
  if (profiles.empty()) {
    return;
  }
  const base::Time min_last_used =
      AutofillClock::Now() - kDisusedDataModelTimeDelta;
  auto is_profile_disused = [&min_last_used](const ProfileWithText& entry) {
    return std::max(entry.profile->usage_history().use_date(),
                    entry.profile->usage_history().modification_date()) <=
           min_last_used;
  };
  const size_t original_size = profiles.size();
  // Exclude the first address from the list of potentially removed ones so that
  // this strategy never results in a non empty list becoming empty.
  profiles.erase(
      std::remove_if(profiles.begin() + 1, profiles.end(), is_profile_disused),
      profiles.end());
  AutofillMetrics::LogNumberOfAddressesSuppressedForDisuse(original_size -
                                                           profiles.size());
}

// Returns non address suggestions which are displayed below address
// suggestions in the Autofill popup. If `should_add_undo` is `true`, add a
// suggestion for undoing the last Autofill operation.
std::vector<Suggestion> GetAddressFooterSuggestions(bool should_add_undo) {
  std::vector<Suggestion> footer_suggestions;
  footer_suggestions.emplace_back(SuggestionType::kSeparator);
  if (should_add_undo) {
    footer_suggestions.push_back(CreateUndoSuggestion());
  }
  footer_suggestions.push_back(CreateManageAddressesSuggestion());
  return footer_suggestions;
}

// Returns a list of profiles that will be displayed as suggestions to the user,
// sorted by their relevance. This involves many steps from fetching the
// profiles to matching with `field_contents`, and deduplicating based on
// `field_types`, which are the relevant types for the current suggestion.
// `options` defines what strategies to follow by the function in order to
// filter the list or returned profiles.
std::vector<AutofillProfile> GetProfilesToSuggest(
    const AddressDataManager& address_data,
    const FormFieldData& trigger_field,
    FieldType trigger_field_type,
    const FieldTypeSet& field_types) {
  // Get the profiles with text to suggest, which are already sorted.
  std::vector<ProfileWithText> profiles_to_suggest = base::ToVector(
      address_data.GetProfilesToSuggest(),
      [&](const AutofillProfile* profile) -> ProfileWithText {
        return {profile, GetProfileSuggestionMainText(
                             *profile, address_data.app_locale(), trigger_field,
                             trigger_field_type)};
      });

  // Erase profiles which has empty value for the trigger field type.
  std::erase_if(profiles_to_suggest, [](const ProfileWithText& profile) {
    return profile.text.empty();
  });

  const std::u16string normalized_field_contents =
      NormalizeForComparisonForType(trigger_field.value(), trigger_field_type);
  // By default, suggestions should be matched with the field content.
  // However, for field by field filling suggestions, prefix matching is
  // disabled because we want to offer the user suggestions to swap the
  // current value of the field with something else, making the prefix
  // matching not useful.
  // Similarly, prefix matching is disabled for <select> fields. Select fields
  // are only used as trigger fields during actor flows, in which the initial
  // value is likely irrelevant.
  // TODO(crbug.com/393114125): Change to use `AutofillField::field_modifiers_`.
  if (!trigger_field.is_autofilled_according_to_renderer() &&
      trigger_field.form_control_type() != FormControlType::kSelectOne) {
    profiles_to_suggest = GetPrefixMatchedProfiles(
        profiles_to_suggest, trigger_field_type, normalized_field_contents);
  }

  // Disused profiles are excluded only if the normalized field value is empty.
  if (normalized_field_contents.empty()) {
    RemoveDisusedSuggestions(profiles_to_suggest);
  }

  // It is important that deduplication is the last filtering strategy to be
  // executed, otherwise some profiles could be deduplicated in favor of
  // another profile that is later removed by another filtering strategy.
  profiles_to_suggest = DeduplicatedProfilesForSuggestions(
      profiles_to_suggest, field_types,
      AutofillProfileComparator(address_data.app_locale()));

  // For field-by-field filling suggestions, we also want to remove suggestions
  // that have the same value as the trigger field. Such suggestions would be
  // useless and thus add visual noise to the suggestion UI.
  //
  // This filtering logic should not result in removing all address suggestions,
  // but rather in reducing the number of suggestions displayed. This is why
  // filtering is only performed when more than one address is stored. It is
  // assumed that addresses filtered by this strategy will all have
  // different values for the trigger field.
  //
  // Even though the comment above the deduplication call warns against adding
  // filtering logic after it, this case is fine since for field-by-field
  // filling suggestions, deduplication is rather trivial and the problem
  // explained above wouldn't apply.
  // TODO(crbug.com/393114125): Change to use `AutofillField::field_modifiers_`.
  if (trigger_field.is_autofilled_according_to_renderer() &&
      profiles_to_suggest.size() > 1) {
    std::erase_if(profiles_to_suggest, [&](const ProfileWithText& profile) {
      return trigger_field.value() == profile.text;
    });
    CHECK(!profiles_to_suggest.empty());
  }

  // Do not show more than `kMaxDisplayedAddressSuggestions` suggestions since
  // it would result in poor UX.
  if (profiles_to_suggest.size() > kMaxDisplayedAddressSuggestions) {
    profiles_to_suggest.resize(kMaxDisplayedAddressSuggestions);
  }
  return base::ToVector(profiles_to_suggest, [](const ProfileWithText& entry) {
    return *entry.profile;
  });
}

// Returns a list of Suggestion objects, each representing an element in
// `profiles`.
// `field_types` holds the type of fields relevant for the current suggestion.
// The profiles passed to this function should already have been matched on
// `trigger_field_contents_canon` and deduplicated.
std::vector<Suggestion> CreateSuggestionsFromProfiles(
    std::vector<AutofillProfile> profiles,
    const std::string& gaia_email,
    const FieldTypeSet& field_types,
    SuggestionType suggestion_type,
    FieldType trigger_field_type,
    const FormFieldData& trigger_field,
    const base::i18n::LanguageTag& app_locale) {
  if (profiles.empty()) {
    return {};
  }

  std::vector<Suggestion::AutofillProfilePayload> payloads =
      base::ToVector(profiles, [](const AutofillProfile& profile) {
        return Suggestion::AutofillProfilePayload(
            Suggestion::Guid(profile.guid()));
      });

  std::vector<Suggestion> suggestions;
  std::vector<std::vector<Suggestion::Text>> labels = CreateSuggestionLabels(
      profiles, field_types, trigger_field_type, app_locale);
  FieldTypeGroup trigger_field_type_group =
      GroupTypeOfFieldType(trigger_field_type);
  for (size_t i = 0; i < profiles.size(); ++i) {
    const AutofillProfile& profile = profiles[i];
    // Compute the main text to be displayed in the suggestion bubble.
    std::u16string main_text = GetProfileSuggestionMainText(
        profile, app_locale, trigger_field, trigger_field_type);
    if (trigger_field_type_group == FieldTypeGroup::kPhone) {
      main_text =
          GetFormattedPhoneNumber(profile, app_locale, trigger_field_type);
    }
    Suggestion& suggestion =
        suggestions.emplace_back(main_text, suggestion_type);
    if (!labels[i].empty()) {
      suggestion.labels.emplace_back(std::move(labels[i]));
    }
    suggestion.payload = std::move(payloads[i]);
    suggestion.acceptance_a11y_announcement =
        l10n_util::GetStringUTF16(IDS_AUTOFILL_A11Y_ANNOUNCE_FILLED_FORM);
    suggestion.acceptability =
        Suggestion::Acceptability::kSelectableAndAcceptable;
    if (suggestion.type == SuggestionType::kAddressFieldByFieldFilling) {
      suggestion.field_by_field_filling_type_used =
          std::optional(trigger_field_type);
    }
    // We add an icon to the address (profile) suggestion if there is more than
    // one profile related field in the form. For email fields, the email icon
    // is used unconditionally.
    if (GroupTypeOfFieldType(trigger_field_type) == FieldTypeGroup::kEmail) {
      suggestion.icon = Suggestion::Icon::kEmail;
    } else {
      switch (profile.record_type()) {
        case AutofillProfile::RecordType::kAccountHome:
          suggestion.icon = Suggestion::Icon::kHome;
          suggestion.iph_metadata = Suggestion::IPHMetadata(
              &feature_engagement::
                  kIPHAutofillHomeWorkProfileSuggestionFeature);
          suggestion.voice_over =
              l10n_util::GetStringFUTF16(IDS_HOME_SUGGESTION_VOICE_OVER,
                                         GetFullSuggestionText(suggestion));
          break;
        case AutofillProfile::RecordType::kAccountWork:
          suggestion.icon = Suggestion::Icon::kWork;
          suggestion.iph_metadata = Suggestion::IPHMetadata(
              &feature_engagement::
                  kIPHAutofillHomeWorkProfileSuggestionFeature);
          suggestion.voice_over =
              l10n_util::GetStringFUTF16(IDS_WORK_SUGGESTION_VOICE_OVER,
                                         GetFullSuggestionText(suggestion));
          break;
        case AutofillProfile::RecordType::kLocalOrSyncable:
        case AutofillProfile::RecordType::kAccount:
        case AutofillProfile::RecordType::kAccountNameEmail:
          suggestion.icon = Suggestion::Icon::kAccount;
      }
    }
    // This is intentionally not using `profile.IsAccountProfile()` because the
    // IPH should only be shown for non-H/W profiles.
    if (profile.record_type() == AutofillProfile::RecordType::kAccount &&
        profile.initial_creator_id() !=
            AutofillProfile::kInitialCreatorChrome) {
      suggestion.iph_metadata = Suggestion::IPHMetadata(
          &feature_engagement::
              kIPHAutofillExternalAccountProfileSuggestionFeature);
    }

    if (profile.record_type() ==
        AutofillProfile::RecordType::kAccountNameEmail) {
      suggestion.iph_metadata = Suggestion::IPHMetadata(
          &feature_engagement::kIPHAutofillAccountNameEmailSuggestionFeature);
    }
  }
  return suggestions;
}

SuggestionType GetSuggestionType(FormFieldData trigger_field) {
  // If the user triggers suggestions on an autofilled field, field-by-field
  // filling suggestions should be shown so that the user could easily correct
  // values to something present in different stored addresses.
  // TODO(crbug.com/393114125): Change to use `AutofillField::field_modifiers_`.
  return trigger_field.is_autofilled_according_to_renderer()
             ? SuggestionType::kAddressFieldByFieldFilling
             : SuggestionType::kAddressEntry;
}

// Returns a vector of `AddressOnTypingSuggestionData` that will be suggested
// on a prefix matched `trigger_field`. Can be empty if there is no data
// available for filling or the filling conditions were not met.
std::vector<AddressOnTypingSuggestionData>
MaybeFetchAddressOnTypingSuggestionData(
    AutofillClient& client,
    const FormFieldData& trigger_field,
    const AutofillField* trigger_autofill_field) {
  if constexpr (BUILDFLAG(IS_IOS)) {
    return {};
  }
  if constexpr (!BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)) {
    if (!trigger_field.should_autocomplete()) {
      return {};
    }
  }
  if (!base::FeatureList::IsEnabled(
          features::kAutofillAddressSuggestionsOnTyping)) {
    return {};
  }
  // Never offer plaintext address suggestions on `<input type="password">`
  // fields.
  if (trigger_field.IsPasswordInputElement()) {
    return {};
  }
  if (trigger_autofill_field &&
      SuppressSuggestionsForAutocompleteUnrecognizedField(
          *trigger_autofill_field, GetAcUnrecognizedBehavior(client))) {
    return {};
  }

  const bool is_classified =
      trigger_autofill_field &&
      trigger_autofill_field->Type().GetAddressType() != UNKNOWN_TYPE;
  if (is_classified &&
      features::kAutofillOnTypingAllowOnlyOnUnclassifiedFields.Get()) {
    return {};
  }

  // Get the profiles to suggest, which are already sorted by relevance.
  const AddressDataManager& address_data_manager =
      client.GetPersonalDataManager().address_data_manager();
  std::vector<const AutofillProfile*> profiles =
      address_data_manager.GetProfilesToSuggest();
  if (profiles.empty()) {
    return {};
  }

  // The minimum number of characters a user needs to type to maybe see a
  // suggestion.
  size_t min_number_of_characters_to_match =
      features::kAutofillOnTypingMinNumberCharactersToMatch.Get();
  // Sanity check, this value should be at least 3.
  if (min_number_of_characters_to_match < 3) {
    return {};
  }

  // This defines the maximum number of characters typed until suggestions are
  // no longer displayed.
  size_t max_number_of_characters_to_match =
      features::kAutofillOnTypingMaxNumberCharactersToMatch.Get();

  // Defines the required number of characters that need to be missing between
  // the typed data and the profile data. This makes sure the value
  // offered by the feature is higher, by for example not displaying a
  // suggestion to fill "Tomas" when the user typed "Tom", since at this point
  // users are more likely to simply finish typing.
  size_t min_missing_characters_number =
      features::kAutofillOnTypingMinMissingCharactersNumber.Get();

  // Field types we are interested in showing suggestions for.
  const FieldTypeSet field_types = GetAutofillOnTypingPossibleTypes();
  auto get_normalized_field_contents =
      [&](FieldType type) -> std::optional<std::u16string> {
    std::u16string normalized_field_contents =
        NormalizeForComparisonForType(trigger_field.value(), type);
    if (normalized_field_contents.size() < min_number_of_characters_to_match ||
        normalized_field_contents.size() > max_number_of_characters_to_match) {
      // Sometimes normalizing the string makes it shorter because of trimming
      // spaces.
      return std::nullopt;
    }
    return normalized_field_contents;
  };

  std::set<std::u16string> suggestions_text;
  std::vector<AddressOnTypingSuggestionData> suggestion_data;
  const AddressOnTypingSuggestionStrikeDatabase* strike_database =
      address_data_manager.GetAddressOnTypingSuggestionStrikeDatabase();
  // TODO(crbug.com/585485879): Simplify once
  // `kAutofillOnTypingIgnoresAutocompleteOff` is launched — remove
  // `has_matching_profile_data` and the post-loop flag check.
  bool has_matching_profile_data = false;
  auto maybe_add_suggestion =
      [&](const AutofillProfile& profile, FieldType type,
          const std::u16string& normalized_field_contents,
          std::u16string suggestion_text, const std::u16string& profile_data) {
        if (!IsValidAddressSuggestionForFieldContents(
                profile_data, normalized_field_contents, type)) {
          return;
        }
        if (profile_data.size() - normalized_field_contents.size() <
            min_missing_characters_number) {
          return;
        }
        has_matching_profile_data = true;
        if (strike_database &&
            strike_database->ShouldBlockFeature(base::NumberToString(type))) {
          return;
        }
        // Do not allow duplicated suggestions, for example if
        // `ADDRESS_HOME_LINE1` and `ADDRESS_HOME_STREET_ADDRESS` hold the same
        // data.
        if (suggestions_text.insert(suggestion_text).second) {
          suggestion_data.push_back(
              {std::move(suggestion_text), type, profile.guid()});
        }
      };

  if (base::FeatureList::IsEnabled(
          features::kAutofillAddressSuggestionsOnTypingLimitPerFieldType)) {
    // For each `FieldType`, inspect up to `kMaxValuesToUsePerFieldType`
    // distinct non-empty normalized values across `profiles` (which are sorted
    // by relevance).
    static constexpr size_t kMaxValuesToUsePerFieldType = 3;
    for (FieldType type : field_types) {
      const std::optional<std::u16string> normalized_field_contents =
          get_normalized_field_contents(type);
      if (!normalized_field_contents) {
        continue;
      }

      std::set<std::u16string> seen_profile_data;
      for (const AutofillProfile* profile : profiles) {
        if (seen_profile_data.size() == kMaxValuesToUsePerFieldType) {
          break;
        }
        std::u16string suggestion_text =
            profile->GetInfo(type, address_data_manager.app_locale());
        const std::u16string profile_data =
            NormalizeForComparisonForType(suggestion_text, type);
        if (profile_data.empty() ||
            !seen_profile_data.insert(profile_data).second) {
          continue;
        }

        maybe_add_suggestion(*profile, type, *normalized_field_contents,
                             std::move(suggestion_text), profile_data);
      }
    }
  } else {
    // The number of profiles that data will be derived from when generating
    // suggestions.
    static constexpr size_t kMaxNumberProfilesToUse = 2;
    size_t profiles_used_count = 0;
    for (const AutofillProfile* profile : profiles) {
      if (profiles_used_count == kMaxNumberProfilesToUse) {
        break;
      }
      profiles_used_count++;

      for (FieldType type : field_types) {
        const std::optional<std::u16string> normalized_field_contents =
            get_normalized_field_contents(type);
        if (!normalized_field_contents) {
          continue;
        }

        std::u16string suggestion_text =
            profile->GetInfo(type, address_data_manager.app_locale());
        const std::u16string profile_data =
            NormalizeForComparisonForType(suggestion_text, type);
        if (profile_data.empty()) {
          continue;
        }

        maybe_add_suggestion(*profile, type, *normalized_field_contents,
                             std::move(suggestion_text), profile_data);
      }
    }
  }

  if (!has_matching_profile_data) {
    return {};
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // Evaluate `kAutofillOnTypingIgnoresAutocompleteOff` unconditionally (for
  // both `trigger_field.should_autocomplete()` == true and false) once the
  // input matches stored profile data, and independently of
  // `AddressOnTypingSuggestionStrikeDatabase` suppression. Deferring until
  // after prefix matching avoids diluting the study on non-matching inputs
  // (e.g., focus or `< 3` characters), while checking independently of strikes
  // prevents Enabled clients (which accrue more persisted strikes across
  // restarts) from dropping out of the study (SRM).
  const bool ignore_autocomplete_off = base::FeatureList::IsEnabled(
      features::kAutofillOnTypingIgnoresAutocompleteOff);
  if (!trigger_field.should_autocomplete() && !ignore_autocomplete_off) {
    return {};
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

  return suggestion_data;
}

std::vector<Suggestion> GenerateAddressOnTypingSuggestions(
    base::span<const AddressOnTypingSuggestionData> addresses_to_suggest) {
  std::vector<Suggestion> suggestions;
  for (const AddressOnTypingSuggestionData& data : addresses_to_suggest) {
    suggestions.emplace_back(data.suggestion_text,
                             SuggestionType::kAddressEntryOnTyping);
    suggestions.back().field_by_field_filling_type_used = data.type;
    suggestions.back().payload =
        Suggestion::AutofillProfilePayload(Suggestion::Guid(data.guid));
  }
  // TODO(crbug.com/381994105): Consider adding undo.
  base::Extend(suggestions,
               GetAddressFooterSuggestions(/*should_add_undo=*/false));
  return suggestions;
}

// Returns a vector of suggestions that will be suggested on a
// `trigger_field` in a `form`.
std::vector<Suggestion> GenerateAddressSuggestions(
    const FormData& form,
    const FormFieldData& trigger_field,
    const FormStructure* form_structure,
    const AutofillField* trigger_autofill_field,
    const AutofillClient& client,
    std::vector<AutofillProfile>& profiles_to_suggest,
    FieldTypeSet field_types) {
  if (!form_structure || !trigger_autofill_field ||
      !client.GetIdentityManager()) {
    return {};
  }

  // Testing profiles were added last.
  auto partition_it = std::ranges::find_if(
      profiles_to_suggest, &AutofillProfile::is_devtools_testing_profile);

  std::vector<Suggestion> suggestions = CreateSuggestionsFromProfiles(
      std::vector(std::make_move_iterator(profiles_to_suggest.begin()),
                  std::make_move_iterator(partition_it)),
      client.GetIdentityManager()
          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .email,
      field_types, GetSuggestionType(trigger_field),
      trigger_autofill_field->Type().GetAddressType(), trigger_field,
      client.GetAppLocale());

  // Add devtools test addresses suggestion if it exists.
  if (std::optional<Suggestion> test_addresses_suggestion =
          GetSuggestionForTestAddresses(
              std::vector(std::make_move_iterator(partition_it),
                          std::make_move_iterator(profiles_to_suggest.end())),
              client.GetAppLocale())) {
    suggestions.push_back(std::move(*test_addresses_suggestion));
  }
  if (suggestions.empty()) {
    return {};
  }
  base::Extend(suggestions, GetAddressFooterSuggestions(ShouldOfferUndoOnField(
                                *trigger_autofill_field)));
  return suggestions;
}

// Returns a vector of `AutofillProfile`s that will be suggested on a
// `trigger_field` in a `form`. Can be empty if there is no data available for
// filling or the filling conditions were not met.
std::vector<AutofillProfile> MaybeFetchRegularAddressSuggestionData(
    const FormData& form,
    const FormFieldData& trigger_field,
    const FormStructure* form_structure,
    const AutofillField* trigger_autofill_field,
    AutofillClient& client,
    FieldTypeSet field_types) {
  if (!form_structure || !trigger_autofill_field) {
    return {};
  }
  if (trigger_autofill_field->Type().GetAddressType() == UNKNOWN_TYPE) {
    return {};
  }
  if (SuppressSuggestionsForAutocompleteUnrecognizedField(
          *trigger_autofill_field, GetAcUnrecognizedBehavior(client))) {
    return {};
  }
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  bool should_suppress =
      client.GetPersonalDataManager()
          .address_data_manager()
          .AreAddressSuggestionsBlocked(
              CalculateFormSignature(form),
              CalculateFieldSignatureForField(trigger_field), form.url());
  base::UmaHistogramBoolean("Autofill.Suggestion.StrikeSuppression.Address",
                            should_suppress);
  if (should_suppress &&
      !base::FeatureList::IsEnabled(
          features::debug::kAutofillDisableSuggestionStrikeDatabase)) {
    if (LogManager* log_manager = client.GetCurrentLogManager()) {
      LOG_AF(log_manager) << LoggingScope::kFilling
                          << LogMessage::kSuggestionSuppressed
                          << " Reason: strike limit reached.";
    }
    // If the user already reached the strike limit on this particular field,
    // address suggestions are suppressed.
    return {};
  }
#endif

  std::vector<AutofillProfile> profiles_to_suggest = GetProfilesToSuggest(
      client.GetPersonalDataManager().address_data_manager(), trigger_field,
      trigger_autofill_field->Type().GetAddressType(), field_types);

  // Add devtools test addresses if it exists. A test addresses will
  // exist if devtools is open and therefore test addresses were set.
  base::Extend(profiles_to_suggest, client.GetTestAddresses());
  return profiles_to_suggest;
}

}  // namespace

std::vector<Suggestion> GetSuggestionsOnTypingForProfile(
    AutofillClient& client,
    const FormData& form,
    const FormFieldData& trigger_field) {
  std::vector<Suggestion> suggestions;
  AddressSuggestionGenerator address_suggestion_generator(
      // AddressOnTyping suggestions do not depend on the trigger source.
      /*trigger_source=*/
      mojom::AutofillSuggestionTriggerSource::kUnspecified);

  auto on_suggestions_generated =
      [&suggestions](
          SuggestionGenerator::ReturnedSuggestions returned_suggestions) {
        suggestions = std::move(returned_suggestions.second);
      };

  // Since regular address suggestions require trigger_autofill_field to exists,
  // it is guaranteed that only AddressOnTyping suggestions can be generated.
  address_suggestion_generator.GenerateSuggestions(
      form, trigger_field, /*form_structure=*/nullptr,
      /*trigger_autofill_field=*/nullptr, client, on_suggestions_generated);
  return suggestions;
}

Suggestion CreateManageAddressesSuggestion() {
  Suggestion suggestion(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_MANAGE_ADDRESSES),
      SuggestionType::kManageAddress);
  suggestion.icon = Suggestion::Icon::kSettings;
  return suggestion;
}

std::vector<AutofillProfile> GetProfilesToSuggestForTest(
    const AddressDataManager& address_data,
    const FormFieldData& trigger_field,
    FieldType trigger_field_type,
    const FieldTypeSet& field_types) {
  return GetProfilesToSuggest(address_data, trigger_field, trigger_field_type,
                              field_types);
}

std::vector<Suggestion> CreateSuggestionsFromProfilesForTest(
    std::vector<AutofillProfile> profiles,
    const FieldTypeSet& field_types,
    SuggestionType suggestion_type,
    FieldType trigger_field_type,
    const FormFieldData& trigger_field,
    const base::i18n::LanguageTag& app_locale,
    const std::string& gaia_email) {
  return CreateSuggestionsFromProfiles(
      std::move(profiles), gaia_email, field_types, suggestion_type,
      trigger_field_type, trigger_field, app_locale);
}

bool ContainsProfileSuggestionWithRecordType(
    base::span<const Suggestion> suggestions,
    const AddressDataManager& address_data_manager,
    AutofillProfile::RecordType record_type) {
  return std::ranges::any_of(suggestions, [&](const Suggestion& suggestion) {
    if (const Suggestion::AutofillProfilePayload* profile_payload =
            std::get_if<Suggestion::AutofillProfilePayload>(
                &suggestion.payload)) {
      if (const AutofillProfile* profile =
              address_data_manager.GetProfileByGUID(
                  profile_payload->guid.value())) {
        return profile->record_type() == record_type;
      }
    }
    return false;
  });
}

AddressSuggestionGenerator::AddressSuggestionGenerator(
    AutofillSuggestionTriggerSource trigger_source)
    : trigger_source_(trigger_source) {}

AddressSuggestionGenerator::~AddressSuggestionGenerator() = default;

void AddressSuggestionGenerator::GenerateSuggestions(
    const FormData& form,
    const FormFieldData& trigger_field,
    const FormStructure* form_structure,
    const AutofillField* trigger_autofill_field,
    AutofillClient& client,
    base::OnceCallback<void(ReturnedSuggestions)> callback) {
  GenerateSuggestions(
      form, trigger_field, form_structure, trigger_autofill_field, client,
      [&callback](ReturnedSuggestions returned_suggestions) {
        std::move(callback).Run(std::move(returned_suggestions));
      });
}

void AddressSuggestionGenerator::GenerateSuggestions(
    const FormData& form,
    const FormFieldData& trigger_field,
    const FormStructure* form_structure,
    const AutofillField* trigger_autofill_field,
    AutofillClient& client,
    base::FunctionRef<void(ReturnedSuggestions)> callback) {
  if (client.IsAutofillTypeBlockedByPolicy(
          client.GetLastCommittedPrimaryMainFrameURL(),
          AutofillClient::AutofillPolicyDataCategory::kContactInfo)) {
    callback({SuggestionDataSource::kAddress, {}});
    return;
  }

  FieldTypeSet field_types = [&]() -> FieldTypeSet {
    if (!form_structure || !trigger_autofill_field) {
      return {};
    }
    if (GetSuggestionType(trigger_field) ==
        SuggestionType::kAddressFieldByFieldFilling) {
      return {trigger_autofill_field->Type().GetAddressType()};
    }
    // If the FormData `form_data` and FormStructure `form` do not have the same
    // size, we assume as a fallback that all fields are fillable.
    base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>
        skip_reasons;
    if (form.fields().size() == form_structure->field_count()) {
      skip_reasons = FormFiller::GetFieldFillingSkipReasons(
          *form_structure, *trigger_autofill_field,
          FormFiller::RefillOptions::NotRefill(), FillingProduct::kAddress,
          TriggerSourceFromSuggestionTriggerSource(trigger_source_), client,
          /*blocked_fields=*/{});
    }
    FieldTypeSet field_types;
    for (size_t i = 0; i < form_structure->field_count(); ++i) {
      if (const DenseSet<FieldFillingSkipReason>* field_skip_reasons =
              base::FindOrNull(skip_reasons,
                               form_structure->field(i)->global_id());
          field_skip_reasons && !field_skip_reasons->empty()) {
        continue;
      }
      if (FieldType address_type =
              form_structure->field(i)->Type().GetAddressType();
          address_type != UNKNOWN_TYPE) {
        field_types.insert(address_type);
      }
    }

    return field_types;
  }();

  if (std::vector<AutofillProfile> addresses_to_suggest =
          MaybeFetchRegularAddressSuggestionData(
              form, trigger_field, form_structure, trigger_autofill_field,
              client, field_types);
      !addresses_to_suggest.empty()) {
    callback({SuggestionDataSource::kAddress,
              GenerateAddressSuggestions(form, trigger_field, form_structure,
                                         trigger_autofill_field, client,
                                         addresses_to_suggest, field_types)});
    return;
  }

  if (std::vector<AddressOnTypingSuggestionData> addresses_to_suggest =
          MaybeFetchAddressOnTypingSuggestionData(client, trigger_field,
                                                  trigger_autofill_field);
      !addresses_to_suggest.empty()) {
    callback({SuggestionDataSource::kAddressOnTyping,
              GenerateAddressOnTypingSuggestions(addresses_to_suggest)});
    return;
  }

  callback({SuggestionDataSource::kAddress, {}});
}

}  // namespace autofill
