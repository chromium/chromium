// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_full_popup_webui_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_webui.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/tab_contents/chrome_web_contents_view_focus_helper.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/url_constants.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/search_engines/template_url_service.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/widget/widget.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace {

searchbox::mojom::InputKeywordModelPtr CreateInputKeywordModel(
    KeywordState keyword_state,
    const std::u16string& keyword,
    const OmniboxClient* client) {
  if (keyword_state == KeywordState::kNone) {
    CHECK(keyword.empty());
    return nullptr;
  }
  CHECK(!keyword.empty());
  const searchbox::mojom::KeywordType type =
      keyword_state == KeywordState::kKeyword
          ? searchbox::mojom::KeywordType::kInKeyword
          : searchbox::mojom::KeywordType::kChip;
  const TemplateURLService* turl_service =
      client ? client->GetTemplateURLService() : nullptr;
  const TemplateURL* turl =
      turl_service ? turl_service->GetTemplateURLForKeyword(keyword) : nullptr;
  return SearchboxHandler::CreateInputKeywordModel(type, keyword, turl, client);
}

}  // namespace

OmniboxPopupViewFullWebUI::OmniboxPopupViewFullWebUI(
    OmniboxView* omnibox_view,
    OmniboxController* controller,
    LocationBar* location_bar,
    std::unique_ptr<OmniboxPopupHost> popup_host,
    base::RepeatingClosure on_ready_callback)
    : OmniboxPopupViewWebUI(omnibox_view,
                            controller,
                            location_bar,
                            std::move(popup_host)),
      on_ready_callback_(std::move(on_ready_callback)) {}

OmniboxPopupViewFullWebUI::~OmniboxPopupViewFullWebUI() = default;

void OmniboxPopupViewFullWebUI::UpdatePopupAppearance() {
  // Intentional no-op in Full WebUI mode. Suggestions and content updates are
  // handled directly via WebUI Mojo handlers and specific event hooks
  // (focus, tab switch). Avoid calling `OnFocus()` or
  // `SyncNativeStateToWebUI()` here, as that would clobber selection and cause
  // focus fights during deactivation or autocomplete changes.
}

// static
void OmniboxPopupViewFullWebUI::AcceptDraftForBlur(
    OmniboxEditModel& edit_model) {
  // Blurring closes the dropdown, so keep the selected match as the user's
  // draft.
  if (edit_model.user_input_in_progress() && edit_model.has_temporary_text()) {
    edit_model.AcceptTemporaryTextAsUserText();
  }
  // Keep the inline autocompletion as part of the draft. The WebUI and
  // the native view are re-synced from `user_text()` (e.g. when focus is
  // restored on window reactivation, or the popup closes), which would
  // otherwise drop it.
  edit_model.AcceptInlineAutocompletionAsUserText();
}

// static
void OmniboxPopupViewFullWebUI::BlurOmnibox(
    OmniboxController& controller,
    bool is_window_active,
    bool should_keep_popup_open,
    base::FunctionRef<void()> move_focus) {
  OmniboxEditModel* edit_model = controller.edit_model();
  AcceptDraftForBlur(*edit_model);

  // Blur the popup view before reverting, so that it saves the selection the
  // user had, like `OmniboxViewViews::OnBlur()`.
  if (OmniboxPopupView* popup_view = edit_model->popup_view()) {
    popup_view->OnBlur();
  }

  // Only revert unedited text when focus moves within the window, so that
  // switching to another window and back doesn't change the omnibox (e.g. a
  // typed prefix of the page's URL that was inline autocompleted to it).
  if (is_window_active) {
    edit_model->RevertUneditedText();
  }

  move_focus();
  edit_model->OnKillFocus();

  // Close the popup unless the host keeps it open or the user has an
  // uncommitted draft. Keyword mode counts as a draft even if the user text is
  // empty.
  // NOTE: Query values directly from edit model, as they are not guaranteed to
  // remain consistent after calling `Revert()` or `OnKillFocus()`.
  if (!should_keep_popup_open && !edit_model->HasDraft()) {
    if (controller.popup_state_manager()->popup_state() ==
        OmniboxPopupState::kFull) {
      controller.popup_state_manager()->SetPopupState(OmniboxPopupState::kNone);
    }
  }
}

#if BUILDFLAG(IS_LINUX)
// static
bool OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive(
    const OmniboxController& controller,
    const views::Widget* browser_widget) {
  // Leave a deactivation while a Views menu runs as is: e.g. the popup widget
  // can't take focus back then (see
  // `OmniboxPopupFullPresenter::ShouldReceiveFocus()`).
  return browser_widget && browser_widget->ShouldPaintAsActive() &&
         !browser_widget->IsTreeActive() &&
         !views::MenuController::GetActiveInstance() &&
         controller.popup_state_manager()->popup_state() ==
             OmniboxPopupState::kFull &&
         controller.edit_model()->has_focus();
}

