// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file defines helper functions shared by the various implementations
// of OmniboxView.

#include "chrome/browser/ui/omnibox/omnibox_view.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/location_bar_model.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search/search.h"
#include "components/search_engines/template_url_service.h"
#include "extensions/buildflags/buildflags.h"
#include "url/url_constants.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/omnibox/browser/featured_search_provider.h"
#include "components/omnibox/browser/vector_icons.h"  // nogncheck
#include "components/search_engines/template_url_starter_pack_data.h"
#include "ui/gfx/paint_vector_icon.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// GN doesn't understand conditional includes, so we need nogncheck here.
#include "extensions/common/constants.h"  // nogncheck
#endif
namespace {

#if !BUILDFLAG(IS_ANDROID)
// Return true if the given match uses a vector icon with a background.
bool HasVectorIconBackground(const AutocompleteMatch& match) {
  return match.type == omnibox::AutocompleteMatchType::kHistoryCluster ||
         match.type == omnibox::AutocompleteMatchType::kPedal;
}
#endif

}  // namespace

bool OmniboxView::IsEditingOrEmpty() const {
  return controller()->edit_model()->user_input_in_progress() ||
         GetOmniboxTextLength() == 0 ||
         (OmniboxFieldTrial::IsOnFocusZeroSuggestEnabledInContext(
              controller()->edit_model()->GetPageClassification()) &&
          controller()->IsPopupOpen());
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(manukh): OmniboxView::GetIcon is very similar to
// OmniboxPopupModel::GetMatchIcon. They contain certain inconsistencies
// concerning what flags are required to display url favicons and bookmark star
// icons. OmniboxPopupModel::GetMatchIcon also doesn't display default search
// provider icons. It's possible they have other inconsistencies as well. We may
// want to consider reusing the same code for both the popup and omnibox icons.
ui::ImageModel OmniboxView::GetIcon(int dip_size,
                                    SkColor color_current_page_icon,
                                    SkColor color_vectors,
                                    SkColor color_bright_vectors,
                                    SkColor color_vectors_with_background,
                                    IconFetchedCallback on_icon_fetched,
                                    bool dark_mode) const {
  if (controller()->edit_model()->ShouldShowCurrentPageIcon()) {
    return ui::ImageModel::FromVectorIcon(
        controller()->client()->GetVectorIcon(), color_current_page_icon,
        dip_size);
  }

  gfx::Image favicon;
  AutocompleteMatch match = controller()->edit_model()->CurrentMatch();
  if (!match.icon_url.is_empty()) {
    const SkBitmap* bitmap =
        controller()->edit_model()->GetIconBitmap(match.icon_url);
    if (bitmap) {
      return ui::ImageModel::FromImage(
          controller()->client()->GetSizedIcon(bitmap));
    }
  }
  if (AutocompleteMatch::IsSearchType(match.type) ||
      match.enterprise_search_aggregator_type ==
          AutocompleteMatch::EnterpriseSearchAggregatorType::PEOPLE) {
    const TemplateURL* turl =
        !match.keyword.empty() ? controller()
                                     ->client()
                                     ->GetTemplateURLService()
                                     ->GetTemplateURLForKeyword(match.keyword)
                               : nullptr;
    // For search queries, display match's search engine's favicon. If the
    // search engine is google, return the icon instead of favicon for
    // search queries with the chrome refresh feature.
    if ((turl &&
         search::TemplateURLIsGoogle(turl, controller()
                                               ->client()
                                               ->GetTemplateURLService()
                                               ->search_terms_data())) ||
        (!turl && search::DefaultSearchProviderIsGoogle(
                      controller()->client()->GetTemplateURLService()))) {
      // For non-chrome builds this would return an empty image model. In
      // those cases revert to using the favicon.
      ui::ImageModel icon =
          controller()->edit_model()->GetSuperGIcon(dip_size, dark_mode);
      if (!icon.IsEmpty()) {
        return icon;
      }
    } else if (turl && turl->CreatedByEnterpriseSearchAggregatorPolicy()) {
      // If the search engine is enterprise search aggregator, return the icon
      // from the bitmap instead of favicon.
      const SkBitmap* bitmap =
          controller()->edit_model()->GetIconBitmap(turl->favicon_url());
      if (bitmap) {
        return ui::ImageModel::FromImage(
            controller()->client()->GetSizedIcon(bitmap));
      }
      // For non-chrome builds this would return an empty image model. In
      // those cases revert to using the favicon.
      gfx::Image icon =
          controller()->edit_model()->GetAgentspaceIcon(dark_mode);
      if (!icon.IsEmpty()) {
        return ui::ImageModel::FromImage(icon);
      }
    }
    favicon = turl ? controller()->client()->GetFaviconForKeywordSearchProvider(
                         turl, std::move(on_icon_fetched))
                   : controller()->client()->GetFaviconForDefaultSearchProvider(
                         std::move(on_icon_fetched));

  } else if (match.type != omnibox::AutocompleteMatchType::kHistoryCluster) {
    // The starter pack suggestions are a unique case. These suggestions
    // normally use a favicon image that cannot be styled further by client
    // code. In order to apply custom styling to the icon (e.g. colors), we
    // ignore this favicon in favor of using a vector icon which has better
    // styling support, except for `@gemini` which uses the colored Gemini icon
    // when available. Featured agent extension suggestions likewise skip page
    // favicons and use their extension icon when still valid.
    if (AutocompleteMatch::IsFeaturedAgentExtensionSearchType(match.type)) {
      if (const TemplateURL* ext_turl =
              FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
                  match, controller()->client()->GetTemplateURLService(),
                  controller()
                      ->autocomplete_controller()
                      ->autocomplete_provider_client())) {
        favicon = controller()->client()->GetExtensionIcon(ext_turl);
      }
    } else if (!AutocompleteMatch::IsStarterPackType(match.type)) {
      // For site suggestions, display site's favicon.
      favicon = controller()->client()->GetFaviconForPageUrl(
          match.destination_url, std::move(on_icon_fetched));
    }
  }

  if (!favicon.IsEmpty()) {
    return ui::ImageModel::FromImage(
        controller()->client()->GetSizedIcon(favicon));
  }
  // If the client returns an empty favicon, fall through to provide the
  // generic vector icon. |on_icon_fetched| may or may not be called later.
  // If it's never called, the vector icon we provide below should remain.

  // For bookmarked suggestions, display bookmark icon.
  const bookmarks::BookmarkModel* bookmark_model =
      controller()->client()->GetBookmarkModel();
  const bool is_bookmarked =
      bookmark_model && bookmark_model->IsBookmarked(match.destination_url);

  // For starter pack suggestions, use template url to generate proper icon.
  const TemplateURL* turl =
      match.associated_keyword.empty()
          ? nullptr
          : controller()
                ->client()
                ->GetTemplateURLService()
                ->GetTemplateURLForKeyword(match.associated_keyword);
  if (AutocompleteMatch::IsStarterPackType(match.type) && turl &&
      turl->starter_pack_id() ==
          template_url_starter_pack_data::StarterPackId::kGemini) {
    gfx::Image gemini_icon = OmniboxEditModel::GetGeminiStarterPackIcon();
    if (!gemini_icon.IsEmpty()) {
      // Use the SkBitmap overload so the 128x128 asset is resized per scale
      // factor instead of hitting the gfx::Image overload's size DCHECK.
      return ui::ImageModel::FromImage(
          controller()->client()->GetSizedIcon(gemini_icon.ToSkBitmap()));
    }
  }
  OmniboxAction* action = nullptr;
  if (match.IsToolbelt() && omnibox_feature_configs::Toolbelt::Get()
                                .use_action_icons_in_location_bar) {
    OmniboxPopupSelection selection =
        controller()->edit_model()->GetPopupSelection();
    if (selection.state ==
            OmniboxPopupSelection::LineState::kFocusedButtonAction &&
        selection.action_index < match.actions.size()) {
      action = match.actions[selection.action_index].get();
    }
  }
  const gfx::VectorIcon& vector_icon =
      action ? action->GetVectorIcon()
             : match.GetVectorIcon(is_bookmarked, turl);
  const auto& color =
      (match.type == omnibox::AutocompleteMatchType::kHistoryCluster ||
       match.type == omnibox::AutocompleteMatchType::kStarterPack)
          ? color_bright_vectors
          : color_vectors;
  return ui::ImageModel::FromVectorIcon(
      vector_icon,
      HasVectorIconBackground(match) ? color_vectors_with_background : color,
      dip_size);
}
#endif  // !BUILDFLAG(IS_ANDROID)

