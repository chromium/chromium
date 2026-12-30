// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"

#include <stddef.h>

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/i18n/case_conversion.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/theme_resources.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/grit/components_scaled_resources.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/navigation_metrics/navigation_metrics.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/actions/omnibox_action_client_delegator.h"
#include "components/omnibox/browser/actions/omnibox_pedal.h"
#include "components/omnibox/browser/actions/omnibox_pedal_concepts.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_enums.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/autocomplete_provider.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/contextual_search_provider.h"
#include "components/omnibox/browser/featured_search_provider.h"
#include "components/omnibox/browser/geolocation_header_service.h"
#include "components/omnibox/browser/history_url_provider.h"
#include "components/omnibox/browser/keyword_provider.h"
#include "components/omnibox/browser/omnibox.mojom-shared.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_event_global_tracker.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_logging_utils.h"
#include "components/omnibox/browser/omnibox_metrics_constants.h"
#include "components/omnibox/browser/omnibox_metrics_provider.h"
#include "components/omnibox/browser/omnibox_navigation_observer.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/omnibox_triggered_feature_service.h"
#include "components/omnibox/browser/page_classification_functions.h"
#include "components/omnibox/browser/search_provider.h"
#include "components/omnibox/browser/searchbox_utils.h"
#include "components/omnibox/browser/vector_icons.h"  // nogncheck
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/omnibox/common/omnibox_focus_state.h"
#include "components/search_engines/ai_mode_button_service.h"
#include "components/search_engines/search_engine_type.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_prepopulate_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"
#include "components/search_engines/util.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/url_utils.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/extension_features.h"
#include "net/cookies/cookie_util.h"
#include "third_party/icu/source/common/unicode/ubidi.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/vector_icon_types.h"
#include "url/third_party/mozilla/url_parse.h"
#include "url/url_canon.h"
#include "url/url_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/desktop_query_contextualizer_delegate.h"  // nogncheck
#include "chrome/browser/ui/contextual_search/searchbox_context_data.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_closer.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "components/vector_icons/vector_icons.h"  // nogncheck
#endif

using bookmarks::BookmarkModel;
using metrics::OmniboxEventProto;
using omnibox::mojom::NavigationPredictor;

// Helpers --------------------------------------------------------------------

namespace {

// The possible histogram values emitted when escape is pressed.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class OmniboxEscapeAction {
  // `kNone` doesn't mean escape did nothing (e.g. it could have stopped a
  // navigation), just that it did not affect the omnibox state.
  //  kNone = 0, No longer used since escape now always blurs the omnibox if it
  //             does nothing else.
  kRevertTemporaryText = 1,
  kClosePopup = 2,
  kClearUserInput = 3,
  kClosePopupAndClearUserInput = 4,
  kBlur = 5,
  kMaxValue = kBlur,
};

void RecordAimEntrypointMetric(const std::string& name,
                               bool value,
                               const std::string& page_context,
                               const std::string& third_party) {
  base::UmaHistogramBoolean(name, value);
  base::UmaHistogramBoolean(
      base::StrCat({name, ".ByPageContext.", page_context}), value);
  if (!third_party.empty()) {
    base::UmaHistogramBoolean(base::StrCat({name, third_party}), value);
    base::UmaHistogramBoolean(
        base::StrCat({name, ".ByPageContext.", page_context, third_party}),
        value);
  }
}

// Records the `SubmitQueryV2.Omnibox` metrics for an AI mode submission that
// navigates without a contextual search session, i.e. when there is no
// `QueryContextualizer` (non-Chrome omnibox client or no browser window) or no
// `ContextualSearchService`. Paths that go through
// `ContextualSearchSessionHandle::CreateSearchUrl()` must not call this, as
// the session records the submission itself.
void RecordAiModeSubmitWithoutSessionMetrics(const std::u16string& query_text) {
  if (query_text.empty()) {
    return;
  }
  base::RecordAction(base::UserMetricsAction(
      "ContextualSearch.UserAction.SubmitQueryV2.WithoutContext.Omnibox"));
  base::UmaHistogramEnumeration(
      "ContextualSearch.UserAction.SubmitQueryV2.Omnibox",
      contextual_search::ContextualSearchContextState::kWithoutContext);
}

void EmitEnteredKeywordModeHistogram(
    OmniboxEventProto::KeywordModeEntryMethod entry_method,
    const TemplateURL* turl,
    bool entered_with_input) {
  UMA_HISTOGRAM_ENUMERATION(
      omnibox::kEnteredKeywordModeHistogram, static_cast<int>(entry_method),
      static_cast<int>(OmniboxEventProto::KeywordModeEntryMethod_MAX + 1));
  if (entered_with_input) {
    UMA_HISTOGRAM_ENUMERATION(
        omnibox::kEnteredKeywordModeWithInputHistogram,
        static_cast<int>(entry_method),
        static_cast<int>(OmniboxEventProto::KeywordModeEntryMethod_MAX + 1));
  }

  if (turl != nullptr) {
    base::UmaHistogramEnumeration(
        omnibox::kKeywordModeUsageByEngineTypeEnteredHistogramName,
        turl->GetBuiltinEngineType(),
        BuiltinEngineType::KEYWORD_MODE_ENGINE_TYPE_MAX);
  }
}

const AiModeButtonUiConfig* GetAiModeButtonUiConfig(
    OmniboxController* controller) {
  // `GetAiModeButtonUiConfig()` is only called when AI mode button is visible.
  CHECK(controller);
  auto* service = controller->client()->GetAiModeButtonService();
  CHECK(service);
  auto* config = service->GetCurrentConfig();
  CHECK(config);
  return config;
}

class OmniboxEditModelActionClient : public OmniboxActionClientDelegator {
 public:
  OmniboxEditModelActionClient(
      AutocompleteProviderClient& autocomplete_provider_client,
      OmniboxEditModel& edit_model)
      : OmniboxActionClientDelegator(autocomplete_provider_client),
        edit_model_(&edit_model) {}
  ~OmniboxEditModelActionClient() override = default;

  void OpenComposeboxForAskG() override {
    edit_model_->OpenComposeboxForAskG();
  }

 private:
  const raw_ptr<OmniboxEditModel> edit_model_;
};

}  // namespace

// OmniboxEditModel::State ----------------------------------------------------

OmniboxEditModel::State::State(
    bool user_input_in_progress,
    std::u16string user_text,
    std::u16string keyword,
    std::u16string keyword_placeholder,
    KeywordState keyword_state,
    OmniboxEventProto::KeywordModeEntryMethod keyword_mode_entry_method,
    OmniboxFocusState focus_state,
    AutocompleteInput autocomplete_input)
    : user_input_in_progress(user_input_in_progress),
      user_text(std::move(user_text)),
      keyword(std::move(keyword)),
      keyword_placeholder(std::move(keyword_placeholder)),
      keyword_state(keyword_state),
      keyword_mode_entry_method(keyword_mode_entry_method),
      focus_state(focus_state),
      autocomplete_input(std::move(autocomplete_input)) {}

OmniboxEditModel::State::~State() = default;

// OmniboxEditModel -----------------------------------------------------------

void OmniboxEditModel::Observer::OnMatchRichImageUpdated(size_t index) {
  OnContentsChanged();
}

OmniboxEditModel::OmniboxEditModel(OmniboxController* controller)
    : controller_(controller) {}

OmniboxEditModel::~OmniboxEditModel() = default;

void OmniboxEditModel::SetQueryContextualizerForTesting(
    std::unique_ptr<contextual_tasks::QueryContextualizer> contextualizer) {
  query_contextualizer_ = std::move(contextualizer);
  query_contextualizer_initialized_ = true;
}

void OmniboxEditModel::set_popup_view(OmniboxPopupView* popup_view) {
  popup_view_ = popup_view;

  // Clear/reset popup-related state.
  rich_suggestion_bitmaps_.clear();
  icon_bitmaps_.clear();
  old_focused_url_ = GURL();
  popup_selection_ =
      OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch,
                            OmniboxPopupSelection::LineState::kNormal);
}

void OmniboxEditModel::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void OmniboxEditModel::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

metrics::OmniboxEventProto::PageClassification
OmniboxEditModel::GetPageClassification() const {
  return controller_->client()->GetPageClassification(/*is_prefetch=*/false);
}

scoped_refptr<OmniboxEditModel::State> OmniboxEditModel::GetStateForTabSwitch()
    const {
  // NOTE: it's important this doesn't attempt to access any state that
  // may come from the active WebContents. At the time this is called, the
  // active WebContents has already changed.

  // Like typing, switching tabs "accepts" the temporary text as the user
  // text, because it makes little sense to have temporary text when the
  // popup is closed.
  std::u16string user_text;
  if (user_input_in_progress_) {
    const std::u16string display_text = GetText();
    if (!MaybePrependKeyword(display_text).empty()) {
      user_text = display_text;
    }
    // Else case is user deleted all the text. The expectation (which matches
    // other browsers) is when the user restores the state a revert happens as
    // well as a select all. The revert shouldn't be done here, as at the time
    // this is called a revert would revert to the url of the newly activated
    // tab (because at the time this is called, the WebContents has already
    // changed). By leaving the |user_text| empty downstream code is able to
    // detect this and select all.
  } else {
    user_text = user_text_;
  }
  return base::MakeRefCounted<State>(
      user_input_in_progress_, std::move(user_text), keyword_,
      keyword_placeholder_, keyword_state_, keyword_mode_entry_method_,
      focus_state_, input_);
}

void OmniboxEditModel::RestoreState(scoped_refptr<const State> state) {
  // Holding `state` by `scoped_refptr` keeps it alive without copying across
  // `RevertAll()`, `SetFocusState()`, and `SetUserText()`, whose observer
  // notifications may re-entrantly replace or destroy the tab's saved state.
  TRACE_EVENT2("omnibox", "OmniboxEditModel::RestoreState",
               "user_input_in_progress",
               state ? state->user_input_in_progress : false, "is_focused",
               state ? (state->focus_state != OMNIBOX_FOCUS_NONE) : false);
  // We need to update the permanent display texts correctly and revert the
  // view regardless of whether there is saved state.
  ResetDisplayTexts();

  if (view_) {
    view_->RevertAll();
  }
  // Restore the autocomplete controller's input, or clear it if this is a new
  // tab.
  input_ = state ? state->autocomplete_input : AutocompleteInput();
  if (!state) {
    return;
  }

  // The tab-management system saves the last-focused control for each tab and
  // restores it. That operation also updates this edit model's focus_state_
  // if necessary. This occurs before we reach this point in the code.
  //
  // The only reason we need to separately save and restore our focus state is
  // to preserve our special "invisible focus" state used for the fakebox.
  const bool invisible_focus_changed =
      focus_state_ == OMNIBOX_FOCUS_INVISIBLE ||
      state->focus_state == OMNIBOX_FOCUS_INVISIBLE;

  if (invisible_focus_changed) {
    SetFocusState(state->focus_state, OMNIBOX_FOCUS_CHANGE_TAB_SWITCH);
  }

  // Restore any user editing.
  if (state->user_input_in_progress) {
    // NOTE: Be sure to set keyword-related state AFTER invoking
    // SetUserText(), as SetUserText() clears the keyword state.
    if ((!state->user_text.empty() || !state->keyword.empty()) && view_) {
      view_->SetUserText(state->user_text, false);
    }
    SetKeywordInfo(state->keyword_state, state->keyword,
                   state->keyword_placeholder,
                   state->keyword_mode_entry_method);
    if (view_) {
      view_->OnKeywordPlaceholderTextChange();
    }
  } else if (!state->user_text.empty()) {
    // If the |user_input_in_progress| is false but we have |user_text|,
    // restore the |user_text| to the model and the view. It's likely unelided
    // text that the user has not made any modifications to.
    InternalSetUserText(state->user_text);

    // We let the View manage restoring the cursor position afterwards.
    if (view_) {
      view_->SetWindowTextAndCaretPos(state->user_text, 0, false, false);
    }
  }
}

AutocompleteMatch OmniboxEditModel::CurrentMatchAndAlternateNavUrl(
    GURL* alternate_nav_url) const {
  // If we have a valid match use it. Otherwise get one for the current text.
  AutocompleteMatch match = current_match_;
  if (!match.destination_url.is_valid()) {
    GetInfoForCurrentText(&match, alternate_nav_url);
  } else if (alternate_nav_url) {
    AutocompleteProviderClient* provider_client =
        autocomplete_controller()->autocomplete_provider_client();
    *alternate_nav_url = AutocompleteResult::ComputeAlternateNavUrl(
        input_, match, provider_client);
  }
  return match;
}

bool OmniboxEditModel::HasDraft() const {
  return is_keyword_selected() ||
         (user_input_in_progress_ && !user_text_.empty());
}

bool OmniboxEditModel::ResetDisplayTexts() {
  const std::u16string old_display_text = GetPermanentDisplayText();
  url_for_editing_ = controller_->client()->GetFormattedFullURL();
  display_text_ = controller_->client()->GetURLForDisplay();

  // Under V2, if there is an active user draft (user_input_in_progress_), we
  // treat the user as active/interacting to prevent background page loads or
  // async tab updates from wiping out the restored draft.
  const bool user_interacting =
      has_focus() ||
      (view_ && view_->IsFullWebUIOmnibox() && user_input_in_progress_);

  // When there's new permanent text, and the user isn't interacting with the
  // omnibox, we want to revert the edit to show the new text.  We could simply
  // define "interacting" as "the omnibox has focus", but we still allow updates
  // when the omnibox has focus as long as the user hasn't begun editing, and
  // isn't seeing zerosuggestions (because changing this text would require
  // changing or hiding those suggestions).  When the omnibox doesn't have
  // focus, we assume the user may have abandoned their interaction and it's
  // always safe to change the text; this also prevents someone toggling "Show
  // URL" (which sounds as if it might be persistent) from seeing just that URL
  // forever afterwards.
  return (GetPermanentDisplayText() != old_display_text) &&
         (!user_interacting || (!user_input_in_progress_ &&
                                !controller_->IsPopupShowingSuggestions()));
}

std::u16string OmniboxEditModel::GetPermanentDisplayText() const {
  return display_text_;
}

void OmniboxEditModel::SetUserText(const std::u16string& text) {
  // Defer observer notification until `user_text_` and the rest of the model
  // state are updated, both so observers see consistent state and so a
  // re-entrant observer cannot invalidate `text` before it is copied into
  // `user_text_`.
  const bool changed_to_user_input_in_progress =
      SetInputInProgressNoNotify(true);
  SetKeywordInfo(KeywordState::kNone, u"", u"", OmniboxEventProto::INVALID);
  if (view_) {
    view_->OnKeywordPlaceholderTextChange();
  }
  InternalSetUserText(text);
  GetInfoForCurrentText(&current_match_, nullptr);
  paste_state_ = PasteState::kNone;
  has_temporary_text_ = false;
  suppress_default_match_autocompletion_ = false;
  if (changed_to_user_input_in_progress) {
    NotifyObserversInputInProgress(true);
  }
}

bool OmniboxEditModel::Unelide() {
  // Unelision should not occur if the user has already inputted text or moved
  // to another match. Doing so would incorrectly reset the omnibox text.
  if (user_input_in_progress() || has_temporary_text_) {
    return false;
  }

  // No need to unelide if we are already displaying the full URL.
  if (GetText() == controller_->client()->GetFormattedFullURL()) {
    return false;
  }

  // Set the user text to the unelided URL, but don't change
  // |user_input_in_progress_|. This is to save the unelided URL on tab switch.
  InternalSetUserText(url_for_editing_);

  if (view_) {
    view_->SetWindowTextAndCaretPos(url_for_editing_, 0, false, false);

    // Select all in reverse to ensure the beginning of the URL is shown.
    view_->SelectAll(true /* reversed */);
  }

  return true;
}

void OmniboxEditModel::OnChanged() {
  // Don't call CurrentMatch() when there's no editing, as in this case we'll
  // never actually use it.  This avoids running the autocomplete providers (and
  // any systems they then spin up) during startup.
  const AutocompleteMatch& current_match =
      user_input_in_progress_ ? CurrentMatch() : AutocompleteMatch();

  controller_->client()->OnTextChanged(
      current_match, user_input_in_progress_, user_text_,
      autocomplete_controller()->result(), has_focus());
}

void OmniboxEditModel::GetDataForURLExport(GURL* url,
                                           std::u16string* title,
                                           gfx::Image* favicon) {
  *url = CurrentMatch().destination_url;
  if (*url == controller_->client()->GetURL()) {
    *title = controller_->client()->GetTitle();
    *favicon = controller_->client()->GetFavicon();
  }
}

bool OmniboxEditModel::CurrentTextIsURL() const {
  // If !user_input_in_progress_, we can determine if the text is a URL without
  // starting the autocomplete system. This speeds browser startup.
  return !user_input_in_progress_ ||
         !AutocompleteMatch::IsSearchType(CurrentMatch().type);
}

void OmniboxEditModel::AdjustTextForCopy(int sel_min,
                                         std::u16string* text,
                                         GURL* url_from_text,
                                         bool* write_url) {
  omnibox::AdjustTextForCopy(
      sel_min, text,
      /*has_user_modified_text=*/user_input_in_progress_ ||
          (*text != display_text_ && *text != url_for_editing_),
      is_keyword_selected(),
      controller_->IsPopupOpen()
          ? std::optional<AutocompleteMatch>(CurrentMatch())
          : std::nullopt,
      controller_->client()->GetNavigationEntryURL(),
      controller_->client()->GetAutocompleteClassifier(),
      controller_->client()->GetPageClassification(/*is_prefetch=*/false),
      url_from_text, write_url);
}

bool OmniboxEditModel::ShouldShowCurrentPageIcon() const {
  // If the popup is open, don't show the current page's icon. The caller is
  // instead expected to show the current match's icon.
  if (controller_->IsPopupOpen()) {
    return false;
  }

  // On the New Tab Page, the omnibox textfield is empty. We want to display
  // the default search provider favicon instead of the NTP security icon.
  if (GetText().empty()) {
    return false;
  }

  // If user input is not in progress, always show the current page's icon.
  if (!user_input_in_progress()) {
    return true;
  }

  // If user input is in progress, keep showing the current page's icon so long
  // as the text matches the current page's URL, elided or unelided.
  return GetText() == display_text_ || GetText() == url_for_editing_;
}