// static
std::vector<base::CallbackListSubscription>
OmniboxPopupViewFullWebUI::RegisterDeferredBlurCallbacks(
    views::Widget& browser_widget,
    const base::RepeatingClosure& callback) {
  std::vector<base::CallbackListSubscription> subscriptions;
  subscriptions.push_back(
      browser_widget.RegisterPaintAsActiveChangedCallback(callback));
  subscriptions.push_back(
      browser_widget.RegisterTreeActiveChangedCallback(callback));
  return subscriptions;
}
#endif  // BUILDFLAG(IS_LINUX)

void OmniboxPopupViewFullWebUI::SyncNativeStateToWebUI(bool query_zps,
                                                       bool show_full_url) {
  SyncNativeStateToWebUIImpl(
      query_zps ? omnibox_popup::mojom::MatchesUpdate::kQueryZps
                : omnibox_popup::mojom::MatchesUpdate::kDefault,
      show_full_url);
}

void OmniboxPopupViewFullWebUI::SyncNativeStateToWebUIPreservingMatches() {
  SyncNativeStateToWebUIImpl(
      omnibox_popup::mojom::MatchesUpdate::kPreserveMatches,
      /*show_full_url=*/false);
}

void OmniboxPopupViewFullWebUI::SyncNativeStateToWebUIImpl(
    omnibox_popup::mojom::MatchesUpdate matches_update,
    bool show_full_url,
    bool end_latency_journey) {
  TRACE_EVENT("omnibox", "OmniboxPopupViewFullWebUI::SyncNativeStateToWebUI",
              "matches_update", matches_update);
  auto* edit_model = controller()->edit_model();

  edit_model->ResetDisplayTexts();
  auto* popup_handler = GetPopupHandler();
  if (!popup_handler) {
    if (matches_update == omnibox_popup::mojom::MatchesUpdate::kQueryZps) {
      pending_query_zps_ = true;
    }
    if (show_full_url) {
      pending_show_full_url_ = true;
    }
    return;
  }

  const bool pending_query_zps = std::exchange(pending_query_zps_, false);
  const bool pending_show_full_url =
      std::exchange(pending_show_full_url_, false);
  if (pending_query_zps && edit_model->has_focus() &&
      !edit_model->user_input_in_progress()) {
    matches_update = omnibox_popup::mojom::MatchesUpdate::kQueryZps;
  }
  if (pending_show_full_url && edit_model->has_focus()) {
    show_full_url = true;
  }

  bool user_input_in_progress = edit_model->user_input_in_progress();
  std::u16string permanent_display_text = edit_model->GetPermanentDisplayText();
  std::u16string text =
      user_input_in_progress ? edit_model->user_text() : permanent_display_text;
  bool focus = edit_model->has_focus();
  const std::u16string full_url = controller()->client()->GetFormattedFullURL();
  bool should_show_full_url =
      show_full_url && !user_input_in_progress && !full_url.empty();
  // Default to select-all on permanent URLs when there's no saved, native or
  // WebUI selection to keep below (empty text defaults to Range(0, 0)).
  gfx::Range selection(
      0, should_show_full_url ? full_url.length() : text.length());

  // `last_sent_text_` is null after a state reset (e.g., tab switch).
  // Otherwise, check if `text` has diverged from what WebUI currently has.
  const bool text_changed = !last_sent_text_ || text != *last_sent_text_;

  const gfx::Range handler_selection = popup_handler->latest_selection();
  // When `user_input_in_progress` is false, a highlight may have been created
  // against the unelided `full_url` rather than the elided
  // `permanent_display_text` (`text`).
  const size_t max_selection_length =
      user_input_in_progress ? text.length()
                             : std::max(text.length(), full_url.length());
  const bool is_handler_selection_valid =
      !text_changed && handler_selection.IsValid() &&
      handler_selection.GetMax() <= max_selection_length;

  // Don't test `OmniboxView::HasSelection()` here. `OmniboxViewViews` keeps
  // reporting a selection long after it was handed off (nothing clears it,
  // since the native view holds `FocusBehavior::NEVER` in Full WebUI mode and
  // so never sees `OnBlur()`), and `WebUIReadOnlyOmnibox` hardcodes it to true
  // because an `<input>` always has a selection. Inspect the range instead, and
  // require it to be in-bounds so a highlight left over from longer, stale text
  // can't be applied.
  const gfx::Range native_selection = omnibox_view_
                                          ? omnibox_view_->GetSelectionBounds()
                                          : gfx::Range::InvalidRange();
  const bool has_native_highlight =
      native_selection.IsValid() && !native_selection.is_empty() &&
      native_selection.GetMax() <= max_selection_length;

  // Restore the selection saved when the omnibox was blurred, like
  // `OmniboxViewViews::OnFocus()`. Otherwise, when `should_show_full_url` is
  // true (e.g. Ctrl+L / Cmd+L), keep the full URL selected rather than
  // restoring a prior native or WebUI selection.
  if (focus && saved_selection_for_focus_change_.IsValid()) {
    selection = gfx::Range(std::min(saved_selection_for_focus_change_.start(),
                                    max_selection_length),
                           std::min(saved_selection_for_focus_change_.end(),
                                    max_selection_length));
    should_show_full_url = saved_show_full_url_for_focus_change_ &&
                           !user_input_in_progress && !full_url.empty();
    saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    saved_show_full_url_for_focus_change_ = false;
  } else if (!should_show_full_url && has_native_highlight &&
             native_selection != last_consumed_native_selection_) {
    // The native view has a highlight we have not handed off yet (e.g. from
    // mouse dragging or double-clicking in Views), so preserve the exact
    // selection range. Record it so that later syncs, which would still see
    // this same range on `omnibox_view_`, defer to whatever selection WebUI
    // reports instead of re-applying it.
    selection = native_selection;
    last_consumed_native_selection_ = native_selection;
  } else if (user_input_in_progress) {
    // Preserve existing WebUI selection if the text has not changed and WebUI
    // selection is valid; otherwise default to placing the caret at the end of
    // the user text.
    selection = is_handler_selection_valid
                    ? handler_selection
                    : gfx::Range(text.length(), text.length());
  } else if (!should_show_full_url && is_handler_selection_valid &&
             (!handler_selection.is_empty() ||
              (focus && last_sent_focus_.value_or(false)))) {
    // For permanent URLs without native selection, if WebUI already has a valid
    // non-empty selection range (e.g. from user highlighting text in WebUI),
    // preserve it. While the omnibox stays focused, also preserve a caret, as
    // `OmniboxViewViews` keeps its selection while focused. Keep whether the
    // URL is unelided too, since the selection is relative to it.
    selection = handler_selection;
    should_show_full_url = popup_handler->show_full_url() && !full_url.empty();
  }

  bool selection_changed = selection != handler_selection;
  bool focus_changed = !last_sent_focus_ || focus != *last_sent_focus_;

  // Always send for a zero-prefix query, or when preserving matches, even if
  // nothing else changed, so that WebUI starts the query or stops any
  // in-flight one, respectively.
  if (text_changed || selection_changed || focus_changed ||
      matches_update != omnibox_popup::mojom::MatchesUpdate::kDefault) {
    searchbox::mojom::InputKeywordModelPtr keyword_model =
        CreateInputKeywordModel(edit_model->keyword_state(),
                                edit_model->keyword(), controller()->client());
    // Only `OnFocus()` passes `end_latency_journey` = true: sending the focus
    // from `OnFocus()` while the popup is open (`OmniboxPopupState::kFull`)
    // ends the latency journey that `OnFocus()` just started, and the page
    // records it with the first frame after this state once its document is
    // visible and has focus. Non-`OnFocus()` syncs (such as
    // `OmniboxViewViews::Update()` or `RequestInputState()`) leave any pending
    // journey alone, e.g. if `OnTabChanged()` already opened the popup before
    // activation or if the page requests its state while the popup is closed.
    // Check the popup state rather than `IsOpen()` (widget visibility): on
    // macOS, a popup opened while its window is off the active Space is only
    // shown once that Space is active.
    // This state is for `web_contents()`, which can still be the previous tab
    // during a tab change: focus can be restored before `OnTabChanged()`
    // observes the new tab.
    omnibox_popup::mojom::LatencyJourneyPtr latency_journey;
    if (end_latency_journey && focus && location_bar() &&
        controller()->popup_state_manager()->popup_state() ==
            OmniboxPopupState::kFull) {
      if (const std::optional<OmniboxLatencyTracker::EndingJourney> journey =
              OmniboxLatencyTracker::OnOmniboxFocused(
                  location_bar()->GetBrowser(),
                  OmniboxLatencyTracker::Ui::kFullWebUI, web_contents())) {
        latency_journey = omnibox_popup::mojom::LatencyJourney::New(
            journey->histogram_name, journey->start_time);
      }
    }
    // TODO(crbug.com/497883783): Consider adding a dedicated
    // `SetSelectionRange` IPC method so that when only the selection
    // changes (e.g. during double clicks or mouse dragging), we do not push
    // the input text and risk resetting DOM input state or scroll position.
    popup_handler->SetInputState(
        base::UTF16ToUTF8(text), selection, user_input_in_progress,
        base::UTF16ToUTF8(full_url), edit_model->has_focus(),
        base::UTF16ToUTF8(permanent_display_text), should_show_full_url,
        matches_update, std::move(keyword_model), /*is_tab_switch=*/false,
        std::move(latency_journey));
    last_sent_text_ = text;
    last_sent_focus_ = focus;
  }
}