void OmniboxView::SetUserText(const std::u16string& text) {
  SetUserText(text, true);
}

void OmniboxView::SetUserText(const std::u16string& text, bool update_popup) {
  controller()->edit_model()->SetUserText(text);
  // If an observer notified during `SetUserText()` reverted the model (e.g.
  // via `RevertAll()`), `Revert()` has already restored the permanent display
  // text in the view and cleared `user_text()`; avoid overwriting it with an
  // empty string.
  if (!controller()->edit_model()->user_input_in_progress()) {
    return;
  }
  // Use `user_text()` instead of `text`, as observer notifications during
  // `SetUserText()` may have freed or mutated the caller's string.
  const std::u16string& user_text = controller()->edit_model()->user_text();
  SetWindowTextAndCaretPos(user_text, user_text.size(), update_popup, true);
}

void OmniboxView::RevertAll() {
  TRACE_EVENT("omnibox", "OmniboxView::RevertAll");
  // This will clear the model's `user_input_in_progress_`.
  controller()->edit_model()->Revert();
  if (!base::FeatureList::IsEnabled(
          omnibox::kOmniboxSkipRedundantLocationBarUpdates)) {
    TextChanged();
  }
}

bool OmniboxView::IsImeShowingPopup() const {
  // Default to claiming that the IME is not showing a popup, since hiding the
  // omnibox dropdown is a bad user experience when we don't know for sure that
  // we have to.
  return false;
}

