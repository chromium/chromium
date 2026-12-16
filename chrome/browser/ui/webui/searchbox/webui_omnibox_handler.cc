// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"

#include <memory>
#include <utility>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_tasks/active_task_context_provider.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/ai_mode_button_service_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/searchbox_context_data.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/ai_mode_page_action_controller.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_pedal_implementations.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/search/omnibox_utils.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_prefs.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_omnibox_client.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/grit/new_tab_page_resources.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/pref_names.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/navigation_metrics/navigation_metrics.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_controller_emitter.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_result.h"
#include "components/omnibox/browser/contextual_search_provider.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_event_global_tracker.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "components/omnibox/browser/searchbox.mojom-shared.h"
#include "components/omnibox/browser/searchbox_utils.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/search_engines/ai_mode_button_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "net/cookies/cookie_util.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/webui/resource_path.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/views/widget/widget.h"

namespace {

searchbox::mojom::SelectionLineState ConvertLineState(
    OmniboxPopupSelection::LineState state) {
  switch (state) {
    case OmniboxPopupSelection::LineState::kNormal:
      return searchbox::mojom::SelectionLineState::kNormal;
    case OmniboxPopupSelection::LineState::kKeywordMode:
      return searchbox::mojom::SelectionLineState::kKeywordMode;
    case OmniboxPopupSelection::LineState::kFocusedButtonAim:
      return searchbox::mojom::SelectionLineState::kFocusedButtonAim;
    case OmniboxPopupSelection::LineState::kFocusedButtonAction:
      return searchbox::mojom::SelectionLineState::kFocusedButtonAction;
    case OmniboxPopupSelection::LineState::kFocusedButtonRemoveSuggestion:
      return searchbox::mojom::SelectionLineState::
          kFocusedButtonRemoveSuggestion;
    default:
      // WebUI omnibox doesn't support the other UIs and their focus states.
      NOTREACHED() << static_cast<int>(state);
  }
}

bool IsActiveTab(content::WebContents* web_contents,
                 std::optional<int32_t> tab_id) {
  if (!tab_id.has_value()) {
    // If no `tab_id` is specified (e.g. unit tests, transient window/tab
    // lifecycle states, or untagged searchbox contexts), fallback to treating
    // as active.
    return true;
  }
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents);
  if (!browser_window_interface) {
    return false;
  }
  tabs::TabInterface* active_tab =
      browser_window_interface->GetActiveTabInterface();
  if (!active_tab) {
    if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
      active_tab = tab_list->GetActiveTab();
    }
  }
  return active_tab && tab_id.value() == active_tab->GetHandle().raw_value();
}

}  // namespace

WebuiOmniboxHandler::WebuiOmniboxHandler(
    mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_page,
    MetricsReporter* metrics_reporter,
    OmniboxController* omnibox_controller,
    Profile* profile,
    content::WebContents* web_contents,
    GetSessionHandleCallback get_session_callback)
    : ContextualSearchboxHandler(std::move(pending_page_handler),
                                 std::move(pending_page),
                                 profile,
                                 web_contents,
                                 /*client=*/nullptr,
                                 std::move(get_session_callback)),
      web_contents_observer_(/*handler=*/this, web_contents),
      metrics_reporter_(metrics_reporter) {
  // Keep a reference to the OmniboxController instance owned by the
  // `OmniboxView`.
  CHECK(omnibox_controller);
  CHECK(profile);
  controller_ = omnibox_controller;
  SendAvailableKeywordModels();
  autocomplete_controller_observation_.Observe(autocomplete_controller());
  edit_model_observation_.Observe(omnibox_controller->edit_model());

  auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  if (aim_eligibility_service) {
    // `base::Unretained(this)` is safe here (and below) because `this` owns
    // the subscriptions and will automatically unsubscribe them when the
    // destructor for this class is invoked (thereby preventing any access to
    // freed memory).
    aim_eligibility_subscription_ =
        aim_eligibility_service->RegisterEligibilityChangedCallback(
            base::BindRepeating(
                &WebuiOmniboxHandler::OnAimPopupEligibilityChanged,
                base::Unretained(this)));
  }
  if (auto* ai_mode_button_service =
          AiModeButtonServiceFactory::GetForProfile(profile_)) {
    ai_mode_config_subscription_ =
        ai_mode_button_service->RegisterOnConfigChanged(base::BindRepeating(
            &WebuiOmniboxHandler::OnAiModeButtonConfigChanged,
            base::Unretained(this)));
  }
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      omnibox::kShowAiModeOmniboxButton,
      base::BindRepeating(&WebuiOmniboxHandler::OnAimPopupEligibilityChanged,
                          base::Unretained(this)));
  pref_change_registrar_.Add(
      contextual_search::kSearchContentSharingSettings,
      base::BindRepeating(&WebuiOmniboxHandler::OnContentSharingPolicyChanged,
                          base::Unretained(this)));

  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    tab_will_detach_subscription_ = tab->RegisterWillDetach(base::BindRepeating(
        &WebuiOmniboxHandler::OnTabWillDetach, base::Unretained(this)));
    tab_did_insert_subscription_ = tab->RegisterDidInsert(base::BindRepeating(
        &WebuiOmniboxHandler::OnTabDidInsert, base::Unretained(this)));
  }

  OnAimPopupEligibilityChanged();
  OnContentSharingPolicyChanged();

  // Ensure the page receives the current autocomplete state on startup.
  // This handles the case where results are generated before the remote is
  // bound and the handler is created and starts observing the
  // AutocompleteController.
  if (base::FeatureList::IsEnabled(
          omnibox::kOmniboxWebUIPopupStabilizeStartupShow)) {
    OnResultChanged(controller_->autocomplete_controller(), false);
  }
}