void OmniboxPopupViewFullWebUI::SaveStateToTab(content::WebContents* tab) {
  CHECK(tab, base::NotFatalUntil::M162);
  TRACE_EVENT("omnibox", "OmniboxPopupViewFullWebUI::SaveStateToTab");

  auto* edit_model = controller()->edit_model();
  bool logically_focused = edit_model->has_focus();

  // The text input lives in WebUI, so the native view hierarchy does not
  // track selection. Fetch it from the WebUI handler, unless it hasn't been
  // sent this tab's state yet (e.g. while a new window's WebUI loads), in which
  // case keep the selection restored from the tab, as `OmniboxViewViews` does.
  gfx::Range selection;
  bool show_full_url = false;
  gfx::Range saved_selection = saved_selection_for_focus_change_;
  auto* popup_handler = GetPopupHandler();
  if (popup_handler && last_sent_text_) {
    selection = popup_handler->latest_selection();
    show_full_url = popup_handler->show_full_url();
  } else if (const auto* existing_state = static_cast<OmniboxState*>(
                 tab->GetUserData(OmniboxTabHelper::kOmniboxStateKey))) {
    selection = existing_state->selection;
    show_full_url = existing_state->show_full_url;
  }
  if (!logically_focused && saved_selection.IsValid()) {
    show_full_url = saved_show_full_url_for_focus_change_;
  }

  // If the user cleared the Omnibox, we should not preserve the empty draft
  // across tab switches. Explicitly revert the edit model so that switching
  // back to this tab restores the page's permanent URL (or empty for NTP).
  // Don't try to revert the model if the user is in keyword mode, even if there
  // is no further query; otherwise, it'd restore the default text as a keyword
  // query.
  const bool was_cleared_by_user = edit_model->user_input_in_progress() &&
                                   edit_model->user_text().empty() &&
                                   !edit_model->is_keyword_selected();

  scoped_refptr<OmniboxEditModel::State> state =
      edit_model->GetStateForTabSwitch();

  const OmniboxFocusState target_focus_state =
      logically_focused ? OMNIBOX_FOCUS_VISIBLE : OMNIBOX_FOCUS_NONE;

  state->focus_state = target_focus_state;

  if (was_cleared_by_user) {
    std::u16string permanent_text = edit_model->GetPermanentDisplayText();
    // If the WebUI input field was physically empty before switching tabs,
    // we must select-all on restoration (since the permanent URL will be
    // restored).
    selection = gfx::Range(0, permanent_text.length());
    saved_selection = gfx::Range::InvalidRange();
    show_full_url = false;
    // Force `user_input_in_progress` to false to trigger a revert
    // to the permanent URL on restoration.
    state->user_input_in_progress = false;
  }

  tab->SetUserData(
      OmniboxTabHelper::kOmniboxStateKey,
      std::make_unique<OmniboxState>(std::move(state), selection,
                                     saved_selection, show_full_url));
}