ui::ImageModel OmniboxEditModel::GetSuperGIcon(int image_size,
                                               bool dark_mode) const {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (dark_mode) {
    return ui::ImageModel::FromVectorIcon(
        vector_icons::kGoogleGLogoMonochromeIcon, ui::kColorRefPrimary100,
        image_size);
  }

  std::optional<int> resource_id;
  // Note: The gradient "Super G" logo requires gradients and clip paths,
  // which are not supported by Chromium vector icons (see
  // `ui/gfx/vector_icon_types.h`). Therefore, we must use multi-size PNGs.
  // LINT.IfChange(SuperGIconSize)
  switch (image_size) {
    case 16:
      resource_id = IDR_GOOGLE_G_GRADIENT_16_ALT;
      break;
    case 20:
      resource_id = IDR_GOOGLE_G_GRADIENT_20;
      break;
  }
  // LINT.ThenChange(//chrome/browser/ui/layout_constants.cc:LocationBarIconSize)

  if (resource_id) {
    const gfx::ImageSkia* image =
        ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(*resource_id);
    if (image->width() == image_size) {
      return ui::ImageModel::FromImageSkia(*image);
    }
  }

  // Fallback if somehow a new size bypasses the lint or if the loaded resource
  // size was incorrect.
  DCHECK(false) << "Unexpected icon size: " << image_size
                << ". Please add a matching IDR_GOOGLE_G_GRADIENT resource.";
  return ui::ImageModel::FromImage(controller_->client()->GetSizedIcon(
      ui::ResourceBundle::GetSharedInstance()
          .GetImageNamed(IDR_GOOGLE_G_GRADIENT_16_ALT)
          .ToSkBitmap()));
#else
  return ui::ImageModel();
#endif
}

gfx::Image OmniboxEditModel::GetAgentspaceIcon(bool dark_mode) const {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  if (dark_mode) {
    // For dark mode, per Agentspace branding, use `SK_ColorWhite` over the
    // monochrome logo.
    return base::FeatureList::IsEnabled(omnibox::kUseAgentspace25Logo)
               ? controller_->client()->GetSizedIcon(
                     vector_icons::kGoogleAgentspaceMonochromeLogo25Icon,
                     SK_ColorWHITE)
               : controller_->client()->GetSizedIcon(
                     vector_icons::kGoogleAgentspaceMonochromeLogoIcon,
                     SK_ColorWHITE);
  } else {
    return base::FeatureList::IsEnabled(omnibox::kUseAgentspace25Logo)
               ? controller_->client()->GetSizedIcon(
                     ui::ResourceBundle::GetSharedInstance()
                         .GetImageNamed(IDR_GOOGLE_AGENTSPACE_LOGO_25)
                         .ToSkBitmap())
               : controller_->client()->GetSizedIcon(
                     ui::ResourceBundle::GetSharedInstance()
                         .GetImageNamed(IDR_GOOGLE_AGENTSPACE_LOGO)
                         .ToSkBitmap());
  }
#else
  return gfx::Image();
#endif
}

// static
gfx::Image OmniboxEditModel::GetGeminiStarterPackIcon() {
#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_ANDROID)
  // Gate on GOOGLE_CHROME_BRANDING so unbranded builds fall back to the
  // monochrome spark vector icon rather than the unbranded placeholder asset.
  if (base::FeatureList::IsEnabled(features::kAgents) &&
      base::FeatureList::IsEnabled(omnibox::kFeaturedAgentExtensionSearch)) {
    return ui::ResourceBundle::GetSharedInstance().GetImageNamed(
        IDR_GLIC_BUTTON_ALT_ICON);
  }
#endif
  return gfx::Image();
}

void OmniboxEditModel::UpdateInput(bool prevent_inline_autocomplete) {
  bool changed_to_user_input_in_progress = SetInputInProgressNoNotify(true);
  if (!has_focus()) {
    if (changed_to_user_input_in_progress) {
      NotifyObserversInputInProgress(true);
    }
    return;
  }

  if (!is_keyword_selected() && changed_to_user_input_in_progress &&
      user_text_.empty()) {
    // In the case the user enters user-input-in-progress mode by clearing
    // everything (i.e. via Backspace), ask for ZeroSuggestions instead of the
    // normal prefix (as-you-type) autocomplete.
    //
    // We also check that no keyword is selected, as otherwise that breaks
    // entering keyword mode via Ctrl+K.
    //
    // TODO(tommycli): The difference between a ZeroSuggest request and a normal
    // prefix autocomplete request is getting fuzzier, and should be fully
    // encapsulated by the AutocompleteInput::focus_type() member. We should
    // merge these two calls soon, lest we confuse future developers.
    StartZeroSuggestRequest(/*user_clobbered_permanent_text=*/true);
  } else {
    // Otherwise run the normal prefix (as-you-type) autocomplete.
    StartAutocomplete(prevent_inline_autocomplete);
  }

  if (changed_to_user_input_in_progress) {
    NotifyObserversInputInProgress(true);
  }
}

void OmniboxEditModel::SetInputInProgress(bool in_progress) {
  if (SetInputInProgressNoNotify(in_progress)) {
    NotifyObserversInputInProgress(in_progress);
  }
}

void OmniboxEditModel::Revert() {
  TRACE_EVENT("omnibox", "OmniboxEditModel::Revert");
  SetInputInProgress(false);
  input_.Clear();
  paste_state_ = PasteState::kNone;
  InternalSetUserText(std::u16string());
  SetKeywordInfo(KeywordState::kNone, u"", u"", OmniboxEventProto::INVALID);
  if (view_) {
    view_->OnKeywordPlaceholderTextChange();
  }
  has_temporary_text_ = false;
  suppress_default_match_autocompletion_ = false;
  gfx::Range selection;
  if (view_) {
    selection = view_->GetSelectionBounds();
  }
  current_match_ = AutocompleteMatch();
  // First home the cursor, so view of text is scrolled to left, then correct
  // it. |SetCaretPos()| doesn't scroll the text, so doing that first wouldn't
  // accomplish anything.
  std::u16string current_permanent_url = GetPermanentDisplayText();
  if (view_) {
    view_->SetWindowTextAndCaretPos(current_permanent_url, 0, false, true);
    view_->SetCaretPos(
        std::min(current_permanent_url.size(), selection.start()));
  }
  controller_->client()->OnRevert();
}

void OmniboxEditModel::RevertUneditedText() {
  // Keyword mode is an uncommitted draft even when the user text is empty,
  // e.g. on the NTP after entering keyword mode via the keyword chip, so
  // reverting unedited text should never exit keyword mode (see
  // `OmniboxViewViews::OnBlur()`).
  if (is_keyword_selected()) {
    return;
  }

  // If the view is showing text that's not user-text, revert the text to the
  // permanent display text. This usually occurs if Steady State Elisions is on
  // and the user has unelided, but not edited the URL.
  // Also revert if the text has been edited but currently exactly matches
  // the permanent text. An example of this scenario is someone typing on the
  // new tab page and then deleting everything using backspace/delete.
  if ((!user_input_in_progress() &&
       (user_text() != GetPermanentDisplayText() || has_temporary_text())) ||
      (user_input_in_progress() &&
       (user_text() == GetPermanentDisplayText() ||
        user_text() == controller_->client()->GetFormattedFullURL()))) {
    Revert();
  }
}

void OmniboxEditModel::StartAutocomplete(bool prevent_inline_autocomplete) {
  suppress_default_match_autocompletion_ = false;
  const std::u16string input_text = MaybePrependKeyword(user_text_);

  size_t cursor_position =
      view_ ? std::min(view_->GetSelectionBounds().end(), user_text_.length())
            : user_text_.length();

  // For keyword searches, the text that AutocompleteInput expects is
  // of the form "<keyword> <query>", where our query is |user_text_|.
  // So we need to adjust the cursor position forward by the length of
  // any keyword added by MaybePrependKeyword() above.
  if (is_keyword_selected()) {
    // If there is user text, the cursor is past the keyword and doesn't
    // account for its size.  Add the keyword's size to the position passed
    // to autocomplete.
    if (!user_text_.empty()) {
      cursor_position += input_text.length() - user_text_.length();
    } else {
      // Otherwise, cursor may point into keyword or otherwise not account
      // for the keyword's size (depending on how this code is reached).
      // Pass a cursor at end of input to autocomplete.  This is safe in all
      // conditions.
      cursor_position = input_text.length();
    }
  }
  input_ = AutocompleteInput(
      input_text, cursor_position, GetPageClassification(),
      controller_->client()->GetSchemeClassifier(),
      controller_->client()->ShouldDefaultTypedNavigationsToHttps(),
      controller_->client()->GetHttpsPortForTesting(),
      controller_->client()->IsUsingFakeHttpsForHttpsUpgradeTesting());
  input_.set_current_url(controller_->client()->GetURL());
  input_.set_current_title(controller_->client()->GetTitle());
  input_.set_prevent_inline_autocomplete(prevent_inline_autocomplete ||
                                         just_deleted_text_ ||
                                         paste_state_ != PasteState::kNone);
  input_.set_in_keyword_mode(is_keyword_selected());
  input_.set_allow_exact_keyword_match(is_keyword_selected() ||
                                       allow_exact_keyword_match_);
  if (std::optional<lens::proto::LensOverlaySuggestInputs> suggest_inputs =
          controller_->client()->GetLensOverlaySuggestInputs()) {
    input_.set_lens_overlay_suggest_inputs(*suggest_inputs);
  }

  controller_->StartAutocomplete(input_);
}

bool OmniboxEditModel::CanPasteAndGo(const std::u16string& text) const {
  return searchbox::CanPasteAndGo(controller_->client(), text);
}

void OmniboxEditModel::PasteAndGo(const std::u16string& text,
                                  base::TimeTicks match_selection_timestamp) {
  if (view_) {
    view_->RevertAll();
  }

  metrics_tracker_.set_match_selection_timestamp(match_selection_timestamp);
  searchbox::PasteAndGo(autocomplete_controller(), controller_->client(), text,
                        metrics_tracker_);
}

void OmniboxEditModel::EnterKeywordMode(
    OmniboxEventProto::KeywordModeEntryMethod entry_method,
    const TemplateURL* template_url,
    const std::u16string& placeholder_text) {
  DCHECK(template_url);
  controller_->StopAutocomplete(/*clear_result=*/false);

  SetKeywordInfo(KeywordState::kKeyword, template_url->keyword(),
                 placeholder_text, entry_method);
  if (view_) {
    view_->OnKeywordPlaceholderTextChange();
  }

  std::u16string display_text =
      user_input_in_progress_ ? GetText() : std::u16string();
  size_t caret_pos = display_text.length();
  if (entry_method == OmniboxEventProto::QUESTION_MARK) {
    display_text.erase(0, 1);
    caret_pos = 0;
  }

  InternalSetUserText(display_text);
  if (view_) {
    view_->SetWindowTextAndCaretPos(display_text, caret_pos, true, false);
    if (entry_method == OmniboxEventProto::KEYBOARD_SHORTCUT) {
      view_->SelectAll(false);
    }
  }

  EmitEnteredKeywordModeHistogram(entry_method, template_url,
                                  !user_text_.empty());
}

void OmniboxEditModel::EnterKeywordModeForDefaultSearchProvider(
    OmniboxEventProto::KeywordModeEntryMethod entry_method) {
  if (!controller_->client()->IsDefaultSearchProviderEnabled()) {
    return;
  }
  EnterKeywordMode(entry_method,
                   controller_->client()
                       ->GetTemplateURLService()
                       ->GetDefaultSearchProvider(),
                   u"");
}

void OmniboxEditModel::OpenComposeboxForAskG() {
  enter_aim_mode_ = false;
  PopulateActiveTabContext();
  controller_->popup_state_manager()->SetPopupState(OmniboxPopupState::kAim);
}

void OmniboxEditModel::PopulateActiveTabContext() {
#if !BUILDFLAG(IS_ANDROID)
  // Ensure we are in a Chrome browser window context.
  auto* client = controller_->client();
  if (!client->IsChromeOmniboxClient()) {
    return;
  }

  BrowserWindowInterface* browser =
      static_cast<ChromeOmniboxClient*>(client)->browser();
  SearchboxContextData* searchbox_context_data =
      browser ? SearchboxContextData::From(browser) : nullptr;
  TabStripModel* tab_strip = browser ? browser->GetTabStripModel() : nullptr;
  tabs::TabInterface* tab = tab_strip ? tab_strip->GetActiveTab() : nullptr;
  content::WebContents* web_contents = tab ? tab->GetContents() : nullptr;

  // Abort if any required component for the active tab context is missing.
  if (!searchbox_context_data || !tab || !web_contents) {
    return;
  }

  // We must use the TabHandle's raw value here, NOT the SessionID.
  // The WebUI's Mojo interfaces (e.g., TabInfo) represent tab IDs using the
  // TabHandle values mapped by SessionMappedTabHandleFactory. Passing a
  // raw SessionID here will cause handle resolution to fail browser-side
  // when the WebUI requests tab upload.
  int32_t tab_handle_val = tab->GetHandle().raw_value();

  auto context = std::make_unique<SearchboxContextData::Context>();
  context->invocation_source =
      lens::LensOverlayInvocationSource::kOmniboxPageAction;
  auto tab_attachment = searchbox::mojom::TabAttachment::New();
  tab_attachment->tab_id = tab_handle_val;
  tab_attachment->title = base::UTF16ToUTF8(web_contents->GetTitle());
  tab_attachment->url = web_contents->GetLastCommittedURL();
  tab_attachment->source = searchbox::mojom::TabAttachmentSource::kAutoAdded;
  context->file_infos.push_back(
      searchbox::mojom::SearchContextAttachment::NewTabAttachment(
          std::move(tab_attachment)));
  searchbox_context_data->SetPendingContext(std::move(context));
#endif  // !BUILDFLAG(IS_ANDROID)
}

void OmniboxEditModel::OpenAiMode(AimActivation activation) {
  AutocompleteMatch current_match =
      CurrentMatchAndAlternateNavUrl(/*alternate_nav_url=*/nullptr);
  std::u16string query_text =
      AutocompleteMatch::IsSearchType(current_match.type)
          ? current_match.contents
          : u"";

  RecordAiModeMetrics(query_text, activation);

  if (GetAiModeButtonUiConfig(controller_)->id !=
      SearchEngineType::SEARCH_ENGINE_GOOGLE) {
    NavigateToThirdPartyAiMode(query_text);
    return;
  }

  if (ShouldOpenAimPopup(activation, current_match.type)) {
    // The AI Mode button opens the compose box in AI Mode; the "+" menu
    // doesn't.
    enter_aim_mode_ = activation != AimActivation::kContextMenu &&
                      omnibox::IsDynamicAimFulfillmentEnabledForOmnibox();
    controller_->popup_state_manager()->SetPopupState(OmniboxPopupState::kAim);
    return;
  }

  InitializeQueryContextualizerIfNeeded();

  if (query_contextualizer_) {
    NavigateToAiModeWithContextualizer(query_text);
  } else {
    // Fallback if contextualizer is not available (e.g. service is null).
    NavigateToAiModeWithoutContextualizer(query_text);
  }
}

void OmniboxEditModel::OpenLensSearch() {
  if (omnibox::kAskGLensChipRoute.Get()) {
    if (auto* client =
            autocomplete_controller()->autocomplete_provider_client()) {
      client->OpenLensOverlay(
          /*show=*/true,
          lens::LensOverlayInvocationSource::kOmniboxPopupButton);
    }
    if (view_) {
      base::AutoReset<bool> tmp(&in_revert_, true);
      view_->RevertAll();
    }
    return;
  }
  if (auto* provider =
          autocomplete_controller()->contextual_search_provider()) {
    OpenMatch(
        OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
        provider->CreateLensEntrypointMatch(autocomplete_controller()->input()),
        ui::mojom::WindowOpenDisposition::kCurrentTab, GURL(), std::u16string(),
        base::TimeTicks::Now());
  }
}

void OmniboxEditModel::OpenSelection(OmniboxPopupSelection selection,
                                     bool via_keyboard) {
  OpenSelection(selection, base::TimeTicks(),
                ui::mojom::WindowOpenDisposition::kCurrentTab, via_keyboard);
}