WebuiOmniboxHandler::~WebuiOmniboxHandler() = default;

void WebuiOmniboxHandler::ActivateKeyword(
    uint8_t line,
    const GURL& url,
    base::TimeTicks match_selection_timestamp,
    searchbox::mojom::KeywordActivationMethod activation_method) {
  if (!edit_model() || !autocomplete_controller()) {
    return;
  }
  const AutocompleteMatch* match = GetMatchWithUrl(line, url);
  if (!match) {
    // This can happen due to asynchronous updates changing the result while
    // the web UI is referencing a stale match.
    return;
  }
  // The rest of this function mirrors
  // `OmniboxSuggestionButtonRowView::ButtonPressed()` for clicks and taps, and
  // `OmniboxEditModel::StepPopupSelection()` for keyboard entry.
  OmniboxPopupSelection selection(
      line, OmniboxPopupSelection::LineState::kKeywordMode);
  // Note: Since keyword mode logic depends on state of the edit model, the
  // selection must first be set to prepare for keyword mode before accepting.
  edit_model()->SetPopupSelection(selection);
  // Don't re-enter keyword mode if already in it. This occurs when the user
  // was in keyword mode and re-clicked the same or a different keyword chip.
  if (edit_model()->is_keyword_hint()) {
    metrics::OmniboxEventProto::KeywordModeEntryMethod entry_method;
    switch (activation_method) {
      case searchbox::mojom::KeywordActivationMethod::kClick:
        entry_method = metrics::OmniboxEventProto::CLICK_HINT_VIEW;
        break;
      case searchbox::mojom::KeywordActivationMethod::kTap:
        entry_method = metrics::OmniboxEventProto::TAP_HINT_VIEW;
        break;
      case searchbox::mojom::KeywordActivationMethod::kKeyboard:
        // Like the Views popup, all keyboard entries are logged as `TAB`, even
        // though e.g. arrow keys can also select an instant keyword match.
        entry_method = metrics::OmniboxEventProto::TAB;
        break;
    }
    edit_model()->AcceptKeyword(entry_method);
  }
}