void OmniboxPopupViewFullWebUI::OnTabChanged(content::WebContents* contents) {
  TRACE_EVENT("omnibox", "OmniboxPopupViewFullWebUI::OnTabChanged");
  Observe(contents);
  last_sent_text_.reset();
  last_sent_focus_.reset();
  last_consumed_native_selection_.reset();
  pending_query_zps_ = false;
  pending_show_full_url_ = false;
  controller()->edit_model()->ResetDisplayTexts();

  // Cancel in-flight queries from the previous tab immediately rather than
  // waiting for the WebUI's `stopAutocomplete` IPC.
  controller()->StopAutocomplete(/*clear_result=*/true);

  // Retain `model_state` by `scoped_refptr` and snapshot the POD fields up
  // front, as observer notifications during `RestoreState()` or focus updates
  // may re-entrantly replace or destroy the tab's saved `OmniboxState`.
  const auto* raw_state = static_cast<OmniboxState*>(
      contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  const scoped_refptr<const OmniboxEditModel::State> model_state =
      raw_state ? raw_state->model_state : nullptr;
  const gfx::Range saved_selection =
      raw_state ? raw_state->selection : gfx::Range();
  const gfx::Range saved_selection_for_focus_change =
      raw_state ? raw_state->saved_selection_for_focus_change
                : gfx::Range::InvalidRange();
  const bool saved_show_full_url = raw_state ? raw_state->show_full_url : false;
  bool should_focus_popup = false;
  // `user_input_in_progress` is true only if there's non-empty input in
  // progress.
  bool non_empty_user_input_in_progress =
      model_state ? model_state->user_input_in_progress : false;

  const bool is_first_tab_changed = !has_completed_first_tab_changed_;
  has_completed_first_tab_changed_ = true;

  // Don't open or focus the popup while the location bar isn't drawn (e.g. a
  // tab switch in fullscreen). `ReshowPopup()` reopens it for a draft once it
  // is drawn again.
  const bool can_show_popup = !location_bar() || location_bar()->IsDrawn();

  // Restore the selection saved when the tab's omnibox was blurred, like
  // `OmniboxViewViews::OnTabChanged()`.
  saved_selection_for_focus_change_ = saved_selection_for_focus_change;
  saved_show_full_url_for_focus_change_ =
      saved_selection_for_focus_change_.IsValid() && saved_show_full_url;
  // `OmniboxViewViews::OnTabChanged()` also applies the tab's selection to the
  // view. If the WebUI can't be sent it yet (e.g. in a new window whose WebUI
  // is still loading), hold onto it so the first sync once the WebUI is ready
  // applies it rather than selecting all.
  if (model_state && !IsPopupHandlerReady() &&
      !saved_selection_for_focus_change_.IsValid()) {
    saved_selection_for_focus_change_ = saved_selection;
    saved_show_full_url_for_focus_change_ = saved_show_full_url;
  }

  if (model_state) {
    // Restore the saved state for the tab, and only focus the popup if the
    // omnibox was logically focused when the user switched tabs.
    controller()->edit_model()->RestoreState(model_state);
    should_focus_popup =
        can_show_popup && model_state->focus_state != OMNIBOX_FOCUS_NONE;
  } else {
    // No saved state. Revert the edit model and check if the tab should focus
    // the location bar by default (e.g., New Tab Page).
    controller()->edit_model()->Revert();
    controller()->edit_model()->OnChanged();
    should_focus_popup =
        can_show_popup && contents->FocusLocationBarByDefault();
  }

  // TODO(b:544433912) Consider removing or fixing `target_popup_state` logic as
  //   it doesn't seem to be opening the popup as it intends, nor is it clear if
  //   it even should.
  //
  // The popup must be visible (`OmniboxPopupState::kFull`) if there is an
  // active draft or if the omnibox should have visible focus. When
  // `on_ready_callback_` is set (e.g. `LocationBarView`), defer opening until
  // the handler connects so the native omnibox keeps focus and hands off in
  // `LocationBarView::OnFullWebUiOmniboxReady()`. Without a ready callback
  // (e.g. `WebUILocationBar`, which has no editable native omnibox), open the
  // popup directly while the WebUI loads, matching
  // `WebUILocationBar::HandleFocusRequestForFullPopup()`, but only in an active
  // window (not one that is still hidden at startup, or minimized).
  const bool can_open_popup =
      IsPopupHandlerReady() ||
      (!on_ready_callback_ && popup_host()->IsBrowserOrPopupActive());
  const OmniboxPopupState target_popup_state =
      can_open_popup && can_show_popup &&
              (non_empty_user_input_in_progress || should_focus_popup)
          ? OmniboxPopupState::kFull
          : OmniboxPopupState::kNone;

  // Set popup state before setting focus state to avoid focus ring flicker.
  controller()->popup_state_manager()->SetPopupState(target_popup_state);

  // Prevent focus state leaks by explicitly syncing the `OmniboxEditModel`'s
  // focus state with the restored state of the newly active tab.
  if (should_focus_popup) {
    if (!is_first_tab_changed) {
      TRACE_EVENT_INSTANT("omnibox",
                          "OmniboxPopupViewFullWebUI::OnTabChanged:OnSetFocus");
    }
    controller()->edit_model()->OnSetFocus(/*control_down=*/false);
  } else {
    controller()->edit_model()->OnKillFocus();
  }

  // Keep `focused_` in sync with the tab's target focus state. When switching
  // to an unfocused tab, `edit_model()->OnKillFocus()` is called directly above
  // rather than `OmniboxPopupViewFullWebUI::OnBlur()`, which would otherwise
  // leave `focused_` stale at `true`.
  focused_ = should_focus_popup;
  // Any state recorded for a modal dialog belongs to the previous tab.
  popup_host()->OnTabChanged();

  const bool was_browser_or_popup_active =
      popup_host()->IsBrowserOrPopupActive();
  auto restore_tab_focus_if_active = [&]() {
    // Focusing a view in an inactive window activates it, which would pull this
    // window in front of the one the user switched to. `BrowserView` restores
    // this tab's focus when the window is next activated.
    if (contents && was_browser_or_popup_active) {
      if (auto* focus_helper =
              ChromeWebContentsViewFocusHelper::FromWebContents(contents)) {
        focus_helper->RestoreFocus();
      }
    }
  };

  // Request focus before pushing content state so our `SetInputState` IPC
  // overrides any OS-default focus selection (such as macOS Select-All).
  if (target_popup_state == OmniboxPopupState::kFull) {
    popup_host()->ResetContentHeightForTabSwitch();
    popup_host()->Show();
    if (should_focus_popup) {
      // Reset stored focus for the newly active WebContents (e.g. NTP) so
      // subsequent calls to `WebContents::RestoreFocus()` in BrowserView
      // do not overwrite native FocusManager focus back to the page
      // container.
      if (contents) {
        if (auto* focus_helper =
                ChromeWebContentsViewFocusHelper::FromWebContents(contents)) {
          focus_helper->ResetStoredFocus();
        }
      }
      popup_host()->RequestFocus();
    } else {
      restore_tab_focus_if_active();
    }
  } else {
    popup_host()->Hide();
    if (!should_focus_popup) {
      restore_tab_focus_if_active();
    }
  }

  // Push the restored state to the WebUI handler so it can render the
  // correct text and selection range for the newly selected tab.
  if (auto* popup_handler = GetPopupHandler()) {
    std::u16string permanent_display_text =
        controller()->edit_model()->GetPermanentDisplayText();
    const std::u16string& text = non_empty_user_input_in_progress
                                     ? model_state->user_text
                                     : permanent_display_text;
    // Only show the unelided URL while focused.
    bool show_full_url =
        model_state && should_focus_popup && saved_show_full_url;
    const std::u16string full_url =
        controller()->client()->GetFormattedFullURL();
    gfx::Range selection =
        model_state ? saved_selection : gfx::Range(0, text.length());
    searchbox::mojom::InputKeywordModelPtr keyword_model;
    if (model_state) {
      keyword_model =
          CreateInputKeywordModel(model_state->keyword_state,
                                  model_state->keyword, controller()->client());
    }
    const bool is_tab_switch = !is_first_tab_changed &&
                               (model_state != nullptr || !should_focus_popup);
    popup_handler->SetInputState(
        base::UTF16ToUTF8(text), selection, non_empty_user_input_in_progress,
        base::UTF16ToUTF8(full_url), should_focus_popup,
        base::UTF16ToUTF8(permanent_display_text), show_full_url,
        omnibox_popup::mojom::MatchesUpdate::kDefault, std::move(keyword_model),
        is_tab_switch);
    last_sent_text_ = text;
    last_sent_focus_ = should_focus_popup;
  }
}

void OmniboxPopupViewFullWebUI::ReshowPopup() {
  // Only a draft reopens the popup. Without one, a blurred omnibox needs no
  // popup: `should_keep_popup_open` only avoids closing one that is open
  // (see `BlurOmnibox()`).
  if (controller()->popup_state_manager()->popup_state() !=
          OmniboxPopupState::kNone ||
      !IsPopupHandlerReady() || !controller()->edit_model()->HasDraft()) {
    return;
  }
  // The host calls this again once it can show the popup.
  if (popup_host()->DeferReshowPopup()) {
    return;
  }
  // Closing the popup cleared the WebUI, so resend the whole input state.
  last_sent_text_.reset();
  last_sent_focus_.reset();
  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kFull);
  SyncNativeStateToWebUI(/*query_zps=*/false, /*show_full_url=*/false);
}

