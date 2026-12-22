// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_BROWSER_SEARCHBOX_UTILS_H_
#define COMPONENTS_OMNIBOX_BROWSER_SEARCHBOX_UTILS_H_

#include <string>

#include "base/time/time.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"
#include "ui/gfx/vector_icon_types.h"

class AutocompleteController;
class AutocompleteProviderClient;
class OmniboxClient;

namespace searchbox {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(FocusResultedInNavigationType)
enum class FocusResultedInNavigationType {
  kNoNavigationNoAttachments = 0,
  kNavigationNoAttachments = 1,
  kNoNavigationWithAttachments = 2,
  kNavigationWithAttachments = 3,
  kMaxValue = kNavigationWithAttachments
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:FocusResultedInNavigationTypes)

// Display names for a keyword search provider chip or button.
struct KeywordLabelNames {
  // The short name of the keyword or search provider (e.g. "google.com"),
  // adjusted for locale text direction. Used in compact UI and accessibility
  // labels (e.g. "Press Tab to search google.com").
  std::u16string short_name;

  // The full user-facing label describing the keyword search action
  // (e.g. "Search google.com", "Ask Google"), used as the chip label.
  std::u16string full_name;
};

// Returns the short and long names that can be used to describe keyword
// behavior, e.g. "Search google.com" or an equivalent translation, with
// consideration for bidirectional text safety using `service`. Empty names
// are returned if `service` is null.
KeywordLabelNames GetKeywordLabelNames(const std::u16string& keyword,
                                       const TemplateURLService* service);

// Tracks searchbox-related metrics and focus state.
class InteractionMetricsTracker {
 public:
  InteractionMetricsTracker();
  InteractionMetricsTracker(const InteractionMetricsTracker&) = delete;
  InteractionMetricsTracker& operator=(const InteractionMetricsTracker&) =
      delete;
  ~InteractionMetricsTracker();

  // Updates focus state and logs navigation metrics on kill focus.
  void FocusChanged(bool focused);

  base::TimeTicks last_omnibox_focus() const { return last_omnibox_focus_; }
  void set_last_omnibox_focus(base::TimeTicks last_omnibox_focus) {
    last_omnibox_focus_ = last_omnibox_focus;
  }

  bool focus_resulted_in_navigation() const {
    return focus_resulted_in_navigation_;
  }
  void set_focus_resulted_in_navigation(bool focus_resulted_in_navigation) {
    focus_resulted_in_navigation_ = focus_resulted_in_navigation;
  }

  base::TimeTicks time_user_first_modified_omnibox() const {
    return time_user_first_modified_omnibox_;
  }
  void set_time_user_first_modified_omnibox(
      base::TimeTicks time_user_first_modified_omnibox) {
    time_user_first_modified_omnibox_ = time_user_first_modified_omnibox;
  }

  base::TimeTicks match_selection_timestamp() const {
    return match_selection_timestamp_;
  }
  void set_match_selection_timestamp(
      base::TimeTicks match_selection_timestamp) {
    match_selection_timestamp_ = match_selection_timestamp;
  }

 private:
  // We keep track of when the user last focused on the searchbox.
  base::TimeTicks last_omnibox_focus_;

  // Indicates whether the current interaction with the searchbox resulted in
  // navigation (true), or user leaving the searchbox without taking any action
  // (false).
  // The value is initialized when the searchbox receives focus and available
  // for use when the focus is about to be cleared.
  bool focus_resulted_in_navigation_ = false;

  // We keep track of when the user began modifying the searchbox text.
  // This should be valid whenever user_input_in_progress_ is true.
  base::TimeTicks time_user_first_modified_omnibox_;

  // We keep track of when the user selected a match.
  base::TimeTicks match_selection_timestamp_;
};

// Associates an AutocompleteInput with the AutocompleteResult generated for it.
struct AutocompleteSnapshot {
  AutocompleteSnapshot();
  AutocompleteSnapshot(const AutocompleteInput& input,
                       AutocompleteResult result);
  AutocompleteSnapshot(const AutocompleteSnapshot&) = delete;
  AutocompleteSnapshot& operator=(const AutocompleteSnapshot&) = delete;
  AutocompleteSnapshot(AutocompleteSnapshot&&) noexcept;
  AutocompleteSnapshot& operator=(AutocompleteSnapshot&&) noexcept;
  ~AutocompleteSnapshot();