void OmniboxEditModel::OpenSelection(
    OmniboxPopupSelection selection,
    base::TimeTicks timestamp,
    ui::mojom::WindowOpenDisposition disposition,
    bool via_keyboard,
    const searchbox::AutocompleteSnapshot* snapshot) {
  controller_->StopAutocomplete(/*clear_result=*/false);

  base::UmaHistogramMicrosecondsTimes("Omnibox.InputToOpenSelection",
                                      base::TimeTicks::Now() - timestamp);

  // Check for AIM button focus state first, since it can have a line selection
  // of `kNoMatch`, which would otherwise be handled by the `AcceptInput` case
  // below.
  if (selection.state == OmniboxPopupSelection::LineState::kFocusedButtonAim) {
    OpenAiMode(via_keyboard ? AimActivation::kKeyboard
                            : AimActivation::kClickOrGesture);
    return;
  }
  // If the AIM page action was NOT activated, then make sure we still record
  // the appropriate AI Mode UMA metrics.
  RecordAiModeMetrics(/*query=*/u"", AimActivation::kNotActivated);

  // For Ctrl+Enter selections triggered via a WebUI searchbox, the event
  // bypasses `AcceptInput` and arrives here directly, so generate the ".com"
  // match here using the same rules `AcceptInput` applies.
  if (selection.state == OmniboxPopupSelection::LineState::kCtrlEnter &&
      autocomplete_controller()->history_url_provider()) {
    std::u16string text_for_desired_tld_navigation = input_.text();
    if (has_temporary_text_) {
      text_for_desired_tld_navigation = GetText();
    } else if (!user_input_in_progress()) {
      text_for_desired_tld_navigation = url_for_editing_;
    }

    AutocompleteInput generated_input;
    AutocompleteMatch url_match = searchbox::GenerateDotComMatch(
        controller_->client(), autocomplete_controller(), input_,
        text_for_desired_tld_navigation,
        has_temporary_text_ ? &current_match_ : nullptr, &generated_input);
    if (url_match.destination_url.is_valid()) {
      input_ = generated_input;
      // `url_match` isn't in the dropdown, so pass `kNoMatch` as `AcceptInput`
      // does. That logs `url_match` as the only match, instead of logging the
      // dropdown line that `selection` is on.
      OpenMatch(OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
                url_match, disposition, GURL(), std::u16string(), timestamp,
                snapshot);
      return;
    }
  }

  const AutocompleteResult& result =
      snapshot ? snapshot->result : autocomplete_controller()->result();
  if (selection.line >= result.size()) {
    AcceptInput(disposition, timestamp);
    return;
  }

  // Without a query, the keyword chip doesn't commit the omnibox, it's a
  // transient UI element leading to other normal omnibox selections. With a
  // query, the keyword chip does commit. But there's no keyword match to open
  // yet; generate one synchronously.
  if (selection.state == OmniboxPopupSelection::LineState::kKeywordMode) {
    if (is_keyword_selected() && !user_text_.empty()) {
      AutocompleteMatch keyword_match;
      GURL alternate_nav_url;
      controller_->client()->GetAutocompleteClassifier()->Classify(
          MaybePrependKeyword(user_text_), /*in_keyword_mode=*/true,
          /*allow_exact_keyword_match=*/true, GetPageClassification(),
          &keyword_match, &alternate_nav_url);
      if (keyword_match.destination_url.is_valid()) {
        OpenMatch(OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
                  keyword_match, disposition, alternate_nav_url,
                  std::u16string(), timestamp);
      }
    }
    return;
  }

  const AutocompleteMatch& match = result.match_at(selection.line);

  const AutocompleteInput& input = snapshot ? snapshot->input : input_;

  // Selecting a featured search match should enter keyword mode instead of
  // navigating to the suggestion.
  if (selection.state == OmniboxPopupSelection::LineState::kNormal &&
      AutocompleteMatch::IsFeaturedSearchType(match.type)) {
    if (IsStaleFeaturedAgentExtensionMatch(match)) {
      return;
    }
    ClearKeyword();
    SetPopupSelection(OmniboxPopupSelection(
        selection.line, OmniboxPopupSelection::LineState::kKeywordMode));
    AcceptKeyword(metrics::OmniboxEventProto::TAB);
    return;
  }

  if (selection.state ==
      OmniboxPopupSelection::LineState::kFocusedButtonThumbsUp) {
    UpdateFeedbackOnMatch(selection.line, FeedbackType::kThumbsUp);
  } else if (selection.state ==
             OmniboxPopupSelection::LineState::kFocusedButtonThumbsDown) {
    UpdateFeedbackOnMatch(selection.line, FeedbackType::kThumbsDown);
  } else if (selection.state ==
             OmniboxPopupSelection::LineState::kFocusedButtonRemoveSuggestion) {
    TryDeletingPopupLine(selection.line);
  } else if (selection.state ==
             OmniboxPopupSelection::LineState::kFocusedIphLink) {
    controller_->client()->OpenIphLink(match.iph_link_url);
  } else {
    // Open the match.
    GURL alternate_nav_url = AutocompleteResult::ComputeAlternateNavUrl(
        input, match,
        autocomplete_controller()->autocomplete_provider_client());
    OpenMatch(selection, match, disposition, alternate_nav_url,
              std::u16string(), timestamp, snapshot);
  }
}

void OmniboxEditModel::OpenCurrentSelection(
    base::TimeTicks timestamp,
    ui::mojom::WindowOpenDisposition disposition,
    bool via_keyboard) {
  if (popup_view_ && popup_view_->IsSelectionPopupControlled()) {
    // The webui popup handles its own selection state. Opening there might
    // result in a call back to the native code to open a specified selection
    // supported by native code. Any others not supported by the host may
    // be acted on directly in the webui logic.
    popup_view_->OpenCurrentSelection(disposition);
    return;
  }

  OpenSelection(popup_selection_, timestamp, disposition, via_keyboard);
}

bool OmniboxEditModel::IsStaleFeaturedAgentExtensionMatch(
    const AutocompleteMatch& match) const {
  return AutocompleteMatch::IsFeaturedAgentExtensionSearchType(match.type) &&
         !FeaturedSearchProvider::GetFeaturedAgentExtensionTemplateURL(
             match, controller_->client()->GetTemplateURLService(),
             autocomplete_controller()->autocomplete_provider_client());
}

void OmniboxEditModel::AcceptKeyword(
    OmniboxEventProto::KeywordModeEntryMethod entry_method) {
  TRACE_EVENT0("omnibox", "OmniboxEditModel::AcceptKeyword");

  if (controller_->IsPopupOpen()) {
    const AutocompleteResult& result = autocomplete_controller()->result();
    const size_t line = GetPopupSelection().line;
    if (line < result.size() &&
        IsStaleFeaturedAgentExtensionMatch(result.match_at(line))) {
      return;
    }
  }

  DCHECK(!keyword_.empty());

  controller_->StopAutocomplete(/*clear_result=*/false);

  SetKeywordInfo(KeywordState::kKeyword, keyword_, keyword_placeholder_,
                 entry_method);
  if (original_user_text_with_keyword_.empty()) {
    original_user_text_with_keyword_ = user_text_;
  }
  user_text_ = MaybeStripKeyword(user_text_);

  if (controller_->IsPopupOpen()) {
    OmniboxPopupSelection selection = GetPopupSelection();
    selection.state = OmniboxPopupSelection::LineState::kKeywordMode;
    SetPopupSelection(selection);
  } else {
    StartAutocomplete(true);
  }

  // When user text is empty (the user hasn't typed anything beyond the
  // keyword), the new text to show is whatever the newly-selected match in the
  // dropdown is.  When user text is not empty, however, we should make sure to
  // use the actual |user_text_| as the basis for the new text.  This ensures
  // that if the user types "<keyword><space>" and the default match would have
  // inline autocompleted a further string (e.g. because there's a past
  // multi-word search beginning with this keyword), the inline autocompletion
  // doesn't get filled in as the keyword search query text.
  //
  // We also treat tabbing into keyword mode like tabbing through the popup in
  // that we set |has_temporary_text_|, whereas pressing space is treated like
  // a new keystroke that changes the current match instead of overlaying it
  // with a temporary one.  This is important because rerunning autocomplete
  // after the user pressed space, which will have happened just before reaching
  // here, may have generated a new match, which the user won't actually see and
  // which we don't want to switch back to when exiting keyword mode; see
  // comments in ClearKeyword().

  if (view_) {
    view_->OnTemporaryTextMaybeChanged(user_text_, {}, !has_temporary_text_,
                                       true);
    // Don't rerun autocomplete on tab. Tab is a navigation key, like arrowing
    // through the popup; replacing the matches would prevent tabbing back or
    // through. Space & click entries will rerun autocomplete to avoid showing
    // stale results and reflect the user's intentional input change or keyword
    // entry.
    if (!user_text_.empty() && entry_method != OmniboxEventProto::TAB) {
      view_->UpdatePopup();
    }
  }

  base::RecordAction(base::UserMetricsAction("AcceptedKeywordHint"));
  const TemplateURL* turl =
      controller_->client()->GetTemplateURLService()->GetTemplateURLForKeyword(
          keyword_);
  EmitEnteredKeywordModeHistogram(entry_method, turl, !user_text_.empty());
}

void OmniboxEditModel::AcceptTemporaryTextAsUserText() {
  InternalSetUserText(GetText());
  has_temporary_text_ = false;

  if (user_input_in_progress_ || !in_revert_) {
    controller_->client()->OnInputStateChanged();
  }
}

void OmniboxEditModel::AcceptInlineAutocompletionAsUserText() {
  if (!user_input_in_progress_ || has_temporary_text_ ||
      inline_autocompletion_.empty()) {
    return;
  }
  InternalSetUserText(user_text_ + inline_autocompletion_);
  // Update the view to the accepted text and collapse the selection to the end.
  if (view_) {
    view_->SetWindowTextAndCaretPos(user_text_, user_text_.length(),
                                    /*update_popup=*/false,
                                    /*notify_text_changed=*/false);
  }
  controller_->client()->OnInputStateChanged();
}

void OmniboxEditModel::ClearPopupSelection() {
  const OmniboxPopupSelection no_match(
      OmniboxPopupSelection::kNoMatch,
      OmniboxPopupSelection::LineState::kNormal);
  if (popup_selection_ == no_match && !has_temporary_text_ &&
      inline_autocompletion_.empty()) {
    return;
  }
  popup_selection_ = no_match;
  has_temporary_text_ = false;
  // Pass the current keyword state, so keyword mode is kept.
  OnPopupDataChanged(/*temporary_text=*/std::u16string(),
                     /*is_temporary_text=*/false,
                     /*inline_autocompletion=*/std::u16string(), keyword_,
                     keyword_placeholder_, keyword_state_,
                     /*additional_text=*/std::u16string(),
                     /*new_match=*/AutocompleteMatch());
}

void OmniboxEditModel::ClearKeyword() {
  if (!is_keyword_selected() || !view_) {
    return;
  }

  TRACE_EVENT0("omnibox", "OmniboxEditModel::ClearKeyword");
  controller_->StopAutocomplete(/*clear_result=*/false);

  // While we're always in keyword mode upon reaching here, sometimes we've just
  // toggled in via space or tab, and sometimes we're on a non-toggled line
  // (usually because the user has typed a search string).  Keep track of the
  // difference, as we'll need it below. `popup_view_` may be nullptr in tests.
  bool was_toggled_into_keyword_mode =
      popup_view_ && GetPopupSelection().state ==
                         OmniboxPopupSelection::LineState::kKeywordMode;

  bool entry_by_tab = keyword_mode_entry_method_ == OmniboxEventProto::TAB;

  controller_->ClearPopupKeywordMode();

  // There are several possible states we could have been in before the user hit
  // backspace or shift-tab to enter this function:
  // (1) was_toggled_into_keyword_mode == false, entry_by_tab == false
  //     The user typed a further key after being in keyword mode already, e.g.
  //     "google.com f".
  // (2) was_toggled_into_keyword_mode == false, entry_by_tab == true
  //     The user tabbed away from a dropdown entry in keyword mode, then tabbed
  //     back to it, e.g. "google.com f<tab><shift-tab>".
  // (3) was_toggled_into_keyword_mode == true, entry_by_tab == false
  //     The user had just typed space to enter keyword mode, e.g.
  //     "google.com ".
  // (4) was_toggled_into_keyword_mode == true, entry_by_tab == true
  //     The user had just typed tab to enter keyword mode, e.g.
  //     "google.com<tab>" or "google.com f<tab>".
  //
  // For states 1-3, we can safely handle the exit from keyword mode by using
  // OnBefore/AfterPossibleChange() to do a complete state update of all
  // objects.  However, with state 4, if we do this, and if the user had tabbed
  // into keyword mode on a line in the middle of the dropdown instead of the
  // first line, then the state update will rerun autocompletion and reset the
  // whole dropdown, and end up with the first line selected instead, instead of
  // just "undoing" the keyword mode entry on the non-first line.  So in this
  // case we simply reset `keyword_state_` to `kHint` and update the window
  // text.
  //
  // You might wonder why we don't simply do this in all cases.  In states 1-2,
  // getting out of keyword mode likely shouldn't put us in keyword hint mode;
  // if the user typed "google.com f" and then put the cursor before 'f' and hit
  // backspace, the resulting text would be "google.comf", which is unlikely to
  // be a keyword.  Unconditionally putting things back in keyword hint mode is
  // going to lead to internally inconsistent state, and possible future
  // crashes.  State 3 is more subtle; here we need to do the full state update
  // because before entering keyword mode to begin with, we will have re-run
  // autocomplete in ways that can produce surprising results if we just switch
  // back out of keyword mode.  For example, if a user has a keyword named "x",
  // an inline-autocompletable history site "xyz.com", and a lower-ranked
  // inline-autocompletable search "x y", then typing "x" will inline-
  // autocomplete to "xyz.com", hitting space will toggle into keyword mode, but
  // then hitting backspace could wind up with the default match as the "x y"
  // search, which feels bizarre.
  if (was_toggled_into_keyword_mode && entry_by_tab) {
    // State 4 above.
    SetKeywordInfo(KeywordState::kHint, keyword_, keyword_placeholder_,
                   OmniboxEventProto::INVALID);
    // Restore `user_text_` too since, unlike states 1-3, this path doesn't go
    // through `OnAfterPossibleChange()`.
    const std::u16string prefix =
        keyword_ + (view_->GetText().empty() ? u"" : u" ");
    const std::u16string window_text = prefix + view_->GetText();
    const size_t caret_pos =
        std::min(window_text.length(),
                 prefix.length() + view_->GetSelectionBounds().end());
    user_text_ = original_user_text_with_keyword_;
    original_user_text_with_keyword_.clear();
    view_->SetWindowTextAndCaretPos(window_text, caret_pos, false, true);
    // TODO (manukh): Exiting keyword mode in this case will not restore
    // the omnibox additional text. E.g., if before entering keyword mode, the
    // location bar displays 'google.com | (Google)', after entering (via tab)
    // and leaving keyword mode, it will display 'google.com' leaving keyword
    // mode, it will only display 'Google.com'.
  } else {
    // States 1-3 above.
    view_->OnBeforePossibleChange();
    // Add a space after the keyword to allow the user to continue typing
    // without re-enabling keyword mode.  The common case is state 3, where
    // the user entered keyword mode unintentionally, so backspacing
    // immediately out of keyword mode should keep the space.  In states 1 and
    // 2, having the space is "safer" behavior.  For instance, if the user types
    // "google.com f" or "google.com<tab>f" in the omnibox, moves the cursor to
    // the left, and presses backspace to leave keyword mode (state 1), it's
    // better to have the space because it may be what the user wanted.  The
    // user can easily delete it.  On the other hand, if there is no space and
    // the user wants it, it's more work to add because typing the space will
    // enter keyword mode, which then the user would have to leave again.

    // If we entered keyword mode in a special way like using a keyboard
    // shortcut or typing a question mark in a blank omnibox, don't restore the
    // keyword.  Instead, restore the question mark iff the user originally
    // typed one.
    std::u16string prefix;
    if (keyword_mode_entry_method_ == OmniboxEventProto::QUESTION_MARK) {
      prefix = u"?";
    } else if (keyword_mode_entry_method_ !=
               OmniboxEventProto::KEYBOARD_SHORTCUT) {
      prefix = keyword_ + u" ";
    }

    SetKeywordInfo(KeywordState::kNone, u"", u"", OmniboxEventProto::INVALID);
    if (view_) {
      view_->OnKeywordPlaceholderTextChange();
    }

    view_->SetWindowTextAndCaretPos(prefix + view_->GetText(), prefix.length(),
                                    false, false);

    view_->OnAfterPossibleChange(false);
  }
}

void OmniboxEditModel::SetKeywordInfo(
    KeywordState keyword_state,
    const std::u16string& keyword,
    const std::u16string& keyword_placeholder,
    metrics::OmniboxEventProto::KeywordModeEntryMethod
        keyword_mode_entry_method) {
  // Entry should be valid iff in keyword mode.
  CHECK_EQ(keyword_state == KeywordState::kKeyword,
           keyword_mode_entry_method !=
               metrics::OmniboxEventProto_KeywordModeEntryMethod_INVALID);
  // `keyword` should be populated iff in keyword or hint mode.
  CHECK_EQ(keyword_state == KeywordState::kNone, keyword.empty());

  keyword_state_ = keyword_state;
  keyword_ = keyword;
  keyword_placeholder_ = keyword_placeholder;
  keyword_mode_entry_method_ = keyword_mode_entry_method;
}

void OmniboxEditModel::ClearAdditionalText() {
  TRACE_EVENT0("omnibox", "OmniboxEditModel::ClearAdditionalText");
  if (view_) {
    view_->SetAdditionalText(std::u16string());
  }
}

bool OmniboxEditModel::AcceptAdditionalText() {
  if (!view_) {
    return false;
  }

  // If moving the cursor within the text or accepting inline autocompletion,
  // then don't also accept additional text.
  const gfx::Range selection = view_->GetSelectionBounds();
  if (has_temporary_text_ || suppress_default_match_autocompletion_ ||
      !inline_autocompletion_.empty() || !selection.is_empty() ||
      selection.end() != user_text_.size() ||
      current_match_.additional_text.empty() ||
      current_match_.fill_into_edit.empty()) {
    return false;
  }

  // Replace the omnibox text with the `fill_into_edit`. That's similar to the
  // `additional_text`, but it's unelided and consistent with arrowing through
  // matches.
  const std::u16string text = current_match_.fill_into_edit;
  SetUserTextKeepingMatches(text);
  view_->SetWindowTextAndCaretPos(text, text.size(), /*update_popup=*/false,
                                  /*notify_text_changed=*/true);
  return true;
}

void OmniboxEditModel::SetUserTextKeepingMatches(const std::u16string& text) {
  // Stop running autocompletion to avoid updating the matches, and don't rerun
  // it, so the matches don't change.
  controller_->StopAutocomplete(/*clear_result=*/false);
  InternalSetUserText(text);
  suppress_default_match_autocompletion_ = true;
}

void OmniboxEditModel::OnSetFocus(bool control_down) {
  TRACE_EVENT0("omnibox", "OmniboxEditModel::OnSetFocus");
  metrics_tracker_.FocusChanged(true);

  // If the omnibox lost focus while the caret was hidden and then regained
  // focus, OnSetFocus() is called and should restore visibility. Note that
  // focus can be regained without an accompanying call to
  // OmniboxView::SetFocus(), e.g. by tabbing in.
  SetFocusState(OMNIBOX_FOCUS_VISIBLE, OMNIBOX_FOCUS_CHANGE_EXPLICIT);
  // On focusing the omnibox, if the ctrl key is pressed, we don't want to
  // trigger ctrl-enter behavior unless it is released and re-pressed. For
  // example, if the user presses ctrl-l to focus the omnibox.
  control_key_state_ =
      control_down ? ControlKeyState::kDownAndConsumed : ControlKeyState::kUp;

  if (user_input_in_progress_ || !in_revert_) {
    controller_->client()->OnInputStateChanged();
  }

  if (omnibox_feature_configs::HappinessTrackingSurveyForOmniboxOnFocusZps::
          Get()
              .enabled) {
    controller_->client()->MaybeShowOnFocusHatsSurvey(
        autocomplete_controller()->autocomplete_provider_client());
  }
}