void OmniboxPopupViewFullWebUI::OnFocus(bool query_zps,
                                        bool select_all,
                                        bool show_full_url) {
  TRACE_EVENT("omnibox", "OmniboxPopupViewFullWebUI::OnFocus", "query_zps",
              query_zps, "select_all", select_all);
  // Don't show the popup while the location bar isn't drawn, e.g. on Ctrl+L in
  // fullscreen, which `BrowserView::SetFocusToLocationBar()` still allows.
  if (location_bar() && !location_bar()->IsDrawn()) {
    return;
  }
  if (popup_host()->GetWebUIContent()) {
    static_cast<OmniboxFullPopupWebUIContent*>(popup_host()->GetWebUIContent())
        ->CancelPendingContextMenuRequest();
  }
  focused_ = true;
  // An explicit select-all, zero-prefix query or unelide replaces the
  // selection saved on blur, like `OmniboxViewViews::OnFocus()` on focus
  // traversal.
  if (query_zps || select_all || show_full_url) {
    saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    saved_show_full_url_for_focus_change_ = false;
  }
  const bool restore_saved_selection =
      saved_selection_for_focus_change_.IsValid();
  const bool changed = controller()->popup_state_manager()->popup_state() !=
                       OmniboxPopupState::kFull;
  const bool will_sync_state =
      changed || restore_saved_selection || !last_sent_text_;
  if (location_bar()) {
    if (will_sync_state) {
      // Starts the latency journey before `SetPopupState()` below opens the
      // popup (see `OmniboxLatencyTracker::OnFullWebUIOmniboxFocusing()`).
      OmniboxLatencyTracker::OnFullWebUIOmniboxFocusing(
          location_bar()->GetBrowser(), web_contents());
    } else {
      OmniboxLatencyTracker::OnFullWebUIOmniboxAlreadyOpen(
          location_bar()->GetBrowser(), web_contents());
    }
  }

  if (changed || restore_saved_selection) {
    last_sent_text_.reset();
    last_sent_focus_.reset();
  }
  // Reset `last_consumed_native_selection_` when the popup is opening
  // (`changed`) or when a user-initiated focus/select-all (`query_zps` or
  // `select_all`) is triggered while the popup is already
  // open (`!changed`), so a repeated `OmniboxView::SelectAll` with identical
  // bounds is still handed off to WebUI. Skip resetting during passive focus
  // restorations (`!changed && !query_zps && !select_all`) so
  // a stale native selection does not overwrite the user's WebUI selection.
  if (changed || query_zps || select_all) {
    last_consumed_native_selection_.reset();
  }

  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kFull);
  controller()->edit_model()->OnSetFocus(/*control_down=*/false);

  popup_host()->OnOmniboxFocused();
  popup_host()->Show();
  // Explicitly request focus on the popup host and its WebContents to ensure
  // keyboard events route to the WebUI input field.
  popup_host()->RequestFocus();

  if (will_sync_state) {
    SyncNativeStateToWebUIImpl(
        query_zps ? omnibox_popup::mojom::MatchesUpdate::kQueryZps
                  : omnibox_popup::mojom::MatchesUpdate::kDefault,
        show_full_url, /*end_latency_journey=*/true);
  } else if (auto* popup_handler = GetPopupHandler()) {
    // If the popup was already open (`!changed`), explicitly send
    // `SetFocus(true, query_zps, select_all, show_full_url)` via IPC to ensure
    // WebUI DOM input element focus and suggestions are restored.
    popup_handler->SetFocus(true, query_zps, select_all, show_full_url);
  } else {
    pending_query_zps_ |= query_zps;
    pending_show_full_url_ |= show_full_url;
  }
}

