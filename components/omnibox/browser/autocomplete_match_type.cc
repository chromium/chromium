// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/autocomplete_match_type.h"

#include <array>
#include <optional>

#include "base/check.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/strings/grit/components_strings.h"
#include "third_party/omnibox_proto/formatted_string.pb.h"
#include "third_party/omnibox_proto/suggest_template_info.pb.h"
#include "ui/base/l10n/l10n_util.h"

namespace omnibox {

std::string AutocompleteMatchTypeToString(AutocompleteMatchType type) {
  // clang-format off
  static constexpr auto strings = std::to_array<const char*>({
    "url-what-you-typed",
    "history-url",
    "history-title",
    "history-body",
    "history-keyword",
    "navsuggest",
    "search-what-you-typed",
    "search-history",
    "search-suggest",
    "search-suggest-entity",
    "search-suggest-infinite",
    "search-suggest-personalized",
    "search-suggest-profile",
    "search-other-engine",
    "extension-app",
    "contact",
    "bookmark-title",
    "navsuggest-personalized",
    "search-calculator-answer",
    "url-from-clipboard",
    "voice-suggest",
    "physical-web",
    "physical-web-overflow",
    "tab-search",
    "document",
    "pedal",
    "text-from-clipboard",
    "image-from-clipboard",
    "query-tiles",
    "navsuggest-tiles",
    "open-tab",
    "history-cluster",
    "null-result-message",
    "starter-pack",
    "most-visited-site-tile",
    "organic-repeatable-query-tile",
    "history-embeddings",
    "featured-enterprise-search",
    "history-embeddings-answer",
    "tab-group",
    "cross-device-tab",
    "recently-closed-tab",
    "featured-agent-extension-search",
  });
  // clang-format on
  static_assert(strings.size() ==
                    static_cast<size_t>(AutocompleteMatchType::kMaxValue) + 1,
                "strings array must have all AutocompleteMatchType elements");
  return strings[static_cast<size_t>(type)];
}

bool AutocompleteMatchTypeFromInteger(int value,
                                      AutocompleteMatchType* result) {
  DCHECK(result);

  if (value < 0 || value > static_cast<int>(AutocompleteMatchType::kMaxValue)) {
    return false;
  }

  *result = static_cast<AutocompleteMatchType>(value);
  return true;
}

static constexpr char16_t kAccessibilityLabelPrefixEndSentinel[] =
    u"\uFFFC";  // Embedded object character.

static int AccessibilityLabelPrefixLength(std::u16string accessibility_label) {
  auto length = accessibility_label.find(kAccessibilityLabelPrefixEndSentinel);
  return length == std::u16string::npos ? 0 : static_cast<int>(length);
}

// Places the |replacement| inside the given format string.
// It also adjusts |label_prefix_length|, if non-nullptr.
std::u16string AddAdditionalMessaging(const std::u16string& format,
                                      const std::u16string& replacement,
                                      int* label_prefix_length) {
  if (label_prefix_length) {
    *label_prefix_length +=
        AccessibilityLabelPrefixLength(l10n_util::FormatString(
            format, {kAccessibilityLabelPrefixEndSentinel}, nullptr));
  }
  return l10n_util::FormatString(format, {replacement}, nullptr);
}

// Returns the text to read for `match.description`: the accessibility text the
// server sent for the SuggestTemplateInfo secondary text (e.g. for text with
// symbols like stars), as long as `description` still equals that text.
// Otherwise, returns `description`.
static std::u16string GetDescriptionForAccessibility(
    const AutocompleteMatch& match) {
  if (match.suggest_template.has_value()) {
    const FormattedString& secondary_text =
        match.suggest_template->secondary_text();
    if (!secondary_text.a11y_text().empty() &&
        match.description == base::UTF8ToUTF16(secondary_text.text())) {
      return base::UTF8ToUTF16(secondary_text.a11y_text());
    }
  }
  return match.description;
}

// Returns the base label for this match, without handling the positional or
// secondary button messaging.
std::u16string GetAccessibilityBaseLabel(const AutocompleteMatch& match,
                                         const std::u16string& match_text,
                                         int* label_prefix_length) {
  // Types with a message ID of zero get |text| returned as-is.
  static constexpr auto message_ids = std::to_array<int>({
      0,                             // URL_WHAT_YOU_TYPED
      IDS_ACC_AUTOCOMPLETE_HISTORY,  // HISTORY_URL
      IDS_ACC_AUTOCOMPLETE_HISTORY,  // HISTORY_TITLE
      IDS_ACC_AUTOCOMPLETE_HISTORY,  // HISTORY_BODY

      // HISTORY_KEYWORD is a custom search engine with no %s in its string - so
      // more or less a regular URL.
      0,                                             // HISTORY_KEYWORD
      0,                                             // NAVSUGGEST
      IDS_ACC_AUTOCOMPLETE_SEARCH,                   // SEARCH_WHAT_YOU_TYPED
      IDS_ACC_AUTOCOMPLETE_SEARCH_HISTORY,           // SEARCH_HISTORY
      IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH,         // SEARCH_SUGGEST
      IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH_ENTITY,  // SEARCH_SUGGEST_ENTITY
      IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH,         // SEARCH_SUGGEST_TAIL

      // SEARCH_SUGGEST_PERSONALIZED are searches from history elsewhere, maybe
      // on other machines via Sync, or when signed in to Google.
      IDS_ACC_AUTOCOMPLETE_HISTORY,           // SEARCH_SUGGEST_PERSONALIZED
      IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH,  // SEARCH_SUGGEST_PROFILE
      IDS_ACC_AUTOCOMPLETE_SEARCH,            // SEARCH_OTHER_ENGINE
      0,                                      // EXTENSION_APP (deprecated)
      0,                                      // CONTACT_DEPRECATED
      IDS_ACC_AUTOCOMPLETE_BOOKMARK,          // BOOKMARK_TITLE

      // NAVSUGGEST_PERSONALIZED is like SEARCH_SUGGEST_PERSONALIZED, but it's a
      // URL instead of a search query.
      IDS_ACC_AUTOCOMPLETE_HISTORY,          // NAVSUGGEST_PERSONALIZED
      0,                                     // CALCULATOR
      IDS_ACC_AUTOCOMPLETE_CLIPBOARD_URL,    // CLIPBOARD_URL
      0,                                     // VOICE_SUGGEST
      0,                                     // PHYSICAL_WEB_DEPRECATED
      0,                                     // PHYSICAL_WEB_OVERFLOW_DEPRECATED
      IDS_ACC_AUTOCOMPLETE_HISTORY,          // TAB_SEARCH_DEPRECATED
      0,                                     // DOCUMENT_SUGGESTION
      0,                                     // PEDAL
      IDS_ACC_AUTOCOMPLETE_CLIPBOARD_TEXT,   // CLIPBOARD_TEXT
      IDS_ACC_AUTOCOMPLETE_CLIPBOARD_IMAGE,  // CLIPBOARD_IMAGE
      0,                                     // TILE_SUGGESTION
      0,                                     // TILE_NAVSUGGEST
      0,                                     // OPEN_TAB
      0,                                     // HISTORY_CLUSTER
      0,                                     // NULL_RESULT_MESSAGE
      0,                                     // STARTER_PACK
      0,                                     // TILE_MOST_VISITED_SITE
      0,                                     // TILE_REPEATABLE_QUERY
      IDS_ACC_AUTOCOMPLETE_HISTORY_EMBEDDINGS,  // HISTORY_EMBEDDINGS
      0,                                        // FEATURED_ENTERPRISE_SEARCH
      0,                                        // HISTORY_EMBEDDINGS_ANSWER
      0,                                        // TAB_GROUP
      0,                                        // CROSS_DEVICE_TAB
      0,                                        // RECENTLY_CLOSED_TAB
      0,  // FEATURED_AGENT_EXTENSION_SEARCH
  });
  static_assert(std::size(message_ids) ==
                    static_cast<size_t>(AutocompleteMatchType::kMaxValue) + 1,
                "message_ids must have all AutocompleteMatchType elements");

  // Document suggestions read their title, their description (already built
  // from `IDS_CONTENT_SUGGESTION_DESCRIPTION_TEMPLATE`) and the match text. The
  // label has three placeholders, so it is built here rather than in the
  // switch below.
  if (match.type == AutocompleteMatchType::kDocumentSuggestion) {
    return l10n_util::GetStringFUTF16(IDS_ACC_AUTOCOMPLETE_DOCUMENT,
                                      match.contents, match.description,
                                      match_text);
  }

  // Standalone action suggestions must use the associated accessibility hint.
  if (match.type == AutocompleteMatchType::kPedal) {
    DCHECK(match.takeover_action);
    return match.takeover_action->GetLabelStrings().accessibility_hint;
  }

  int message = message_ids[static_cast<size_t>(match.type)];
  if (!message || match.IsThreadsHistorySuggestion()) {
    return match_text;
  }

  std::optional<std::u16string> description;
  bool show_match_text = true;
  switch (message) {
    case IDS_ACC_AUTOCOMPLETE_SEARCH_HISTORY:
    case IDS_ACC_AUTOCOMPLETE_SEARCH:
    case IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH:
      // Search match.
      break;
    case IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH_ENTITY:
      if (match.description.empty()) {
        // No description, so fall back to ordinary search suggestion format.
        message = IDS_ACC_AUTOCOMPLETE_SUGGESTED_SEARCH;
      } else {
        // Full entity search suggestion with description.
        description = GetDescriptionForAccessibility(match);
      }
      break;
    case IDS_ACC_AUTOCOMPLETE_HISTORY:
    case IDS_ACC_AUTOCOMPLETE_HISTORY_EMBEDDINGS:
    case IDS_ACC_AUTOCOMPLETE_BOOKMARK:
      // History match.
      // May have descriptive text for the title of the page.
      description = GetDescriptionForAccessibility(match);
      break;
    case IDS_ACC_AUTOCOMPLETE_CLIPBOARD_URL:
    case IDS_ACC_AUTOCOMPLETE_CLIPBOARD_TEXT:
      // Clipboard match.
      // Description contains clipboard content
      description = GetDescriptionForAccessibility(match);
      show_match_text = false;
      break;
    case IDS_ACC_AUTOCOMPLETE_CLIPBOARD_IMAGE:
      // Clipboard match with no textual clipboard content.
      break;
    default:
      NOTREACHED();
  }

  // Get the length of friendly text inserted before the actual suggested match.
  if (label_prefix_length) {
    *label_prefix_length =
        description.has_value() && show_match_text
            ? AccessibilityLabelPrefixLength(l10n_util::GetStringFUTF16(
                  message, kAccessibilityLabelPrefixEndSentinel, *description))
            : AccessibilityLabelPrefixLength(l10n_util::GetStringFUTF16(
                  message, kAccessibilityLabelPrefixEndSentinel));
  }

  if (description.has_value() && show_match_text) {
    return l10n_util::GetStringFUTF16(message, match_text, *description);
  }
  if (show_match_text) {
    return l10n_util::GetStringFUTF16(message, match_text);
  }
  CHECK(description.has_value());
  return l10n_util::GetStringFUTF16(message, *description);
}

std::u16string AutocompleteMatchToAccessibilityLabel(
    const AutocompleteMatch& match,
    const std::u16string& header_text,
    const std::u16string& match_text,
    size_t match_index,
    size_t total_matches,
    const std::u16string& additional_message_format,
    int* label_prefix_length) {
  if (label_prefix_length)
    *label_prefix_length = 0;

  // Start with getting the base label.
  std::u16string result =
      GetAccessibilityBaseLabel(match, match_text, label_prefix_length);

  // Add the suggestion group header text, if applicable.
  if (!header_text.empty()) {
    result = base::StrCat({result, u", ", header_text});
  }

  // Add the additional message, if applicable.
  if (!additional_message_format.empty()) {
    result = AddAdditionalMessaging(additional_message_format, result,
                                    label_prefix_length);
  }

  // Add the positional info, if applicable.
  if (total_matches != 0 && match_index != OmniboxPopupSelection::kNoMatch) {
    // TODO(tommycli): If any localization of the "n of m" positional message
    // puts it as a prefix, then |label_prefix_length| will get the wrong value.
    result = l10n_util::GetStringFUTF16(IDS_ACC_AUTOCOMPLETE_N_OF_M, result,
                                        base::NumberToString16(match_index + 1),
                                        base::NumberToString16(total_matches));
  }

  return result;
}

}  // namespace omnibox