void OmniboxEditModel::StartZeroSuggestRequest(
    bool user_clobbered_permanent_text) {
  // In Full WebUI mode, the WebUI searchbox manages zero-suggest queries
  // directly via `SearchboxHandler`.
  if (view_ && view_->IsFullWebUIOmnibox()) {
    return;
  }

  // Early exit if a query is already in progress or the popup is already open.
  // This is what allows this method to be called multiple times in multiple
  // code locations without harm.
  if (!autocomplete_controller()->done() || controller_->IsPopupOpen()) {
    return;
  }

  // Early exit if the page has not loaded yet, so we don't annoy users.
  if (!controller_->client()->CurrentPageExists()) {
    return;
  }

  // Early exit if the user already has a navigation or search query in mind.
  if (user_input_in_progress_ && !user_clobbered_permanent_text) {
    return;
  }

  TRACE_EVENT0("omnibox", "OmniboxEditModel::StartZeroSuggestRequest");

  // Send the textfield contents exactly as-is, as otherwise the verbatim
  // match can be wrong. The full page URL is anyways in set_current_url().
  // Don't attempt to use https as the default scheme for these requests.
  input_ = AutocompleteInput(
      GetText(), GetPageClassification(),
      controller_->client()->GetSchemeClassifier(),
      /*should_use_https_as_default_scheme=*/false,
      controller_->client()->GetHttpsPortForTesting(),
      controller_->client()->IsUsingFakeHttpsForHttpsUpgradeTesting());
  input_.set_current_url(controller_->client()->GetURL());
  input_.set_current_title(controller_->client()->GetTitle());
  input_.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);
  // Set the lens overlay suggest inputs, if available.
  if (std::optional<lens::proto::LensOverlaySuggestInputs> suggest_inputs =
          controller_->client()->GetLensOverlaySuggestInputs()) {
    input_.set_lens_overlay_suggest_inputs(*suggest_inputs);
  }
  controller_->StartAutocomplete(input_);
}

void OmniboxEditModel::SetCaretVisibility(bool visible) {
  // Caret visibility only matters if the omnibox has focus.
  if (focus_state_ != OMNIBOX_FOCUS_NONE) {
    SetFocusState(visible ? OMNIBOX_FOCUS_VISIBLE : OMNIBOX_FOCUS_INVISIBLE,
                  OMNIBOX_FOCUS_CHANGE_EXPLICIT);
  }
}

void OmniboxEditModel::ConsumeCtrlKey() {
  if (control_key_state_ == ControlKeyState::kDown) {
    control_key_state_ = ControlKeyState::kDownAndConsumed;
  }
}

void OmniboxEditModel::OnWillKillFocus() {
  if (user_input_in_progress_ || !in_revert_) {
    controller_->client()->OnInputStateChanged();
  }
}

void OmniboxEditModel::OnKillFocus() {
  TRACE_EVENT0("omnibox", "OmniboxEditModel::OnKillFocus");
  metrics_tracker_.FocusChanged(false);
  SetFocusState(OMNIBOX_FOCUS_NONE, OMNIBOX_FOCUS_CHANGE_EXPLICIT);
  paste_state_ = PasteState::kNone;
  control_key_state_ = ControlKeyState::kUp;
#if BUILDFLAG(IS_WIN)
  if (view_) {
    view_->HideImeIfNeeded();
  }
#endif
}

bool OmniboxEditModel::OnEscapeKeyPressed() {
  const char* kOmniboxEscapeHistogramName = "Omnibox.Escape";

  // If there is temporary text (i.e. a non default suggestion is selected),
  // revert it.
  if (has_temporary_text_) {
    base::UmaHistogramEnumeration(kOmniboxEscapeHistogramName,
                                  OmniboxEscapeAction::kRevertTemporaryText);
    RevertTemporaryTextAndPopup();
    return true;
  }

  // We do not clear the pending entry from the omnibox when a load is first
  // stopped.  If the user presses Escape while stopped, whether editing or not,
  // we clear it.
  if (controller_->client()->CurrentPageExists() &&
      !controller_->client()->IsLoading()) {
    controller_->client()->DiscardNonCommittedNavigations();
    if (view_) {
      view_->Update();
    }
  }

  // Close the popup if it's open.
  if (controller_->IsPopupOpen()) {
    base::UmaHistogramEnumeration(kOmniboxEscapeHistogramName,
                                  OmniboxEscapeAction::kClosePopup);
#if !BUILDFLAG(IS_ANDROID)
    if (auto* popup_closer = controller_->client()->GetOmniboxPopupCloser()) {
      popup_closer->CloseWithReason(
          omnibox::PopupCloseReason::kEscapeKeyPressed);
    }
#endif
    return true;
  }

  // Unconditionally revert/select all.  This ensures any popup, whether due to
  // normal editing or ZeroSuggest, is closed, and the full text is selected.
  // This in turn allows the user to use escape to quickly select all the text
  // for ease of replacement, and matches other browsers.
  bool user_input_was_in_progress = user_input_in_progress_;
  // TODO(crbug.com/40230336): If the popup was open, `user_input_in_progress_`
  //  *should* also be true; checking `user_text_` in the DCHECK below, and
  //  checking `popup_was_open` in the if predicate below *should* be
  //  unnecessary. However, that's not always the case (see
  //  `user_input_in_progress_` comment in the header).
  if (view_) {
    view_->RevertAll();
    view_->SelectAll(true);
  }

  if (user_input_was_in_progress) {
    base::UmaHistogramEnumeration(kOmniboxEscapeHistogramName,
                                  OmniboxEscapeAction::kClearUserInput);
    // If the user was in the midst of editing, don't cancel any underlying page
    // load.  This doesn't match IE or Firefox, but seems more correct.  Note
    // that we do allow the page load to be stopped in the case where
    // ZeroSuggest was visible; this is so that it's still possible to focus the
    // address bar and hit escape once to stop a load even if the address being
    // loaded triggers the ZeroSuggest popup.
    return true;
  }

  // Blur the omnibox and focus the web contents.
  base::UmaHistogramEnumeration(kOmniboxEscapeHistogramName,
                                OmniboxEscapeAction::kBlur);
  controller_->client()->FocusWebContents();
  return true;
}

void OmniboxEditModel::OnControlKeyChanged(bool pressed) {
  if (pressed == (control_key_state_ == ControlKeyState::kUp)) {
    control_key_state_ =
        pressed ? ControlKeyState::kDown : ControlKeyState::kUp;
  }
}

void OmniboxEditModel::OnPaste() {
  UMA_HISTOGRAM_COUNTS_1M("Omnibox.Paste", 1);
  paste_state_ = PasteState::kPasting;
}

void OmniboxEditModel::OnUpOrDownPressed(bool down, bool page) {
  const auto direction = down ? OmniboxPopupSelection::Direction::kForward
                              : OmniboxPopupSelection::Direction::kBackward;
  const auto step = page ? OmniboxPopupSelection::Step::kAllLines
                         : OmniboxPopupSelection::Step::kWholeLine;

  if (popup_view_ && popup_view_->IsSelectionPopupControlled()) {
    const OmniboxPopupSelection old_selection = GetPopupSelection();
    OmniboxPopupSelection new_selection = old_selection.GetNextSelection(
        autocomplete_controller()->input(), autocomplete_controller()->result(),
        controller_->client()->GetTemplateURLService(),
        view_->AimButtonVisible(), direction, step);
    // Pass through to native step if this is a keyword mode transition because
    // the popup does not yet support keyword mode.
    if (new_selection.state != OmniboxPopupSelection::LineState::kKeywordMode) {
      popup_view_->StepSelection(direction, step);
      return;
    }
  }

  StepPopupSelection(direction, step);
}

void OmniboxEditModel::OnTabPressed(bool shift) {
  const OmniboxPopupSelection::Direction direction =
      shift ? OmniboxPopupSelection::Direction::kBackward
            : OmniboxPopupSelection::Direction::kForward;
  const OmniboxPopupSelection::Step step =
      OmniboxPopupSelection::Step::kStateOrLine;

  if (popup_view_ && popup_view_->IsSelectionPopupControlled()) {
    const OmniboxPopupSelection old_selection = GetPopupSelection();
    OmniboxPopupSelection new_selection = old_selection.GetNextSelection(
        autocomplete_controller()->input(), autocomplete_controller()->result(),
        controller_->client()->GetTemplateURLService(),
        view_->AimButtonVisible(), direction, step);
    // Pass through to native step if this is a keyword mode transition because
    // the popup does not yet support keyword mode.
    if (new_selection.state != OmniboxPopupSelection::LineState::kKeywordMode) {
      popup_view_->StepSelection(direction, step);
      return;
    }
  }

  StepPopupSelection(direction, step);
}

bool OmniboxEditModel::OnSpacePressed() {
  if (!AllowKeywordSpaceTriggering()) {
    return false;
  }
  if (keyword_.empty() && input_.cursor_position() == input_.text().length()) {
    // Keywords can now be accessed anywhere in the match list. If one is
    // found on an instant keyword match, select and accept it.
    const AutocompleteResult& result = autocomplete_controller()->result();
    const TemplateURLService* template_url_service =
        controller_->client()->GetTemplateURLService();
    for (size_t i = 0; i < result.size(); i++) {
      const AutocompleteMatch& match = result.match_at(i);
      if (IsStaleFeaturedAgentExtensionMatch(match)) {
        continue;
      }
      const bool matches_keyword =
          AutocompleteMatch::IsFeaturedAgentExtensionSearchType(match.type)
              ? base::i18n::ToLower(input_.text()) == match.keyword
              : input_.text() == match.keyword;
      if (matches_keyword && match.HasInstantKeyword(template_url_service)) {
        SetPopupSelection(OmniboxPopupSelection(i));
        AcceptKeyword(metrics::OmniboxEventProto::SPACE_AT_END);
        return true;
      }
    }
  }
  return false;
}

void OmniboxEditModel::OnNavigationLikely(
    size_t line,
    NavigationPredictor navigation_predictor) {
  if (autocomplete_controller()->result().empty()) {
    return;
  }

  if (line == OmniboxPopupSelection::kNoMatch) {
    return;
  }

  if (line >= autocomplete_controller()->result().size()) {
    return;
  }

  controller_->client()->OnNavigationLikely(
      line, autocomplete_controller()->result().match_at(line),
      navigation_predictor);
}

void OmniboxEditModel::NotifyObserversCharTyped(base::TimeTicks timestamp) {
  observers_.Notify(&Observer::OnCharTyped, timestamp);
}

void OmniboxEditModel::OnPopupDataChanged(
    const std::u16string& temporary_text,
    bool is_temporary_text,
    const std::u16string& inline_autocompletion,
    const std::u16string& keyword,
    const std::u16string& keyword_placeholder,
    KeywordState keyword_state,
    const std::u16string& additional_text,
    const AutocompleteMatch& new_match) {
  current_match_ = new_match;
  // When keyword mode is entered, the `user_text_` is stripped of its keyword.
  // It must be restored when leaving keyword mode by reverting to the default
  // selection. E.g. when the user entered keyword mode (either on the default
  // or on a non-default match), selects a non-default match, then selects the
  // default match.
  if (!original_user_text_with_keyword_.empty() && !is_temporary_text &&
      !is_keyword_selected(keyword_state)) {
    user_text_ = original_user_text_with_keyword_;
    original_user_text_with_keyword_.clear();
  }

  // Update keyword/hint-related local state.
  // `keyword_state_changed` is misleading. There are cases where it is false
  // even though keyword state changes.
  // TODO(b/509630597) It's unclear if this mismatch between
  // `keyword_state_changed` and whether keyword state actually changed is
  // intentional or bugs/oversights.
  // old state   -> new state         | keyword_state_changed:
  // --------------------------------------------------------------------------
  // hint        -> hint              | false
  // hint        -> keyword           | true
  // hint        -> no keyword        | false even though keyword state changed
  // hint        -> different hint    | true
  // hint        -> different keyword | true
  // keyword     -> hint              | true
  // keyword     -> keyword           | false
  // keyword     -> no keyword        | false even though keyword state changed
  // keyword     -> different hint    | true
  // keyword     -> different keyword | true
  // no keyword  -> hint              | true
  // no keyword  -> keyword           | false even though keyword state changed
  // no keyword  -> no keyword        | false
  bool keyword_state_changed =
      (keyword_ != keyword) ||
      (is_keyword_hint() != is_keyword_hint(keyword_state) && !keyword.empty());
  if (keyword_state_changed) {
    metrics::OmniboxEventProto::KeywordModeEntryMethod entry_method =
        keyword_mode_entry_method_;
    if (!is_keyword_selected(keyword_state)) {
      // We've left keyword mode, so align the entry method field with that.
      entry_method = OmniboxEventProto::INVALID;
    } else if (!is_keyword_selected()) {
      // Since we entered keyword mode, record the reason. Note that we don't do
      // this simply because the keyword changes, since the user never left
      // keyword mode. This is called when arrowing to a in-keyword mode
      // suggestion. Since keyword entry was already logged when initially
      // creating the in-keyword suggestion, don't re-log
      // `EmitEnteredKeywordModeHistogram()`. This is inconsistent with other
      // keyword re-entry methods that do
      // re-log`EmitEnteredKeywordModeHistogram()`. This also means keyword
      // histograms logged before and after this point for this keyword will
      // have different `keyword_mode_entry_method_` slices.
      entry_method = OmniboxEventProto::SELECT_SUGGESTION;
    }
    SetKeywordInfo(keyword_state, keyword, keyword_placeholder, entry_method);
    if (view_) {
      view_->OnKeywordPlaceholderTextChange();
    }
  }

  // Handle changes to temporary text.
  if (is_temporary_text) {
    const bool save_original_selection = !has_temporary_text_;
    if (save_original_selection) {
      // Save the original selection and URL so it can be reverted later.
      has_temporary_text_ = true;
      inline_autocompletion_.clear();
      if (view_) {
        view_->OnInlineAutocompleteTextCleared();
      }
    }
    // Arrowing around the popup cancels control-enter.
    ConsumeCtrlKey();
    // Now things are a bit screwy: the desired_tld has changed, but if we
    // update the popup, the new order of entries won't match the old, so the
    // user's selection gets screwy; and if we don't update the popup, and the
    // user reverts, then the selected item will be as if control is still
    // pressed, even though maybe it isn't any more.  There is no obvious
    // right answer here :(

    if (view_) {
      view_->OnTemporaryTextMaybeChanged(
          MaybeStripKeyword(temporary_text), current_match_,
          save_original_selection && original_user_text_with_keyword_.empty(),
          true);
    }
    return;
  }

  inline_autocompletion_ = inline_autocompletion;
  if (inline_autocompletion_.empty() && view_) {
    view_->OnInlineAutocompleteTextCleared();
  }

  const std::u16string& user_text =
      user_input_in_progress_ ? user_text_ : input_.text();
  if (keyword_state_changed && is_keyword_selected() &&
      inline_autocompletion_.empty()) {
    // If we reach here, the user most likely entered keyword mode by inserting
    // a space between a keyword name and a search string (as pressing space or
    // tab after the keyword name alone would have been be handled in
    // `ShouldAcceptKeywordAfterInsertingSpaceAtEnd()` by calling
    // `AcceptKeyword()`, which won't reach here).  In this case, we don't want
    // to call `OnInlineAutocompleteTextMaybeChanged()` as normal, because that
    // will correctly change the text (to the search string alone) but move the
    // caret to the end of the string; instead we want the caret at the start of
    // the search string since that's where it was in the original input.  So we
    // set the text and caret position directly.
    //
    // It may also be possible to reach here if we're reverting from having
    // temporary text back to a default match that's a keyword search, but in
    // that case the `RevertTemporaryTextAndPopup()` call below will reset the
    // caret or selection correctly so the caret positioning we do here won't
    // matter.
    if (view_) {
      view_->SetWindowTextAndCaretPos(user_text, 0, false, true);
    }
  } else {
    if (view_) {
      view_->OnInlineAutocompleteTextMaybeChanged(user_text,
                                                  inline_autocompletion_);
      view_->SetAdditionalText(additional_text);
    }
  }
  // We need to invoke OnChanged in case the destination url changed (as could
  // happen when control is toggled).
  OnChanged();
}