void WebuiOmniboxHandler::QueryAutocomplete(
    int32_t query_id,
    std::optional<int32_t> tab_id,
    const std::u16string& input,
    bool prevent_inline_autocomplete,
    uint32_t cursor_position,
    omnibox::SuggestInventory suggest_inventory,
    bool is_on_focus,
    const std::string& keyword,
    searchbox::mojom::InputMethod input_method) {
  if (!edit_model() || !autocomplete_controller()) {
    return;
  }
  if (!omnibox::internal::IsWebUIOmniboxFullPopupEnabled()) {
    if (tab_id.has_value()) {
      return;
    }
    SearchboxHandler::QueryAutocomplete(
        query_id, /*tab_id=*/std::nullopt, input, prevent_inline_autocomplete,
        cursor_position, suggest_inventory, is_on_focus, keyword, input_method);
    return;
  }

  if (!IsActiveTab(web_contents_.get(), tab_id)) {
    // Query IPC arrived for a background tab (e.g., user switched tabs while
    // IPC was in flight). Update that tab's saved draft text without querying
    // autocomplete.
    tabs::TabInterface* const target_tab =
        tab_id.has_value() ? GetTabForProfile(tab_id.value()) : nullptr;
    auto* const current_window =
        webui::GetBrowserWindowInterface(web_contents_.get());
    // Fail closed when `current_window` is null (e.g. while a pooled popup
    // WebContents is detached between windows) so an unattached popup cannot
    // bypass window scoping or match a detached tab via `nullptr == nullptr`.
    const bool belongs_to_same_window =
        target_tab && current_window &&
        target_tab->GetBrowserWindowInterface() == current_window;
    if (belongs_to_same_window && target_tab->GetContents()) {
      OmniboxViewViews::SetUserTextForTab(target_tab->GetContents(), input,
                                          cursor_position);
    }
    return;
  }

  // Captured before starting the query, which may update the edit model.
  const bool is_zero_prefix_query_of_permanent_text =
      is_on_focus && !edit_model()->user_input_in_progress();

  SearchboxHandler::QueryAutocomplete(
      query_id, /*tab_id=*/std::nullopt, input, prevent_inline_autocomplete,
      cursor_position, suggest_inventory, is_on_focus, keyword, input_method);

  // Ensure the `OmniboxEditModel` reflects the current input state.
  //
  // The query above has been started either way. But don't write a zero-prefix
  // query of the permanent text back into the native view: such a query
  // doesn't change what the view should show, and because it arrives
  // asynchronously, writing it back can clobber newer native state. E.g. the
  // second press of a double-click on the elided URL unelides it and selects a
  // word. If the WebUI receives the first click's state only after that press,
  // the zero-prefix query that it then issues would re-elide the URL here and
  // drop that selection.
  if (auto* view = edit_model()->view();
      view && !is_zero_prefix_query_of_permanent_text) {
    view->SetWindowTextAndCaretPos(input, cursor_position,
                                   /*update_popup=*/false,
                                   /*notify_text_changed=*/false);
  }
}

void WebuiOmniboxHandler::OpenLensSearch() {
  if (!edit_model()) {
    return;
  }
  // Every popup Lens entrypoint, including the Lens icon (click or keyboard),
  // ends up here. Opening Lens counts as using the IPH's promoted feature.
  if (omnibox::kAskGLensIconIph.Get()) {
    if (auto* const user_education =
            BrowserUserEducationInterface::MaybeGetForWebUiContents(
                web_contents_.get())) {
      user_education->NotifyFeaturePromoFeatureUsed(
          feature_engagement::kIPHOmniboxAskGLensIconFeature,
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent);
    }
  }
  edit_model()->OpenLensSearch();
}