void OmniboxPopupViewFullWebUI::
    FocusSearchWithDefaultSearchEngineKeywordMode() {
  if (auto* popup_handler = GetPopupHandler()) {
    popup_handler->FocusSearchWithDefaultSearchEngineKeywordMode();
  }
}

void OmniboxPopupViewFullWebUI::Blur() {
  popup_host()->DeactivateAndKillFocus();
}

void OmniboxPopupViewFullWebUI::OnBlur() {
  auto* popup_handler = GetPopupHandler();
  // Save the selection to restore when the omnibox is focused again, like
  // `OmniboxViewViews::OnBlur()`. Only the WebUI knows it, and only once it was
  // sent this tab's state. Check the edit model too, since clicking into an
  // open popup focuses the omnibox without `OnFocus()`.
  if ((focused_ || controller()->edit_model()->has_focus()) && popup_handler &&
      last_sent_text_) {
    saved_selection_for_focus_change_ = popup_handler->latest_selection();
    saved_show_full_url_for_focus_change_ = popup_handler->show_full_url();
  }
  focused_ = false;
  pending_query_zps_ = false;
  pending_show_full_url_ = false;
  if (popup_handler) {
    popup_handler->SetFocus(false);
    last_sent_focus_ = false;
  }
}

void OmniboxPopupViewFullWebUI::ClearSavedSelectionForFocusChange() {
  saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
  saved_show_full_url_for_focus_change_ = false;
}

