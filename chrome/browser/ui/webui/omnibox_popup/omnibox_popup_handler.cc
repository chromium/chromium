// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"

#include <optional>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/history_clusters/history_clusters_tab_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/omnibox/omnibox_placeholder_util.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_dogfood_feedback.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_logging_utils.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/suggest_template_info_mojo_utils.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/message.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/models/menu_model.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/color_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

// Returns whether the page's input should expect URLs, like the Views omnibox.
bool PrefersUrlInput(const ui::InputMethod* input_method) {
  return OmniboxViewViews::GetPreferredTextInputType(input_method) ==
         ui::TEXT_INPUT_TYPE_URL;
}

}  // namespace

OmniboxPopupHandler::OmniboxPopupHandler(
    mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> receiver,
    mojo::PendingRemote<omnibox_popup::mojom::Page> page,
    content::WebContents* web_contents,
    OmniboxController* controller)
    : receiver_(this, std::move(receiver)),
      page_(std::move(page)),
      web_contents_(web_contents),
      controller_(controller) {
  if (controller_ && controller_->client()) {
    if (auto* turl_service = controller_->client()->GetTemplateURLService()) {
      template_url_service_observation_.Observe(turl_service);
    }
  }
  NotifyDefaultSearchProviderChanged();
}

OmniboxPopupHandler::~OmniboxPopupHandler() = default;

void OmniboxPopupHandler::DetachFromOmniboxController() {
  controller_ = nullptr;
  // These describe the text in the old window's omnibox. The page reports new
  // values on its next edit in the new window.
  latest_selection_ = gfx::Range();
  show_full_url_ = false;
  can_undo_ = false;
  can_redo_ = false;
}

void OmniboxPopupHandler::AttachToOmniboxController(
    OmniboxController* controller) {
  CHECK(controller);
  controller_ = controller;
}

void OmniboxPopupHandler::ShowContextMenu(const gfx::Point& point) {
  if (embedder_) {
    embedder_->ShowContextMenu(point, nullptr);
  }
}

void OmniboxPopupHandler::ExecuteContextMenuAction(
    omnibox_popup::mojom::ContextMenuActionPtr action) {
  // Don't expose the WebUI context menu's browser-side actions unless the
  // menu is enabled.
  if (!base::FeatureList::IsEnabled(
          omnibox::kWebUIOmniboxPopupWebUIContextMenu)) {
    mojo::ReportBadMessage(
        "ExecuteContextMenuAction requires the WebUI context menu feature.");
    return;
  }
  if ((action->is_tool() && action->get_tool() < 0) ||
      (action->is_model() && action->get_model() < 0)) {
    mojo::ReportBadMessage(
        "ExecuteContextMenuAction requires non-negative tool/model keys.");
    return;
  }
  if (auto* helper =
          OmniboxPopupWebContentsHelper::FromWebContents(web_contents_)) {
    helper->ExecuteContextMenuAction(std::move(action));
  }
}

// TODO(crbug.com/553005514): Add traces for popup dismissal (CloseUI/Hide) and
// in-flight query cancellation when the Omnibox is closed rapidly or queries
// arrive from inactive tabs.
void OmniboxPopupHandler::CloseUI() {
  if (embedder_) {
    // NOTE: `embedder_->CloseUI()` transitions the popup state to `kNone`,
    // which prompts `LocationBarView::OnPopupStateChanged()` to centrally clear
    // Views focus and notify the edit model via `OnKillFocus()`.
    embedder_->CloseUI();
  }
  // Return keyboard focus to the active webpage.
  if (controller_ && controller_->client()) {
    controller_->client()->FocusWebContents();
  }
}

void OmniboxPopupHandler::OnSelectionChanged(const gfx::Range& selection,
                                             uint32_t sequence_number,
                                             bool show_full_url) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  latest_selection_ = selection;
  show_full_url_ = show_full_url;
}

void OmniboxPopupHandler::Revert(uint32_t sequence_number) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  if (controller_ && controller_->edit_model()) {
    if (auto* popup_view = controller_->edit_model()->popup_view()) {
      popup_view->SetIsReverting(true);
    }
    controller_->edit_model()->Revert();
    if (auto* popup_view = controller_->edit_model()->popup_view()) {
      popup_view->SetIsReverting(false);
    }
  }
  latest_selection_ = gfx::Range(0, 0);
  show_full_url_ = false;
}