void WebuiOmniboxHandler::AddTabContext(
    int32_t tab_id,
    bool delay_upload,
    searchbox::mojom::TabAttachmentSource source,
    AddTabContextCallback callback) {
  if (!contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs())) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  auto* const browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents_.get());
  if (!browser_window_interface || !edit_model()) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  tabs::TabInterface* const tab = GetTabForProfile(tab_id);
  content::WebContents* const tab_contents = tab ? tab->GetContents() : nullptr;
  TabUIHelper* const tab_ui_helper = tab ? TabUIHelper::From(tab) : nullptr;
  if (!tab || tab->GetBrowserWindowInterface() != browser_window_interface ||
      !tab_contents || !tab_ui_helper) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }

  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser_window_interface);
  if (!searchbox_context_data) {
    std::move(callback).Run(base::unexpected(
        contextual_search::ContextUploadErrorType::kBrowserProcessingError));
    return;
  }
  auto context = searchbox_context_data->TakePendingContext();
  if (!context) {
    context = std::make_unique<SearchboxContextData::Context>();
  }

  if (source == searchbox::mojom::TabAttachmentSource::kCurrentTabChip) {
    context->invocation_source =
        lens::LensOverlayInvocationSource::kOmniboxPageAction;
  }

  auto tab_attachment = searchbox::mojom::TabAttachment::New();
  tab_attachment->tab_id = tab_id;
  tab_attachment->title = base::UTF16ToUTF8(tab_ui_helper->GetTitle());
  tab_attachment->url = tab_contents->GetLastCommittedURL();
  tab_attachment->source = source;
  context->file_infos.push_back(
      searchbox::mojom::SearchContextAttachment::NewTabAttachment(
          std::move(tab_attachment)));

  searchbox_context_data->SetPendingContext(std::move(context));

  auto context_token = base::UnguessableToken::Create();
  // When a tab is selected from the NTP context menu, immediately underline
  // it on the tabstrip (before the popup opens and before any async context
  // uploads begin) so the user gets immediate visual feedback.
  if (base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox)) {
    selected_tabs[context_token] = tab_id;
    if (auto* active_task_context_provider = GetActiveTaskContextProvider()) {
      active_task_context_provider->AddLocalTabUnderline(
          tabs::TabHandle(tab_id));
    }
  }

  // Adding context should always open the AI popup, which `kContextMenu`
  // guarantees.
  edit_model()->OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu);
  std::move(callback).Run(base::ok(context_token));
}
void WebuiOmniboxHandler::StepSelection(
    OmniboxPopupSelection::Direction direction,
    OmniboxPopupSelection::Step step) {
  searchbox::mojom::SelectionStep mojom_step;
  switch (step) {
    case OmniboxPopupSelection::Step::kWholeLine: {
      mojom_step = searchbox::mojom::SelectionStep::kWholeLine;
      break;
    }
    case OmniboxPopupSelection::Step::kStateOrLine: {
      mojom_step = searchbox::mojom::SelectionStep::kStateOrLine;
      break;
    }
    case OmniboxPopupSelection::Step::kAllLines: {
      mojom_step = searchbox::mojom::SelectionStep::kAllLines;
      break;
    }
    default: {
      NOTREACHED();
    }
  }
  page_->StepSelection(direction == OmniboxPopupSelection::Direction::kForward
                           ? searchbox::mojom::SelectionDirection::kForward
                           : searchbox::mojom::SelectionDirection::kBackward,
                       mojom_step);
}

void WebuiOmniboxHandler::OpenCurrentSelection(
    ui::mojom::WindowOpenDisposition disposition) {
  page_->OpenCurrentSelection(disposition);
}

void WebuiOmniboxHandler::SetAimButtonVisible(bool visible) {
  page_->SetAimButtonVisible(visible);
}

void WebuiOmniboxHandler::DetachFromOmniboxController() {
  edit_model_observation_.Reset();
  autocomplete_controller_observation_.Reset();
  controller_ = nullptr;
  web_contents_observer_.ScopedObserve(nullptr);
  // The snapshots hold matches from the old window's results.
  autocomplete_result_snapshots_.clear();
  DetachFromBrowserWindow();
}

void WebuiOmniboxHandler::AttachToOmniboxController(
    OmniboxController* omnibox_controller) {
  CHECK(omnibox_controller);
  controller_ = omnibox_controller;
  autocomplete_controller_observation_.Observe(autocomplete_controller());
  edit_model_observation_.Observe(omnibox_controller->edit_model());
  AttachToBrowserWindow();

  content::WebContents* active_contents = nullptr;
  if (auto* browser_window_interface =
          webui::GetBrowserWindowInterface(web_contents_)) {
    if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
      if (auto* active_tab = tab_list->GetActiveTab()) {
        active_contents = active_tab->GetContents();
      }
    }
  }
  web_contents_observer_.ScopedObserve(active_contents);

  // Only hidden popups move, and hiding cleared the page's results. The new
  // window has results only when the move happens while its popup opens, e.g.
  // from `Show()` after synchronous matches arrived; send them then. The page
  // keeps its selected line across result updates, so also send the new
  // window's selection rather than let the page apply the old one to it.
  if (autocomplete_controller()->result().empty()) {
    return;
  }
  OnStart(autocomplete_controller(), autocomplete_controller()->input());
  OnResultChanged(autocomplete_controller(), /*default_match_changed=*/false);
  OnSelectionChanged(OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch),
                     edit_model()->GetPopupSelection());
}