bool OmniboxEditModel::OnAfterPossibleChange(
    const OmniboxView::StateChanges& state_changes,
    bool allow_keyword_ui_change) {
  // Update the paste state as appropriate: if we're just finishing a paste
  // that replaced all the text, preserve that information; otherwise, if we've
  // made some other edit, clear paste tracking.
  if (paste_state_ == PasteState::kPasting) {
    paste_state_ = PasteState::kPasted;
    GURL url = GURL(*state_changes.new_text);
    if (url.is_valid()) {
      controller_->client()->OnUserPastedInOmniboxResultingInValidURL();
    }
  } else if (state_changes.text_differs) {
    paste_state_ = PasteState::kNone;
  }

  if (state_changes.text_differs || state_changes.selection_differs) {
    // Restore caret visibility whenever the user changes text or selection in
    // the omnibox.
    SetFocusState(OMNIBOX_FOCUS_VISIBLE, OMNIBOX_FOCUS_CHANGE_TYPING);
  }

  // When the user performs an action with the ctrl key pressed down, we assume
  // the ctrl key was intended for that action. If they then press enter without
  // releasing the ctrl key, we prevent "ctrl-enter" behavior.
  ConsumeCtrlKey();

  // If the user text does not need to be changed, return now, so we don't
  // change any other state, lest arrowing around the omnibox do something like
  // reset `just_deleted_text_`. Modifying the selection accepts any inline
  // autocompletion, which results in a user text change.
  if (!state_changes.text_differs &&
      (!state_changes.selection_differs || inline_autocompletion_.empty())) {
    if (state_changes.keyword_differs && view_) {
      // We won't need the below logic for creating a keyword by a space at the
      // end or in the middle, or by typing a '?', but we do need to update the
      // popup view because the keyword can change without the text changing,
      // for example when the keyword is "youtube.com" and the user presses
      // ctrl-k to change it to "google.com", or if the user text is empty and
      // the user presses backspace.
      view_->UpdatePopup();
    }
    return state_changes.keyword_differs;
  }

  InternalSetUserText(*state_changes.new_text);
  has_temporary_text_ = false;
  just_deleted_text_ = state_changes.just_deleted_text;

  const bool no_selection = state_changes.new_selection.is_empty();

  // Update the popup for the change, in the process changing to keyword mode
  // if the user hit space in mid-string after a keyword.
  // `allow_exact_keyword_match_` will be used by `StartAutocomplete()`, which
  // will be called by `view_->UpdatePopup()`; so after that returns we can
  // safely reset this flag.
  allow_exact_keyword_match_ =
      state_changes.text_differs && allow_keyword_ui_change &&
      !state_changes.just_deleted_text && no_selection &&
      ShouldAcceptKeywordAfterInsertingSpaceInMiddle(
          *state_changes.old_text, user_text_,
          state_changes.new_selection.start());
  if (view_) {
    view_->UpdatePopup();
  }
  if (allow_exact_keyword_match_) {
    if (is_keyword_selected()) {
      SetKeywordInfo(keyword_state_, keyword_, keyword_placeholder_,
                     OmniboxEventProto::SPACE_IN_MIDDLE);
      const TemplateURL* turl = controller_->client()
                                    ->GetTemplateURLService()
                                    ->GetTemplateURLForKeyword(keyword_);
      EmitEnteredKeywordModeHistogram(OmniboxEventProto::SPACE_IN_MIDDLE, turl,
                                      !user_text_.empty());
    }
    allow_exact_keyword_match_ = false;
  }

  if (!state_changes.text_differs || !allow_keyword_ui_change ||
      (state_changes.just_deleted_text && no_selection) ||
      is_keyword_selected() || paste_state_ != PasteState::kNone) {
    return true;
  }

  // If the user input a "?" at the beginning of the text, put them into
  // keyword mode for their default search provider.
  if (state_changes.new_selection.start() == 1 && user_text_[0] == '?') {
    EnterKeywordModeForDefaultSearchProvider(OmniboxEventProto::QUESTION_MARK);
    return false;
  }

  if (state_changes.new_selection.start() != user_text_.size()) {
    return true;
  }

  // Change to keyword mode if the user is now pressing space after a keyword
  // name. If this is the case, then even if there was no keyword hint when we
  // entered this function (e.g. if the user has used space to replace some
  // selected text that was adjoined to this keyword), there will be one now
  // because of the call to `UpdatePopup()` above; so it's safe for
  // `ShouldAcceptKeywordAfterInsertingSpaceAtEnd()` to look at `keyword_` and
  // `keyword_state_` to determine what keyword, if any, is applicable.
  //
  // If `ShouldAcceptKeywordAfterInsertingSpaceAtEnd()` accepts the keyword and
  // returns true, that will have updated our state already, so in that case we
  // don't also return true from this function.
  if (ShouldAcceptKeywordAfterInsertingSpaceAtEnd(user_text_)) {
    AcceptKeyword(OmniboxEventProto::SPACE_AT_END);
    return true;
  }
  return false;
}

// TODO(beaudoin): Merge OnPopupDataChanged with this method once the popup
// handling has completely migrated to omnibox_controller.
void OmniboxEditModel::OnCurrentMatchChanged() {
  has_temporary_text_ = false;

  DCHECK(autocomplete_controller()->result().default_match());
  const AutocompleteMatch& match =
      *autocomplete_controller()->result().default_match();

  // We store `keyword` and `keyword_state` in temporary variables since
  // OnPopupDataChanged use their previous state to detect changes.
  KeywordState keyword_state;
  std::u16string keyword;
  std::u16string keyword_placeholder;
  TemplateURLService* service = controller_->client()->GetTemplateURLService();
  match.GetKeywordUiState(service, &keyword_state, &keyword,
                          &keyword_placeholder);

  if (!is_keyword_selected() && is_keyword_selected(keyword_state)) {
    // We just entered keyword mode, so remove the keyword from the input.
    // We don't call MaybeStripKeyword, as we haven't yet updated our internal
    // state (keyword_ and keyword_state_), and MaybeStripKeyword checks this.
    user_text_ =
        AutocompleteInput::SplitReplacementStringFromInput(user_text_, false);
    original_user_text_with_keyword_.clear();
  }

  // Update the popup selection before calling `OnPopupDataChanged()` because
  // `OnPopupDataChanged()` triggers `GetInfoForCurrentText()` which uses the
  // popup selection to retrieve the match. If the result set has shrunk, the
  // old selection index might be out of bounds.
  UpdatePopupSelectionOnResultChanged();

  // OnPopupDataChanged() resets OmniboxController's |current_match_| early
  // on.  Therefore, copy match.inline_autocompletion to a temp to preserve
  // its value across the entire call.
  OnPopupDataChanged(
      std::u16string(),
      /*is_temporary_text=*/false,
      suppress_default_match_autocompletion_ ? std::u16string()
                                             : match.inline_autocompletion,
      keyword, keyword_placeholder, keyword_state,
      suppress_default_match_autocompletion_ ? std::u16string()
                                             : match.additional_text,
      match);

  // Notify observers after the match has been safely copied to |current_match_|
  // in OnPopupDataChanged(). This prevents use-after-free if observers
  // invalidate the autocomplete results. See https://crbug.com/462736555.
  observers_.Notify(&Observer::OnContentsChanged);
}

// static
const char OmniboxEditModel::kCutOrCopyAllTextHistogram[] =
    "Omnibox.CutOrCopyAllText";

void OmniboxEditModel::SetAccessibilityLabel(const AutocompleteMatch& match) {
  if (view_) {
    view_->SetAccessibilityLabel(view_->GetText(), match, true);
  }
}

void OmniboxEditModel::InternalSetUserText(std::u16string text) {
  user_text_ = std::move(text);
  original_user_text_with_keyword_.clear();
  just_deleted_text_ = false;
  inline_autocompletion_.clear();
  if (view_) {
    view_->OnInlineAutocompleteTextCleared();
  }
}

std::u16string OmniboxEditModel::MaybeStripKeyword(
    const std::u16string& text) const {
  return is_keyword_selected()
             ? AutocompleteInput::SplitReplacementStringFromInput(text, false)
             : text;
}

std::u16string OmniboxEditModel::MaybePrependKeyword(
    const std::u16string& text) const {
  return is_keyword_selected() ? keyword_ + u' ' + text : text;
}

void OmniboxEditModel::GetInfoForCurrentText(AutocompleteMatch* match,
                                             GURL* alternate_nav_url) const {
  DCHECK(match);

  // If there's a query in progress or the popup is open, pick out the default
  // match or selected match, if there is one.
  bool found_match_for_text = false;
  if (!autocomplete_controller()->done() || controller_->IsPopupOpen()) {
    if (!autocomplete_controller()->done() &&
        autocomplete_controller()->result().default_match()) {
      // The user cannot have manually selected a match, or the query would have
      // stopped. So the default match must be the desired selection.
      *match = *autocomplete_controller()->result().default_match();
      found_match_for_text = true;
    } else if (controller_->IsPopupOpen() &&
               GetPopupSelection().line != OmniboxPopupSelection::kNoMatch) {
      const OmniboxPopupSelection selection = GetPopupSelection();
      *match = autocomplete_controller()->result().match_at(selection.line);
      found_match_for_text = true;
    }
    if (found_match_for_text && alternate_nav_url &&
        (!popup_view_ || IsPopupSelectionOnInitialLine())) {
      AutocompleteProviderClient* provider_client =
          autocomplete_controller()->autocomplete_provider_client();
      *alternate_nav_url = AutocompleteResult::ComputeAlternateNavUrl(
          input_, *match, provider_client);
    }
  }

  if (!found_match_for_text) {
    // For match generation, we use the unelided |url_for_editing_|, unless the
    // user input is in progress.
    std::u16string text_for_match_generation = MaybePrependKeyword(
        user_input_in_progress() ? user_text_ : url_for_editing_);

    // Classifying empty text never produces a match. Skip it to avoid creating
    // the `AutocompleteClassifier`, which builds a full
    // `AutocompleteController`, while the browser window is being created (e.g.
    // `LocationBarView::Init()` queries the location icon before any tab is
    // added).
    if (text_for_match_generation.empty() &&
        base::FeatureList::IsEnabled(
            features::kLazyKeyedServiceInstantiation) &&
        features::kLazyKeyedServiceInstantiationCommerceAndUI.Get()) {
      if (alternate_nav_url) {
        *alternate_nav_url = GURL();
      }
      return;
    }

    controller_->client()->GetAutocompleteClassifier()->Classify(
        text_for_match_generation, is_keyword_selected(), true,
        GetPageClassification(), match, alternate_nav_url);
  }
}

void OmniboxEditModel::RevertTemporaryTextAndPopup() {
  // The user typed something, then selected a different item.  Restore the
  // text they typed and change back to the default item.
  // NOTE: This purposefully does not reset paste_state_.
  just_deleted_text_ = false;
  has_temporary_text_ = false;

  ResetPopupToInitialState();

  // There are two cases in which resetting to the default match doesn't restore
  // the proper original text:
  //  1. If user input is not in progress, we are reverting an on-focus
  //     suggestion. These may be unrelated to the original input.
  //  2. If there's no default match at all.
  //
  // The original selection will be restored in OnRevertTemporaryText() below.
  if ((!user_input_in_progress_ ||
       !autocomplete_controller()->result().default_match()) &&
      view_) {
    view_->SetWindowTextAndCaretPos(input_.text(), /*caret_pos=*/0,
                                    /*update_popup=*/false,
                                    /*notify_text_changed=*/true);
  }

  if (view_) {
    AutocompleteMatch match = CurrentMatch();
    view_->OnRevertTemporaryText(match.fill_into_edit, match);
  }
}

bool OmniboxEditModel::IsStarredMatch(const AutocompleteMatch& match) const {
  auto* bookmark_model = controller_->client()->GetBookmarkModel();
  return bookmark_model && bookmark_model->IsBookmarked(match.destination_url);
}

gfx::Image OmniboxEditModel::GetMatchIcon(const AutocompleteMatch& match,
                                          SkColor vector_icon_color,
                                          bool dark_mode) const {
  if (!match.icon_url.is_empty()) {
    const SkBitmap* bitmap = GetIconBitmap(match.icon_url);
    if (bitmap) {
      return controller_->client()->GetSizedIcon(bitmap);
    }
  }

  gfx::Image extension_icon = GetMatchIconIfExtension(match);
  if (!extension_icon.IsEmpty()) {
    return extension_icon;
  }

  const TemplateURL* turl =
      match.associated_keyword.empty()
          ? nullptr
          : controller_->client()
                ->GetTemplateURLService()
                ->GetTemplateURLForKeyword(match.associated_keyword);

  // Get the favicon for navigational suggestions.
  //
  // The starter pack suggestions are a unique case. These suggestions
  // normally use a favicon image that cannot be styled further by client
  // code. In order to apply custom styling to the icon (e.g. colors), we ignore
  // this favicon in favor of using a vector icon which has better styling
  // support, except for `@gemini` which uses the colored Gemini icon when
  // available.
  // Enterprise search aggregator people suggestions are another unique case.
  // These suggestions should use the Agentspace icon if available. Otherwise,
  // they should use the vector icon instead of the favicon.
  if (match.enterprise_search_aggregator_type ==
      AutocompleteMatch::EnterpriseSearchAggregatorType::PEOPLE) {
    gfx::Image agentspace_icon = GetAgentspaceIcon(dark_mode);
    if (!agentspace_icon.IsEmpty()) {
      return agentspace_icon;
    }
  } else if (AutocompleteMatch::IsStarterPackType(match.type) && turl &&
             turl->starter_pack_id() ==
                 template_url_starter_pack_data::StarterPackId::kGemini) {
    gfx::Image gemini_icon = GetGeminiStarterPackIcon();
    if (!gemini_icon.IsEmpty()) {
      // Use the SkBitmap overload so the 128x128 asset is resized per scale
      // factor instead of hitting the gfx::Image overload's size DCHECK.
      return controller_->client()->GetSizedIcon(gemini_icon.ToSkBitmap());
    }
  } else if (!AutocompleteMatch::IsSearchType(match.type) &&
             match.type !=
                 omnibox::AutocompleteMatchType::kDocumentSuggestion &&
             match.type != omnibox::AutocompleteMatchType::kHistoryCluster &&
             match.type !=
                 omnibox::AutocompleteMatchType::kHistoryEmbeddingsAnswer &&
             !AutocompleteMatch::IsStarterPackType(match.type) &&
             !AutocompleteMatch::IsFeaturedAgentExtensionSearchType(
                 match.type)) {
    // Because the Views UI code calls GetMatchIcon in both the layout and
    // painting code, we may generate multiple `OnFaviconFetched` callbacks,
    // all run one after another. This seems to be harmless as the callback
    // just flips a flag to schedule a repaint. However, if it turns out to be
    // costly, we can optimize away the redundant extra callbacks.
    gfx::Image favicon;
    auto on_icon_fetched =
        base::BindOnce(&OmniboxEditModel::OnFaviconFetched,
                       weak_factory_.GetWeakPtr(), match.destination_url);
    favicon =
        (turl && AutocompleteMatch::IsFeaturedEnterpriseSearchType(match.type))
            ? controller_->client()->GetFaviconForKeywordSearchProvider(
                  turl, std::move(on_icon_fetched))
            : controller_->client()->GetFaviconForPageUrl(
                  match.destination_url, std::move(on_icon_fetched));

    // Extension icons are the correct size for non-touch UI but need to be
    // adjusted to be the correct size for touch mode.
    if (!favicon.IsEmpty()) {
      return controller_->client()->GetSizedIcon(favicon);
    }
  }

  bool is_starred_match = IsStarredMatch(match);
  const auto& vector_icon_type = match.GetVectorIcon(is_starred_match, turl);

  return controller_->client()->GetSizedIcon(vector_icon_type,
                                             vector_icon_color);
}

gfx::Image OmniboxEditModel::GetMatchIconIfExtension(
    const AutocompleteMatch& match) const {
  // Return an empty image if not an extension match.
  TemplateURLService* service = controller_->client()->GetTemplateURLService();
  const TemplateURL* template_url = match.GetTemplateURL(service);
  if (!template_url ||
      template_url->type() != TemplateURL::OMNIBOX_API_EXTENSION) {
    return gfx::Image();
  }

  // Return the image specified in the suggestion match if set by looking it up
  // in the rich suggestions bitmaps. Fall back to the extension icon if empty
  // or not found.
  if (match.provider &&
      match.provider->type() ==
          AutocompleteProvider::Type::kUnscopedExtension &&
      !match.ImageUrl().is_empty()) {
    const SkBitmap* bitmap = GetPopupRichSuggestionBitmap(match.image_url);
    if (bitmap) {
      return controller_->client()->GetSizedIcon(bitmap);
    }
  }

  gfx::Image extension_icon =
      controller_->client()->GetExtensionIcon(template_url);
  // Extension icons are the correct size for non-touch UI but need to be
  // adjusted to be the correct size for touch mode
  return extension_icon.IsEmpty()
             ? extension_icon
             : controller_->client()->GetSizedIcon(extension_icon);
}

void OmniboxEditModel::ResetPopupToInitialState() {
  if (!popup_view_) {
    return;
  }
  size_t new_line = autocomplete_controller()->result().default_match()
                        ? 0
                        : OmniboxPopupSelection::kNoMatch;
  SetPopupSelection(OmniboxPopupSelection(
                        new_line, OmniboxPopupSelection::LineState::kNormal),
                    /*reset_to_default=*/true);
  popup_view_->OnDragCanceled();
}

OmniboxPopupSelection OmniboxEditModel::GetPopupSelection() const {
  return popup_selection_;
}

void OmniboxEditModel::SetPopupSelection(OmniboxPopupSelection new_selection,
                                         bool reset_to_default,
                                         bool force_update_ui,
                                         bool native_update) {
  // Special case for updating the focus ring around the AIM button.
  if (view_) {
    view_->ApplyFocusRingToAimButton(
        new_selection.state ==
        OmniboxPopupSelection::LineState::kFocusedButtonAim);
  }

  if (autocomplete_controller()->result().empty()) {
    return;
  }

  if (native_update) {
    // Cancel the query so the matches don't change on the user.
    controller_->StopAutocomplete(/*clear_result=*/false);
  }

  if (new_selection == popup_selection_ && !force_update_ui) {
    // This occurs when e.g. pressing tab to select an action chip or the x
    // delete icon. Nothing else to do.
    return;
  }

  // We need to update selection before notifying any views, as they will query
  // `popup_selection_` to update themselves.
  const OmniboxPopupSelection old_selection = popup_selection_;
  popup_selection_ = new_selection;
  if (native_update) {
    observers_.Notify(&Observer::OnSelectionChanged, old_selection,
                      popup_selection_);
  }

  const AutocompleteMatch& match =
      popup_selection_.line == OmniboxPopupSelection::kNoMatch ||
              popup_selection_.line >=
                  autocomplete_controller()->result().size()
          ? AutocompleteMatch()
          : autocomplete_controller()->result().match_at(popup_selection_.line);

  // Can't select keyword chip if the match shouldn't show a keyword chip.
  DCHECK(popup_selection_.state !=
             OmniboxPopupSelection::LineState::kKeywordMode ||
         !match.associated_keyword.empty());

  if (popup_selection_.IsButtonFocused()) {
    old_focused_url_ = match.destination_url;
    SetAccessibilityLabel(match);
    // TODO(tommycli): Fold the focus hint into
    // popup_view_->OnSelectionChanged(). Caveat: We must update the
    // accessibility label before notifying the View.
    if (popup_view_ &&
        popup_selection_.line != OmniboxPopupSelection::kNoMatch) {
      popup_view_->ProvideButtonFocusHint(GetPopupSelection().line);
    }
  }

  KeywordState keyword_state;
  std::u16string keyword;
  std::u16string keyword_placeholder;
  TemplateURLService* service = controller_->client()->GetTemplateURLService();
  match.GetKeywordUiState(service, &keyword_state, &keyword,
                          &keyword_placeholder);

  // Don't update the edit model if entering or leaving keyword mode; doing so
  // breaks keyword mode. Updating when there is no line change is necessary
  // because omnibox text changes when:
  // a) Moving down from a header row.
  // b) Focusing other states; e.g. the switch-to-tab chip.
  if (old_selection.line != popup_selection_.line ||
      (old_selection.state != OmniboxPopupSelection::LineState::kKeywordMode &&
       new_selection.state != OmniboxPopupSelection::LineState::kKeywordMode)) {
    if (reset_to_default) {
      OnPopupDataChanged(
          std::u16string(),
          /*is_temporary_text=*/false,
          suppress_default_match_autocompletion_ ? std::u16string()
                                                 : match.inline_autocompletion,
          keyword, keyword_placeholder, keyword_state,
          suppress_default_match_autocompletion_ ? std::u16string()
                                                 : match.additional_text,
          match);
    } else {
      OnPopupDataChanged(match.fill_into_edit,
                         /*is_temporary_text=*/true, std::u16string(), keyword,
                         keyword_placeholder, keyword_state, std::u16string(),
                         match);
    }
  }
}