void OmniboxPopupHandler::RevertTemporaryText(uint32_t sequence_number) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  if (controller_ && controller_->edit_model() &&
      controller_->edit_model()->has_temporary_text()) {
    controller_->edit_model()->RevertTemporaryTextAndPopup();
  }
}

void OmniboxPopupHandler::OnInputCleared(uint32_t sequence_number) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  latest_selection_ = gfx::Range(0, 0);
  show_full_url_ = false;
  if (controller_ && controller_->edit_model()) {
    OmniboxEditModel* model = controller_->edit_model();
    const bool was_user_input_in_progress = model->user_input_in_progress();
    // TODO(b/504668292): Vet if this setting of `SetWindowTextAndCaretPos` can
    // be removed. Right now `FullWebUIOmniboxInteractiveTest.ClearAndSwitchTab`
    // relies on this, since it checks if the Views Omnibox has the same string
    // as the WebUI Omnibox, but it might not be needed in production.
    if (auto* view = model->view()) {
      view->SetWindowTextAndCaretPos(
          /*text=*/std::u16string(), /*caret_pos=*/0, /*update_popup=*/false,
          /*notify_text_changed=*/false);
    }
    model->SetUserText(std::u16string());
    // Rerun autocomplete on empty text for typed input (matching Views); keep
    // zero-prefix suggestions when clearing permanent text.
    if (was_user_input_in_progress) {
      model->StartAutocomplete(/*prevent_inline_autocomplete=*/true);
    }
  }
}

void OmniboxPopupHandler::StartUserInput(uint32_t sequence_number) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  if (controller_ && controller_->edit_model()) {
    controller_->edit_model()->SetInputInProgress(true);
  }
}

void OmniboxPopupHandler::OnPaste(const std::string& text,
                                  const gfx::Range& selection,
                                  uint32_t sequence_number) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  gfx::Range prev_selection = latest_selection_;
  latest_selection_ = selection;
  show_full_url_ = false;

  if (controller_ && controller_->edit_model()) {
    OmniboxEditModel* model = controller_->edit_model();
    model->OnPaste();

    // The old text is deliberately set to the "empty string" in order to align
    // with the logic in `OmniboxViewViews::OnOmniboxPasteComplete()`.
    std::u16string u16_old_text;
    std::u16string u16_new_text = base::UTF8ToUTF16(text);

    if (auto* view = model->view()) {
      view->SetWindowTextAndCaretPos(
          u16_new_text, std::min(selection.end(), u16_new_text.length()),
          /*update_popup=*/false, /*notify_text_changed=*/false);
    }

    OmniboxView::StateChanges state_changes;
    state_changes.old_text = &u16_old_text;
    state_changes.new_text = &u16_new_text;
    state_changes.new_selection = selection;
    state_changes.selection_differs =
        (!prev_selection.is_empty() || !selection.is_empty()) &&
        !prev_selection.EqualsIgnoringDirection(selection);
    state_changes.text_differs = u16_old_text != u16_new_text;
    // By definition, a PASTE operation cannot enter/exit keyword mode, so
    // `keyword_differs` is always set to `false`.
    state_changes.keyword_differs = false;
    // Since "old text" is an empty string and "new text" is a (potentially)
    // non-empty string, a PASTE operation is never going to be a deletion, so
    // `just_deleted_text` is always set to `false`.
    state_changes.just_deleted_text = false;

    bool something_changed = model->OnAfterPossibleChange(
        state_changes, /*allow_keyword_ui_change=*/true);

    if (something_changed &&
        (state_changes.text_differs || state_changes.keyword_differs)) {
      // TODO(b/514811525): Trigger URL component emphasis in WebUI.
      model->OnChanged();
    }
  }
}

void OmniboxPopupHandler::OnAcceptAdditionalText(const std::string& text,
                                                 uint32_t sequence_number) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  const std::u16string u16_text = base::UTF8ToUTF16(text);
  latest_selection_ = gfx::Range(u16_text.length());
  show_full_url_ = false;

  if (controller_ && controller_->edit_model()) {
    // The WebUI already checked that the additional text should be accepted,
    // so don't use `OmniboxEditModel::AcceptAdditionalText()`, whose checks
    // read this model's selection and inline autocompletion, which can lag
    // behind the WebUI's.
    OmniboxEditModel* model = controller_->edit_model();
    model->SetUserTextKeepingMatches(u16_text);
    if (OmniboxView* view = model->view()) {
      view->SetWindowTextAndCaretPos(u16_text, u16_text.length(),
                                     /*update_popup=*/false,
                                     /*notify_text_changed=*/false);
    }
  }
}