ui::mojom::WindowOpenDisposition
WebuiOmniboxHandler::ComputeWindowOpenDisposition(uint8_t mouse_button,
                                                  bool alt_key,
                                                  bool ctrl_key,
                                                  bool meta_key,
                                                  bool shift_key,
                                                  bool via_keyboard) {
  return via_keyboard
             ? searchbox::ComputeOpenDispositionFromModifiersAndLogToUma(
                   shift_key, ctrl_key, alt_key, meta_key)
             : ui::DispositionFromClick(
                   /*middle_button=*/mouse_button == 1, alt_key, ctrl_key,
                   meta_key, shift_key);
}

bool WebuiOmniboxHandler::ShouldShowFirstContextualDescription() const {
  return omnibox::kAskGShowFirstDescription.Get() &&
         autocomplete_controller() &&
         autocomplete_controller()
             ->GetSuggestionGroupHeaderText(
                 omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH)
             .empty();
}

bool WebuiOmniboxHandler::SupportsKeywordMode() const {
  return true;
}

void WebuiOmniboxHandler::OverrideIconPaths(
    const AutocompleteMatch& match,
    searchbox::mojom::AutocompleteMatch* mojom_match) const {
  // Override contextual search spark loupe icon for GROUP_CONTEXTUAL_SEARCH.
  // Results on the omnibox webui will use an arrow icon instead.
  if (match.suggestion_group_id == omnibox::GroupId::GROUP_CONTEXTUAL_SEARCH) {
    mojom_match->icon_path =
        omnibox::kAskGSwapSuggestionIcon.Get()
            ? searchbox_internal::kSearchSparkIconResourceName
            : searchbox_internal::kReplyRotated180IconResourceName;
  }

  // Show a side panel icon in front of the "Opens in side panel" description.
  // Description icons are new; consider moving this to its own hook (e.g.
  // GetDescriptionIconPath()) depending on how this parameter evolves.
  // For now we are keeping this icon override scoped to webui omnibox.
  // The icon reflects the physical side the contextual tasks panel opens on.
  if (ContextualSearchProvider::HasSidePanelDescription(
          match, autocomplete_controller()->autocomplete_provider_client())) {
    mojom_match->description_icon_path =
        side_panel_prefs::IsSidePanelRightAligned(
            *profile_->GetPrefs(), SidePanelEntryId::kContextualTasks)
            ? searchbox_internal::kDockToLeftIconResourceName
            : searchbox_internal::kDockToRightIconResourceName;
  }
  SearchboxHandler::OverrideIconPaths(match, mojom_match);
}

void WebuiOmniboxHandler::OnFocusChanged(bool focused) {
  if (!edit_model()) {
    return;
  }
  if (focused) {
    if (omnibox::internal::IsWebUIOmniboxFullPopupEnabled()) {
      if (omnibox_controller() &&
          omnibox_controller()->popup_state_manager()->popup_state() ==
              OmniboxPopupState::kNone) {
        return;
      }
    }
    edit_model()->OnSetFocus(/*control_down=*/false);
    // The user focused the WebUI input directly (e.g. clicking into a popup a
    // draft kept open), so its own selection replaces the one saved on blur.
    if (auto* popup_view = edit_model()->popup_view()) {
      popup_view->ClearSavedSelectionForFocusChange();
    }
  } else {
    edit_model()->OnWillKillFocus();
    // Delay killing focus for full popup until state is properly synced in
    // omnibox_popup_view_full_webui's `OnTabChanged`
    if (!omnibox::internal::IsWebUIOmniboxFullPopupEnabled()) {
      // Kill focus on focus loss to properly terminate the edit session and
      // reset popup and keyword state.
      edit_model()->OnKillFocus();
    }
  }
  UpdateAimButtonVisibility();
}