bool OmniboxEditModel::IsPopupSelectionOnInitialLine() const {
  size_t initial_line = autocomplete_controller()->result().default_match()
                            ? 0
                            : OmniboxPopupSelection::kNoMatch;
  return GetPopupSelection().line == initial_line;
}

bool OmniboxEditModel::IsPopupControlPresentOnMatch(
    OmniboxPopupSelection selection) const {
  return selection.IsControlPresentOnMatch(autocomplete_controller()->result());
}

void OmniboxEditModel::TryDeletingPopupLine(size_t line) {
  // When called with line == GetPopupSelection().line, we could use
  // GetInfoForCurrentText() here, but it seems better to try and delete the
  // actual selection, rather than any "in progress, not yet visible" one.
  if (line == OmniboxPopupSelection::kNoMatch) {
    return;
  }

  // Cancel the query so the matches don't change on the user.
  controller_->StopAutocomplete(/*clear_result=*/false);

  const AutocompleteMatch& match =
      autocomplete_controller()->result().match_at(line);
  if (match.SupportsDeletion()) {
    // Try to preserve the selection even after match deletion.
    size_t old_selected_line = GetPopupSelection().line;

    // This will synchronously notify both the edit and us that the results
    // have changed, causing both to revert to the default match.
    autocomplete_controller()->DeleteMatch(match);

    // Clamp the old selection to the new size of
    // autocomplete_controller()->result(), since there may be fewer results
    // now.
    if (old_selected_line != OmniboxPopupSelection::kNoMatch) {
      old_selected_line =
          std::min(line, autocomplete_controller()->result().size() - 1);
    }

    // Move the selection to the next choice after the deleted one.
    // SetPopupSelection() will clamp to take care of the case where we deleted
    // the last item.
    // TODO(pkasting): Eventually the controller should take care of this
    // before notifying us, reducing flicker.  At that point the check for
    // deletability can move there too.
    SetPopupSelection(
        OmniboxPopupSelection(old_selected_line,
                              OmniboxPopupSelection::LineState::kNormal),
        false, true);
  }
}

std::u16string OmniboxEditModel::GetPopupAccessibilityLabelForCurrentSelection(
    const std::u16string& match_text,
    bool include_positional_info,
    int* label_prefix_length) {
  DCHECK_NE(popup_selection_.line, OmniboxPopupSelection::kNoMatch)
      << "GetPopupAccessibilityLabelForCurrentSelection should never be called "
         "if the current selection is kNoMatch.";

  const AutocompleteResult& result = autocomplete_controller()->result();
  return searchbox::GetAccessibilityLabelForSelection(
      result, popup_selection_,
      autocomplete_controller()->GetSuggestionGroupHeaderText(
          result.match_at(popup_selection_.line).suggestion_group_id),
      match_text, include_positional_info,
      controller_->client()->GetTemplateURLService(),
      autocomplete_controller()->autocomplete_provider_client(),
      label_prefix_length);
}

std::u16string OmniboxEditModel::GetPopupAccessibilityLabelForAimButton() {
  DCHECK(popup_selection_.state ==
         OmniboxPopupSelection::LineState::kFocusedButtonAim);
  return GetAiModeButtonUiConfig(controller_)->a11y_label;
}

std::u16string
OmniboxEditModel::MaybeGetPopupAccessibilityLabelForIPHSuggestion() {
  DCHECK(popup_view_);
  DCHECK_NE(popup_selection_.line, OmniboxPopupSelection::kNoMatch)
      << "MaybeGetPopupAccessibilityLabelForIPHSuggestion should never be "
         "called "
         "if the current selection is kNoMatch.";

  return searchbox::GetAccessibilityLabelForFollowingIphSuggestion(
      autocomplete_controller()->input(), autocomplete_controller()->result(),
      popup_selection_, controller_->client()->GetTemplateURLService(),
      view_->AimButtonVisible());
}

void OmniboxEditModel::UpdatePopupSelectionOnResultChanged() {
  if (!popup_view_) {
    return;
  }
  TRACE_EVENT("omnibox",
              "OmniboxEditModel::UpdatePopupSelectionOnResultChanged");
  rich_suggestion_bitmaps_.clear();
  const AutocompleteResult& result = autocomplete_controller()->result();

  // Reset selection.
  const OmniboxPopupSelection old_selection = popup_selection_;
  popup_selection_ = OmniboxPopupSelection(
      result.default_match() ? 0 : OmniboxPopupSelection::kNoMatch,
      OmniboxPopupSelection::LineState::kNormal);

  // If the AI button was previously focused and the selection state changed,
  // remove the focus ring from the AI mode button.
  if (old_selection.state ==
          OmniboxPopupSelection::LineState::kFocusedButtonAim &&
      popup_selection_.state !=
          OmniboxPopupSelection::LineState::kFocusedButtonAim) {
    view_->ApplyFocusRingToAimButton(false);
  }
}

void OmniboxEditModel::OnPopupResultChanged() {
  if (!popup_view_) {
    return;
  }
  TRACE_EVENT("omnibox", "OmniboxEditModel::OnPopupResultChanged");
  UpdatePopupSelectionOnResultChanged();
  observers_.NotifyAllowReentrancy(&Observer::OnContentsChanged);
}

const SkBitmap* OmniboxEditModel::GetPopupRichSuggestionBitmap(
    int result_index) const {
  DCHECK(popup_view_);

  const auto iter = rich_suggestion_bitmaps_.find(result_index);
  if (iter == rich_suggestion_bitmaps_.end()) {
    return nullptr;
  }
  return &iter->second;
}

const SkBitmap* OmniboxEditModel::GetPopupRichSuggestionBitmap(
    const GURL& image_url) const {
  DCHECK(popup_view_);
  auto iter =
      std::ranges::find_if(autocomplete_controller()->result(),
                           [&image_url](const AutocompleteMatch& result_match) {
                             return (!result_match.ImageUrl().is_empty() &&
                                     result_match.ImageUrl() == image_url);
                           });
  return iter == autocomplete_controller()->result().end()
             ? nullptr
             : GetPopupRichSuggestionBitmap(std::distance(
                   autocomplete_controller()->result().begin(), iter));
}

const SkBitmap* OmniboxEditModel::GetIconBitmap(const GURL& icon_url) const {
  DCHECK(popup_view_);
  auto iter = icon_bitmaps_.find(icon_url);
  if (iter == icon_bitmaps_.end()) {
    return nullptr;
  }
  return &iter->second;
}

void OmniboxEditModel::SetPopupRichSuggestionBitmap(int result_index,
                                                    const SkBitmap& bitmap) {
  DCHECK(popup_view_);
  rich_suggestion_bitmaps_[result_index] = bitmap;
  observers_.Notify(&Observer::OnMatchRichImageUpdated, result_index);
}

void OmniboxEditModel::SetIconBitmap(const GURL& icon_url,
                                     const SkBitmap& bitmap) {
  DCHECK(popup_view_ && !icon_url.is_empty());
  icon_bitmaps_[icon_url] = bitmap;
  observers_.Notify(&Observer::OnContentsChanged);
}

void OmniboxEditModel::SetAutocompleteInput(AutocompleteInput input) {
  input_ = std::move(input);
}

PrefService* OmniboxEditModel::GetPrefService() {
  return controller_->client()->GetPrefs();
}

const PrefService* OmniboxEditModel::GetPrefService() const {
  return controller_->client()->GetPrefs();
}

AutocompleteController* OmniboxEditModel::autocomplete_controller() const {
  return controller_->autocomplete_controller();
}

bool OmniboxEditModel::MaybeStartQueryForPopup() {
  if (controller_->IsPopupOpen() || !autocomplete_controller()->done()) {
    return false;
  }

  // The popup is neither open nor working on a query already. So, start an
  // autocomplete query for the current text. This also sets
  // `user_input_in_progress_` to true, which we want: if the user has started
  // to interact with the popup, changing the `url_for_editing_` shouldn't
  // change the displayed text.
  // Note: This does not force the popup to open immediately.
  // TODO(pkasting): We should, in fact, force this particular query to open
  //   the popup immediately.
  if (!user_input_in_progress_) {
    InternalSetUserText(url_for_editing_);
  }
  if (view_) {
    view_->UpdatePopup();
  }
  return true;
}

void OmniboxEditModel::StepPopupSelection(
    OmniboxPopupSelection::Direction direction,
    OmniboxPopupSelection::Step step) {
  // NOTE: This purposefully doesn't trigger any code that resets
  // `paste_state_`.

  // The popup could be working on a query but is not open. In that case, force
  // it to open immediately.
  if (MaybeStartQueryForPopup() || !controller_->IsPopupOpen()) {
    return;
  }

  // The popup is open, so the user should be able to interact with it normally.

  // This block steps the popup selection, with special consideration for
  // existing keyword logic in the edit model, where `ClearKeyword()` must be
  // called before changing the selected line. `AcceptKeyword()` should be
  // called after changing the selected line so we don't accept keyword on the
  // wrong suggestion when stepping backwards.
  const OmniboxPopupSelection old_selection = GetPopupSelection();
  OmniboxPopupSelection new_selection = old_selection.GetNextSelection(
      autocomplete_controller()->input(), autocomplete_controller()->result(),
      controller_->client()->GetTemplateURLService(), view_->AimButtonVisible(),
      direction, step);
  if (old_selection.IsChangeToKeyword(new_selection)) {
    ClearKeyword();
    SetPopupSelection(new_selection);
  } else if (new_selection.state ==
             OmniboxPopupSelection::LineState::kKeywordMode) {
    const AutocompleteResult& result = autocomplete_controller()->result();
    if (new_selection.line < result.size() &&
        IsStaleFeaturedAgentExtensionMatch(
            result.match_at(new_selection.line))) {
      return;
    }
    // Prepare for keyword mode before accepting it.
    SetPopupSelection(OmniboxPopupSelection(
        new_selection.line, OmniboxPopupSelection::LineState::kNormal));
    // Note: Popup behavior currently depends on the entry method being tab.
    // This is not ideal for nuanced metrics, but it is how it has worked
    // for a long time. Consider refactoring to fix this if needed.
    AcceptKeyword(metrics::OmniboxEventProto::TAB);
  } else {
    // If, as a result of the key press, we would select the first result,
    // then we should revert the temporary text same as what pressing escape
    // would have done.
    //
    // Reverting, however, does not make sense for on-focus suggestions
    // (`user_input_in_progress_` is false) unless the first result is a
    // verbatim match of the omnibox input (on-focus query refinements on
    // SERP).
    if (autocomplete_controller()->result().default_match() &&
        has_temporary_text_ && new_selection == OmniboxPopupSelection(0) &&
        (user_input_in_progress_ || autocomplete_controller()
                                        ->result()
                                        .default_match()
                                        ->IsVerbatimType())) {
      RevertTemporaryTextAndPopup();
    } else {
      SetPopupSelection(new_selection);
    }
  }

  DCHECK(popup_selection_ == new_selection);

  // Inform the client that a new row is now selected.
  OnNavigationLikely(popup_selection_.line,
                     NavigationPredictor::kUpOrDownArrowButton);
}

void OmniboxEditModel::AcceptInput(ui::mojom::WindowOpenDisposition disposition,
                                   base::TimeTicks match_selection_timestamp) {
  TRACE_EVENT("omnibox", "OmniboxEditModel::AcceptInput");
  // Get the URL and transition type for the selected entry.
  GURL alternate_nav_url;
  AutocompleteMatch match = CurrentMatchAndAlternateNavUrl(&alternate_nav_url);

  // If CTRL is down it means the user wants to append ".com" to the text they
  // typed. If we can successfully generate a URL_WHAT_YOU_TYPED match doing
  // that, then we use this. These matches are marked as generated by the
  // HistoryURLProvider so we only generate them if this provider is present.
  bool accept_via_control_enter =
      control_key_state_ == ControlKeyState::kDown && !is_keyword_selected() &&
      autocomplete_controller()->history_url_provider();
  base::UmaHistogramBoolean("Omnibox.Search.CtrlEnter.Used",
                            accept_via_control_enter);
  if (accept_via_control_enter) {
    // For generating the hostname of the URL, we use the most recent
    // input instead of the currently visible text. This means we'll ignore any
    // visible inline autocompletion: if a user types "foo" and is autocompleted
    // to "foodnetwork.com", ctrl-enter will navigate to "foo.com", not
    // "foodnetwork.com".  At the time of writing, this behavior matches
    // Internet Explorer, but not Firefox. Two exceptions to our own rule:
    //  1. If the user has selected a suggestion, use the suggestion text.
    //  2. If the user has never edited the text, use the current page's full
    //     URL instead of the elided URL to avoid HTTPS downgrading.
    std::u16string text_for_desired_tld_navigation = input_.text();
    if (has_temporary_text_) {
      text_for_desired_tld_navigation = GetText();
    } else if (!user_input_in_progress()) {
      text_for_desired_tld_navigation = url_for_editing_;
    }

    AutocompleteMatch url_match = searchbox::GenerateDotComMatch(
        controller_->client(), autocomplete_controller(), input_,
        text_for_desired_tld_navigation,
        has_temporary_text_ ? &current_match_ : nullptr, &input_);

    if (url_match.destination_url.is_valid()) {
      // We have a valid URL, we use this newly generated AutocompleteMatch.
      match = url_match;
      alternate_nav_url = GURL();
    }
  }

  if (!match.destination_url.is_valid()) {
    return;
  }

  if (paste_state_ != PasteState::kNone &&
      match.type == omnibox::AutocompleteMatchType::kUrlWhatYouTyped) {
    // When the user pasted in a URL and hit enter, score it like a link click
    // rather than a normal typed URL, so it doesn't get inline autocompleted
    // as aggressively later.
    match.transition = ui::PAGE_TRANSITION_LINK;
  }

  if (popup_view_) {
    OpenMatch(OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch), match,
              disposition, alternate_nav_url, std::u16string(),
              match_selection_timestamp);
  }
}

void OmniboxEditModel::OnDefaultSearchExtensionDialogDone(
    OmniboxPopupSelection selection,
    AutocompleteMatch match,
    ui::mojom::WindowOpenDisposition disposition,
    const GURL& alternate_nav_url,
    const std::u16string& pasted_text,
    base::TimeTicks match_selection_timestamp,
    OmniboxClient::ExtensionControlledDialogResult proceed) {
  // Reaching here means the default search engine was initially overridden by
  // an extension and the dialog has resolved.
  //
  // When accepted, the search continues as normal. When rejected, the input is
  // re-classified against the restored search settings to build a new
  // navigation URL. When cancelled, no search is performed.
  if (proceed == OmniboxClient::ExtensionControlledDialogResult::kAccept) {
    OpenMatch(selection, match, disposition, alternate_nav_url, pasted_text,
              match_selection_timestamp);
  } else if (proceed ==
             OmniboxClient::ExtensionControlledDialogResult::kReject) {
    std::u16string input_text =
        pasted_text.empty()
            ? (user_input_in_progress_ ? user_text_ : url_for_editing_)
            : pasted_text;

    AutocompleteMatch new_match;
    GURL new_alternate_nav_url;

    // Re-classify using the current (restored) settings.
    ClassifyString(input_text, &new_match, &new_alternate_nav_url);

    OpenMatch(selection, new_match, disposition, new_alternate_nav_url,
              pasted_text, match_selection_timestamp);

    // The omnibox is focused during the string classification, so we need to
    // focus the web contents after the string classification.
    controller_->client()->FocusWebContents();
  } else {
    CHECK_EQ(proceed, OmniboxClient::ExtensionControlledDialogResult::kCancel);
  }
}