bool OmniboxPopupViewFullWebUI::HandleCutCopyPasteCommand(int command_id) {
  if (!IsPopupHandlerReady() || !controller()->edit_model()->has_focus()) {
    return false;
  }
  // Drop the command if the user has left this window.
  OmniboxPopupHost* host = popup_host();
  if (!host || !host->IsBrowserOrPopupActive()) {
    return false;
  }
  // The omnibox hosted in the location bar is reached through the browser
  // window's focus.
  // TODO(crbug.com/593492701): Remove this method once the omnibox is always
  // hosted in the location bar.
  if (omnibox::ShouldHostUnboundedOmniboxInLocationBar()) {
    return false;
  }
  OmniboxPopupWebUIBaseContent* content = host->GetWebUIContent();
  content::WebContents* web_contents =
      content ? content->GetWrappedWebContents() : nullptr;
  if (!web_contents) {
    return false;
  }
  switch (command_id) {
    case IDC_CUT:
      web_contents->Cut();
      return true;
    case IDC_COPY:
      web_contents->Copy();
      return true;
    case IDC_PASTE:
      web_contents->Paste();
      return true;
    default:
      NOTREACHED();
  }
}

bool OmniboxPopupViewFullWebUI::RequestWebUIContextMenu(
    const gfx::Point& screen_point,
    ui::mojom::MenuSourceType source_type) {
  if (!popup_host()->GetWebUIContent()) {
    return false;
  }
  return static_cast<OmniboxFullPopupWebUIContent*>(
             popup_host()->GetWebUIContent())
      ->RequestContextMenu(screen_point, source_type);
}