void OmniboxPopupHandler::RequestInputState() {
  NotifyDefaultSearchProviderChanged();
  auto* edit_model = controller_ ? controller_->edit_model() : nullptr;
  auto* popup_view = edit_model ? edit_model->popup_view() : nullptr;
  if (popup_view) {
    popup_view->SyncNativeStateToWebUI(/*query_zps=*/false,
                                       /*show_full_url=*/false);
  }
}

void OmniboxPopupHandler::OnShow() {
  page_->OnShow();
}

void OmniboxPopupHandler::OnContextMenuClosed() {
  page_->OnContextMenuClosed();
}

void OmniboxPopupHandler::SetInputState(
    const std::string& text,
    const gfx::Range& selection,
    bool user_input_in_progress,
    const std::string& full_url,
    bool is_focused,
    const std::string& permanent_display_text,
    bool show_full_url,
    omnibox_popup::mojom::MatchesUpdate matches_update,
    searchbox::mojom::InputKeywordModelPtr keyword_model,
    bool is_tab_switch,
    omnibox_popup::mojom::LatencyJourneyPtr latency_journey) {
  current_sequence_number_++;
  TRACE_EVENT("omnibox", "OmniboxPopupHandler::SetInputState",
              "sequence_number", current_sequence_number_, "is_focused",
              is_focused, "is_tab_switch", is_tab_switch);

  latest_selection_ = selection;
  show_full_url_ = show_full_url;

  auto state = omnibox_popup::mojom::OmniboxInputState::New();
  state->sequence_number = current_sequence_number_;
  state->text = text;
  state->selection = selection;
  state->user_input_in_progress = user_input_in_progress;
  state->full_url = full_url;
  state->is_focused = is_focused;
  state->permanent_display_text = permanent_display_text;
  state->show_full_url = show_full_url;
  state->matches_update = matches_update;
  state->keyword_model = std::move(keyword_model);
  state->is_tab_switch = is_tab_switch;
  state->url_emphasis = ComputeUrlEmphasis(text);
  state->unelided_url_emphasis = ComputeUrlEmphasis(full_url);
  if (is_tab_switch && user_input_in_progress && controller_ &&
      controller_->edit_model()) {
    AutocompleteMatch current_match = controller_->edit_model()->CurrentMatch();
    auto mojom_match = searchbox::mojom::AutocompleteMatch::New();
    mojom_match->suggest_template =
        suggest_template_info::CreateSuggestTemplateInfo(current_match);
    mojom_match->destination_url = current_match.destination_url;
    mojom_match->fill_into_edit = current_match.fill_into_edit;
    mojom_match->inline_autocompletion = current_match.inline_autocompletion;
    mojom_match->is_search_type =
        AutocompleteMatch::IsSearchType(current_match.type);
    mojom_match->type =
        omnibox::AutocompleteMatchTypeToString(current_match.type);
    mojom_match->allowed_to_be_default_match =
        current_match.allowed_to_be_default_match;
    mojom_match->icon_url = current_match.icon_url;
    const bookmarks::BookmarkModel* bookmark_model =
        controller_->client()->GetBookmarkModel();
    const bool is_bookmarked =
        bookmark_model &&
        bookmark_model->IsBookmarked(current_match.destination_url);
    const TemplateURLService* turl_service =
        controller_->client()->GetTemplateURLService();
    const TemplateURL* associated_keyword_turl =
        (turl_service && !current_match.associated_keyword.empty())
            ? turl_service->GetTemplateURLForKeyword(
                  current_match.associated_keyword)
            : nullptr;
    mojom_match->icon_path = SearchboxHandler::VectorIconToResourceName(
        current_match.GetVectorIcon(is_bookmarked, associated_keyword_turl));
    state->current_match = std::move(mojom_match);
  }
  // The input language is the same for all widgets, but Windows only tells the
  // focused window's input method when it changes, and that's the popup's
  // while the user types in it.
  views::Widget* widget = web_contents_
                              ? views::Widget::GetTopLevelWidgetForNativeView(
                                    web_contents_->GetNativeView())
                              : nullptr;
  ui::InputMethod* input_method = widget ? widget->GetInputMethod() : nullptr;
  if (input_method &&
      !input_method_observation_.IsObservingSource(input_method)) {
    input_method_observation_.Reset();
    input_method_observation_.Observe(input_method);
  }
  state->prefers_url_input = PrefersUrlInput(input_method);
  state->drag_url = GetDragUrl(permanent_display_text);
  // Extract active tab ID if in a Chrome browser window context.
  if (controller_ && controller_->client()->IsChromeOmniboxClient()) {
    auto* chrome_client =
        static_cast<ChromeOmniboxClient*>(controller_->client());
    auto* browser = chrome_client->browser();
    auto* tab_strip = browser ? browser->GetTabStripModel() : nullptr;
    auto* tab = tab_strip ? tab_strip->GetActiveTab() : nullptr;
    if (tab) {
      state->tab_id = tab->GetHandle().raw_value();
    }
  }
  if (latency_journey) {
    TRACE_EVENT_INSTANT("omnibox",
                        "OmniboxPopupHandler::SetInputState:LatencyJourney",
                        "histogram", latency_journey->histogram_name);
  }
  state->latency_journey = std::move(latency_journey);
  page_->SetInputState(std::move(state));
}