void OmniboxView::ShowVirtualKeyboardIfEnabled() {}

void OmniboxView::HideImeIfNeeded() {}

bool OmniboxView::IsFullWebUIOmnibox() const {
  return false;
}

OmniboxView::State OmniboxView::GetState() const {
  State state;
  state.text = GetText();
  state.keyword = controller()->edit_model()->keyword();
  state.is_keyword_selected = controller()->edit_model()->is_keyword_selected();
  state.selection = GetSelectionBounds();
  return state;
}

// static
OmniboxView::StateChanges OmniboxView::GetStateChanges(const State& before,
                                                       const State& after) {
  OmniboxView::StateChanges state_changes;
  state_changes.old_text = &before.text;
  state_changes.new_text = &after.text;
  state_changes.new_selection = after.selection;
  state_changes.selection_differs =
      (!before.selection.is_empty() || !after.selection.is_empty()) &&
      !before.selection.EqualsIgnoringDirection(after.selection);
  state_changes.text_differs = before.text != after.text;
  state_changes.keyword_differs =
      (after.is_keyword_selected != before.is_keyword_selected) ||
      (after.is_keyword_selected && before.is_keyword_selected &&
       after.keyword != before.keyword);

  // When the user has deleted text, we don't allow inline autocomplete.  Make
  // sure to not flag cases like selecting part of the text and then pasting
  // (or typing) the prefix of that selection.  (We detect these by making
  // sure the caret, which should be after any insertion, hasn't moved
  // forward of the old selection start.)
  state_changes.just_deleted_text =
      before.text.size() > after.text.size() &&
      after.selection.start() <= before.selection.GetMin();

  return state_changes;
}

OmniboxView::OmniboxView(OmniboxController* controller)
    : controller_(controller) {
  controller_->SetView(this);
}

OmniboxView::~OmniboxView() {
  // Clear the references to this to avoid dangling pointers.
  controller_->SetView(nullptr);
}

OmniboxController* OmniboxView::controller() {
  return const_cast<OmniboxController*>(
      const_cast<const OmniboxView*>(this)->controller());
}

const OmniboxController* OmniboxView::controller() const {
  return controller_;
}

void OmniboxView::TextChanged() {
  EmphasizeURLComponents();
  controller()->edit_model()->OnChanged();
}