// TODO(crbug.com/469098088): Use something other than
//   `AutocompleteController::Observer::OnStart()` to reduce the IPC overhead
//   due to the fact that `AutocompleteController::Start()` gets invoked on
//   *every* keystroke in the Omnibox.
void WebuiOmniboxHandler::OnStart(AutocompleteController* controller,
                                  const AutocompleteInput& input) {
  const AutocompleteProviderClient* client =
      autocomplete_controller()->autocomplete_provider_client();
  bool cobrowse_blocked = (omnibox::kAskGCoBrowse.Get() ||
                           omnibox::kAskGCoBrowseWithVisualSelection.Get()) &&
                          client && !client->ShouldOpenCoBrowsePanel();
  bool composebox_blocked = omnibox::kAskGComposeBox.Get() && client &&
                            !client->ShouldOpenComposeboxForAskG();
  bool ask_g_fallback_to_lens = cobrowse_blocked || composebox_blocked;
  // Check if there are zero suggest (either on NTP or on web) or the
  // input text is empty (necessary because `IsZeroSuggest()` is false on
  // clobber).
  page_->UpdateLensSearchEligibility(
      ContextualSearchProvider::LensEntrypointEligible(input, client) &&
      !ask_g_fallback_to_lens &&
      (input.IsZeroSuggest() || input.text().empty()));
}

void WebuiOmniboxHandler::OnResultChanged(AutocompleteController* controller,
                                          bool default_match_changed) {
  // TODO: (crbug.com/506266490) - Clean up these metrics since it is no longer
  // relevant to track after moving to factory pattern for searchbox::mojom.
  if (metrics_reporter_ && !metrics_reporter_->HasLocalMark("FirstAccess")) {
    metrics_reporter_->Mark("FirstAccess");
    base::UmaHistogramBoolean(
        "Omnibox.Popup.WebUI.PageRemoteIsBoundOnFirstCall", true);
  }

  if (metrics_reporter_ && !metrics_reporter_->HasLocalMark("ResultChanged")) {
    metrics_reporter_->Mark("ResultChanged");
  }

  UpdateAimButtonVisibility();

  SearchboxHandler::OnResultChanged(controller, default_match_changed);
}

void WebuiOmniboxHandler::SetPopupSelection(
    searchbox::mojom::OmniboxPopupSelectionPtr selection) {
  if (!edit_model() || !autocomplete_controller()) {
    return;
  }
  SearchboxHandler::SetPopupSelection(std::move(selection));
  UpdateAimButtonVisibility();
}

void WebuiOmniboxHandler::OnSelectionChanged(
    OmniboxPopupSelection old_selection,
    OmniboxPopupSelection selection) {
  page_->UpdateSelection(
      searchbox::mojom::OmniboxPopupSelection::New(
          old_selection.line, ConvertLineState(old_selection.state),
          old_selection.action_index),
      searchbox::mojom::OmniboxPopupSelection::New(
          selection.line, ConvertLineState(selection.state),
          selection.action_index));
  UpdateAimButtonVisibility();
}

void WebuiOmniboxHandler::OnCharTyped(base::TimeTicks timestamp) {
  if (metrics_reporter_ && !metrics_reporter_->HasLocalMark("CharTyped")) {
    metrics_reporter_->Mark("CharTyped", timestamp);
  }
}

void WebuiOmniboxHandler::OnActiveTabChanged(TabListInterface& tab_list,
                                             tabs::TabInterface* tab) {
  web_contents_observer_.ScopedObserve(tab->GetContents());
  ContextualSearchboxHandler::OnActiveTabChanged(tab_list, tab);
  UpdateAimButtonVisibility();
}

void WebuiOmniboxHandler::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  edit_model_observation_.Reset();
  autocomplete_controller_observation_.Reset();
  controller_ = nullptr;
  UpdateTabListObservation(nullptr);
}

void WebuiOmniboxHandler::OnTabDidInsert(tabs::TabInterface* tab) {
  if (auto* browser_window_interface = tab->GetBrowserWindowInterface()) {
    // The window can be absent in unit tests that stub out the browser.
    BrowserWindow* const browser_window =
        BrowserWindow::FromBrowser(browser_window_interface);
    if (auto* location_bar =
            browser_window ? browser_window->GetLocationBar() : nullptr) {
      if (auto* omnibox_controller = location_bar->GetOmniboxController()) {
        edit_model_observation_.Reset();
        autocomplete_controller_observation_.Reset();
        controller_ = omnibox_controller;
        autocomplete_controller_observation_.Observe(autocomplete_controller());
        edit_model_observation_.Observe(omnibox_controller->edit_model());
        if (auto* helper = OmniboxPopupWebContentsHelper::FromWebContents(
                web_contents_.get())) {
          helper->set_omnibox_controller(omnibox_controller);
        }
        UpdateTabListObservation(
            TabListInterface::From(browser_window_interface));
      }
    }
  }
}