void OmniboxEditModel::OpenMatch(
    OmniboxPopupSelection selection,
    AutocompleteMatch match,
    ui::mojom::WindowOpenDisposition disposition,
    const GURL& alternate_nav_url,
    const std::u16string& pasted_text,
    base::TimeTicks match_selection_timestamp,
    const searchbox::AutocompleteSnapshot* snapshot) {
  // If the user is executing an action, this will be non-null and some match
  // opening and metrics behavior will be adjusted accordingly.
  OmniboxAction* action = nullptr;
  if (selection.state == OmniboxPopupSelection::LineState::kNormal &&
      match.takeover_action) {
    DCHECK_NE(match_selection_timestamp, base::TimeTicks());
    action = match.takeover_action.get();
  } else if (selection.IsAction()) {
    DCHECK_LT(selection.action_index, match.actions.size());
    action = match.actions[selection.action_index].get();
  }

  // Defer opening a search match on the first search while an extension
  // controls default search so the user can confirm or revert the override.
#if BUILDFLAG(ENABLE_EXTENSIONS)
  if (!action &&
      base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineExplicitChoiceDialog) &&
      AutocompleteMatch::IsSearchType(match.type) &&
      match.destination_url.is_valid() &&
      controller_->client()
          ->ShowConfirmationDialogIfDefaultSearchExtensionControlled(
              match,
              base::BindOnce(
                  &OmniboxEditModel::OnDefaultSearchExtensionDialogDone,
                  weak_factory_.GetWeakPtr(), selection, match, disposition,
                  alternate_nav_url, pasted_text, match_selection_timestamp))) {
    return;
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  // Invalid URLs such as chrome://history can end up here, but that's okay
  // if the user is executing an action instead of navigating to the URL.
  if (!match.destination_url.is_valid() && !action) {
    return;
  }

  // NULL_RESULT_MESSAGE matches are informational only and cannot be acted
  // upon. Immediately return when attempting to open one.
  // When the toolbelt is enabled, a non-selectable match may still have
  // selectable actions on it, and these can still be executed.
  if (match.type == omnibox::AutocompleteMatchType::kNullResultMessage &&
      (!omnibox_feature_configs::Toolbelt::Get().enabled || !action)) {
    return;
  }

  // Switch the window disposition to SWITCH_TO_TAB for open tab matches that
  // originated while in keyword mode.  This is to support the keyword mode
  // starter pack's tab search (@tabs) feature, which should open all
  // suggestions in the existing open tab.
  bool is_open_tab_match =
      match.from_keyword &&
      match.type == omnibox::AutocompleteMatchType::kOpenTab;
  // Also switch the window disposition for tab switch actions. The action
  // itself will already open with SWITCH_TO_TAB disposition, but the change
  // is needed earlier for metrics.
  bool is_tab_switch_action =
      action && action->ActionId() == OmniboxActionId::TAB_SWITCH;
  if (is_open_tab_match || is_tab_switch_action) {
    disposition = ui::mojom::WindowOpenDisposition::kSwitchToTab;
  }

  TRACE_EVENT("omnibox", "OmniboxEditModel::OpenMatch", "match", match,
              "disposition", disposition, "alternate_nav_url",
              alternate_nav_url, "pasted_text", pasted_text, "is_search",
              AutocompleteMatch::IsSearchType(match.type), "match_type",
              omnibox::AutocompleteMatchTypeToString(match.type));
  const base::TimeTicks& now(base::TimeTicks::Now());
  base::TimeDelta elapsed_time_since_user_first_modified_omnibox(
      now - metrics_tracker_.time_user_first_modified_omnibox());
  autocomplete_controller()
      ->UpdateMatchDestinationURLWithAdditionalSearchboxStats(
          elapsed_time_since_user_first_modified_omnibox, &match);

  GURL destination_url = action ? action->getUrl() : match.destination_url;

  // Save the result of the interaction, but do not record the histogram yet.
  metrics_tracker_.set_focus_resulted_in_navigation(true);

  const AutocompleteResult& result =
      snapshot ? snapshot->result : autocomplete_controller()->result();
  omnibox::RecordActionShownForAllActions(result, selection);

  const AutocompleteInput& input = snapshot ? snapshot->input : input_;
  // Save the flags needed by `OnAutocompleteAccept()` before observers or
  // `end_edit_session()` can mutate `input_` or invalidate `snapshot`.
  const bool added_default_scheme_to_typed_url =
      input.added_default_scheme_to_typed_url();
  const bool typed_url_had_http_scheme = input.typed_url_had_http_scheme();

  std::u16string input_text(pasted_text);
  if (input_text.empty()) {
    input_text =
        snapshot ? input.text()
                 : (user_input_in_progress_ ? user_text_ : url_for_editing_);
  }
  // Create a dummy AutocompleteInput for use in calling
  // ComputeAlternativeNavMatch() to create an alternate navigational match.
  AutocompleteInput alternate_input(
      input_text, GetPageClassification(),
      controller_->client()->GetSchemeClassifier(),
      controller_->client()->ShouldDefaultTypedNavigationsToHttps(), 0, false);
  // Somehow we can occasionally get here with no active tab.  It's not
  // clear why this happens.
  alternate_input.set_current_url(controller_->client()->GetURL());
  alternate_input.set_current_title(controller_->client()->GetTitle());

  base::TimeDelta elapsed_time_since_last_change_to_default_match(
      now - autocomplete_controller()->last_time_default_match_changed());
  DCHECK(match.provider);
  // These elapsed times don't really make sense for matches that come from
  // omnibox focus (because the user did not modify the omnibox), so for those
  // we set the elapsed times to something that will be ignored by
  // metrics_log.cc.  They also don't necessarily make sense if the omnibox
  // dropdown is closed or the user used paste-and-go.  (In most
  // cases when this happens, the user never modified the omnibox.)
  const bool popup_open = controller_->IsPopupOpen();
  const base::TimeDelta default_time_delta = base::Milliseconds(-1);
  if (input.IsZeroSuggest() || !pasted_text.empty()) {
    elapsed_time_since_user_first_modified_omnibox = default_time_delta;
    elapsed_time_since_last_change_to_default_match = default_time_delta;
  }

  base::TimeDelta elapsed_time_since_user_focused_omnibox = default_time_delta;
  if (!metrics_tracker_.last_omnibox_focus().is_null()) {
    elapsed_time_since_user_focused_omnibox =
        now - metrics_tracker_.last_omnibox_focus();
    // Only record focus to open time when a focus actually happened (as
    // opposed to, say, dragging a link onto the omnibox).
    omnibox::LogFocusToOpenTime(
        elapsed_time_since_user_focused_omnibox, input.IsZeroSuggest(),
        GetPageClassification(), match,
        selection.IsAction() ? selection.action_index : -1);
  }

  // In some unusual cases, we ignore autocomplete_controller()->result() and
  // instead log a fake result set with a single element (|match|) and
  // selected_index of 0. For these cases:
  //  1. If the popup is closed (there is no result set). This doesn't apply
  //  for WebUI searchboxes since they don't have an associated popup.
  //  2. If the index is out of bounds. This should only happen if
  //  |selection.line| is
  //     kNoMatch, which can happen if the default search provider is disabled.
  //  3. If this is paste-and-go (meaning the contents of the dropdown
  //     are ignored regardless).
  const bool dropdown_ignored =
      (!popup_open && !omnibox::IsWebUISearchbox(GetPageClassification())) ||
      selection.line >= result.size() || !pasted_text.empty();
  ACMatches fake_single_entry_matches;
  fake_single_entry_matches.push_back(match);
  AutocompleteResult fake_single_entry_result;
  fake_single_entry_result.AppendMatches(fake_single_entry_matches);

  std::u16string user_text =
      input.IsZeroSuggest() ? std::u16string() : input_text;
  size_t completed_length = match.allowed_to_be_default_match
                                ? match.inline_autocompletion.length()
                                : std::u16string::npos;
  bool is_incognito = autocomplete_controller()
                          ->autocomplete_provider_client()
                          ->IsOffTheRecord();
  OmniboxLog log(
      user_text, just_deleted_text_, input.type(), is_keyword_selected(),
      keyword_mode_entry_method_, popup_open,
      dropdown_ignored ? OmniboxPopupSelection(0) : selection, disposition,
      !pasted_text.empty(),
      SessionID::InvalidValue(),  // don't know tab ID; set later if appropriate
      GetPageClassification(), elapsed_time_since_user_first_modified_omnibox,
      completed_length, elapsed_time_since_last_change_to_default_match,
      dropdown_ignored ? fake_single_entry_result : result, destination_url,
      is_incognito, input.IsZeroSuggest(), match.session);
  DCHECK(dropdown_ignored ||
         (log.elapsed_time_since_user_first_modified_omnibox >=
          log.elapsed_time_since_last_change_to_default_match))
      << "We should've got the notification that the user modified the "
      << "omnibox text at same time or before the most recent time the "
      << "default match changed.";
  log.elapsed_time_since_user_focused_omnibox =
      elapsed_time_since_user_focused_omnibox;
  log.ukm_source_id = controller_->client()->GetUKMSourceId();
  log.input_state = input.input_state();

  if ((disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) &&
      controller_->client()->CurrentPageExists()) {
    // If we know the destination is being opened in the current tab,
    // we can easily get the tab ID.  (If it's being opened in a new
    // tab, we don't know the tab ID yet.)
    log.tab_id = controller_->client()->GetSessionID();
  }
  autocomplete_controller()->AddProviderAndTriggeringLogs(&log);

  searchbox::RecordSuggestionUsedMetrics(match);

  omnibox::LogIPv4PartsCount(user_text, destination_url, completed_length);

  controller_->client()->OnURLOpenedFromOmnibox(&log);
  OmniboxEventGlobalTracker::GetInstance()->OnURLOpened(&log);

  autocomplete_controller()->MaybeProcessInlineLocationSuggestionMatch(match);

  // Ends the omnibox edit session now that a match has been accepted: dismisses
  // the Full WebUI popup and reverts the box to its unedited state. Background
  // tab navigations leave the session intact, since the omnibox keeps focus.
  auto end_edit_session = [&] {
    if (disposition == ui::mojom::WindowOpenDisposition::kNewBackgroundTab) {
      return;
    }
    if (view_ && view_->IsFullWebUIOmnibox()) {
      if (auto* state_manager = controller_->popup_state_manager()) {
        state_manager->SetPopupState(OmniboxPopupState::kNone);
      }
    }
    if (view_) {
      base::AutoReset<bool> tmp(&in_revert_, true);
      view_->RevertAll();
    }
  };

  TemplateURLService* template_url_service =
      controller_->client()->GetTemplateURLService();
  TemplateURL* template_url = match.GetTemplateURL(template_url_service);
  if (template_url) {
    // |match| is a Search navigation or a URL navigation in keyword mode; log
    // search engine usage metrics.
    AutocompleteMatch::LogSearchEngineUsed(match, template_url_service);

    if (ui::PageTransitionTypeIncludingQualifiersIs(
            match.transition, ui::PAGE_TRANSITION_KEYWORD) ||
        match.provider->type() ==
            AutocompleteProvider::Type::kUnscopedExtension) {
      // User is in keyword mode or accepted an unscoped extension suggestion,
      // increment usage count for the keyword.
      searchbox::EmitAcceptedKeywordSuggestionHistogram(
          keyword_mode_entry_method_, template_url);
      template_url_service->IncrementUsageCount(template_url);

      // Notify the extension of the selected input, but ignore if the selection
      // corresponds to an action created by an extension in unscoped mode.
      if (template_url->type() == TemplateURL::OMNIBOX_API_EXTENSION &&
          !action) {
        controller_->client()->ProcessExtensionMatch(input_text, template_url,
                                                     match, disposition);
        end_edit_session();
        // Avoid calling `OmniboxClient::OnAutocompleteAccept()`. The extension
        // was notfied of the accepted input and will handle the navigation.
        return;
      }
    } else {
      DCHECK(ui::PageTransitionTypeIncludingQualifiersIs(
                 match.transition, ui::PAGE_TRANSITION_GENERATED) ||
             ui::PageTransitionTypeIncludingQualifiersIs(
                 match.transition, ui::PAGE_TRANSITION_RELOAD));
      // NOTE: We purposefully don't increment the usage count of the default
      // search engine here like we do for explicit keywords above; see comments
      // in template_url.h.
    }
  } else {
    // |match| is a URL navigation, not a search.
    // For logging the below histogram, only record uses that depend on the
    // omnibox suggestion system, i.e., TYPED navigations.  That is, exclude
    // omnibox URL interactions that are treated as reloads or link-following
    // (i.e., cut-and-paste of URLs) or paste-and-go.
    if (ui::PageTransitionTypeIncludingQualifiersIs(
            match.transition, ui::PAGE_TRANSITION_TYPED) &&
        pasted_text.empty()) {
      navigation_metrics::RecordOmniboxURLNavigation(destination_url);
    }

    // The following histograms should be recorded for both TYPED and pasted
    // URLs, but should still exclude reloads.
    if (ui::PageTransitionTypeIncludingQualifiersIs(
            match.transition, ui::PAGE_TRANSITION_TYPED) ||
        ui::PageTransitionTypeIncludingQualifiersIs(match.transition,
                                                    ui::PAGE_TRANSITION_LINK)) {
      net::cookie_util::RecordCookiePortOmniboxHistograms(destination_url);
    }
  }

  end_edit_session();

  if (action) {
    OmniboxEditModelActionClient action_client(
        *(autocomplete_controller()->autocomplete_provider_client()), *this);
    controller_->client()->ExecuteAction(
        action, disposition, match_selection_timestamp, action_client);
  }

  if (!action) {
    searchbox::RecordNonActionSearchMetrics(
        template_url_service, match, is_incognito, match_selection_timestamp);

    BookmarkModel* bookmark_model = controller_->client()->GetBookmarkModel();
    if (bookmark_model && bookmark_model->IsBookmarked(destination_url)) {
      controller_->client()->OnBookmarkLaunched();
    }

    // This block should be the last call in OpenMatch, because controller_ is
    // not guaranteed to exist after client()->OnAutocompleteAccept is called.
    if (destination_url.is_valid()) {
      // This calls RevertAll again.
      base::AutoReset<bool> tmp(&in_revert_, true);
      controller_->client()->OnAutocompleteAccept(
          destination_url, match.post_content.get(), disposition,
          ui::PageTransitionFromInt(match.transition |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR),
          match.type, match_selection_timestamp,
          added_default_scheme_to_typed_url,
          typed_url_had_http_scheme &&
              match.type == omnibox::AutocompleteMatchType::kUrlWhatYouTyped,
          input_text, match,
          autocomplete_controller()->ComputeAlternativeNavMatch(
              alternate_input, alternate_nav_url));
    }
  }
}

void OmniboxEditModel::UpdateFeedbackOnMatch(size_t match_index,
                                             FeedbackType feedback_type) {
  if (match_index == OmniboxPopupSelection::kNoMatch ||
      match_index >= autocomplete_controller()->result().size()) {
    return;
  }
  auto& match = const_cast<AutocompleteMatch&>(
      autocomplete_controller()->result().match_at(match_index));

  // Set the feedback or reset it if the same feedback is given.
  match.feedback_type = match.feedback_type == feedback_type
                            ? FeedbackType::kNone
                            : feedback_type;
  // Update the suggestion appearance.
  observers_.Notify(&Observer::OnContentsChanged);
  // Show the feedback form on negative feedback.
  if (match.feedback_type == FeedbackType::kThumbsDown) {
    controller_->client()->ShowFeedbackPage(
        autocomplete_controller()->input().text(), match.destination_url);
  }
}

bool OmniboxEditModel::AllowKeywordSpaceTriggering() const {
  return GetPrefService()->GetBoolean(omnibox::kKeywordSpaceTriggeringEnabled);
}

bool OmniboxEditModel::ShouldAcceptKeywordAfterInsertingSpaceAtEnd(
    const std::u16string& new_text) {
  // Check if the user has disabled space triggering.
  if (!AllowKeywordSpaceTriggering()) {
    return false;
  }

  // Check a keyword hint was being shown. If the text matches a keyword, a hint
  // would have been shown. Even if this weren't the case, and the input matched
  // a keyword without showing a hint, entering keyword mode in this case would
  // be surprising.
  if (!is_keyword_hint()) {
    return false;
  }

  // Pasting a space shouldn't enter keyword mode. This isn't strictly necessary
  // because `OnAfterPossibleChange()`, the only caller of
  // `ShouldAcceptKeywordAfterInsertingSpaceAtEnd()`, doesn't make the call if
  // there was a paste. But it'd be fragile to rely on that logic.
  if (paste_state_ != PasteState::kNone) {
    return false;
  }

  // `input` must end with space. Typing 'youtube' shouldn't enter
  // keyword mode until the user types a final space.
  if (!IsSpaceCharForAcceptingKeyword(new_text[new_text.length() - 1])) {
    return false;
  }

  // Check the rest of the input matches `keyword`. This isn't necessary,
  // `AutocompleteController` shouldn't show keyword hints on the default match
  // for inputs like 'yout '. But that's not a guarantee.
  if (new_text.substr(0, new_text.length() - 1) != keyword_) {
    return false;
  }

  return true;
}

bool OmniboxEditModel::ShouldAcceptKeywordAfterInsertingSpaceInMiddle(
    std::u16string_view old_text,
    std::u16string_view new_text,
    size_t caret_position) const {
  DCHECK_GE(new_text.length(), caret_position);
  // Check if the user has disabled space triggering.
  if (!AllowKeywordSpaceTriggering()) {
    return false;
  }

  // Unlike `ShouldAcceptKeywordAfterInsertingSpaceAtEnd()`, don't check a
  // keyword hint was being shown. The input may have been 'youtube|query',
  // which won't show a keyword hint, but space should still enter keyword mode.

  // Pasting a space shouldn't enter keyword mode.
  if (paste_state_ != PasteState::kNone) {
    return false;
  }

  // Check a space was inserted in the middle of the input text. E.g.
  // - 'youtube |query'  -> valid
  // - ' |youtube'       -> invalid
  // - 'youtube |'       -> invalid
  // - 'youtube  |query' -> invalid
  // Some of these are redundant with other checks below.
  size_t space_position = caret_position - 1;
  if (caret_position < 2 || old_text.length() < caret_position ||
      new_text.length() == caret_position ||
      !IsSpaceCharForAcceptingKeyword(new_text[space_position]) ||
      base::IsUnicodeWhitespace(new_text[space_position - 1])) {
    return false;
  }

  // If the text preceding the space changed, then it's not a simple space
  // insertion.
  if (old_text.substr(0, space_position) !=
      new_text.substr(0, space_position)) {
    return false;
  }

  // Check if the text was unchanged. E.g. old text was 'youtube[ ]query' and
  // the user replaced the selected space with another space.
  if (old_text == new_text) {
    return false;
  }

  // Check there aren't multiple words preceding the space. E.g.
  // 'youtube google |query' shouldn't accept the 'youtube' keyword.
  if (new_text.substr(0, space_position)
          .find_first_of(base::kWhitespaceUTF16) != std::u16string_view::npos) {
    return false;
  }

  // Check the word preceding the space matches a keyword.
  std::u16string keyword;
  base::TrimWhitespace(new_text.substr(0, space_position), base::TRIM_LEADING,
                       &keyword);
  const TemplateURL* turl =
      autocomplete_controller()->keyword_provider()->GetTemplateUrlForText(
          keyword, controller_->client()->GetTemplateURLService());
  if (!turl || turl->keyword() != keyword) {
    return false;
  }

  return true;
}