void OmniboxPopupHandler::SetFocus(bool is_focused,
                                   bool query_zps,
                                   bool select_all,
                                   bool show_full_url) {
  page_->SetFocus(is_focused, query_zps, select_all, show_full_url);
}

void OmniboxPopupHandler::FocusSearchWithDefaultSearchEngineKeywordMode() {
  if (page_.is_bound()) {
    page_->FocusSearchWithDefaultSearchEngineKeywordMode();
  }
}

void OmniboxPopupHandler::ClearAutocompleteMatches() {
  page_->ClearAutocompleteMatches();
}

void OmniboxPopupHandler::ClearPopup(base::OnceClosure callback) {
  page_->ClearPopup(std::move(callback));
}

void OmniboxPopupHandler::OnTemplateURLServiceChanged() {
  NotifyDefaultSearchProviderChanged();
}

void OmniboxPopupHandler::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
}

void OmniboxPopupHandler::OnInputMethodDestroyed(
    const ui::InputMethod* input_method) {
  input_method_observation_.Reset();
}

void OmniboxPopupHandler::OnInputLocaleChanged() {
  page_->SetPrefersUrlInput(
      PrefersUrlInput(input_method_observation_.GetSource()));
}

void OmniboxPopupHandler::NotifyDefaultSearchProviderChanged() {
  if (!page_.is_bound()) {
    return;
  }
  const bool is_dark_mode =
      web_contents_ &&
      color_utils::IsDark(web_contents_->GetColorProvider().GetColor(
          kColorOmniboxIconBackground));
  const TemplateURLService* template_url_service =
      template_url_service_observation_.GetSource();
  const TemplateURL* default_provider =
      template_url_service ? template_url_service->GetDefaultSearchProvider()
                           : nullptr;
  auto placeholder_type = omnibox_popup::mojom::PlaceholderType::kNone;
  std::string search_engine_name;
  if (default_provider) {
    // Use the user profile, since the popup can be in TopChromeWebUIProfile,
    // which is shared by the windows of all profiles.
    Profile* profile =
        web_contents_ ? webui::GetUserProfile(web_contents_) : nullptr;
    placeholder_type =
        omnibox::ShouldUseAskPlaceholderText(
            omnibox::IsAimPopupEnabled(profile), template_url_service)
            ? omnibox_popup::mojom::PlaceholderType::kAskOrTypeUrl
            : omnibox_popup::mojom::PlaceholderType::kSearchOrTypeUrl;
    search_engine_name = base::UTF16ToUTF8(default_provider->short_name());
  }
  page_->SetDefaultSearchProvider(
      GetDefaultSearchProviderIcon(template_url_service, is_dark_mode),
      placeholder_type, search_engine_name);
}

void OmniboxPopupHandler::LogEscapeAction(
    omnibox_popup::mojom::OmniboxEscapeAction action) {
  base::UmaHistogramEnumeration("Omnibox.Escape", action);
}

void OmniboxPopupHandler::OpenAimPopup(bool via_keyboard) {
  if (controller_) {
    controller_->edit_model()->OpenSelection(
        OmniboxPopupSelection(
            OmniboxPopupSelection::kNoMatch,
            OmniboxPopupSelection::LineState::kFocusedButtonAim),
        via_keyboard);
  }
}