void OmniboxView::UpdateTextStyle(
    const std::u16string& display_text,
    const bool text_is_url,
    const AutocompleteSchemeClassifier& classifier) {
  if (!text_is_url) {
    SetEmphasis(true, gfx::Range::InvalidRange());
    return;
  }

  // LINT.IfChange(DemphasizeComponents)
  enum DemphasizeComponents {
    kEverything,
    kAllButScheme,
    kAllButHost,
    kNothing,
  } deemphasize = kNothing;
  // LINT.ThenChange(//components/omnibox/browser/searchbox.mojom:UrlDeemphasisMode)

  url::Component scheme;
  url::Component host;
  AutocompleteInput::ParseForEmphasizeComponents(display_text, classifier,
                                                 &scheme, &host);

  const std::u16string url_scheme =
      display_text.substr(scheme.begin, scheme.len);

  const bool is_extension_url =
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
      base::EqualsASCII(url_scheme, extensions::kExtensionScheme);
#else
      false;
#endif

  // Extension IDs are not human-readable, so deemphasize everything to draw
  // attention to the human-readable name in the location icon text.
  // Data URLs are rarely human-readable and can be used for spoofing, so draw
  // attention to the scheme to emphasize "this is just a bunch of data".
  // For normal URLs, the host is the best proxy for "identity".
  if (is_extension_url) {
    deemphasize = kEverything;
  } else if (url_scheme == url::kDataScheme16) {
    deemphasize = kAllButScheme;
  } else if (host.is_nonempty()) {
    deemphasize = kAllButHost;
  }

  gfx::Range scheme_range = scheme.is_nonempty()
                                ? gfx::Range(scheme.begin, scheme.end())
                                : gfx::Range::InvalidRange();
  switch (deemphasize) {
    case kEverything:
      SetEmphasis(false, gfx::Range::InvalidRange());
      break;
    case kAllButScheme:
      DCHECK(scheme_range.IsValid());
      SetEmphasis(false, gfx::Range::InvalidRange());
      SetEmphasis(true, scheme_range);
      break;
    case kAllButHost:
      SetEmphasis(false, gfx::Range::InvalidRange());
      SetEmphasis(true, gfx::Range(host.begin, host.end()));
      break;
    case kNothing:
      SetEmphasis(true, gfx::Range::InvalidRange());
      break;
  }

  // Emphasize the scheme for security UI display purposes (if necessary).
  if (!controller()->edit_model()->user_input_in_progress() &&
      scheme_range.IsValid()) {
    UpdateSchemeStyle(scheme_range);
  }
}

bool OmniboxView::IsSuggestionNarrationOwnedByWebUIPopup() const {
  return controller()->popup_state_manager()->popup_state() ==
         OmniboxPopupState::kFull;
}

std::u16string OmniboxView::ComputeFriendlySuggestionTextForAccessibility(
    const std::u16string& display_text,
    const AutocompleteMatch& match,
    int& suggestion_text_prefix_length) {
  std::u16string friendly_suggestion_text;
  suggestion_text_prefix_length = 0;

  if (controller()->edit_model()->GetPopupSelection().state ==
      OmniboxPopupSelection::LineState::kFocusedButtonAim) {
    friendly_suggestion_text =
        controller()->edit_model()->GetPopupAccessibilityLabelForAimButton();
  } else if (controller()->edit_model()->GetPopupSelection().line ==
             OmniboxPopupSelection::kNoMatch) {
    // If nothing is selected in the popup, we are in the no-default-match edge
    // case, and |match| is a synthetically generated match. In that case,
    // bypass OmniboxPopupModel and get the label from our synthetic |match|.
    friendly_suggestion_text = omnibox::AutocompleteMatchToAccessibilityLabel(
        match, /*header_text=*/u"", display_text,
        OmniboxPopupSelection::kNoMatch,
        controller()->autocomplete_controller()->result().size(),
        std::u16string(), &suggestion_text_prefix_length);
  } else {
    friendly_suggestion_text =
        controller()
            ->edit_model()
            ->GetPopupAccessibilityLabelForCurrentSelection(
                display_text, /*include_positional_info=*/true,
                &suggestion_text_prefix_length);

    // If the line immediately after the current selection is the
    // informational IPH row, append its accessibility label at the end of
    // this selection's accessibility label.
    friendly_suggestion_text +=
        controller()
            ->edit_model()
            ->MaybeGetPopupAccessibilityLabelForIPHSuggestion();
  }
  return friendly_suggestion_text;
}