//  static
bool OmniboxEditModel::IsSpaceCharForAcceptingKeyword(wchar_t c) {
  switch (c) {
    case 0x0020:  // Space
    case 0x3000:  // Ideographic Space
      return true;
    default:
      return false;
  }
}

void OmniboxEditModel::ClassifyString(const std::u16string& text,
                                      AutocompleteMatch* match,
                                      GURL* alternate_nav_url) const {
  DCHECK(match);
  controller_->client()->GetAutocompleteClassifier()->Classify(
      text, false, false, GetPageClassification(), match, alternate_nav_url);
}

bool OmniboxEditModel::SetInputInProgressNoNotify(bool in_progress) {
  if (user_input_in_progress_ == in_progress) {
    return false;
  }

  user_input_in_progress_ = in_progress;
  if (user_input_in_progress_) {
    metrics_tracker_.set_time_user_first_modified_omnibox(
        base::TimeTicks::Now());
    base::RecordAction(base::UserMetricsAction("OmniboxInputInProgress"));
    autocomplete_controller()->ResetSession();
  }
  return true;
}

void OmniboxEditModel::NotifyObserversInputInProgress(bool in_progress) {
  controller_->client()->OnInputInProgress(in_progress);

  if (user_input_in_progress_ || !in_revert_) {
    controller_->client()->OnInputStateChanged();
  }
}

void OmniboxEditModel::SetFocusState(OmniboxFocusState state,
                                     OmniboxFocusChangeReason reason) {
  if (state == focus_state_) {
    return;
  }

  // Update state and notify view if the omnibox focus or caret visibility
  // changed.
  const bool had_focus = has_focus();
  const bool was_caret_visible = is_caret_visible();
  focus_state_ = state;
  if (view_) {
    if (has_focus() != had_focus) {
      view_->OnFocusChanged();
    }
    if (is_caret_visible() != was_caret_visible) {
      view_->ApplyCaretVisibility();
    }
  }

  controller_->client()->OnFocusChanged(focus_state_, reason);
}

void OmniboxEditModel::OnFaviconFetched(const GURL& page_url,
                                        const gfx::Image& icon) const {
  if (icon.IsEmpty() || !controller_->IsPopupOpen()) {
    return;
  }

  // Notify all affected matches.
  for (size_t i = 0; i < autocomplete_controller()->result().size(); ++i) {
    auto& match = autocomplete_controller()->result().match_at(i);
    if (!AutocompleteMatch::IsSearchType(match.type) &&
        match.destination_url == page_url) {
      observers_.Notify(&Observer::OnMatchIconUpdated, i);
    }
  }
}

std::u16string OmniboxEditModel::GetText() const {
  // Once the model owns primary text, the check for `view_` won't be needed.
  if (view_) {
    return view_->GetText();
  } else {
    NOTREACHED();
  }
}

void OmniboxEditModel::RecordAiModeMetrics(const std::u16string& query,
                                           AimActivation activation) {
  const auto* triggered_feature_service =
      autocomplete_controller()
          ->autocomplete_provider_client()
          ->GetOmniboxTriggeredFeatureService();
  const std::string page_context =
      ::metrics::OmniboxEventProto::PageClassification_Name(
          GetPageClassification());
  std::string third_party;
  if (auto* service = controller_->client()->GetAiModeButtonService()) {
    // `config` may be null if the button wasn't shown.
    if (auto* config = service->GetCurrentConfig()) {
      third_party = (config->id == SearchEngineType::SEARCH_ENGINE_GOOGLE)
                        ? ".google"
                        : ".3p";
    }
  }

  // Record whether or not the AIM page action was shown during the session.
  const bool shown_in_session =
      triggered_feature_service->GetFeatureTriggeredInSession(
          metrics::OmniboxEventProto_Feature::
              OmniboxEventProto_Feature_AIM_PAGE_ACTION_OMNIBOX_ENTRYPOINT);
  RecordAimEntrypointMetric("Omnibox.AimEntrypoint.Shown", shown_in_session,
                            page_context, third_party);

  if (activation == AimActivation::kNotActivated) {
    return;
  }

  // Record whether or not the AIM page action was activated with non-empty
  // query text.
  RecordAimEntrypointMetric("Omnibox.AimEntrypoint.Activated.UserTextPresent",
                            !query.empty(), page_context, third_party);

  // Record the entry method used to activate the AIM page action.
  const bool via_keyboard = activation == AimActivation::kKeyboard;
  RecordAimEntrypointMetric("Omnibox.AimEntrypoint.Activated.ViaKeyboard",
                            via_keyboard, page_context, third_party);

  // Record button click metrics if activated via click or keyboard (not context
  // menu).
  // Note, the page classification mapping is different than for the histograms
  // above. And despite its name being '...Click...', its logged for keyboard
  // activation too.
  if (activation == AimActivation::kClickOrGesture ||
      activation == AimActivation::kKeyboard) {
    OmniboxEventProto::PageClassification classification =
        GetPageClassification();
    const char* surface = "WebOmnibox";
    if (omnibox::IsNtpOmnibox(classification)) {
      surface = "NtpOmnibox";
    } else if (omnibox::IsSearchResultsPage(classification)) {
      surface = "SrpOmnibox";
    }
    std::string action =
        base::StrCat({"ContextualSearch.AiModeButtonClick.", surface});
    base::RecordAction(base::UserMetricsAction(action.c_str()));
    base::UmaHistogramBoolean(action, true);
  }
}

bool OmniboxEditModel::ShouldOpenAimPopup(
    AimActivation activation,
    omnibox::AutocompleteMatchType current_match_type) {
  if (!controller_->client()->IsAimPopupEnabled()) {
    return false;
  }

  // In general, adding a context will always open the AIM popup, while the AIM
  // button will prefer to navigate to the AI page with a query prepopulated.
  if (activation == AimActivation::kContextMenu) {
    return true;
  }

  if (base::FeatureList::IsEnabled(omnibox::kAiModeEntryPointAlwaysNavigates)) {
    return false;
  }

  // When the default suggestion is selected and the text is unmodified or
  // clobbered, then there is no text to prepopulate, so resort to opening the
  // AIM popup. `kNoMatch` is used on NTP focus and some other edge cases.
  if ((popup_selection_.line == 0 ||
       popup_selection_.line == OmniboxPopupSelection::kNoMatch) &&
      (!user_input_in_progress_ || user_text_.empty())) {
    return true;
  }

  // If a URL match has been selected, there are privacy concerns with
  // prepopulating the URL when navigating to the AI page, so instead open the
  // AIM popup. This also applies to when the default suggestion is still
  // selected with a user edit that defaults a URL.
  if (!AutocompleteMatch::IsSearchType(current_match_type)) {
    return true;
  }

  return false;

  // In summary:
  // - Default suggestion selected:
  //   - The text is unmodified -> AIM popup
  //   - The text is clobbered -> AIM popup
  //   - The text is modified, not empty, and defaults a URL -> AIM popup
  //   - The text is modified, not empty, and defaults a search -> AI page
  // - A non default suggestion is selected, regardless of user input state:
  //   - If a URL suggestion is selected -> AIM popup
  //   - If a search suggestion is selected -> AI page
}

void OmniboxEditModel::InitializeQueryContextualizerIfNeeded() {
  if (query_contextualizer_initialized_) {
    return;
  }

  query_contextualizer_initialized_ = true;
#if !BUILDFLAG(IS_ANDROID)
  if (!controller_->client()->IsChromeOmniboxClient()) {
    return;
  }

  auto* chrome_omnibox_client =
      static_cast<ChromeOmniboxClient*>(controller_->client());
  auto* profile = chrome_omnibox_client->profile();
  if (!profile || !chrome_omnibox_client->browser()) {
    return;
  }

  auto get_session_callback = base::BindRepeating(
      &OmniboxEditModel::GetOrCreateContextualSearchSessionHandle,
      base::Unretained(this), profile);
  auto get_viewport_options_callback =
      base::BindRepeating([]() -> std::optional<lens::ImageEncodingOptions> {
        return std::nullopt;
      });

  query_contextualizer_delegate_ =
      std::make_unique<contextual_tasks::DesktopQueryContextualizerDelegate>(
          profile, std::move(get_session_callback),
          std::move(get_viewport_options_callback),
          contextual_tasks::ContextualTasksContextServiceFactory::GetForProfile(
              profile),
          base::BindRepeating(
              [](ChromeOmniboxClient* client) -> BrowserWindowInterface* {
                return client->browser();
              },
              base::Unretained(chrome_omnibox_client)));
  auto* service =
      contextual_tasks::ContextualTasksServiceFactory::GetForProfile(profile);
  query_contextualizer_ =
      std::make_unique<contextual_tasks::QueryContextualizer>(
          service, query_contextualizer_delegate_.get());
#endif
}

contextual_search::ContextualSearchSessionHandle*
OmniboxEditModel::GetOrCreateContextualSearchSessionHandle(Profile* profile) {
  if (!session_handle_) {
    auto* service = ContextualSearchServiceFactory::GetForProfile(profile);
    if (!service) {
      return nullptr;
    }
    auto config_params = std::make_unique<
        contextual_search::ContextualSearchContextController::ConfigParams>();
    session_handle_ = service->CreateSession(
        std::move(config_params),
        contextual_search::ContextualSearchSource::kOmnibox,
        lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
    if (session_handle_) {
      session_handle_->CheckSearchContentSharingSettings(profile->GetPrefs());
      // Start the session so submissions record their query metrics instead
      // of `QuerySubmittedWithoutSessionStart`. The handle is brand new here,
      // so this cannot restart an existing session; a later
      // `NotifySessionStarted()` from the contextualizer on this same handle
      // is harmless since it happens before any submit and the recorder
      // keeps its original start time. For a text-only direct submit this
      // runs right before `CreateSearchUrl()`, so the omnibox's
      // `Time.ToSubmission` is ~0 by design: it has no earlier "session
      // opened" moment.
      session_handle_->NotifySessionStarted();
    }
  }
  return session_handle_.get();
}

void OmniboxEditModel::NavigateToAiModeWithContextualizer(
    const std::u16string& query_text) {
  bool sts_active =
      session_handle_ &&
      session_handle_->smart_tab_sharing_active().value_or(false);
  contextual_tasks::QueryContextualizer::ContextualizeParams params;
  params.task_id = std::nullopt;
  params.query_text = base::UTF16ToUTF8(query_text);
  params.on_ineligible_callback = base::DoNothing();
  params.on_processed_callback = base::DoNothing();
  auto on_contextualized_callback = base::BindOnce(
      &OmniboxEditModel::
          NavigateToAiModeWithContextualizerOnContextualizationComplete,
      weak_factory_.GetWeakPtr(), query_text,
      ui::mojom::WindowOpenDisposition::kCurrentTab);
  if (contextual_tasks::GetIsContextualTasksNonBlockingUrlNavigationEnabled()) {
    params.on_uploads_started_callback = std::move(on_contextualized_callback);
    params.complete_callback = base::DoNothing();
  } else {
    params.complete_callback = std::move(on_contextualized_callback);
  }
  params.enable_smart_tab_selection = sts_active;
  query_contextualizer_->Contextualize(std::move(params));
}

void OmniboxEditModel::
    NavigateToAiModeWithContextualizerOnContextualizationComplete(
        const std::u16string& query_text,
        ui::mojom::WindowOpenDisposition disposition,
        base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
            session_handle) {
#if !BUILDFLAG(IS_ANDROID)
  if (!controller_->client()->IsChromeOmniboxClient()) {
    return;
  }
  auto* chrome_omnibox_client =
      static_cast<ChromeOmniboxClient*>(controller_->client());

  auto* profile = chrome_omnibox_client->profile();
  // Create session handle so metrics can get recorded when a user enters AI
  // mode through the omnibox entrypoint.
  auto* active_session_handle = session_handle.get();
  if (!active_session_handle) {
    active_session_handle = GetOrCreateContextualSearchSessionHandle(profile);
  }

  if (active_session_handle) {
    auto request_info =
        std::make_unique<contextual_search::ContextualSearchContextController::
                             CreateSearchUrlRequestInfo>();
    request_info->query_text = base::UTF16ToUTF8(query_text);
    request_info->query_start_time = base::Time::Now();
    request_info->search_url_type = contextual_search::
        ContextualSearchContextController::SearchUrlType::kAim;
    request_info->aim_entry_point =
        omnibox::DESKTOP_CHROME_OMNIBOX_KEYWORD_ENTRY_POINT;
    request_info->invocation_source =
        lens::LensOverlayInvocationSource::kOmniboxContextualQuery;

    active_session_handle->CreateSearchUrl(
        std::move(request_info),
        base::BindOnce(
            &OmniboxEditModel::
                NavigateToAiModeWithContextualizerNavigateToUrlWithSession,
            weak_factory_.GetWeakPtr(), active_session_handle->AsWeakPtr(),
            query_text, disposition));
    return;
  }

  // No session is available, so `CreateSearchUrl()` will not record the
  // submission; record it here instead.
  RecordAiModeSubmitWithoutSessionMetrics(query_text);

  GURL ai_mode_url =
      GetUrlForAim(chrome_omnibox_client->GetTemplateURLService(),
                   omnibox::DESKTOP_CHROME_OMNIBOX_KEYWORD_ENTRY_POINT,
                   /*query_start_time=*/base::Time::Now(), query_text,
                   lens::LensOverlayInvocationSource::kOmniboxContextualQuery,
                   /*additional_params=*/{});

  NavigateToAiModeWithContextualizerNavigateToUrlWithSession(
      nullptr, query_text, disposition, ai_mode_url);
#endif
}

void OmniboxEditModel::
    NavigateToAiModeWithContextualizerNavigateToUrlWithSession(
        base::WeakPtr<contextual_search::ContextualSearchSessionHandle>
            session_handle,
        const std::u16string& query_text,
        ui::mojom::WindowOpenDisposition disposition,
        GURL url) {
#if !BUILDFLAG(IS_ANDROID)
  auto* chrome_omnibox_client =
      static_cast<ChromeOmniboxClient*>(controller_->client());
  auto* location_bar = chrome_omnibox_client->GetLocationBar();
  content::WebContents* web_contents =
      location_bar ? location_bar->GetWebContents() : nullptr;

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle> new_handle;
  auto* service = ContextualSearchServiceFactory::GetForProfile(
      chrome_omnibox_client->profile());
  if (session_handle && service) {
    new_handle = service->GetSession(session_handle->session_id(),
                                     session_handle->invocation_source());
    if (new_handle) {
      new_handle->set_smart_tab_sharing_active(
          session_handle->smart_tab_sharing_active());
      new_handle->set_smart_tab_sharing_toggled_since_last_turn(
          session_handle->smart_tab_sharing_toggled_since_last_turn());
      new_handle->set_sts_toggled_removed_contexts(
          session_handle->sts_toggled_removed_contexts());
      new_handle->SetSubmittedContextTokens(
          session_handle->GetSubmittedContextTokens());
      new_handle->SetPersistedTabs(session_handle->GetPersistedTabs());
      new_handle->set_deselected_tabs_urls(
          session_handle->deselected_tabs_urls());
      new_handle->CheckSearchContentSharingSettings(
          chrome_omnibox_client->profile()->GetPrefs());
    }
  }

  // This submit is done with the omnibox's session. Release the omnibox's
  // handle so the next submit starts a fresh session, whether or not the
  // session was handed to a tab via `new_handle`. Keeping it would reuse a
  // session that already counted a query, and when a tab does take it over
  // (e.g. a full-tab AI Mode follow-up) the tab retagging the shared metrics
  // recorder as `ContextualTasks` would misattribute all later omnibox
  // submits in this window. Delete it asynchronously:
  // `ComposeboxQueryController::CreateSearchUrl()` usually runs this callback
  // synchronously, so the handle's own `CreateSearchUrl()` frame is still on
  // the stack here.
  if (session_handle && session_handle_.get() == session_handle.get()) {
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(session_handle_));
  }

  if (new_handle && web_contents) {
    auto navigation_handle_callback = base::BindOnce(
        [](std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
               handle,
           base::WeakPtr<content::WebContents> web_contents,
           base::WeakPtr<content::NavigationHandle> navigation_handle) {
          if (!web_contents) {
            return;
          }
          auto* helper =
              ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
                  web_contents.get());
          helper->SetTaskSession(std::nullopt, std::move(handle), nullptr);
        },
        std::move(new_handle), web_contents->GetWeakPtr());

    chrome_omnibox_client->OpenUrlWithCallback(
        url, disposition, std::move(navigation_handle_callback));

    // Manually close the popup and revert text synchronously here because
    // `OpenUrlWithCallback` uses the asynchronous version of `Navigate()`.
    // In the `else` block, `OpenUrl` uses the synchronous `Navigate()`, which
    // causes the browser to immediately shift focus and reset state. For the
    // async branch, doing it manually ensures immediate UI feedback.
    if (view_) {
      base::AutoReset<bool> tmp(&in_revert_, true);
      view_->RevertAll();
    }
  } else {
    chrome_omnibox_client->OpenUrl(url, disposition);
  }
#endif
}

void OmniboxEditModel::NavigateToAiModeWithoutContextualizer(
    const std::u16string& query_text) {
  RecordAiModeSubmitWithoutSessionMetrics(query_text);
  GURL ai_mode_url =
      GetUrlForAim(controller_->client()->GetTemplateURLService(),
                   omnibox::DESKTOP_CHROME_OMNIBOX_KEYWORD_ENTRY_POINT,
                   /*query_start_time=*/base::Time::Now(), query_text,
                   lens::LensOverlayInvocationSource::kOmniboxContextualQuery,
                   /*additional_params=*/{});
  controller_->client()->OpenUrl(ai_mode_url);
}

void OmniboxEditModel::NavigateToThirdPartyAiMode(
    const std::u16string& query_text) {
  auto* config = GetAiModeButtonUiConfig(controller_);
  std::string url(query_text.empty() ? config->navigation_url_empty
                                     : config->navigation_url);
  TemplateURLService* turl_service =
      controller_->client()->GetTemplateURLService();
  GURL ai_mode_url = turl_service->ExpandUrlTemplate(url, query_text);
  if (ai_mode_url.is_valid()) {
    controller_->client()->OpenUrl(ai_mode_url);
  }
}