void OmniboxPopupHandler::OnCutOrCopy(uint32_t sequence_number,
                                      bool is_cut,
                                      const std::string& full_text,
                                      const gfx::Range& selection) {
  if (sequence_number < current_sequence_number_) {
    return;
  }
  gfx::Range prev_selection = latest_selection_;
  latest_selection_ =
      is_cut ? gfx::Range(selection.GetMin(), selection.GetMin()) : selection;

  if (!controller_ || !controller_->edit_model()) {
    return;
  }

  std::u16string u16_old_text = base::UTF8ToUTF16(full_text);
  size_t sel_min = selection.GetMin();
  size_t sel_max = std::min(selection.GetMax(), u16_old_text.length());
  if (sel_min > sel_max) {
    sel_min = sel_max;
  }
  std::u16string u16_selected_text =
      u16_old_text.substr(sel_min, sel_max - sel_min);
  bool is_select_all = (sel_min == 0 && sel_max == u16_old_text.length() &&
                        !u16_old_text.empty());

  GURL url;
  bool write_url = false;
  controller_->edit_model()->AdjustTextForCopy(sel_min, &u16_selected_text,
                                               &url, &write_url);

  if (is_select_all) {
    base::UmaHistogramCounts1M(OmniboxEditModel::kCutOrCopyAllTextHistogram, 1);

    const auto last_omnibox_focus =
        controller_->edit_model()->last_omnibox_focus();
    if (!last_omnibox_focus.is_null()) {
      omnibox::LogFocusToCutOrCopyAllTextTime(
          base::TimeTicks::Now() - last_omnibox_focus,
          controller_->autocomplete_controller() &&
              controller_->autocomplete_controller()->input().IsZeroSuggest(),
          controller_->edit_model()->GetPageClassification());
    }

    if (write_url && url.is_valid() && controller_->client() &&
        controller_->client()->IsChromeOmniboxClient()) {
      if (auto* browser =
              static_cast<ChromeOmniboxClient*>(controller_->client())
                  ->browser()) {
        if (auto* browser_elements = BrowserElements::From(browser)) {
          browser_elements->NotifyEvent(kBrowserViewElementId,
                                        kOmniboxUrlCopiedEventId);
        }
      }
    }

    if (web_contents_) {
      if (auto* clusters_helper =
              HistoryClustersTabHelper::FromWebContents(web_contents_)) {
        clusters_helper->OnOmniboxUrlCopied();
      }
    }
  }

  // TODO(b/522957982): Update this variable to also reflect IME state (to
  // better align with `TextfieldModel::CutOrCopyAllowed()` logic).
  bool is_cut_or_copy_allowed = !selection.is_empty();
  if (is_cut_or_copy_allowed) {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    // Use the user profile, since the popup can be in TopChromeWebUIProfile,
    // which is shared by the windows of all profiles.
    if (web_contents_ &&
        webui::GetUserProfile(web_contents_)->IsOffTheRecord()) {
      writer.MarkAsOffTheRecord();
    }
    writer.WriteText(u16_selected_text);
  }

  std::u16string u16_new_text =
      is_cut ? (u16_old_text.substr(0, sel_min) + u16_old_text.substr(sel_max))
             : u16_old_text;
  gfx::Range new_selection = is_cut ? gfx::Range(sel_min, sel_min) : selection;

  if (is_cut) {
    if (auto* view = controller_->edit_model()->view()) {
      view->SetWindowTextAndCaretPos(u16_new_text, sel_min,
                                     /*update_popup=*/false,
                                     /*notify_text_changed=*/false);
    }
  }

  OmniboxView::StateChanges state_changes;
  state_changes.old_text = &u16_old_text;
  state_changes.new_text = &u16_new_text;
  state_changes.new_selection = new_selection;
  state_changes.selection_differs =
      (!prev_selection.is_empty() || !new_selection.is_empty()) &&
      !prev_selection.EqualsIgnoringDirection(new_selection);
  state_changes.text_differs = is_cut && (u16_old_text != u16_new_text);
  state_changes.keyword_differs = false;
  state_changes.just_deleted_text = is_cut && !u16_selected_text.empty();

  bool something_changed = controller_->edit_model()->OnAfterPossibleChange(
      state_changes, /*allow_keyword_ui_change=*/true);

  if (something_changed &&
      (state_changes.text_differs || state_changes.keyword_differs)) {
    controller_->edit_model()->OnChanged();
  }
}