void WebuiOmniboxHandler::UpdateAimButtonVisibility() {
  if (omnibox_controller() &&
      omnibox_controller()->client()->IsChromeOmniboxClient()) {
    auto* client =
        static_cast<ChromeOmniboxClient*>(omnibox_controller()->client());
    if (LocationBar* location_bar = client->GetLocationBar()) {
      if (auto* ai_mode_controller = omnibox::AiModePageActionController::From(
              location_bar->GetBrowser())) {
        ai_mode_controller->UpdatePageAction();
      }
      SetAimButtonVisible(
          omnibox::AiModePageActionController::ShouldShowPageAction(
              profile_, *location_bar));
    }
  }
}

WebuiOmniboxHandler::WebContentsObserver::WebContentsObserver(
    WebuiOmniboxHandler* handler,
    content::WebContents* web_contents)
    : handler_(handler) {
  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents);
  if (browser_window_interface) {
    if (auto* tab_list = TabListInterface::From(browser_window_interface)) {
      if (auto* active_tab = tab_list->GetActiveTab()) {
        Observe(active_tab->GetContents());
      }
    }
  }
}

void WebuiOmniboxHandler::WebContentsObserver::ScopedObserve(
    content::WebContents* web_contents) {
  Observe(web_contents);
}

void WebuiOmniboxHandler::WebContentsObserver::DidFinishNavigation(
    content::NavigationHandle* handle) {
  handler_->OnNavigationFinished(handle);
}

int WebuiOmniboxHandler::GetContextMenuMaxTabSuggestions() {
  omnibox::InputState input_state = GetInputState();
  if (auto it = input_state.max_inputs_by_type.find(
          omnibox::InputType::INPUT_TYPE_BROWSER_TAB);
      it != input_state.max_inputs_by_type.end()) {
    return it->second;
  }
  return omnibox::kContextMenuMaxTabSuggestions.Get();
}

void WebuiOmniboxHandler::OnContentSharingPolicyChanged() {
  page_->UpdateContentSharingPolicy(
      contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile_->GetPrefs()));
}

void WebuiOmniboxHandler::OnAimPopupEligibilityChanged() {
  InitializeInputStateModel();
  UpdateAimButtonVisibility();

  page_->UpdateAimPopupEligibility(
      omnibox::IsAimPopupEnabled(profile_) &&
      profile_->GetPrefs()->GetBoolean(omnibox::kShowAiModeOmniboxButton));
}

void WebuiOmniboxHandler::OnAiModeButtonConfigChanged(
    const AiModeButtonUiConfig* config) {
  if (!config) {
    return;
  }
  GURL compose_icon(
      features::IsWebUIRoundedIconsEnabled()
          ? "chrome://resources/cr_components/searchbox/icons/search_spark.svg"
          : "chrome://resources/cr_components/searchbox/icons/"
            "search_spark_old.svg");
  std::string favicon_url(config->favicon_url);
  if (config->id != SearchEngineType::SEARCH_ENGINE_GOOGLE &&
      !favicon_url.empty()) {
    GURL chrome_favicon_url("chrome://favicon2/");
    chrome_favicon_url =
        net::AppendQueryParameter(chrome_favicon_url, "iconUrl", favicon_url);
    chrome_favicon_url =
        net::AppendQueryParameter(chrome_favicon_url, "size", "32");
    chrome_favicon_url =
        net::AppendQueryParameter(chrome_favicon_url, "scaleFactor", "2x");
    compose_icon = chrome_favicon_url;
  }
  page_->SetAimButtonConfig(
      base::UTF16ToUTF8(config->text), base::UTF16ToUTF8(config->tooltip),
      base::UTF16ToUTF8(config->a11y_label), compose_icon);
}

void WebuiOmniboxHandler::OnNavigationFinished(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->HasCommitted() && navigation_handle->IsInMainFrame()) {
    page_->OnTabStripChanged();
  }
}