  AutocompleteInput input;
  AutocompleteResult result;
};

// Constructs an AutocompleteSnapshot from the current input and published
// autocomplete result of `controller`.
AutocompleteSnapshot MakeAutocompleteSnapshot(
    const AutocompleteController* controller);

// Handles the acceptance of a match from a WebUI searchbox.
// Generates a URL_WHAT_YOU_TYPED match with ".com" appended.
// Strips 'javascript:' scheme from `text_for_desired_tld_navigation` if it's
// not user typed (e.g. from a search suggestion or page title), unless it's
// `selected_match`'s own javascript: URL (e.g. a bookmarklet).
// If |generated_input| is provided, it will be updated with the new input used
// to generate the match.
AutocompleteMatch GenerateDotComMatch(
    OmniboxClient* client,
    AutocompleteController* autocomplete_controller,
    const AutocompleteInput& original_input,
    const std::u16string& text_for_desired_tld_navigation,
    const AutocompleteMatch* selected_match,
    AutocompleteInput* generated_input = nullptr);

// Handles opening a match (called by AcceptInput). `snapshot` is the input and
// result the match was activated from; see `MakeAutocompleteSnapshot()`.
void OpenMatch(AutocompleteController* autocomplete_controller,
               OmniboxClient* client,
               const AutocompleteSnapshot& snapshot,
               OmniboxPopupSelection selection,
               AutocompleteMatch match,
               ui::mojom::WindowOpenDisposition disposition,
               const InteractionMetricsTracker& metrics_tracker,
               metrics::OmniboxEventProto::KeywordModeEntryMethod
                   keyword_mode_entry_method,
               const std::u16string& pasted_text);

// Classifies `text` using the AutocompleteClassifier to generate a match and an
// optional alternate navigation URL.
void ClassifyString(OmniboxClient* client,
                    const std::u16string& text,
                    bool in_keyword_mode,
                    bool allow_exact_keyword_match,
                    AutocompleteMatch* match,
                    GURL* alternate_nav_url = nullptr);

// Determines whether the user can "paste and go", given the specified text.
bool CanPasteAndGo(OmniboxClient* client, const std::u16string& text);

// Navigates to the destination for given "paste and go" text.
void PasteAndGo(AutocompleteController* autocomplete_controller,
                OmniboxClient* client,
                const std::u16string& text,
                const InteractionMetricsTracker& metrics_tracker =
                    InteractionMetricsTracker(),
                metrics::OmniboxEventProto::KeywordModeEntryMethod
                    keyword_mode_entry_method =
                        metrics::OmniboxEventProto::INVALID);

// Utility functions to preserve histogram parity with OmniboxEditModel.
void RecordNonActionSearchMetrics(TemplateURLService* template_url_service,
                                  const AutocompleteMatch& match,
                                  bool is_off_the_record,
                                  base::TimeTicks match_selection_timestamp);
void EmitAcceptedKeywordSuggestionHistogram(
    metrics::OmniboxEventProto::KeywordModeEntryMethod entry_method,
    const TemplateURL* turl);
void RecordSuggestionUsedMetrics(const AutocompleteMatch& match);

ui::mojom::WindowOpenDisposition ComputeOpenDispositionFromModifiersAndLogToUma(
    bool shift,
    bool control,
    bool alt,
    bool command);

// Returns the correct VectorIcon for a given TemplateURL (Keyword provider).
const gfx::VectorIcon& GetKeywordVectorIcon(const TemplateURL& turl);

// Returns the Search Spark vector icon used for AI Mode / Ask Google entry
// points.
const gfx::VectorIcon& GetSearchSparkIcon();

// Returns the screen reader label for `selection` within `result`. This is an
// extended version of AutocompleteMatchType::ToAccessibilityLabel() which also
// narrates any focused secondary button and the controls available on the
// match. Shared by the omnibox edit model and the WebUI searchbox handler so
// that all omnibox UIs announce the same text.
//   - `header_text` is the suggestion group header text for the match.
//   - `match_text` is the text narrated for the match, i.e. the text shown in
//     the input when the match is selected (typically `fill_into_edit`).
//   - `include_positional_info` controls whether "n of m" is appended. It is
//     always omitted when a button is focused.
//   - `client` is used to check whether the match shows the "Opens in side
//     panel" description, which is then also narrated.
// `selection.line` must not be kNoMatch.
std::u16string GetAccessibilityLabelForSelection(
    const AutocompleteResult& result,
    const OmniboxPopupSelection& selection,
    const std::u16string& header_text,
    const std::u16string& match_text,
    bool include_positional_info,
    const TemplateURLService* template_url_service,
    const AutocompleteProviderClient* client,
    int* label_prefix_length = nullptr);

// The IPH message that sometimes appears at the bottom of the omnibox is
// informational only and cannot be selected/focused. Its a11y label therefore
// has to be read at the end of the preceding suggestion. Returns the label for
// the IPH row if `selection` is right before the IPH row. Otherwise, returns
// an empty string. `selection.line` must not be kNoMatch.
std::u16string GetAccessibilityLabelForFollowingIphSuggestion(
    const AutocompleteInput& input,
    const AutocompleteResult& result,
    const OmniboxPopupSelection& selection,
    TemplateURLService* template_url_service,
    bool aim_button_visible);

}  // namespace searchbox

#endif  // COMPONENTS_OMNIBOX_BROWSER_SEARCHBOX_UTILS_H_