void OmniboxPopupHandler::SetEditHistoryState(bool can_undo, bool can_redo) {
  can_undo_ = can_undo;
  can_redo_ = can_redo;
}

void OmniboxPopupHandler::OpenDevTools() {
  CHECK(base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxPopupDebug));
  if (web_contents_) {
    DevToolsWindow::OpenDevToolsWindow(web_contents_,
                                       DevToolsOpenedByAction::kUnknown);
  }
}

void OmniboxPopupHandler::OpenDogfoodFeedback() {
  if (!omnibox::kWebUIOmniboxFullPopupDogfoodFeedback.Get() || !controller_ ||
      !controller_->client()->IsChromeOmniboxClient()) {
    return;
  }
  auto* browser =
      static_cast<ChromeOmniboxClient*>(controller_->client())->browser();
  if (!browser) {
    return;
  }
  omnibox_dogfood_feedback::ShowFeedbackForm(browser);
}

void OmniboxPopupHandler::AdvanceFocus(bool reverse) {
  if (auto* helper =
          OmniboxPopupWebContentsHelper::FromWebContents(web_contents_)) {
    helper->AdvanceFocus(reverse);
  }
}

void OmniboxPopupHandler::RequestAimHint(RequestAimHintCallback callback) {
  // Only the full WebUI omnibox shows the hint in this page. Otherwise the
  // omnibox view shows it and records its impressions.
  const OmniboxView* view =
      controller_ ? controller_->edit_model()->view() : nullptr;
  if (!view || !view->IsFullWebUIOmnibox()) {
    std::move(callback).Run(std::string());
    return;
  }
  // `hint` is the AIM hint only if the omnibox is focused and AIM is enabled.
  std::u16string hint;
  std::optional<std::u16string> unused_a11y_hint;
  omnibox::ComputePlaceholderText(*controller_, hint, unused_a11y_hint);
  if (!omnibox::IsAimPlaceholderText(*controller_, hint) ||
      omnibox::AreAimHintImpressionLimitsReached(
          *controller_, /*aim_hint_currently_shown=*/false)) {
    std::move(callback).Run(std::string());
    return;
  }
  omnibox::RecordAimHintImpression(*controller_);
  std::move(callback).Run(base::UTF16ToUTF8(hint));
}

searchbox::mojom::UrlEmphasisPtr OmniboxPopupHandler::ComputeUrlEmphasis(
    const std::string& text) const {
  const auto* edit_model = controller_ ? controller_->edit_model() : nullptr;
  const bool text_is_url = edit_model && edit_model->CurrentTextIsURL();
  const bool is_user_input = edit_model && edit_model->user_input_in_progress();
  return SearchboxHandler::ComputeUrlEmphasis(
      base::UTF8ToUTF16(text), text_is_url,
      /*include_security_style=*/!is_user_input,
      controller_ ? controller_->client() : nullptr);
}

GURL OmniboxPopupHandler::GetDragUrl(
    const std::string& permanent_display_text) const {
  if (!controller_ || !web_contents_ || permanent_display_text.empty()) {
    return GURL();
  }

  // The URL that `OmniboxViewViews::OnWriteDragData()` writes for a selection
  // of all of the unedited permanent text, whichever text the omnibox shows
  // right now. This doesn't call `OmniboxEditModel::AdjustTextForCopy()` for
  // it, since that requests the `AutocompleteClassifier`, which creates it if
  // it doesn't exist yet, and this runs for every input state.
  OmniboxClient* const client = controller_->client();
  const GURL url = omnibox::GetUrlForCopyOfUnmodifiedText(
      client->GetNavigationEntryURL(),
      client->GetContextualTasksInnerFrameURL());
  if (!url.is_valid()) {
    return GURL();
  }

  // The page writes the URL to the drag. In a drag, the browser replaces a URL
  // that the page's process may not request, e.g. a view-source: URL, with
  // `content::kBlockedURL` (see `RenderWidgetHostImpl::StartDragging()`).
  // Leave such a URL out, so that the page drags its text instead.
  if (!content::ChildProcessSecurityPolicy::GetInstance()->CanRequestURL(
          web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
          url)) {
    return GURL();
  }
  return url;
}