void OmniboxPopupViewFullWebUI::OnPopupHandlerReady() {
  popup_host()->OnPopupHandlerReady();
  if (on_ready_callback_) {
    on_ready_callback_.Run();
  }
  // If `OnFocus()` requested zero-prefix suggestions or an unelided URL before
  // the handler connected (and `on_ready_callback_` did not already sync
  // state), flush them now rather than waiting for `RequestInputState()`, which
  // does not carry those flags and does not run again when adopting an
  // already-loaded `WebContents` from another window (via
  // `OmniboxPopupWebUIPool`).
  if (pending_query_zps_ || pending_show_full_url_) {
    SyncNativeStateToWebUIImpl(omnibox_popup::mojom::MatchesUpdate::kDefault,
                               /*show_full_url=*/false);
  }
}

bool OmniboxPopupViewFullWebUI::IsPopupHandlerReady() const {
  const OmniboxPopupWebUIBaseContent* content = popup_host()->GetWebUIContent();
  const WebUIContentsWrapperT<OmniboxPopupUI>* contents_wrapper =
      content ? content->contents_wrapper() : nullptr;
  const OmniboxPopupUI* popup_ui =
      contents_wrapper ? contents_wrapper->GetWebUIController() : nullptr;
  return popup_ui && popup_ui->is_popup_handler_ready();
}

OmniboxPopupHandler* OmniboxPopupViewFullWebUI::GetPopupHandler() {
  if (!popup_host()->GetWebUIContent()) {
    return nullptr;
  }
  auto* contents_wrapper = popup_host()->GetWebUIContent()->contents_wrapper();
  auto* webui_controller =
      contents_wrapper ? contents_wrapper->GetWebUIController() : nullptr;
  auto* popup_ui = static_cast<OmniboxPopupUI*>(webui_controller);
  return popup_ui ? popup_ui->popup_handler() : nullptr;
}

bool OmniboxPopupViewFullWebUI::IsReverting() const {
  return is_reverting_;
}

void OmniboxPopupViewFullWebUI::SetIsReverting(bool reverting) {
  is_reverting_ = reverting;
}

void OmniboxPopupViewFullWebUI::UpdateAimButtonVisibility() {
  if (auto* webui_content = popup_host()->GetWebUIContent()) {
    static_cast<OmniboxFullPopupWebUIContent*>(webui_content)
        ->UpdateAimButtonVisibility();
  }
}

// TODO(crbug.com/582852137): Handle ChromeOS in
// `OnFullscreenTransitionStarting` too, instead of in
// `BrowserView::PrepareFullscreen()` (crrev.com/c/8717429).
void OmniboxPopupViewFullWebUI::OnFullscreenTransitionStarting() {
#if BUILDFLAG(IS_MAC)
  // This popup is a child window, so AppKit doesn't animate it with the
  // browser window, and `LocationBarView` doesn't close it for fullscreen on
  // macOS, where the location bar stays drawn. Close it for the transition
  // while the omnibox is unfocused, keeping any draft. `BrowserView` reopens
  // it with `ReshowPopup()` once the transition completes. A focused popup
  // holds activation, see crbug.com/582521205.
  if (!controller()->edit_model()->has_focus() &&
      controller()->popup_state_manager()->popup_state() ==
          OmniboxPopupState::kFull) {
    controller()->popup_state_manager()->SetPopupState(
        OmniboxPopupState::kNone);
  }
#endif  // BUILDFLAG(IS_MAC)
}

void OmniboxPopupViewFullWebUI::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted() ||
      !navigation_handle->IsInPrimaryMainFrame()) {
    return;
  }
  // A same-document navigation that keeps the URL, e.g.
  // `history.replaceState()` with the current URL, doesn't change the URL the
  // omnibox shows, so leave the omnibox as is, like `OmniboxViewViews` does.
  if (navigation_handle->IsSameDocument() &&
      navigation_handle->GetURL() ==
          navigation_handle->GetPreviousPrimaryMainFrameURL()) {
    return;
  }
  // A selection saved for the previous URL doesn't apply to the new one, even
  // after a same-document navigation, as `OmniboxViewViews::RevertAll()` drops
  // its saved selection whenever the URL changes.
  ClearSavedSelectionForFocusChange();
  // Clicking into the page with a draft in the omnibox leaves the popup open,
  // unfocused, to show the draft (see OmniboxPopupFullPresenter::OnEvent()).
  // A later navigation of the page to a new URL ends that edit session, e.g.
  // clicking a link, including one handled in the page by
  // `history.pushState()`, as in single-page apps.
  //
  // An unfocused draft is shown in the open popup, or kept in the edit model
  // while the popup is closed because the location bar isn't drawn (see
  // `ReshowPopup()`). Leave the AI Mode popup alone.
  auto* edit_model = controller()->edit_model();
  if (edit_model->has_focus() || !edit_model->HasDraft() ||
      controller()->popup_state_manager()->popup_state() ==
          OmniboxPopupState::kAim) {
    return;
  }
  if (omnibox_view_) {
    omnibox_view_->RevertAll();
  }
  controller()->popup_state_manager()->SetPopupState(OmniboxPopupState::kNone);
}
