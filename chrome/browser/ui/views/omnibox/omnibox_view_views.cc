// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/memory/safety_checks.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/trace_event/histogram_scope.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/trace_id_helper.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/command_updater.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/history_clusters/history_clusters_tab_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/omnibox/clipboard_utils.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/frame/contents_web_view.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"
#include "chrome/browser/ui/views/omnibox/omnibox_placeholder_util.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_closer.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_text_view.h"
#include "chrome/browser/ui/views/page_action/page_action_container_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view.h"
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/contextual_tasks/public/features.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_logging_utils.h"
#include "components/omnibox/browser/omnibox_popup_selection.h"
#include "components/omnibox/browser/omnibox_pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/omnibox_text_util.h"
#include "components/omnibox/browser/searchbox_utils.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search/search.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/security_state/core/security_state.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/url_fixer.h"
#include "components/url_formatter/url_formatter.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/focused_node_details.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "extensions/common/constants.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "net/base/url_util.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/dragdrop/mojom/drag_drop_types.mojom.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/base/dragdrop/os_exchange_data_provider.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_edit_commands.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/base/ime/virtual_keyboard_controller.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/scoped_time.h"
#include "ui/base/ui_base_features.h"
#include "ui/compositor/layer.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/font_list.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/selection_model.h"
#include "ui/gfx/text_utils.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/border.h"
#include "ui/views/button_drag_utils.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/metrics.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "ui/base/cocoa/appkit_utils.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/browser_process.h"
#endif

namespace {

using ::metrics::OmniboxEventProto;
using ::ui::mojom::DragOperation;

}  // namespace

// OmniboxState ---------------------------------------------------------------
OmniboxState::OmniboxState(
    scoped_refptr<const OmniboxEditModel::State> model_state,
    const gfx::Range& selection,
    const gfx::Range& saved_selection_for_focus_change,
    const bool show_full_url)
    : model_state(std::move(model_state)),
      selection(selection),
      saved_selection_for_focus_change(saved_selection_for_focus_change),
      show_full_url(show_full_url) {
  CHECK(this->model_state);
}

OmniboxState::~OmniboxState() = default;

// OmniboxViewViews -----------------------------------------------------------

OmniboxViewViews::OmniboxViewViews(bool popup_window_mode,
                                   OmniboxController* controller,
                                   LocationBarView* location_bar_view,
                                   const gfx::FontList& font_list)
    : OmniboxView(controller),
      OmniboxContextMenuMixin<views::Textfield>(location_bar_view, controller),
      popup_window_mode_(popup_window_mode),
      saved_selection_for_focus_change_(gfx::Range::InvalidRange()),
      location_bar_view_(location_bar_view),
      latency_histogram_state_(LatencyHistogramState::kNotActive),
      friendly_suggestion_text_prefix_length_(0) {
  SetID(VIEW_ID_OMNIBOX);
  SetProperty(views::kElementIdentifierKey, kOmniboxElementId);
  SetFontList(font_list);
  set_force_text_directionality(true);

  // Unit tests may use a mock location bar that has no browser, or use no
  // location bar at all. In addition, location bar may has no browser in
  // production environment when constructed by simple_web_view_dialog or by
  // presentation_receiver_window_view. See crbug.com/379534750.
  if (location_bar_view_ && location_bar_view_->browser()) {
    pref_change_registrar_.Init(
        location_bar_view_->browser()->GetProfile()->GetPrefs());
    pref_change_registrar_.Add(
        omnibox::kPreventUrlElisionsInOmnibox,
        base::BindRepeating(&OmniboxViewViews::Update, base::Unretained(this)));
  }

  // Remove the default textfield hover effect. Omnibox has a custom hover
  // effect over the entire location bar.
  RemoveHoverEffect();

  GetViewAccessibility().SetRole(ax::mojom::Role::kTextField);
  GetViewAccessibility().SetName(
      l10n_util::GetStringUTF8(IDS_ACCNAME_LOCATION));
  // Sometimes there are additional ignored views, such as a View representing
  // the cursor, inside the address bar's text field. These should always be
  // ignored by accessibility since a plain text field should always be a leaf
  // node in the accessibility trees of all the platforms we support.
  GetViewAccessibility().SetIsLeaf(true);
  if (popup_window_mode_) {
    GetViewAccessibility().SetReadOnly(true);
  } else {
    GetViewAccessibility().SetIsEditable(true);
  }
  GetViewAccessibility().SetAutoComplete("both");
  GetViewAccessibility().AddHTMLAttributes(std::make_pair("type", "url"));
  // Expose keyboard shortcut where it makes sense.
#if BUILDFLAG(IS_MAC)
  GetViewAccessibility().SetKeyShortcuts("⌘L");
#else
  GetViewAccessibility().SetKeyShortcuts("Ctrl+L");
#endif

  SetSelectionBackgroundColorId(kColorOmniboxSelectionBackground);
  SetSelectionTextColorId(kColorOmniboxSelectionForeground);
}

OmniboxViewViews::~OmniboxViewViews() {
#if BUILDFLAG(IS_CHROMEOS)
  ash::input_method::InputMethodManager::Get()->RemoveCandidateWindowObserver(
      this);
#endif
}

void OmniboxViewViews::Init() {
  set_controller(this);
  SetTextInputType(GetPreferredTextInputType());
  GetRenderText()->SetElideBehavior(gfx::ELIDE_TAIL);
  GetRenderText()->set_symmetric_selection_visual_bounds(true);
  InstallPlaceholderText();
  scoped_template_url_service_observation_.Observe(
      controller()->client()->GetTemplateURLService());

  if (popup_window_mode_) {
    SetReadOnly(true);
  }

  if (location_bar_view_) {
    // Set whether the text should be used to improve typing suggestions.
    SetShouldDoLearning(!location_bar_view_->GetProfile()->IsOffTheRecord());
  }

  // Override the default FocusableBorder from Textfield, since the
  // LocationBarView will indicate the focus state.
  constexpr gfx::Insets kTextfieldInsets(0);
  SetBorder(views::CreateEmptyBorder(kTextfieldInsets));

#if BUILDFLAG(IS_CHROMEOS)
  ash::input_method::InputMethodManager::Get()->AddCandidateWindowObserver(
      this);
#endif
  UpdateAccessibleTextSelection();
}

void OmniboxViewViews::SaveStateToTab(content::WebContents* tab) {
  CHECK(tab, base::NotFatalUntil::M162);

  // We don't want to keep the IME status, so force quit the current
  // session here.  It may affect the selection status, so order is
  // also important.
  if (IsIMEComposing()) {
    ConfirmCompositionText(/* keep_selection */ false);
    GetInputMethod()->CancelComposition(this);
  }

  // NOTE: GetStateForTabSwitch() may affect GetSelectedRange(), so order is
  // important.
  scoped_refptr<const OmniboxEditModel::State> state =
      controller()->edit_model()->GetStateForTabSwitch();
  tab->SetUserData(
      OmniboxTabHelper::kOmniboxStateKey,
      std::make_unique<OmniboxState>(std::move(state), GetSelectedRange(),
                                     saved_selection_for_focus_change_));
  UpdateAccessibleTextSelection();
}

void OmniboxViewViews::OnTabChanged(content::WebContents* web_contents) {
  // Observe the WebContents for title changes and navigations for updating the
  // placeholder text.
  Observe(web_contents);

  if (!IsFullWebUIOmnibox()) {
    const OmniboxState* state = static_cast<OmniboxState*>(
        web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
    // Snapshot fields needed after `RestoreState()`, as observer notifications
    // during `RestoreState()` may re-entrantly replace or destroy `state`.
    const bool has_state = state != nullptr;
    const bool should_select_all = has_state &&
                                   state->model_state->user_input_in_progress &&
                                   state->model_state->user_text.empty() &&
                                   state->model_state->keyword.empty();
    const gfx::Range selection = has_state ? state->selection : gfx::Range();
    const gfx::Range saved_selection_for_focus_change =
        has_state ? state->saved_selection_for_focus_change : gfx::Range();
    controller()->edit_model()->RestoreState(state ? state->model_state
                                                   : nullptr);
    if (has_state) {
      // This assumes that the omnibox has already been focused or blurred as
      // appropriate; otherwise, a subsequent OnFocus() or OnBlur() call could
      // goof up the selection.  See comments on OnActiveTabChanged() call in
      // Browser::ActiveTabChanged().
      if (should_select_all) {
        // See comment in OmniboxEditModel::GetStateForTabSwitch() for details
        // on this.
        SelectAll(true);
        saved_selection_for_focus_change_ = gfx::Range();
      } else {
        SetSelectedRange(selection);
        saved_selection_for_focus_change_ = saved_selection_for_focus_change;
      }
    }
  }

  // TODO(msw|oshima): Consider saving/restoring edit history.
  ClearEditHistory();
}

void OmniboxViewViews::ResetTabState(content::WebContents* web_contents) {
  web_contents->SetUserData(OmniboxTabHelper::kOmniboxStateKey, nullptr);
}

// static
void OmniboxViewViews::SetUserTextForTab(content::WebContents* web_contents,
                                         const std::u16string& text,
                                         size_t cursor_position) {
  CHECK(web_contents, base::NotFatalUntil::M162);
  auto* existing_state = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  // Default to the end of the text if no position is specified.
  size_t cursor = (cursor_position != std::u16string::npos)
                      ? std::min(cursor_position, text.length())
                      : text.length();
  const bool text_unchanged =
      existing_state && existing_state->model_state->user_text == text;
  // Preserve existing selection if text is unchanged and
  // no custom cursor position was explicitly provided. Otherwise, set the
  // cursor to the specified position.
  gfx::Range selection =
      (text_unchanged && cursor_position == std::u16string::npos &&
       existing_state->selection.IsValid())
          ? existing_state->selection
          : gfx::Range(cursor, cursor);
  // If text is unchanged, preserve the existing parsed `AutocompleteInput`.
  // Otherwise, start with a clean `AutocompleteInput` so it does not retain
  // stale parsed URL components or types that mismatch the new draft text.
  AutocompleteInput autocomplete_input =
      text_unchanged ? existing_state->model_state->autocomplete_input
                     : AutocompleteInput();
  if (!text_unchanged) {
    autocomplete_input.UpdateText(text, cursor, /*parts=*/url::Parsed());
  }

  // Restore any existing state from the tab, setting defaults if none exists.
  std::u16string keyword =
      existing_state ? existing_state->model_state->keyword : std::u16string();
  std::u16string keyword_placeholder =
      existing_state ? existing_state->model_state->keyword_placeholder
                     : std::u16string();
  KeywordState keyword_state = existing_state
                                   ? existing_state->model_state->keyword_state
                                   : KeywordState::kNone;
  metrics::OmniboxEventProto::KeywordModeEntryMethod keyword_mode_entry_method =
      existing_state
          ? existing_state->model_state->keyword_mode_entry_method
          : metrics::OmniboxEventProto_KeywordModeEntryMethod_INVALID;
  OmniboxFocusState focus_state = existing_state
                                      ? existing_state->model_state->focus_state
                                      : OmniboxFocusState::OMNIBOX_FOCUS_NONE;

  auto model_state = base::MakeRefCounted<OmniboxEditModel::State>(
      /*user_input_in_progress=*/true,
      /*user_text=*/text, std::move(keyword), std::move(keyword_placeholder),
      keyword_state, keyword_mode_entry_method, focus_state,
      std::move(autocomplete_input));

  web_contents->SetUserData(
      OmniboxTabHelper::kOmniboxStateKey,
      std::make_unique<OmniboxState>(
          std::move(model_state), selection,
          existing_state ? existing_state->saved_selection_for_focus_change
                         : gfx::Range::InvalidRange(),
          existing_state ? existing_state->show_full_url : false));
}

void OmniboxViewViews::InstallPlaceholderText() {
  std::u16string placeholder_text;
  std::optional<std::u16string> maybe_a11y_placeholder_text;
  omnibox::ComputePlaceholderText(*controller(), placeholder_text,
                                  maybe_a11y_placeholder_text);
  SetPlaceholderText(placeholder_text);
  const std::u16string a11y_text =
      maybe_a11y_placeholder_text.value_or(placeholder_text);
  const bool is_focused =
      controller()->edit_model()->has_focus() || HasFocus();

  if (is_focused) {
    if (!a11y_text.empty()) {
      GetViewAccessibility().SetPlaceholder(l10n_util::GetStringFUTF8(
          IDS_CONCAT_TWO_STRINGS_WITH_PERIODS, a11y_text,
          l10n_util::GetStringUTF16(IDS_ACC_OMNIBOX_AUTOCOMPLETE_PLACEHOLDER)));
    } else {
      GetViewAccessibility().SetPlaceholder(
          l10n_util::GetStringUTF8(IDS_ACC_OMNIBOX_AUTOCOMPLETE_PLACEHOLDER));
    }
  } else {
    GetViewAccessibility().SetPlaceholder(base::UTF16ToUTF8(a11y_text));
  }

  UpdatePlaceholderTextColor();
}

bool OmniboxViewViews::GetSelectionAtEnd() const {
  const gfx::Range sel = GetSelectedRange();
  return sel.GetMin() == GetText().size();
}

void OmniboxViewViews::EmphasizeURLComponents() {
  // If the current contents is a URL, turn on special URL rendering mode in
  // RenderText.
  const bool text_is_url = controller()->edit_model()->CurrentTextIsURL();
  GetRenderText()->SetDirectionalityMode(
      text_is_url ? gfx::DIRECTIONALITY_AS_URL : gfx::DIRECTIONALITY_FROM_TEXT);
  SetStyle(gfx::TEXT_STYLE_STRIKE, false);

  const std::u16string text = GetText();
  UpdateTextStyle(text, text_is_url,
                  controller()->client()->GetSchemeClassifier());
}

void OmniboxViewViews::Update() {
  TRACE_EVENT("omnibox", "OmniboxViewViews::Update");
  if (controller()->edit_model()->ResetDisplayTexts()) {
    RevertAll();

    // Only select all when we have focus.  If we don't have focus, selecting
    // all is unnecessary since the selection will change on regaining focus.
    if (controller()->edit_model()->has_focus()) {
      SelectAll(true);
    }

    // In Full WebUI mode while kFull is open, the popup's WebUI input is what
    // the user sees, and reverting the native view doesn't reach it so also
    // perform a sync.
    if (IsFullWebUIOmnibox() &&
        controller()->popup_state_manager()->popup_state() ==
            OmniboxPopupState::kFull &&
        location_bar_view_) {
      if (auto* popup_view = location_bar_view_->GetOmniboxPopupView()) {
        popup_view->SyncNativeStateToWebUI(/*query_zps=*/false,
                                           /*show_full_url=*/false);
      }
    }
  } else {
    // If the text is unchanged, we still need to re-emphasize the text, as the
    // security state may be different from before the Update.
    EmphasizeURLComponents();
    InstallPlaceholderText();
  }
}

std::u16string OmniboxViewViews::GetText() const {
  // TODO(oshima): IME support
  return std::u16string(Textfield::GetText());
}

void OmniboxViewViews::SetUserText(const std::u16string& text,
                                   bool update_popup) {
  saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
  OmniboxView::SetUserText(text, update_popup);
  UpdateAccessibleTextSelection();
}

void OmniboxViewViews::SetAdditionalText(
    const std::u16string& additional_text) {
  // TODO (manukh): Ideally, OmniboxView wouldn't be responsible for its sibling
  // label owned by LocationBarView. However, this is the only practical pathway
  // between the OmniboxEditModel, which handles setting the omnibox match, and
  // LocationBarView. Perhaps, if we decide to launch rich autocompletion we'll
  // consider alternatives.
  if (location_bar_view_) {
    location_bar_view_->SetOmniboxAdditionalText(additional_text);
  }
}

void OmniboxViewViews::EnterKeywordModeForDefaultSearchProvider() {
  // Transition the user into keyword mode using their default search provider.
  controller()->edit_model()->EnterKeywordModeForDefaultSearchProvider(
      OmniboxEventProto::KEYBOARD_SHORTCUT);
}

gfx::Range OmniboxViewViews::GetSelectionBounds() const {
  return GetSelectedRange();
}

void OmniboxViewViews::SetSelectionBounds(gfx::Range selection) {
  SetSelectedRange(selection);
}

bool OmniboxViewViews::HasSelection() const {
  return views::Textfield::HasSelection();
}

void OmniboxViewViews::SelectAll(bool reversed) {
  views::Textfield::SelectAll(reversed);
}

void OmniboxViewViews::RevertAll() {
  TRACE_EVENT("omnibox", "OmniboxViewViews::RevertAll");
  base::ScopedUmaHistogramTimer timer(
      "Omnibox.Views.RevertAll.Time",
      base::ScopedUmaHistogramTimer::ScopedHistogramTiming::kMicrosecondTimes);
  saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
  OmniboxView::RevertAll();
  // This will stop the `AutocompleteController`. This should happen after
  // `user_input_in_progress_` is cleared in `OmniboxView::RevertAll()`;
  // otherwise, closing the popup will trigger unnecessary
  // `AutocompleteClassifier::Classify()` calls to try to update the views
  // which are unnecessary since they'll be thrown away during the model revert
  // anyways.
  if (auto* popup_closer = controller()->client()->GetOmniboxPopupCloser()) {
    popup_closer->CloseWithReason(omnibox::PopupCloseReason::kRevertAll);
  }
  UpdateAccessibleTextSelection();
}

void OmniboxViewViews::SetFocus(bool is_user_initiated) {
  // Temporarily reveal the top-of-window views (if not already revealed) so
  // that the location bar view is visible and is considered focusable. When it
  // actually receives focus, ImmersiveFocusWatcher will add another lock to
  // keep it revealed. |location_bar_view_| can be nullptr in unit tests.
  //
  // Besides tests, location bar is also used in non-browser UI in production
  // environment. There are only two known case so far, one is
  // simple_web_view_dialog for ChromeOS to draw captive portal during OOBE
  // signin. The other one is presentation_receiver_window_view which applies to
  // both ChromeOS and other desktop platforms. Null check to avoid crash before
  // these UIs are migrated away. See crbug.com/379534750 for a production crash
  // example. There is an effort to move simple_web_view_dialog away from
  // location_bar_view and from this nullptr situation.
  std::unique_ptr<ImmersiveRevealedLock> focus_reveal_lock;
  if (location_bar_view_ && location_bar_view_->browser()) {
    focus_reveal_lock =
        ImmersiveModeController::From(location_bar_view_->browser())
            ->GetRevealedLock(ImmersiveModeController::ANIMATE_REVEAL_YES);
  }
  is_user_initiated_focus_ = is_user_initiated;

  const bool omnibox_already_focused =
      HasFocus() ||
      (IsFullWebUIOmnibox() && controller()->edit_model()->has_focus());
  const bool is_full_webui_ready = IsFullWebUIOmniboxReady();

  if (!is_full_webui_ready && is_user_initiated) {
    controller()->edit_model()->Unelide();
  }

  const bool select_all = is_user_initiated || !omnibox_already_focused;
  if (is_full_webui_ready) {
    // Keyboard focus lives in the WebUI popup window and the
    // native textfield has `FocusBehavior::NEVER`. Delegate directly to the
    // popup view to open and focus the WebUI searchbox input.
    if (auto* popup_view = location_bar_view_->GetOmniboxPopupView()) {
      popup_view->OnFocus(/*query_zps=*/is_user_initiated, select_all,
                          /*show_full_url=*/false);
    }
  } else {
    // On browser startup while WebUI is still initializing asynchronously,
    // grant temporary focus to the native textfield. Focus will be handed off
    // to WebUI via `LocationBarView::OnFullWebUiOmniboxReady()` once ready.
    RequestFocus();
  }

  // Re-focusing the already focused omnibox exits keyword mode, e.g. when the
  // user presses Ctrl+L while in keyword mode. Once the full WebUI omnibox is
  // ready, `LocationBarView` no longer reaches here, and the remaining caller,
  // `search::FocusOmnibox()`, focuses it invisibly for NTP fakeboxes, which
  // shouldn't exit keyword mode either.
  if (omnibox_already_focused && !is_full_webui_ready) {
    controller()->edit_model()->ClearKeyword();
  }

  // If the user initiated the focus, then we always select-all, even if the
  // omnibox is already focused. This can happen if the user pressed Ctrl+L
  // while already typing in the omnibox.
  //
  // For renderer initiated focuses (like NTP or about:blank page load finish):
  //  - If the omnibox was not already focused, select-all. This handles the
  //    about:blank homepage case, where the location bar has initial focus.
  //    It annoys users if the URL is not pre-selected.
  //    https://crbug.com/40402896.
  //  - If the omnibox is already focused, DO NOT select-all. This can happen
  //    if the user starts typing before the NTP finishes loading. If the NTP
  //    finishes loading and then does a renderer-initiated focus, performing
  //    a select-all here would surprisingly overwrite the user's first few
  //    typed characters. https://crbug.com/40610912.
  if (!is_full_webui_ready && select_all) {
    SelectAll(true);
  }

  // |is_user_initiated| is true for focus events from keyboard accelerators.
  if (is_user_initiated) {
    controller()->edit_model()->StartZeroSuggestRequest();
  }

  // Restore caret visibility if focus is explicitly requested. This is
  // necessary because if we already have invisible focus, the RequestFocus()
  // call above will short-circuit, preventing us from reaching
  // OmniboxEditModel::OnSetFocus(), which handles restoring visibility when the
  // omnibox regains focus after losing focus.
  if (!is_full_webui_ready) {
    controller()->edit_model()->SetCaretVisibility(true);
  }
  // If the user attempts to focus the omnibox, and the ctrl key is pressed, we
  // want to prevent ctrl-enter behavior until the ctrl key is released and
  // re-pressed. This occurs even if the omnibox is already focused and we
  // re-request focus (e.g. pressing ctrl-l twice).
  controller()->edit_model()->ConsumeCtrlKey();
}

IconLabelBubbleView* OmniboxViewViews::GetAiModePageActionIconView() const {
  // Verify location bar is fully initialized because the
  // page_action_icon_controller may not be ready yet.
  if (!location_bar_view_ || !location_bar_view_->IsInitialized()) {
    return nullptr;
  }
  return location_bar_view_->page_action_container()->GetPageActionView(
      kActionAiMode);
}

void OmniboxViewViews::ApplyFocusRingToAimButton(bool force_focus) {
  // Early exit to prevent redundant invalidations (e.g., SchedulePaint).
  // BrowserView::OnWidgetMove() unconditionally attempts to close the omnibox
  // popup during window drags, which calls this method repeatedly.
  if (aim_page_action_icon_has_fake_focus_ == force_focus) {
    return;
  }

  IconLabelBubbleView* icon_view = GetAiModePageActionIconView();
  if (!icon_view) {
    return;
  }
  auto* const focus_ring = views::FocusRing::Get(icon_view);
  focus_ring->SetColorId(kColorOmniboxResultsFocusIndicator);
  focus_ring->SetHasFocusPredicate(base::BindRepeating(
      [](bool force_focus, const views::View* parent) {
        if (force_focus) {
          // Focus ring is forced to be shown in this case. Used by the omnibox
          // popup when it wants to indicate button focus even though the
          // omnibox itself is still the focused view.
          return true;
        } else {
          // Otherwise, focus ring is shown if the parent view has focus (the
          // standard behavior, required to handle normal tab key focus
          // traversal).
          return parent->HasFocus();
        }
      },
      force_focus));
  focus_ring->SchedulePaint();

  aim_page_action_icon_has_fake_focus_ = force_focus;
}

bool OmniboxViewViews::AimButtonVisible() const {
  if (!location_bar_view_ || !location_bar_view_->IsInitialized()) {
    return false;
  }
  return location_bar_view_->page_action_container()->IsPageActionVisible(
      kActionAiMode);
}

int OmniboxViewViews::GetTextWidth() const {
  // Returns the width necessary to display the current text, including any
  // necessary space for the cursor or border/margin.
  return GetRenderText()->GetContentWidth() + GetInsets().width();
}

int OmniboxViewViews::GetUnelidedTextWidth() const {
  const auto elide_behavior = GetRenderText()->elide_behavior();
  GetRenderText()->SetElideBehavior(gfx::NO_ELIDE);
  const auto width = GetTextWidth();
  GetRenderText()->SetElideBehavior(elide_behavior);
  return width;
}

gfx::Size OmniboxViewViews::GetMinimumSize() const {
  constexpr int kMinCharacters = 20;
  return gfx::Size(
      GetFontList().GetExpectedTextWidth(kMinCharacters) + GetInsets().width(),
      GetPreferredSize().height());
}

void OmniboxViewViews::OnPaint(gfx::Canvas* canvas) {
  // The metric below is a critical user journey to avoid impact we exclude
  // free-d memory from additional safety checks.
  // TODO(crbug.com/478634529): Optimize and remove if possible.
  base::ScopedSafetyChecksExclusion excluded;
  if (latency_histogram_state_ == LatencyHistogramState::kCharTyped) {
    CHECK(!insert_char_time_.is_null(), base::NotFatalUntil::M162);
    const auto now = base::TimeTicks::Now();
    UMA_HISTOGRAM_TIMES("Omnibox.CharTypedToRepaintLatency.ToPaint",
                        now - insert_char_time_);
    latency_histogram_state_ = LatencyHistogramState::kOnPaintCalled;
    GetWidget()->GetCompositor()->RequestSuccessfulPresentationTimeForNextFrame(
        base::BindOnce(
            [](base::TimeTicks insert_timestamp,
               base::TimeTicks paint_timestamp,
               const viz::FrameTimingDetails& frame_timing_details) {
              base::TimeTicks presentation_timestamp =
                  frame_timing_details.presentation_feedback.timestamp;
              UMA_HISTOGRAM_TIMES(
                  "Omnibox.CharTypedToRepaintLatency.PaintToPresent",
                  presentation_timestamp - paint_timestamp);
              UMA_HISTOGRAM_TIMES(
                  "Omnibox.CharTypedToRepaintLatency.InsertToPresent",
                  presentation_timestamp - insert_timestamp);
            },
            insert_char_time_, now));
  }

  {
    SCOPED_UMA_HISTOGRAM_TIMER("Omnibox.PaintTime");
    // In Full WebUI mode, once the popup is ready the native textfield has
    // `FocusBehavior::NEVER`, so `Textfield::OnFocus()` is not called to set
    // `render_text->focused(true)`. When the textfield has focus on startup or
    // while the user is actively pressing/dragging the mouse over the location
    // bar, ensure `render_text` is marked as focused so the live selection
    // highlight and caret are visibly drawn, while keeping it unhighlighted
    // in steady state on page load.
    if (IsFullWebUIOmnibox()) {
      GetRenderText()->set_focused(HasFocus() || is_mouse_pressed_);
    }
    Textfield::OnPaint(canvas);
  }

  // Record an impression of the AIM hint text if it is being shown. With the
  // full WebUI omnibox, its popup records the impressions instead.
  const bool should_show_placeholder = ShouldShowPlaceholderText();
  const bool is_aim_placeholder =
      omnibox::IsAimPlaceholderText(*controller(), GetPlaceholderText());
  if (should_show_placeholder && is_aim_placeholder && !aim_hint_shown_ &&
      !IsFullWebUIOmnibox()) {
    aim_hint_shown_ = true;
    omnibox::RecordAimHintImpression(*controller());
  }
}

void OmniboxViewViews::ExecuteCommand(int command_id, int event_flags) {
  // In the base class, touch text selection is deactivated when a command is
  // executed. Since we are not always calling the base class implementation
  // here, we need to deactivate touch text selection here, too.
  DestroyTouchSelection();

  if (HandleExecuteCommand(command_id, event_flags)) {
    return;
  }

  switch (command_id) {
    // These commands invoke the popup via OnBefore/AfterPossibleChange().
    case std::to_underlying(ui::TouchEditable::MenuCommands::kPaste):
      ExecuteTextEditCommand(ui::TextEditCommand::PASTE);
      return;
    default:
      if (Textfield::IsCommandIdEnabled(command_id)) {
        // The Textfield code will invoke OnBefore/AfterPossibleChange() itself
        // as necessary.
        Textfield::ExecuteCommand(command_id, event_flags);
        return;
      }
      OnBeforePossibleChange();
      location_bar_view_->command_updater()->ExecuteCommand(command_id);
      OnAfterPossibleChange(true);
      return;
  }
}

void OmniboxViewViews::ShowContextMenuForViewImpl(
    views::View* source,
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  if (HandOffContextMenuToWebUI(point, source_type)) {
    return;
  }
  PrepareToShowContextMenu(
      base::BindOnce(&OmniboxViewViews::ShowContextMenuForViewImplComplete,
                     weak_factory_.GetWeakPtr(), point, source_type));
}

bool OmniboxViewViews::HandOffContextMenuToWebUI(
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  if (!IsFullWebUIOmniboxReady() || !location_bar_view_) {
    return false;
  }
  // Open and focus the WebUI omnibox if it isn't already open. On Windows a
  // right-click gets here after `OnMouseReleased()` has done so, but touch,
  // keyboard and accessibility requests reach this method directly.
  auto* popup_state_manager = controller()->popup_state_manager();
  if (popup_state_manager->popup_state() != OmniboxPopupState::kFull) {
    SelectAll(true);
    location_bar_view_->OpenOmniboxPopup(/*query_zps=*/false);
    // `OpenOmniboxPopup()` doesn't report failure, and it's ignored briefly
    // after any popup state change. Show the native menu if it didn't open.
    if (popup_state_manager->popup_state() != OmniboxPopupState::kFull) {
      return false;
    }
  }
  // Mac/Linux: the menu is shown on press. Consume the release, like
  // `MenuRunner::RunMenuAt()`, so `OnMouseReleased()` doesn't refocus the
  // WebUI omnibox and drop this request.
  if (is_mouse_pressed_) {
    select_all_on_mouse_release_ = false;
    is_mouse_pressed_ = false;
    filter_drag_events_for_unelision_ = false;
    ElideAfterPress();
    if (GetWidget() && GetWidget()->GetRootView()) {
      GetWidget()->GetRootView()->SetMouseAndGestureHandler(nullptr);
    }
  }
  auto* popup_view = location_bar_view_->GetOmniboxPopupView();
  return popup_view && popup_view->RequestWebUIContextMenu(point, source_type);
}

void OmniboxViewViews::ShowContextMenuForViewImplComplete(
    const gfx::Point& point,
    ui::mojom::MenuSourceType source_type) {
  // `source` is not used in `Textfield::ShowContextMenuForViewImpl()`.
  Textfield::ShowContextMenuForViewImpl(/*source=*/nullptr, point, source_type);
}

void OmniboxViewViews::OnInputMethodChanged() {
#if BUILDFLAG(IS_WIN)
  // Update the input type with the input method on Windows for CJK.
  SetTextInputType(GetPreferredTextInputType());
#endif  // BUILDFLAG(IS_WIN)
}

ui::TextInputType OmniboxViewViews::GetPreferredTextInputType() const {
#if BUILDFLAG(IS_WIN)
  if (location_bar_view_) {
    return GetPreferredTextInputType(
        location_bar_view_->GetWidget()->GetInputMethod());
  }
#endif  // BUILDFLAG(IS_WIN)
  return GetPreferredTextInputType(/*input_method=*/nullptr);
}

// static
ui::TextInputType OmniboxViewViews::GetPreferredTextInputType(
    const ui::InputMethod* input_method) {
#if BUILDFLAG(IS_WIN)
  // We'd like to set the text input type to TEXT_INPUT_TYPE_URL, because this
  // triggers URL-specific layout in software keyboards, e.g. adding top-level
  // "/" and ".com" keys for English.  However, this also causes IMEs to default
  // to Latin character mode, which makes entering search queries difficult for
  // IME users. Therefore, we try to guess whether an IME will be used based on
  // the input language, and set the input type accordingly.
  if (input_method && input_method->IsInputLocaleCJK()) {
    return ui::TEXT_INPUT_TYPE_SEARCH;
  }
#endif  // BUILDFLAG(IS_WIN)
  return ui::TEXT_INPUT_TYPE_URL;
}

bool OmniboxViewViews::IsFullWebUIOmnibox() const {
  return location_bar_view_ && location_bar_view_->is_full_webui_omnibox();
}

bool OmniboxViewViews::IsFullWebUIOmniboxReady() const {
  return location_bar_view_ && location_bar_view_->IsFullWebUiOmniboxReady();
}

void OmniboxViewViews::AddedToWidget() {
  views::Textfield::AddedToWidget();
  scoped_compositor_observation_.Observe(GetWidget()->GetCompositor());
}

void OmniboxViewViews::RemovedFromWidget() {
  views::Textfield::RemovedFromWidget();
  scoped_compositor_observation_.Reset();
}

bool OmniboxViewViews::IsContextMenuForReadOnlyOmnibox() const {
  return GetReadOnly();
}

const gfx::FontList& OmniboxViewViews::FontListForContextMenu() const {
  return Textfield::GetFontList();
}

bool OmniboxViewViews::IsContextMenuTextEditingCommandEnabled(
    int command_id) const {
  return Textfield::IsCommandIdEnabled(command_id);
}

void OmniboxViewViews::UpdateSchemeStyle(const gfx::Range& range) {
  CHECK(range.IsValid(), base::NotFatalUntil::M162);
  CHECK(!controller()->edit_model()->user_input_in_progress(),
        base::NotFatalUntil::M162);

  // Do not style the scheme for non-http/https URLs. For such schemes, styling
  // could be confusing or misleading. For example, the scheme isn't meaningful
  // in about:blank URLs. Or in blob: or filesystem: URLs, which have an inner
  // origin, the URL is likely too syntax-y to be able to meaningfully draw
  // attention to any part of it.
  if (!controller()->client()->GetNavigationEntryURL().SchemeIsHTTPOrHTTPS()) {
    return;
  }

  if (net::IsCertStatusError(controller()->client()->GetCertStatus())) {
    if (location_bar_view_) {
      ApplyColor(location_bar_view_->GetSecurityChipColor(
                     controller()->client()->GetSecurityLevel()),
                 range);
    }
    ApplyStyle(gfx::TEXT_STYLE_STRIKE, true, range);
  }
}

void OmniboxViewViews::OnThemeChanged() {
  views::Textfield::OnThemeChanged();

  EmphasizeURLComponents();
}

bool OmniboxViewViews::IsDropCursorForInsertion() const {
  // Dragging text from within omnibox itself will behave like text input
  // editor, showing insertion-style drop cursor as usual;
  // but dragging text from outside omnibox will replace entire contents with
  // paste-and-go behavior, so returning false in that case prevents the
  // confusing insertion-style drop cursor.
  return HasTextBeingDragged();
}

void OmniboxViewViews::ApplyColor(SkColor color, const gfx::Range& range) {
  Textfield::ApplyColor(color, range);
}

void OmniboxViewViews::ApplyStyle(gfx::TextStyle style,
                                  bool value,
                                  const gfx::Range& range) {
  Textfield::ApplyStyle(style, value, range);
}

void OmniboxViewViews::SetTextAndSelectedRange(const std::u16string& text,
                                               const gfx::Range& selection) {
  TRACE_EVENT("omnibox", "OmniboxViewViews::SetTextAndSelectedRange");
  base::ScopedUmaHistogramTimer timer(
      "Omnibox.Views.SetTextAndSelectedRange.Time",
      base::ScopedUmaHistogramTimer::ScopedHistogramTiming::kMicrosecondTimes);
  bool is_idempotent =
      (GetText() == text && GetSelectedRange() == selection &&
       (!location_bar_view_ ||
        location_bar_view_->GetOmniboxAdditionalText().empty()));
  base::UmaHistogramBoolean(
      "Omnibox.Views.SetTextAndSelectedRange.IdempotentCall", is_idempotent);

  // Will try to fit as much of the text preceding the cursor as possible. If
  // possible, guarantees at least |kPadLeading| chars of the text preceding the
  // the cursor are visible. If possible given the prior guarantee, also
  // guarantees |kPadTrailing| chars of the text following the cursor are
  // visible.
  static constexpr size_t kPadTrailing = 30;
  static constexpr size_t kPadLeading = 10;

  // We use SetTextWithoutCaretBoundsChangeNotification() in order to avoid
  // triggering accessibility events multiple times.
  SetTextWithoutCaretBoundsChangeNotification(text, selection.end());
  Scroll({0, std::min(selection.end() + kPadTrailing, text.size()),
          selection.end() - std::min(kPadLeading, selection.end())});
  // Setting the primary selected range will also fire an appropriate final
  // accessibility event after the changes above.
  SetSelectedRange(selection);

  // Clear the additional text.
  SetAdditionalText(std::u16string());
}

std::u16string_view OmniboxViewViews::GetSelectedText() const {
  // TODO(oshima): Support IME.
  return views::Textfield::GetSelectedText();
}

void OmniboxViewViews::UpdateAccessibleTextSelection() {
  gfx::Range entry;

  if (saved_selection_for_focus_change_.IsValid()) {
    entry = {saved_selection_for_focus_change_.start(),
             saved_selection_for_focus_change_.end()};
  } else {
    entry = GetSelectionBounds();
  }

  GetViewAccessibility().SetTextSelStart(
      entry.start() + friendly_suggestion_text_prefix_length_);
  GetViewAccessibility().SetTextSelEnd(entry.end() +
                                       friendly_suggestion_text_prefix_length_);
}

void OmniboxViewViews::OnOmniboxPaste() {
  GetClipboardText(
      /*notify_if_restricted=*/true,
      base::BindOnce(&OmniboxViewViews::OnOmniboxPasteComplete,
                     weak_factory_.GetWeakPtr()));
}

void OmniboxViewViews::OnOmniboxPasteComplete(std::u16string text) {
  if (text.empty() ||
      // When the fakebox is focused, ignore pasted whitespace because if the
      // fakebox is hidden and there's only whitespace in the omnibox, it's
      // difficult for the user to see that the focus moved to the omnibox.
      (controller()->edit_model()->focus_state() == OMNIBOX_FOCUS_INVISIBLE &&
       std::ranges::all_of(text, base::IsUnicodeWhitespace<char16_t>))) {
    return;
  }

  OnBeforePossibleChange();
  // Record this paste, so we can do different behavior.
  controller()->edit_model()->OnPaste();
  // Force a Paste operation to trigger the text_changed code in
  // OnAfterPossibleChange(), even if identical contents are pasted.
  state_before_change_.text.clear();
  InsertOrReplaceText(text);
  OnAfterPossibleChange(true);
  UpdateAccessibleTextSelection();
}

bool OmniboxViewViews::HandleEarlyTabActions(const ui::KeyEvent& event) {
  // This must run before accelerator handling invokes a focus change on tab.
  // Note the parallel with SkipDefaultKeyEventProcessing above.
  if (!views::FocusManager::IsTabTraversalKeyEvent(event)) {
    return false;
  }

  if (controller()->IsPopupOpen()) {
    controller()->edit_model()->OnTabPressed(event.IsShiftDown());
    return true;
  } else {
    // When the popup is open, focus on the AI Mode page action icon is handled
    // by `OmniboxPopupSelection` and `OmniboxEditModel`. And normally, when the
    // popup is closed, the user can focus the AI Mode page action icon with
    // standard keyboard navigation. However, on Mac only, when the popup is
    // closed and the keyboard accessibility setting is disabled, tab traversal
    // will move directly from the omnibox to the web contents. In order to keep
    // the behavior of the AI Mode page action icon consistent with the popup
    // open case, where it can always be focused with tab traversal, special
    // logic is required. The approach used here is to retain focus in the
    // omnibox but change the focus indicators to show the page action icon as
    // focused. If the user attempts to activate the page action icon with
    // <space> or <return>, these events will still be handled by the omnibox in
    // `HandleKeyEvent`, which has a special cases for when the page action icon
    // has this "fake" focus.
#if BUILDFLAG(IS_MAC)
    if (AimButtonVisible() && !GetFocusManager()->keyboard_accessible()) {
      if (!event.IsShiftDown()) {
        if (aim_page_action_icon_has_fake_focus_) {
          // If the page action icon already has focus and the user presses
          // <tab>, remove the focus ring from the page action and have the
          // focus manager advance focus as normal.
          ApplyFocusRingToAimButton(false);
          GetFocusManager()->AdvanceFocus(/*reverse=*/false);
        } else {
          // If the page action icon lacks focus and the user presses <tab>,
          // remove focus indicators from the omnibox (the omnibox's focus ring
          // is shown when the caret is visible) and add the focus ring to the
          // icon to establish the "fake" focus.
          controller()->edit_model()->SetCaretVisibility(false);
          ApplyFocusRingToAimButton(true);
        }
      } else {
        if (aim_page_action_icon_has_fake_focus_) {
          // In the <shift>-<tab> case, remove the focus ring from the page
          // action icon and restore focus indicators to the omnibox.
          ApplyFocusRingToAimButton(false);
          controller()->edit_model()->SetCaretVisibility(true);
        } else {
          // Normal case of using <shift>-<tab> to do reverse focus traversal
          // out of the omnibox.
          GetFocusManager()->AdvanceFocus(/*reverse=*/true);
        }
      }
      return true;
    }
#endif
    return false;
  }
}

#if BUILDFLAG(IS_MAC)
void OmniboxViewViews::AnnounceFriendlySuggestionText() {
  GetViewAccessibility().AnnounceText(friendly_suggestion_text_);
}
#endif

void OmniboxViewViews::SetWindowTextAndCaretPos(const std::u16string& text,
                                                size_t caret_pos,
                                                bool update_popup,
                                                bool notify_text_changed) {
  TRACE_EVENT("omnibox", "OmniboxViewViews::SetWindowTextAndCaretPos");
  const gfx::Range range(caret_pos);
  SetTextAndSelectedRange(text, range);

  if (update_popup) {
    UpdatePopup();
  }

  if (notify_text_changed) {
    TextChanged();
  }
}

void OmniboxViewViews::SetCaretPos(size_t caret_pos) {
  TRACE_EVENT("omnibox", "OmniboxViewViews::SetCaretPos");
  SetSelectedRange(gfx::Range(caret_pos, caret_pos));
}

bool OmniboxViewViews::IsSelectAll() const {
  // TODO(oshima): IME support.
  return !GetText().empty() && GetText() == GetSelectedText();
}

void OmniboxViewViews::UpdatePopup() {
  // Prevent inline autocomplete when the caret isn't at the end of the text.
  controller()->edit_model()->UpdateInput(!GetSelectionAtEnd());
}

void OmniboxViewViews::ApplyCaretVisibility() {
  if (controller()->edit_model()->focus_state() != OMNIBOX_FOCUS_NONE) {
    if (!IsFullWebUIOmniboxReady()) {
      // In Full WebUI mode, text input and caret rendering are handled by
      // WebUI once the popup is ready. While the popup is not yet ready (or in
      // classic mode), enable the native cursor timer so the caret blinks in
      // the native textfield.
      SetCursorEnabled(controller()->edit_model()->is_caret_visible());
    }

    // TODO(tommycli): Because the LocationBarView has a somewhat different look
    // depending on whether or not the caret is visible, we have to resend a
    // "focused" notification. Remove this once we get rid of the concept of
    // "invisible focus".
    if (location_bar_view_) {
      location_bar_view_->OnOmniboxFocused();
    }
  } else if (location_bar_view_ && IsFullWebUIOmnibox()) {
    // In Full WebUI mode, native Views `Textfield::OnBlur()` is never called by
    // `FocusManager` because the textfield has `FocusBehavior::NEVER`. When
    // focus state drops to `OMNIBOX_FOCUS_NONE`, explicitly notify
    // `LocationBarView` to refresh and erase the focus ring.
    location_bar_view_->OnOmniboxBlurred();
  }
  InstallPlaceholderText();
}

void OmniboxViewViews::OnTemporaryTextMaybeChanged(
    const std::u16string& display_text,
    const AutocompleteMatch& match,
    bool save_original_selection,
    bool notify_text_changed) {
  if (save_original_selection) {
    saved_temporary_selection_ = GetSelectedRange();
  }

  // SetWindowTextAndCaretPos will fire the accessibility notification,
  // so do not also generate redundant notification here.
  SetAccessibilityLabel(display_text, match, false);

  SetWindowTextAndCaretPos(display_text, display_text.length(), false,
                           notify_text_changed);
  UpdateAccessibleTextSelection();
}

void OmniboxViewViews::OnInlineAutocompleteTextMaybeChanged(
    const std::u16string& user_text,
    const std::u16string& inline_autocompletion) {
  // In Full WebUI mode, the WebUI renders autocomplete results, and the native
  // textfield only handles the mouse gestures that hand focus and the selection
  // off to it. Don't let results that arrive in the middle of such a gesture
  // overwrite the text. E.g. the second press of a double-click on the elided
  // URL unelides it and selects a word. If the zero-prefix suggestions that the
  // first click requested arrive before the second release, setting their text
  // here would re-elide the URL and drop that selection, so the release would
  // hand off the whole elided URL instead of the word.
  if (is_mouse_pressed_ && IsFullWebUIOmniboxReady()) {
    return;
  }

  std::u16string display_text = user_text + inline_autocompletion;
  if (display_text == GetText()) {
    return;
  }

  if (!IsIMEComposing()) {
    SetTextAndSelectedRange(display_text,
                            {display_text.size(), user_text.length()});
  } else if (location_bar_view_) {
    location_bar_view_->SetImeInlineAutocompletion(inline_autocompletion);
  }

  EmphasizeURLComponents();
}

void OmniboxViewViews::OnInlineAutocompleteTextCleared() {
  // Hide the inline autocompletion for IME users.
  if (location_bar_view_) {
    location_bar_view_->SetImeInlineAutocompletion(std::u16string());
  }
}

void OmniboxViewViews::OnRevertTemporaryText(const std::u16string& display_text,
                                             const AutocompleteMatch& match) {
  // We got here because the user hit the Escape key. We explicitly don't call
  // TextChanged(), since OmniboxPopupModel::ResetToDefaultMatch() has already
  // been called by now, and it would've called TextChanged() if it was
  // warranted.
  // However, it's important to notify accessibility that the value has changed,
  // otherwise the screen reader will use the old accessibility label text.
  SetAccessibilityLabel(display_text, match, true);
  SetSelectedRange(saved_temporary_selection_);
}

void OmniboxViewViews::ClearAccessibilityLabel() {
  if (friendly_suggestion_text_.empty()) {
    return;
  }
  friendly_suggestion_text_.clear();
  friendly_suggestion_text_prefix_length_ = 0;

  UpdateAccessibleTextSelection();
  UpdateAccessibleValue();
}

void OmniboxViewViews::SetAccessibilityLabel(const std::u16string& display_text,
                                             const AutocompleteMatch& match,
                                             bool notify_text_changed) {
  if (IsSuggestionNarrationOwnedByWebUIPopup()) {
    // The full WebUI popup narrates selections itself; also narrating here
    // (especially the macOS announcement below) interrupts it.
    ClearAccessibilityLabel();
    return;
  }
  friendly_suggestion_text_ = ComputeFriendlySuggestionTextForAccessibility(
      display_text, match, friendly_suggestion_text_prefix_length_);
  UpdateAccessibleValue();

#if BUILDFLAG(IS_MAC)
  // On macOS, the only way to get VoiceOver to speak the friendly suggestion
  // text (for example, "how to open a pdf, search suggestion, 4 of 8") is
  // with an explicit announcement. Use PostTask to ensure that this
  // announcement happens after the text change notification, otherwise
  // the text change can interrupt the announcement.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&OmniboxViewViews::AnnounceFriendlySuggestionText,
                     weak_factory_.GetWeakPtr()));
#endif
}

bool OmniboxViewViews::UnapplySteadyStateElisions(UnelisionGesture gesture) {
  // If everything is selected, the user likely does not intend to edit the URL.
  // But if the Home key is pressed, the user probably does want to interact
  // with the beginning of the URL - in which case we unelide.
  if (IsSelectAll() && gesture != UnelisionGesture::kHomeKeyPressed) {
    return false;
  }

  // Get the original selection bounds so we can adjust it later.
  gfx::Range selection = GetSelectionBounds();

  // Try to unelide. Early exit if there's no unelisions to perform.
  const std::u16string original_text = GetText();
  const std::u16string original_selected_text(GetSelectedText());
  if (!controller()->edit_model()->Unelide()) {
    return false;
  }

  // Find the length of the prefix that was chopped off to form the elided URL.
  // This simple logic only works because we elide only prefixes from the full
  // URL. Otherwise, we would have to use the FormatURL offset adjustments.
  size_t offset = GetText().find(original_text);

  // Some intranet URLs have an elided form that's not a substring of the full
  // URL string. e.g. "https://foobar" has the elided form "foobar/". This is
  // to prevent elided URLs from looking like search terms. See
  // AutocompleteInput::FormattedStringWithEquivalentMeaning for details.
  //
  // In this special case, chop off the trailing slash and search again.
  if (offset == std::u16string::npos && !original_text.empty() &&
      original_text.back() == u'/') {
    offset = GetText().find(original_text.substr(0, original_text.size() - 1));
  }

  if (offset != std::u16string::npos) {
    AutocompleteMatch match;
    controller()->edit_model()->ClassifyString(original_selected_text, &match,
                                               nullptr);
    const bool selection_classifes_as_search =
        AutocompleteMatch::IsSearchType(match.type);
    if (!selection.is_empty() && gesture == UnelisionGesture::kMouseRelease &&
        !selection_classifes_as_search) {
      // For user selections that look like a URL instead of a Search:
      // If we are uneliding at the end of a drag-select (on mouse release),
      // and the selection spans to the beginning of the elided URL, ensure that
      // the new selection spans to the beginning of the unelided URL too.
      // i.e. google.com/maps => https://www.google.com/maps
      //      ^^^^^^^^^^         ^^^^^^^^^^^^^^^^^^^^^^
      if (selection.start() != 0) {
        selection.set_start(selection.start() + offset);
      }
      if (selection.end() != 0) {
        selection.set_end(selection.end() + offset);
      }
    } else {
      selection.set_start(selection.start() + offset);
      selection.set_end(selection.end() + offset);
    }

    // Since we are changing the text in the double-click event handler, we
    // need to fix the cached indices of the double-clicked word.
    OffsetDoubleClickWord(offset);
  }

  SetSelectedRange(selection);
  return true;
}

void OmniboxViewViews::OnBeforePossibleChange() {
  // Record our state.
  state_before_change_ = GetState();
  ime_composing_before_change_ = IsIMEComposing();

  // User is editing or traversing the text, as opposed to moving
  // through suggestions. Clear the accessibility label
  // so that the screen reader reports the raw text in the field.
  ClearAccessibilityLabel();
}

bool OmniboxViewViews::OnAfterPossibleChange(bool allow_keyword_ui_change) {
  // See if the text or selection have changed since OnBeforePossibleChange().
  State new_state = GetState();
  OmniboxView::StateChanges state_changes =
      GetStateChanges(state_before_change_, new_state);

  state_changes.text_differs =
      state_changes.text_differs ||
      (ime_composing_before_change_ != IsIMEComposing());

  bool something_changed = controller()->edit_model()->OnAfterPossibleChange(
      state_changes, allow_keyword_ui_change && !IsIMEComposing());

  // Unapply steady state elisions in response to selection changes due to
  // keystroke, tap gesture, and caret placement. Ignore selection changes while
  // the mouse is down, as we generally defer handling that until mouse release.
  if (state_changes.selection_differs && !is_mouse_pressed_ &&
      UnapplySteadyStateElisions(UnelisionGesture::kOther)) {
    something_changed = true;
    state_changes.text_differs = true;
  }

  // If only selection was changed, we don't need to call
  // OmniboxEditModel::OnChanged(), which is called in TextChanged().
  // But we still need to call EmphasizeURLComponents() to make sure the text
  // attributes are updated correctly.
  if (something_changed &&
      (state_changes.text_differs || state_changes.keyword_differs)) {
    TextChanged();
  } else if (state_changes.selection_differs) {
    EmphasizeURLComponents();
  }

  return something_changed;
}

void OmniboxViewViews::OnKeywordPlaceholderTextChange() {
  InstallPlaceholderText();
}

gfx::NativeView OmniboxViewViews::GetNativeView() const {
  return GetWidget()->GetNativeView();
}

int OmniboxViewViews::GetWidth() const {
  return location_bar_view_ ? location_bar_view_->width() : 0;
}

bool OmniboxViewViews::IsImeShowingPopup() const {
#if BUILDFLAG(IS_CHROMEOS)
  return ime_candidate_window_open_;
#else
  return GetInputMethod() && GetInputMethod()->IsCandidatePopupOpen();
#endif
}

void OmniboxViewViews::ShowVirtualKeyboardIfEnabled() {
  if (auto* input_method = GetInputMethod()) {
    input_method->SetVirtualKeyboardVisibilityIfEnabled(true);
  }
}

void OmniboxViewViews::HideImeIfNeeded() {
  if (auto* input_method = GetInputMethod()) {
    if (auto* keyboard = input_method->GetVirtualKeyboardController()) {
      keyboard->DismissVirtualKeyboard();
    }
  }
}

int OmniboxViewViews::GetOmniboxTextLength() const {
  // TODO(oshima): Support IME.
  return static_cast<int>(Textfield::GetText().length());
}

void OmniboxViewViews::SetEmphasis(bool emphasize, const gfx::Range& range) {
  const SkColor color = GetColorProvider()->GetColor(
      emphasize ? kColorOmniboxText : kColorOmniboxTextDimmed);
  if (range.IsValid()) {
    ApplyColor(color, range);
  } else {
    SetColor(color);
  }
}

void OmniboxViewViews::OnMouseMoved(const ui::MouseEvent& event) {
  if (location_bar_view_) {
    location_bar_view_->OnOmniboxHovered(true);
  }
}

void OmniboxViewViews::OnMouseExited(const ui::MouseEvent& event) {
  if (location_bar_view_) {
    location_bar_view_->OnOmniboxHovered(false);
  }
}

bool OmniboxViewViews::SupportsDrag() const {
  // In Full WebUI mode, mouse drags on the steady-state Omnibox are intended to
  // perform text selection rather than initiating an OS-level Drag-and-Drop of
  // the URL text. Returning false prevents `views::SelectionController` from
  // marking the gesture as `initiating_drag_` when a drag starts inside
  // existing selection bounds, ensuring drag-to-select works and can be synced
  // to the WebUI popup input on mouse release.
  return !IsFullWebUIOmniboxReady();
}

bool OmniboxViewViews::OnMousePressed(const ui::MouseEvent& event) {
  PermitExternalProtocolHandler();

  // Clear focus of buttons, but do not clear keyword mode.
  if (controller()->IsPopupOpen()) {
    OmniboxPopupSelection selection =
        controller()->edit_model()->GetPopupSelection();
    if (selection.state != OmniboxPopupSelection::LineState::kKeywordMode) {
      selection.state = OmniboxPopupSelection::LineState::kNormal;
      controller()->edit_model()->SetPopupSelection(selection);
    }
  }

  is_mouse_pressed_ = true;
  is_user_initiated_focus_ = true;

  // In Full WebUI mode the textfield never takes focus, so `OnFocus()` never
  // stops eliding its text, and tail-elided text can't scroll: a drag past the
  // ellipsis would select to the end of the URL without showing where. Stop
  // eliding for the duration of the press, as `OnFocus()` does in classic
  // mode, so the text scrolls to follow the drag. `ElideAfterPress()` elides
  // it again once the press is over. This must precede
  // `views::Textfield::OnMousePressed()`, which places the caret, so that the
  // press lands on the unelided layout.
  if (IsFullWebUIOmniboxReady() && event.IsOnlyLeftMouseButton()) {
    StopEliding();
  }

  // A single click starts a new click gesture. Later clicks of a multi-click
  // gesture (e.g. a double-click) inherit whether the first click requested
  // zero-prefix suggestions.
  //
  // Detect later clicks the same way `views::SelectionController` does (time
  // and distance since the last click), rather than via
  // `event.GetClickCount()`. In Full WebUI mode, the first click opens the
  // popup over the location bar, so the second click is forwarded from the
  // popup's widget. On macOS, its platform click count then restarts at 1, even
  // though `views::SelectionController` still treats it as a double-click.
  //
  // `GetLastClickTime()` and `GetLastClickRootLocation()` still describe the
  // previous left press here, since `views::Textfield::OnMousePressed()` below
  // updates them.
  if (event.IsOnlyLeftMouseButton()) {
    const base::TimeTicks last_click_time = GetLastClickTime();
    const bool continues_click_gesture =
        event.GetClickCount() > 1 ||
        (!last_click_time.is_null() &&
         event.time_stamp() - last_click_time <=
             views::GetDoubleClickInterval() &&
         !ExceededDragThreshold(event.root_location() -
                                GetLastClickRootLocation()));
    if (!continues_click_gesture) {
      click_gesture_requested_zps_ = false;
    }
  } else {
    click_gesture_requested_zps_ = false;
  }

  // In Full WebUI mode, `controller()->IsPopupOpen()` may return false on the
  // New Tab Page (NTP) before query suggestions arrive. Check physical popup
  // visibility to avoid re-arming `select_all_on_mouse_release_` when forwarded
  // mouse presses are received from an already-open WebUI popup.
  const bool is_popup_open =
      controller()->IsPopupOpen() ||
      (IsFullWebUIOmnibox() && location_bar_view_ &&
       location_bar_view_->GetOmniboxPopupView() &&
       location_bar_view_->GetOmniboxPopupView()->IsOpen());

  // In Full WebUI mode, the native textfield operates with
  // `FocusBehavior::NEVER` (`HasFocus()` is false). Require a single click so
  // multi-clicks (e.g. double-click word selection) do not arm
  // `select_all_on_mouse_release_` and clobber selections on mouse release.
  const bool is_click_valid =
      !IsFullWebUIOmniboxReady() || event.GetClickCount() == 1;

  select_all_on_mouse_release_ =
      (event.IsOnlyLeftMouseButton() || event.IsOnlyRightMouseButton()) &&
      is_click_valid && !is_popup_open &&
      (!HasFocus() ||
       (controller()->edit_model()->focus_state() == OMNIBOX_FOCUS_INVISIBLE));
  if (select_all_on_mouse_release_) {
    // Restore caret visibility whenever the user clicks in the omnibox in a way
    // that would give it focus. We must handle this case separately here
    // because if the omnibox currently has invisible focus, the mouse event
    // won't trigger either SetFocus() or OmniboxEditModel::OnSetFocus().
    controller()->edit_model()->SetCaretVisibility(true);

    // When we're going to select all on mouse release, invalidate any saved
    // selection lest restoring it fights with the "select all" action. It's
    // possible to later set select_all_on_mouse_release_ back to false, but
    // that happens for things like dragging, which are cases where having
    // invalidated this saved selection is still OK.
    saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    UpdateAccessibleTextSelection();
  }

  // Show on-focus suggestions if either:
  //  - The textfield doesn't already have focus.
  //  - Or if the textfield is empty, to cover the NTP ZeroSuggest case.
  if (!base::FeatureList::IsEnabled(omnibox::kShowPopupOnMouseReleased)) {
    if (event.IsOnlyLeftMouseButton() && (!HasFocus() || GetText().empty())) {
      controller()->edit_model()->StartZeroSuggestRequest();
    }
  }

  const bool handled = views::Textfield::OnMousePressed(event);

  // Reset next double click length
  if (event.GetClickCount() == 1) {
    next_double_click_selection_len_ = 0;
  }

  if (!select_all_on_mouse_release_) {
    if (UnapplySteadyStateElisions(UnelisionGesture::kOther)) {
      // This ensures that when the user makes a double-click partial select, we
      // perform the unelision at the same time as we make the partial
      // selection, which is on mousedown.
      TextChanged();
      filter_drag_events_for_unelision_ = true;
    } else if (event.GetClickCount() == 1 && event.IsLeftMouseButton()) {
      // Select the current word and record it for later. This is done to handle
      // an edge case where the wrong word is selected on a double click when
      // the elided URL is selected prior to the double click. Unelision happens
      // between the first and second click, causing the wrong word to be
      // selected because it's based on the click position in the newly unelided
      // URL. See https://crbug.com/40693090.
      if (IsSelectAll()) {
        SelectWordAt(event.location());
        const std::u16string shown_url = GetText();
        const std::u16string full_url =
            controller()->client()->GetFormattedFullURL();
        const size_t offset = full_url.find(shown_url);
        if (offset != std::u16string::npos) {
          next_double_click_selection_len_ = GetSelectedText().length();
          next_double_click_selection_offset_ =
              offset + GetCursorPosition() - next_double_click_selection_len_;
        }
        // Reset selection
        // Select all in the reverse direction so as not to scroll the caret
        // into view and shift the contents jarringly.
        SelectAll(true);
      }
    } else if (event.GetClickCount() == 2 && event.IsLeftMouseButton()) {
      // If the user double clicked and we unelided between the first and second
      // click, offset double click.
      if (next_double_click_selection_len_ != 0) {
        SetSelectedRange(gfx::Range(next_double_click_selection_offset_,
                                    next_double_click_selection_offset_ +
                                        next_double_click_selection_len_));
      }
    }
  }

  return handled;
}

bool OmniboxViewViews::OnMouseDragged(const ui::MouseEvent& event) {
  if (filter_drag_events_for_unelision_ &&
      !ExceededDragThreshold(event.root_location() -
                             GetLastClickRootLocation())) {
    return true;
  }

  if (HasTextBeingDragged()) {
    if (auto* popup_closer = controller()->client()->GetOmniboxPopupCloser()) {
      popup_closer->CloseWithReason(omnibox::PopupCloseReason::kTextDrag);
    }
  }

  const bool handled = views::Textfield::OnMouseDragged(event);

  if (HasSelection() || ExceededDragThreshold(event.root_location() -
                                              GetLastClickRootLocation())) {
    select_all_on_mouse_release_ = false;
  }

  return handled;
}

void OmniboxViewViews::OnMouseReleased(const ui::MouseEvent& event) {
  PermitExternalProtocolHandler();

  views::Textfield::OnMouseReleased(event);
  // When the user has clicked and released to give us focus, select all.
  if ((event.IsOnlyLeftMouseButton() || event.IsOnlyRightMouseButton()) &&
      select_all_on_mouse_release_) {
    // Select all in the reverse direction so as not to scroll the caret
    // into view and shift the contents jarringly.
    SelectAll(true);
  }
  // When the user has released the left mouse button only, show on-focus
  // suggestions if `select_all_on_mouse_release_` is true (or if the textfield
  // is empty, to cover the NTP ZeroSuggest case).
  //
  // Note that ZeroSuggest is run on mouse release rather than on mouse press in
  // order to delay the omnibox text shift (due to presenting the popup) until
  // after the mouse events are handled. Otherwise, when a small, unintentional
  // drag is detected, the mouse cursor might end up a few characters distant
  // from the original click position, leading to selection of some characters
  // rather than the whole-URL selection the user intended.
  //
  // The same condition gates zero-prefix suggestions in Full WebUI mode below.
  const bool should_query_zps =
      event.IsOnlyLeftMouseButton() &&
      (select_all_on_mouse_release_ || GetText().empty());
  if (base::FeatureList::IsEnabled(omnibox::kShowPopupOnMouseReleased) &&
      should_query_zps) {
    controller()->edit_model()->StartZeroSuggestRequest();
  }
  select_all_on_mouse_release_ = false;

  is_mouse_pressed_ = false;
  filter_drag_events_for_unelision_ = false;

  // Make an unelision check on mouse release. This handles the drag selection
  // case, in which we defer uneliding until mouse release.
  if (UnapplySteadyStateElisions(UnelisionGesture::kMouseRelease)) {
    TextChanged();
  }

  // The press is over, so the text no longer needs to scroll to follow a drag
  // (see `OnMousePressed()`). In Full WebUI mode the WebUI popup opens over the
  // textfield below and takes over the selection, so elide the text again,
  // back to how the textfield shows it while the popup is closed.
  ElideAfterPress();

  if (IsFullWebUIOmniboxReady()) {
    // In Full WebUI mode, the native textfield maintains `FocusBehavior::NEVER`
    // so `views::Textfield::OnMouseReleased()` does not acquire Views focus.
    // Explicitly open and focus the WebUI popup searchbox via
    // `OpenOmniboxPopup` rather than calling
    // `SetFocus(/*is_user_initiated=*/true)`. Calling `SetFocus(true)` triggers
    // `OmniboxEditModel::Unelide()`, which forces `view_->SelectAll(true)` and
    // clobbers partial drag or double-click word selections made during mouse
    // interactions.
    //
    // Only a click that focuses the omnibox (or one on an empty omnibox)
    // queries zero-prefix suggestions. A drag or a multi-click selection only
    // hands focus and the selection off to WebUI, without opening the
    // dropdown.
    //
    // However, the later clicks of a multi-click gesture whose first click
    // opened the dropdown (e.g. a double-click from the unfocused location
    // bar) must keep it open. Sync their selection while preserving the
    // WebUI's current matches (a plain selection sync without `query_zps`
    // clears them), which also stops any in-flight zero-prefix query rather
    // than re-requesting one for the new selection.
    const bool preserve_matches = !should_query_zps &&
                                  event.IsOnlyLeftMouseButton() &&
                                  click_gesture_requested_zps_;
    click_gesture_requested_zps_ |= should_query_zps;
    // A left click that focuses the omnibox (or one on an empty omnibox)
    // opens the suggestions dropdown. A right-click should focus the omnibox
    // and select its text without showing suggestions, since the context menu
    // follows this release.
    OpenFullWebUIOmniboxPopup(should_query_zps, preserve_matches);
  }
}

void OmniboxViewViews::OnMouseCaptureLost() {
  // In Full WebUI mode, `is_mouse_pressed_` directly controls whether selection
  // highlights are rendered in steady-state (via `OnPaint`) and whether the
  // popup presenter is held open. If mouse capture is interrupted mid-drag
  // (e.g. by an OS window switch, Alt+Tab, or modal dialog),
  // `OnMouseReleased()` is never dispatched. Reset transient mouse drag state
  // here to prevent staying stuck in drag-selection painting mode, or with the
  // text unelided and scrolled.
  if (IsFullWebUIOmnibox()) {
    is_mouse_pressed_ = false;
    select_all_on_mouse_release_ = false;
    filter_drag_events_for_unelision_ = false;
    ElideAfterPress();
  }

  views::Textfield::OnMouseCaptureLost();
}

void OmniboxViewViews::OnGestureEvent(ui::GestureEvent* event) {
  PermitExternalProtocolHandler();

  const bool is_popup_open =
      controller()->IsPopupOpen() ||
      (IsFullWebUIOmnibox() && location_bar_view_ &&
       location_bar_view_->GetOmniboxPopupView() &&
       location_bar_view_->GetOmniboxPopupView()->IsOpen());
  const bool is_tap_valid =
      event->type() == ui::EventType::kGestureTap &&
      (!IsFullWebUIOmniboxReady() || event->details().tap_count() == 1);

  const bool gesture_should_take_focus =
      !is_popup_open && is_tap_valid && !HasFocus();
  if (gesture_should_take_focus) {
    select_all_on_gesture_tap_ = true;

    // If we're trying to select all on tap, invalidate any saved selection lest
    // restoring it fights with the "select all" action.
    saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    UpdateAccessibleTextSelection();
  }

  // Show on-focus suggestions if either:
  //  - The textfield is taking focus.
  //  - The textfield is focused but empty, to cover the NTP ZeroSuggest case.
  if (gesture_should_take_focus || (HasFocus() && GetText().empty())) {
    controller()->edit_model()->StartZeroSuggestRequest();
  }

  views::Textfield::OnGestureEvent(event);

  if (select_all_on_gesture_tap_ &&
      event->type() == ui::EventType::kGestureTap) {
    // Select all in the reverse direction so as not to scroll the caret
    // into view and shift the contents jarringly.
    SelectAll(true);
  }

  if (event->type() == ui::EventType::kGestureTap ||
      event->type() == ui::EventType::kGestureTapCancel ||
      event->type() == ui::EventType::kGestureTwoFingerTap ||
      event->type() == ui::EventType::kGestureScrollBegin ||
      event->type() == ui::EventType::kGesturePinchBegin ||
      event->type() == ui::EventType::kGestureLongPress ||
      event->type() == ui::EventType::kGestureLongTap) {
    select_all_on_gesture_tap_ = false;
  }

  if (event->type() == ui::EventType::kGestureTap &&
      IsFullWebUIOmniboxReady()) {
    OpenFullWebUIOmniboxPopup(/*query_zps=*/true);
  }
}

bool OmniboxViewViews::SkipDefaultKeyEventProcessing(
    const ui::KeyEvent& event) {
  if (views::FocusManager::IsTabTraversalKeyEvent(event)) {
    // There are three cases where <tab> traversal should be handled by the
    // omnibox:
    // 1. Entering keyword mode.
    //    TODO(crbug.com/439564633): This case seems obsolete. Investigate
    //    whether it can be removed.
    // 2. On Mac only: The AIM page action icon is present and the keyboard
    //    accessibility setting is disabled. See comments in
    //    `HandleEarlyTabActions` for more details on this case.
    // 3. The popup is open (in this case, <tab> events will be handled by
    //    `OmniboxPopupSelection`.
    if ((controller()->edit_model()->is_keyword_hint() &&
         !event.IsShiftDown()) ||
#if BUILDFLAG(IS_MAC)
        (AimButtonVisible() && !GetFocusManager()->keyboard_accessible()) ||
#endif
        controller()->IsPopupOpen()) {
      return true;
    }
  }

  if (event.key_code() == ui::VKEY_ESCAPE && !event.IsShiftDown()) {
    return true;
  }

  return Textfield::SkipDefaultKeyEventProcessing(event);
}

bool OmniboxViewViews::HandleAccessibleAction(
    const ui::AXActionData& action_data) {
  if (GetReadOnly()) {
    return Textfield::HandleAccessibleAction(action_data);
  }

  if (action_data.action == ax::mojom::Action::kSetValue) {
    SetUserText(base::UTF8ToUTF16(action_data.value), true);
    return true;
  } else if (action_data.action == ax::mojom::Action::kReplaceSelectedText) {
    controller()->edit_model()->SetInputInProgress(true);
    if (saved_selection_for_focus_change_.IsValid()) {
      SetSelectedRange(saved_selection_for_focus_change_);
      saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    }
    InsertOrReplaceText(base::UTF8ToUTF16(action_data.value));
    TextChanged();
    UpdateAccessibleTextSelection();
    return true;
  } else if (action_data.action == ax::mojom::Action::kSetSelection) {
    // Adjust for friendly text inserted at the start of the url.
    ui::AXActionData set_selection_action_data;
    set_selection_action_data.action = ax::mojom::Action::kSetSelection;
    set_selection_action_data.anchor_node_id = action_data.anchor_node_id;
    set_selection_action_data.focus_node_id = action_data.focus_node_id;
    set_selection_action_data.focus_offset =
        action_data.focus_offset - friendly_suggestion_text_prefix_length_;
    set_selection_action_data.anchor_offset =
        action_data.anchor_offset - friendly_suggestion_text_prefix_length_;
    return Textfield::HandleAccessibleAction(set_selection_action_data);
  }

  return Textfield::HandleAccessibleAction(action_data);
}

void OmniboxViewViews::OnFocus() {
  views::Textfield::OnFocus();

  // TODO(oshima): Get control key state.
  controller()->edit_model()->OnSetFocus(false);
  // Don't call WebLocationBar::OnSetFocus(), this view has already acquired
  // focus.

  const bool is_focus_traversal =
      GetFocusManager() &&
      GetFocusManager()->focus_change_reason() ==
          views::FocusManager::FocusChangeReason::kFocusTraversal;

  // Restore the selection we saved in OnBlur() if it's still valid. If focus
  // was acquired via tab traversal under full WebUI popup, select all instead
  // of restoring stale selection.
  if (IsFullWebUIOmnibox() && is_focus_traversal) {
    saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    SelectAll(true);
  } else if (saved_selection_for_focus_change_.IsValid()) {
    SetSelectedRange(saved_selection_for_focus_change_);
    saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
    UpdateAccessibleTextSelection();
  }

  StopEliding();

  if (location_bar_view_) {
    location_bar_view_->OnOmniboxFocused();
  }

  // The omnibox is now focused with its caret, which
  // `OmniboxEditModel::OnSetFocus()` above made visible, so it can end a
  // latency journey. In Full WebUI mode, this textfield only holds the focus
  // until the Full WebUI omnibox is ready, and the journey ends at the handoff
  // once that one shows the focus.
  if (location_bar_view_) {
    if (IsFullWebUIOmnibox()) {
      if (!IsFullWebUIOmniboxReady()) {
        // TODO(b/578627841): Rename the held-focus inputs in
        // omnibox_latency_tracker.h, such as `OnFocusHeldForFullWebUI()`
        // and `OnHeldFocusLost()`, to say "temporary focus", along with
        // their callers and tests.
        OmniboxLatencyTracker::OnFocusHeldForFullWebUI(
            location_bar_view_->GetBrowser(),
            location_bar_view_->GetWebContents());
      }
    } else if (const std::optional<OmniboxLatencyTracker::EndingJourney>
                   journey = OmniboxLatencyTracker::OnOmniboxFocused(
                       location_bar_view_->GetBrowser(),
                       OmniboxLatencyTracker::Ui::kViews,
                       location_bar_view_->GetWebContents())) {
      RecordLatencyJourneyOnNextPresentation(*journey);
    }
  }

  // When navigated to via Tab or Shift+Tab, open and focus the full WebUI
  // popup instead of retaining focus in the native view.
  if (IsFullWebUIOmniboxReady() && is_focus_traversal) {
    if (location_bar_view_) {
      location_bar_view_->OpenOmniboxPopup(/*query_zps=*/false);
    }
  }
}

void OmniboxViewViews::OnBlur() {
  // The frame that a pending latency journey ends on would no longer show the
  // omnibox focused. Deactivating, minimizing or hiding the window all blur
  // it, and its compositor may not present again until the window is shown.
  if (pending_latency_journey_) {
    TRACE_EVENT_INSTANT("omnibox", "OmniboxViewViews::LatencyJourneyDiscarded",
                        "reason", "omnibox_blurred");
    DropPendingLatencyJourney(
        OmniboxLatencyTracker::JourneyOutcome::kFocusWithdrawn);
  }
  views::Textfield::OnBlur();
  is_user_initiated_focus_ = false;

  views::FocusManager* focus_manager = GetFocusManager();
  const bool focus_moved_to_another_view =
      focus_manager && focus_manager->GetFocusedView() &&
      focus_manager->GetFocusedView() != this;

  // In Full WebUI mode, focus only moves from the native textfield to
  // `LocationBarView` when `LocationBarView::OnFullWebUiOmniboxReady()` hands
  // it off to the WebUI omnibox (e.g. the user started typing in a new window
  // before WebUI was ready). That isn't a blur, but the popup is still closed,
  // so the checks below would treat it as one.
  if (IsFullWebUIOmnibox() && focus_manager &&
      focus_manager->GetFocusedView() == location_bar_view_) {
    // The native textfield stays visible whenever the popup is closed, but it
    // can't take focus anymore, so it won't get another `OnBlur()`. Restore how
    // it displays text while unfocused now.
    ElideAndResetScrollPosition();
    ClearAccessibilityLabel();
    return;
  }

  // Any other blur before the Full WebUI omnibox is ready loses the focus that
  // this textfield held for it, which drops the latency journey waiting for the
  // handoff.
  if (location_bar_view_ && IsFullWebUIOmnibox() &&
      !IsFullWebUIOmniboxReady()) {
    OmniboxLatencyTracker::OnHeldFocusLost(location_bar_view_->GetBrowser());
  }

  const OmniboxPopupState popup_state =
      controller()->popup_state_manager()->popup_state();
  if (popup_state == OmniboxPopupState::kFull ||
      popup_state == OmniboxPopupState::kAim) {
    const bool is_full_popup =
        IsFullWebUIOmnibox() && popup_state == OmniboxPopupState::kFull;

    // Now that the native textfield has blurred after handing off focus to
    // WebUI, switch its focus behavior to `NEVER`, so future focus routes to
    // `LocationBarView`.
    if (is_full_popup && location_bar_view_) {
      location_bar_view_->UpdateFocusBehavior(
          location_bar_view_->is_toolbar_visible());
    }

    // If focus is transferring to a WebUI popup widget (e.g., Full Popup or AIM
    // Popup), treat this as a logical focus transfer rather than a true blur.
    // Keep the edit model's focus state active, and skip all
    // reversion/blurring.
    if (!focus_moved_to_another_view) {
      return;
    }

    // If the full WebUI popup was open and focus is truly leaving the Omnibox,
    // notify the popup view and dismiss the popup unless there is an active
    // draft.
    if (is_full_popup) {
      if (location_bar_view_ && location_bar_view_->GetOmniboxPopupView()) {
        location_bar_view_->GetOmniboxPopupView()->OnBlur();
      }
      const bool user_input_in_progress =
          controller()->edit_model()->user_input_in_progress();
      const std::u16string& user_text = controller()->edit_model()->user_text();
      if (!user_input_in_progress || user_text.empty()) {
        controller()->popup_state_manager()->SetPopupState(
            OmniboxPopupState::kNone);
      }
      return;
    }
  }

  HandleLogicalBlur();
}

void OmniboxViewViews::HandleLogicalBlur() {
  // Save the user's existing selection to restore it later.
  saved_selection_for_focus_change_ = GetSelectedRange();

  // If the view is showing text that's not user-text, revert the text to the
  // permanent display text. This usually occurs if Steady State Elisions is on
  // and the user has unelided, but not edited the URL.
  //
  // Because merely Alt-Tabbing to another window and back should not change the
  // Omnibox state, we only revert the text only if the Omnibox is blurred in
  // favor of some other View in the same Widget.
  //
  // Also revert if the text has been edited but currently exactly matches
  // the permanent text. An example of this scenario is someone typing on the
  // new tab page and then deleting everything using backspace/delete.
  //
  // This should never exit keyword mode.
  if (GetWidget() && GetWidget()->IsActive() &&
      !controller()->edit_model()->is_keyword_selected()) {
    if ((!controller()->edit_model()->user_input_in_progress() &&
         GetText() != controller()->edit_model()->GetPermanentDisplayText()) ||
        (controller()->edit_model()->user_input_in_progress() &&
         GetText() == controller()->edit_model()->GetPermanentDisplayText())) {
      RevertAll();
    }
  }

  controller()->edit_model()->OnWillKillFocus();

  // If `ZeroSuggest` is active, and there is evidence that there is a text
  // update to show, revert to ensure that update is shown now. Otherwise, at
  // least close the popup so that if `ZeroSuggest` is in the midst of running
  // but hasn't yet opened the popup, it will be halted. If we fully reverted in
  // this case, we'd lose the cursor/highlight information saved above.
  if (!controller()->edit_model()->user_input_in_progress() &&
      controller()->IsPopupOpen() &&
      GetText() != controller()->edit_model()->GetPermanentDisplayText()) {
    RevertAll();
  } else if (auto* popup_closer =
                 controller()->client()->GetOmniboxPopupCloser()) {
    popup_closer->CloseWithReason(omnibox::PopupCloseReason::kBlur);
  }

  // Tell the model to reset itself.
  controller()->edit_model()->OnKillFocus();

  // Deselect the text. Ensures the cursor is an I-beam.
  SetSelectedRange(gfx::Range(GetCursorPosition()));

  ElideAndResetScrollPosition();

  aim_hint_shown_ = false;

  // `location_bar_view_` can be null in tests.
  if (location_bar_view_) {
    location_bar_view_->OnOmniboxBlurred();

    // The location bar needs to repaint without a focus ring.
    location_bar_view_->SchedulePaint();
  }

  ClearAccessibilityLabel();
  InstallPlaceholderText();
}

void OmniboxViewViews::StopEliding() {
  GetRenderText()->SetElideBehavior(gfx::NO_ELIDE);

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  // The text offsets are no longer valid when the elide behavior changes, even
  // if the accessible value is technically still the same. Therefore we are
  // forcing the update.
  UpdateAccessibleTextOffsetsIfNeeded();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
}

void OmniboxViewViews::ElideAfterPress() {
  // A focused textfield stays unelided, as `OnFocus()` left it. An unfocused
  // one should show the elided URL, whether a press unelided it or `OnBlur()`
  // skipped eliding it because a WebUI popup was open.
  if (HasFocus() || GetRenderText()->elide_behavior() != gfx::NO_ELIDE) {
    return;
  }
  ElideAndResetScrollPosition();
  // `gfx::RenderText` changes don't repaint the view by themselves.
  SchedulePaint();
}

void OmniboxViewViews::ElideAndResetScrollPosition() {
  // After eliding, the old scroll offset is meaningless (since the string is
  // guaranteed to fit within the view). The scroll must be reset or the text
  // may be rendered partly or wholly off-screen.
  //
  // Important: Since the URL can contain bidirectional text, it is important to
  // set the display offset directly to 0 (not simply scroll to the start of the
  // text, since the start of the text may not be at the left edge).
  gfx::RenderText* render_text = GetRenderText();
  render_text->SetElideBehavior(gfx::ELIDE_TAIL);

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  // The text offsets are no longer valid when the elide behavior changes.
  UpdateAccessibleTextOffsetsIfNeeded();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)

  // In cases where there's a lot of whitespace in the text being shown, we want
  // the elision marker to be at the right of the text field, so don't elide
  // whitespace to the left of the elision point.
  render_text->SetWhitespaceElision(false);
  render_text->SetDisplayOffset(0);
}

void OmniboxViewViews::RecordLatencyJourneyOnNextPresentation(
    const OmniboxLatencyTracker::EndingJourney& journey) {
  views::Widget* const widget = GetWidget();
  ui::Compositor* const compositor = widget ? widget->GetCompositor() : nullptr;
  if (!compositor) {
    TRACE_EVENT_INSTANT("omnibox", "OmniboxViewViews::LatencyJourneyDiscarded",
                        "histogram", journey.histogram_name, "reason",
                        "no_compositor");
    OmniboxLatencyTracker::RecordJourneyOutcome(
        journey, OmniboxLatencyTracker::JourneyOutcome::kNoCompositor);
    return;
  }
  // A hidden compositor produces no frames until it's shown again, which can be
  // much later, as on macOS for a window on a Space that isn't visible, so the
  // sample would include that wait.
  if (!compositor->IsVisible()) {
    TRACE_EVENT_INSTANT("omnibox", "OmniboxViewViews::LatencyJourneyDiscarded",
                        "histogram", journey.histogram_name, "reason",
                        "compositor_hidden");
    OmniboxLatencyTracker::RecordJourneyOutcome(
        journey, OmniboxLatencyTracker::JourneyOutcome::kCompositorHidden);
    return;
  }
  pending_latency_journey_ = journey;
  // Make sure that a frame is produced even if nothing visibly changed.
  SchedulePaint();
  compositor->RequestSuccessfulPresentationTimeForNextFrame(
      base::BindOnce(&OmniboxViewViews::OnLatencyJourneyFramePresented,
                     latency_journey_weak_factory_.GetWeakPtr(), journey));
}

void OmniboxViewViews::OnLatencyJourneyFramePresented(
    const OmniboxLatencyTracker::EndingJourney& journey,
    const viz::FrameTimingDetails& frame_timing_details) {
  pending_latency_journey_.reset();
  // The window can stop being shown without blurring the omnibox first, e.g.
  // when it's closed.
  const views::Widget* const widget = GetWidget();
  if (!widget || widget->IsClosed() || !widget->IsVisible() ||
      widget->IsMinimized()) {
    TRACE_EVENT_INSTANT("omnibox", "OmniboxViewViews::LatencyJourneyDiscarded",
                        "histogram", journey.histogram_name, "reason",
                        "window_not_shown");
    OmniboxLatencyTracker::RecordJourneyOutcome(
        journey, OmniboxLatencyTracker::JourneyOutcome::kWindowNotShown);
    return;
  }
  OmniboxLatencyTracker::RecordJourney(
      journey, frame_timing_details.presentation_feedback.timestamp);
}

void OmniboxViewViews::DropPendingLatencyJourney(
    OmniboxLatencyTracker::JourneyOutcome outcome) {
  OmniboxLatencyTracker::RecordJourneyOutcome(*pending_latency_journey_,
                                              outcome);
  pending_latency_journey_.reset();
  latency_journey_weak_factory_.InvalidateWeakPtrs();
}

bool OmniboxViewViews::SupportsEmoji() const {
  return !features::IsMenuSimplificationEnabled();
}

#if BUILDFLAG(IS_MAC)
bool OmniboxViewViews::SupportsEditableContextMenuItems() const {
  return !features::IsMenuSimplificationEnabled();
}

bool OmniboxViewViews::SupportsLookUp() const {
  return !features::IsMenuSimplificationEnabled();
}

bool OmniboxViewViews::SupportsAutoFill() const {
  return !features::IsMenuSimplificationEnabled();
}
#endif  // BUILDFLAG(IS_MAC)

void OmniboxViewViews::PasteSelectionClipboard(
    base::OnceCallback<void(bool)> callback) {
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kSelection, /* data_dst = */ std::nullopt,
      base::BindOnce(&OmniboxViewViews::OnTextReadForPasteSelectionClipboard,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void OmniboxViewViews::OnTextReadForPasteSelectionClipboard(
    base::OnceCallback<void(bool)> callback,
    std::u16string text) {
  text = omnibox::SanitizeTextForPaste(text);
  Textfield::OnTextReadForPasteSelectionClipboard(std::move(callback), text);
}

void OmniboxViewViews::DoInsertChar(char16_t ch) {
  // `insert_char_time_` is part of a critical user journey, to avoid impact we
  // exclude free-d memory from additional safety checks.
  // TODO(crbug.com/478634529): Optimize and remove if possible.
  base::ScopedSafetyChecksExclusion excluded;
  // When the fakebox is focused, ignore whitespace input because if the
  // fakebox is hidden and there's only whitespace in the omnibox, it's
  // difficult for the user to see that the focus moved to the omnibox.
  if ((controller()->edit_model()->focus_state() == OMNIBOX_FOCUS_INVISIBLE) &&
      base::IsUnicodeWhitespace(ch)) {
    return;
  }

  // If |insert_char_time_| is not null, there's a pending insert char operation
  // that hasn't been painted yet. Keep the earlier time.
  if (insert_char_time_.is_null()) {
    CHECK_EQ(latency_histogram_state_, LatencyHistogramState::kNotActive,
             base::NotFatalUntil::M162);
    latency_histogram_state_ = LatencyHistogramState::kCharTyped;
    insert_char_time_ = base::TimeTicks::Now();
    controller()->edit_model()->NotifyObserversCharTyped(insert_char_time_);
  }
  Textfield::DoInsertChar(ch);
}

bool OmniboxViewViews::IsTextEditCommandEnabled(
    ui::TextEditCommand command) const {
  switch (command) {
    case ui::TextEditCommand::MOVE_UP:
    case ui::TextEditCommand::MOVE_DOWN:
    // Assume the clipboard contains text like the Textfield parent class.
    case ui::TextEditCommand::PASTE:
      return !GetReadOnly();
    default:
      return Textfield::IsTextEditCommandEnabled(command);
  }
}

void OmniboxViewViews::ExecuteTextEditCommand(ui::TextEditCommand command) {
  // In the base class, touch text selection is deactivated when a command is
  // executed. Since we are not always calling the base class implementation
  // here, we need to deactivate touch text selection here, too.
  DestroyTouchSelection();

  base::AutoReset<bool> show_rejection_ui(&show_rejection_ui_if_any_, true);

  if (!IsTextEditCommandEnabled(command)) {
    return;
  }

  switch (command) {
    case ui::TextEditCommand::MOVE_UP:
      controller()->edit_model()->OnUpOrDownPressed(false, false);
      break;
    case ui::TextEditCommand::MOVE_DOWN:
      controller()->edit_model()->OnUpOrDownPressed(true, false);
      break;
    case ui::TextEditCommand::PASTE:
      OnOmniboxPaste();
      break;
    default:
      Textfield::ExecuteTextEditCommand(command);
      break;
  }
}

bool OmniboxViewViews::ShouldShowPlaceholderText() const {
  // Don't display placeholder text if there is text present or if there is no
  // placeholder text to show.
  if (!Textfield::ShouldShowPlaceholderText()) {
    return false;
  }

  return omnibox::ShouldShowPlaceholderText(
      *controller(),
      /*in_popup_state_transition=*/location_bar_view_ &&
          location_bar_view_->in_popup_state_transition(),
      /*aim_button_visible=*/AimButtonVisible(),
      /*aim_hint_currently_shown=*/aim_hint_shown_);
}

void OmniboxViewViews::UpdateAccessibleValue() {
  if (friendly_suggestion_text_.empty()) {
    // While user edits text, use the exact text displayed in the omnibox.
    GetViewAccessibility().SetValue(GetText());
  } else {
    // While user navigates omnibox suggestions, use the current editable
    // text decorated with additional friendly labelling text, such as the
    // title of the page and the type of autocomplete, for example:
    // "Google https://google.com location from history".
    // The edited text is always a substring of the friendly label, so that
    // users can navigate to specific characters in the friendly version using
    // Braille display routing keys or other assistive technologies.
    GetViewAccessibility().SetValue(friendly_suggestion_text_);
  }

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
  UpdateAccessibleTextOffsetsIfNeeded();
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
}

#if BUILDFLAG(IS_CHROMEOS)
void OmniboxViewViews::CandidateWindowOpened(
    ash::input_method::InputMethodManager* manager) {
  ime_candidate_window_open_ = true;
}

void OmniboxViewViews::CandidateWindowClosed(
    ash::input_method::InputMethodManager* manager) {
  ime_candidate_window_open_ = false;
}
#endif

void OmniboxViewViews::ContentsChanged(views::Textfield* sender,
                                       const std::u16string& new_contents) {
  saved_selection_for_focus_change_ = gfx::Range::InvalidRange();
}

bool OmniboxViewViews::HandleKeyEvent(views::Textfield* textfield,
                                      const ui::KeyEvent& event) {
  // Typing in the Omnibox is a critical user journey to avoid impact on this we
  // exclude free-d memory from additional safety checks.
  // TODO(crbug.com/478634529): Optimize and remove if possible.
  base::ScopedSafetyChecksExclusion excluded;
  PermitExternalProtocolHandler();

  if (event.type() == ui::EventType::kKeyReleased) {
    // The omnibox contents may change while the control key is pressed.
    if (event.key_code() == ui::VKEY_CONTROL) {
      controller()->edit_model()->OnControlKeyChanged(false);
    }

    return false;
  }

  // Skip processing of [Alt]+<num-pad digit> Unicode alt key codes.
  // Otherwise, if num-lock is off, the events are handled as [Up], [Down], etc.
  if (event.IsUnicodeKeyCode()) {
    return false;
  }

  // Show a notification if the clipboard is restricted by the rules of the
  // data leak prevention policy. This state is used by the
  // IsTextEditCommandEnabled(ui::TextEditCommand::PASTE) cases below.
  base::AutoReset<bool> show_rejection_ui(&show_rejection_ui_if_any_, true);

  const bool shift = event.IsShiftDown();
  const bool control = event.IsControlDown();
  const bool alt = event.IsAltDown() || event.IsAltGrDown();
  const bool command = event.IsCommandDown();
  switch (event.key_code()) {
    case ui::VKEY_RETURN: {
      if (omnibox::kShowRhsAimHint.Get()) {
#if BUILDFLAG(IS_MAC)
        const bool ai_mode_modifier = command;
#else
        const bool ai_mode_modifier = control;
#endif
        if (ai_mode_modifier && !shift) {
          controller()->edit_model()->OpenAiMode(
              OmniboxEditModel::AimActivation::kKeyboard);
          return true;
        }
      }

      ui::mojom::WindowOpenDisposition disposition =
          searchbox::ComputeOpenDispositionFromModifiersAndLogToUma(
              shift, control, alt, command);
      // Expose the real key timestamp to `CreateNormalBrowserForNavigation()`
      // for synchronous new-window navigations (e.g. Shift+Enter). Async paths
      // such as extension search dialogs unwind before navigating.
      ui::ScopedTime scoped_event_time(ui::kInputEventTime, event.time_stamp());
      if (controller()->IsPopupOpen() && !control) {
        // Normal case of pressing <return> when the popup is open.
        controller()->edit_model()->OpenCurrentSelection(event.time_stamp(),
                                                         disposition,
                                                         /*via_keyboard=*/true);
      } else {
        // There are two cases handled here.
        // 1. The popup is closed and the AIM page action icon has "fake" focus
        //    (see comments in `HandleEarlyTabActions`). In this case, have
        //    `OmniboxEditModel` open a `kNoMatch`/`FOCUSED_BUTTON_AIM`
        //    selection.
        // 2. The popup is open but <control> is down. This produces a special
        //    behavior handled by `AcceptInput`. Instead of opening the selected
        //    suggestion in the popup, the user is accepting their current
        //    verbatim input, but with "www." prepended and ".com" appended (if
        //    not already present in the input). This is triggered by having
        //    `OmniboxEditModel` open a `kNoMatch`/`NORMAL` selection.
        OmniboxPopupSelection::LineState line_state =
            aim_page_action_icon_has_fake_focus_
                ? OmniboxPopupSelection::LineState::kFocusedButtonAim
                : OmniboxPopupSelection::LineState::kNormal;
        controller()->edit_model()->OpenSelection(
            OmniboxPopupSelection(OmniboxPopupSelection::kNoMatch, line_state),
            event.time_stamp(), disposition, /*via_keyboard=*/true);
      }
      return true;
    }
    case ui::VKEY_ESCAPE:
      return controller()->edit_model()->OnEscapeKeyPressed();

    case ui::VKEY_CONTROL:
      controller()->edit_model()->OnControlKeyChanged(true);
      break;

    case ui::VKEY_DELETE:
      if (shift && controller()->IsPopupOpen()) {
        controller()->edit_model()->TryDeletingPopupLine(
            controller()->edit_model()->GetPopupSelection().line);
      }
      break;

    case ui::VKEY_UP:
      // Shift-up is handled by the text field class to enable text selection.
      if (shift) {
        return false;
      }

      if (IsTextEditCommandEnabled(ui::TextEditCommand::MOVE_UP)) {
        ExecuteTextEditCommand(ui::TextEditCommand::MOVE_UP);
        return true;
      }
      break;

    case ui::VKEY_DOWN:
      // Shift-down is handled by the text field class to enable text selection.
      if (shift) {
        return false;
      }

      if (IsTextEditCommandEnabled(ui::TextEditCommand::MOVE_DOWN)) {
        ExecuteTextEditCommand(ui::TextEditCommand::MOVE_DOWN);
        return true;
      }
      break;

    case ui::VKEY_PRIOR:
      if (control || alt || shift || GetReadOnly()) {
        return false;
      }
      controller()->edit_model()->OnUpOrDownPressed(false, true);
      return true;

    case ui::VKEY_NEXT:
      if (control || alt || shift || GetReadOnly()) {
        return false;
      }
      controller()->edit_model()->OnUpOrDownPressed(true, true);
      return true;

    case ui::VKEY_V:
      if (control && !alt &&
          IsTextEditCommandEnabled(ui::TextEditCommand::PASTE)) {
        ExecuteTextEditCommand(ui::TextEditCommand::PASTE);
        return true;
      }
      break;

    case ui::VKEY_INSERT:
      if (shift && !control &&
          IsTextEditCommandEnabled(ui::TextEditCommand::PASTE)) {
        ExecuteTextEditCommand(ui::TextEditCommand::PASTE);
        return true;
      }
      break;

    case ui::VKEY_BACK:
      // No extra handling is needed in keyword search mode, if there is a
      // non-empty selection, or if the cursor is not leading the text.
      if (controller()->edit_model()->is_keyword_hint() ||
          controller()->edit_model()->keyword().empty() || HasSelection() ||
          GetCursorPosition() != 0) {
        return false;
      }
      controller()->edit_model()->ClearKeyword();
      return true;

    case ui::VKEY_LEFT:
    case ui::VKEY_RIGHT:
    case ui::VKEY_END: {
      // With the caret at the end, End and the arrow toward the end (Right in
      // LTR text, Left in RTL text) should accept the additional text.
      const bool is_rtl = GetTextDirection() == base::i18n::RIGHT_TO_LEFT;
      const ui::KeyboardCode key_code = event.key_code();
      const bool moves_to_end =
          key_code == ui::VKEY_END ||
          key_code == (is_rtl ? ui::VKEY_LEFT : ui::VKEY_RIGHT);
      if (moves_to_end && !shift && !control && !alt && !command &&
          controller()->edit_model()->AcceptAdditionalText()) {
        return true;
      }
      break;
    }

    case ui::VKEY_HOME:
      // The Home key indicates that the user wants to move the cursor to the
      // beginning of the full URL, so it should always trigger an unelide.
      if (UnapplySteadyStateElisions(UnelisionGesture::kHomeKeyPressed)) {
        if (shift) {
          // After uneliding, we need to move the end of the selection range
          // to the beginning of the full unelided URL.
          SetSelectedRange(gfx::Range(GetSelectionBounds().start(), 0));
        } else {
          // After uneliding, move the caret to the beginning of the full
          // unelided URL.
          SetCaretPos(0);
        }

        TextChanged();
        return true;
      }
      break;

    case ui::VKEY_SPACE: {
      if (aim_page_action_icon_has_fake_focus_) {
        // Pressing space should add a space to user input, cause AIM button
        // to lose focus, and move focus back to first suggestion.
        ApplyFocusRingToAimButton(false);
        controller()->edit_model()->SetCaretVisibility(true);
        return false;  // Fallthrough to insert space
      }

      if (controller()->IsPopupOpen() && !control && !alt && !shift) {
        if (controller()->edit_model()->OnSpacePressed()) {
          return true;
        }
        OmniboxPopupSelection selection =
            controller()->edit_model()->GetPopupSelection();
        if (selection.IsButtonFocused()) {
          controller()->edit_model()->OpenSelection(
              selection, event.time_stamp(),
              ui::mojom::WindowOpenDisposition::kCurrentTab,
              /*via_keyboard=*/true);
          return true;
        }
      }
      break;
    }
    default:
      break;
  }

  if (is_mouse_pressed_ && select_all_on_mouse_release_) {
    // https://crbug.com/40123188 If the user presses the mouse button down and
    // begins to type without releasing the mouse button, the subsequent release
    // will delete any newly typed characters due to the SelectAll happening on
    // mouse-up. If we detect this state, do the select-all immediately.
    SelectAll(true);
    select_all_on_mouse_release_ = false;
  }

  return HandleEarlyTabActions(event);
}

void OmniboxViewViews::OnBeforeUserAction(views::Textfield* sender) {
  OnBeforePossibleChange();
}

void OmniboxViewViews::OnAfterUserAction(views::Textfield* sender) {
  OnAfterPossibleChange(true);
}

bool OmniboxViewViews::OnBeforeCutOrCopy(views::Textfield* sender,
                                         std::u16string* copy_contents) {
  *copy_contents = std::u16string(GetSelectedText());
  HandleCutOrCopyAdjustments(ui::ClipboardBuffer::kCopyPaste, copy_contents);
  return true;
}

void OmniboxViewViews::OnAfterCutOrCopy(ui::ClipboardBuffer clipboard_buffer) {}

void OmniboxViewViews::HandleCutOrCopyAdjustments(
    ui::ClipboardBuffer clipboard_buffer,
    std::u16string* text) {
  const base::TimeTicks now(base::TimeTicks::Now());
  GURL url;
  bool write_url = false;
  controller()->edit_model()->AdjustTextForCopy(GetSelectedRange().GetMin(),
                                                text, &url, &write_url);
  if (IsSelectAll()) {
    UMA_HISTOGRAM_COUNTS_1M(OmniboxEditModel::kCutOrCopyAllTextHistogram, 1);

    const auto last_omnibox_focus =
        controller()->edit_model()->last_omnibox_focus();
    if (!last_omnibox_focus.is_null()) {
      omnibox::LogFocusToCutOrCopyAllTextTime(
          now - last_omnibox_focus,
          controller()->autocomplete_controller()->input().IsZeroSuggest(),
          controller()->edit_model()->GetPageClassification());
    }

    if (clipboard_buffer != ui::ClipboardBuffer::kSelection) {
      if (write_url && url.is_valid()) {
        views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
            kOmniboxUrlCopiedEventId, this);
      }

      if (location_bar_view_) {
        auto* web_contents = location_bar_view_->GetWebContents();
        if (web_contents) {
          if (auto* clusters_helper =
                  HistoryClustersTabHelper::FromWebContents(web_contents)) {
            clusters_helper->OnOmniboxUrlCopied();
          }
        }
      }
    }
  }
}

void OmniboxViewViews::OnWriteDragData(ui::OSExchangeData* data) {
  GURL url;
  bool write_url;
  std::u16string selected_text(GetSelectedText());
  controller()->edit_model()->AdjustTextForCopy(
      GetSelectedRange().GetMin(), &selected_text, &url, &write_url);
  data->SetString(selected_text);
  if (write_url && url.is_valid()) {
    gfx::Image favicon;
    std::u16string title = selected_text;
    if (IsSelectAll()) {
      controller()->edit_model()->GetDataForURLExport(&url, &title, &favicon);
    }
    button_drag_utils::SetURLAndDragImage(url, title, favicon.AsImageSkia(),
                                          nullptr, data);
    data->SetURL(url, title);
  }
}

void OmniboxViewViews::OnGetDragOperationsForTextfield(int* drag_operations) {
  std::u16string selected_text(GetSelectedText());
  GURL url;
  bool write_url;
  controller()->edit_model()->AdjustTextForCopy(
      GetSelectedRange().GetMin(), &selected_text, &url, &write_url);
  if (write_url) {
    *drag_operations |= ui::DragDropTypes::DRAG_LINK;
  }
}

void OmniboxViewViews::AppendDropFormats(
    int* formats,
    std::set<ui::ClipboardFormatType>* format_types) {
  *formats = *formats | ui::OSExchangeData::URL;
}

views::View::DropCallback OmniboxViewViews::CreateDropCallback(
    const ui::DropTargetEvent& event) {
  // Drags initiated within the omnibox should fallback to the default textfield
  // drop handling: `Textfield::DropDraggedText()`.
  if (HasTextBeingDragged()) {
    return base::NullCallback();
  }
  return base::BindOnce(&OmniboxViewViews::PerformDrop,
                        weak_factory_.GetWeakPtr());
}

void OmniboxViewViews::UpdateContextMenu(ui::SimpleMenuModel* menu_contents) {
  AddOmniboxSpecificItems(menu_contents);
}

std::unique_ptr<ui::ScopedClipboardWriter>
OmniboxViewViews::CreateClipboardWriter() {
  auto writer = std::make_unique<ui::ScopedClipboardWriter>(
      ui::ClipboardBuffer::kCopyPaste);
  if (!ShouldDoLearning()) {
    writer->MarkAsOffTheRecord();
  }
  return writer;
}

void OmniboxViewViews::UpdateSelectionClipboard() {
  if (ui::Clipboard::IsSupportedClipboardBuffer(
          ui::ClipboardBuffer::kSelection)) {
    if (GetTextInputType() != ui::TEXT_INPUT_TYPE_PASSWORD) {
      std::u16string text(GetSelectedText());
      HandleCutOrCopyAdjustments(ui::ClipboardBuffer::kSelection, &text);
      ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kSelection);
      writer.WriteText(text);
      if (!ShouldDoLearning()) {
        writer.MarkAsOffTheRecord();
      }
    }
  }
}

void OmniboxViewViews::OnCompositingDidCommit(ui::Compositor* compositor) {
  if (latency_histogram_state_ == LatencyHistogramState::kOnPaintCalled) {
    // Advance the state machine.
    latency_histogram_state_ = LatencyHistogramState::kCompositingCommit;
  } else if (latency_histogram_state_ ==
             LatencyHistogramState::kCompositingCommit) {
    // If we get two commits in a row (without compositing end in-between), it
    // means compositing wasn't done for the previous commit, which can happen
    // due to occlusion. In such a case, reset the state to inactive and don't
    // log the metric.
    insert_char_time_ = base::TimeTicks();
    latency_histogram_state_ = LatencyHistogramState::kNotActive;
  }
}

void OmniboxViewViews::OnCompositingStarted(ui::Compositor* compositor,
                                            base::TimeTicks start_time) {
  // Track the commit to completion. This state is necessary to ensure the ended
  // event we get is the one we're waiting for (and not for a previous paint).
  if (latency_histogram_state_ == LatencyHistogramState::kCompositingCommit) {
    latency_histogram_state_ = LatencyHistogramState::kCompositingStarted;
  }
}

void OmniboxViewViews::OnDidPresentCompositorFrame(
    ui::Compositor* compositor,
    uint32_t frame_token,
    const gfx::PresentationFeedback& feedback) {
  if (latency_histogram_state_ == LatencyHistogramState::kCompositingStarted) {
    CHECK(!insert_char_time_.is_null(), base::NotFatalUntil::M162);

    uint64_t event_id = base::trace_event::GetNextGlobalTraceId();
    base::trace_event::HistogramScope scoped_event(event_id);

    const base::TimeTicks now = base::TimeTicks::Now();
    UMA_HISTOGRAM_TIMES("Omnibox.CharTypedToRepaintLatency",
                        now - insert_char_time_);

    auto track = perfetto::NamedTrack("Omnibox.Latency");
    TRACE_EVENT_BEGIN("omnibox", "CharTypedToRepaint", track, insert_char_time_,
                      perfetto::Flow::ProcessScoped(event_id));
    TRACE_EVENT_END("omnibox", track, now);

    latency_histogram_state_ = LatencyHistogramState::kNotActive;
    insert_char_time_ = base::TimeTicks();
  }
}

void OmniboxViewViews::OnCompositingShuttingDown(ui::Compositor* compositor) {
  scoped_compositor_observation_.Reset();
}

void OmniboxViewViews::OnCompositorVisibilityChanged(ui::Compositor* compositor,
                                                     bool visible) {
  // Hiding the compositor stops its frames without blurring the omnibox, as on
  // macOS when the window's Space stops being visible. The frame that a pending
  // latency journey waits for would only come once the compositor is shown
  // again.
  if (!visible && pending_latency_journey_) {
    TRACE_EVENT_INSTANT("omnibox", "OmniboxViewViews::LatencyJourneyDiscarded",
                        "reason", "compositor_hidden");
    DropPendingLatencyJourney(
        OmniboxLatencyTracker::JourneyOutcome::kCompositorHidden);
  }
}

void OmniboxViewViews::OnTemplateURLServiceChanged() {
  InstallPlaceholderText();
}

void OmniboxViewViews::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  // Update the placeholder text after primary main frame navigation of the
  // currently displayed WebContents to ensure it reflects the current page,
  // including cases like back/forward navigation between the New Tab Page and
  // Contextual Tasks page.
  if (!location_bar_view_ ||
      location_bar_view_->GetWebContents() != web_contents()) {
    return;
  }

  if (navigation_handle->IsInPrimaryMainFrame() &&
      navigation_handle->HasCommitted()) {
    InstallPlaceholderText();
  }
}

void OmniboxViewViews::TitleWasSet(content::NavigationEntry* entry) {
  // Update the placeholder text after title changes in the primary main frame
  // of the currently displayed WebContents.
  // For Contextual Tasks page, updates the placeholder text to the page title.
  if (!location_bar_view_ ||
      location_bar_view_->GetWebContents() != web_contents()) {
    return;
  }

  if (entry &&
      entry == web_contents()->GetController().GetLastCommittedEntry()) {
    InstallPlaceholderText();
  }
}

void OmniboxViewViews::PermitExternalProtocolHandler() {
  ExternalProtocolHandler::PermitLaunchUrl();
}

void OmniboxViewViews::OpenFullWebUIOmniboxPopup(bool query_zps,
                                                 bool preserve_matches) {
  if (!location_bar_view_) {
    return;
  }
  location_bar_view_->OpenOmniboxPopup(query_zps);

  // Transfer selection to the full webui popup (necessary when the popup is
  // already open and double-click events are forwarded).
  if (auto* popup_view = location_bar_view_->GetOmniboxPopupView();
      popup_view && base::FeatureList::IsEnabled(
                        omnibox::kWebUIOmniboxFullPopupDoubleClick)) {
    if (preserve_matches) {
      popup_view->SyncNativeStateToWebUIPreservingMatches();
    } else {
      popup_view->SyncNativeStateToWebUI(/*query_zps=*/false,
                                         /*show_full_url=*/false);
    }
  }
}

void OmniboxViewViews::PerformDrop(
    const ui::DropTargetEvent& event,
    ui::mojom::DragOperation& output_drag_op,
    std::unique_ptr<ui::LayerTreeOwner> drag_image_layer_owner) {
  // Drags initiated within the omnibox should be handled by the default
  // textfield implementation. `CreateDropCallback()` should not create a
  // `PerformDrop()` callback.
  CHECK(!HasTextBeingDragged());

  const ui::OSExchangeData& data = event.data();
  std::u16string text;
  const std::vector<ui::ClipboardUrlInfo> url_infos =
      data.GetURLs(ui::FilenameToURLPolicy::CONVERT_FILENAMES);
  if (!url_infos.empty()) {
    text = omnibox::StripJavascriptSchemas(
        base::UTF8ToUTF16(url_infos.front().url.spec()));
  } else if (const std::optional<std::u16string> text_result = data.GetString();
             text_result.has_value()) {
    text = omnibox::StripJavascriptSchemas(
        base::CollapseWhitespace(*text_result, true));
  } else {
    output_drag_op = DragOperation::kNone;
    return;
  }

  SetUserText(text);
  if (IsFullWebUIOmniboxReady()) {
    // Once the Full WebUI omnibox is ready, the native textfield can't take
    // focus (see `LocationBarView::UpdateFocusBehavior()`), so
    // `RequestFocus()` would do nothing and leave the dropped text unfocused
    // in the native view, with the popup closed. Focus the location bar like a
    // non-user-initiated `FocusLocation()` instead, which opens and focuses the
    // WebUI popup without querying zero-prefix suggestions. Opening the popup
    // hands off the dropped text with the native selection, so select it
    // first.
    SelectAll(false);
    location_bar_view_->FocusLocation(/*is_user_initiated=*/false,
                                      /*clear_focus_if_failed=*/false);
  } else {
    if (!HasFocus()) {
      RequestFocus();
    }
    SelectAll(false);
  }
  output_drag_op = DragOperation::kCopy;
}

void OmniboxViewViews::UpdatePlaceholderTextColor() {
  SetPlaceholderTextColorId(omnibox::ShouldUseDimPlaceholderColor(*controller())
                                ? kColorOmniboxForegroundDisabled
                                : kColorOmniboxText);
}

BEGIN_METADATA(OmniboxViewViews)
ADD_READONLY_PROPERTY_METADATA(bool, SelectionAtEnd)
ADD_READONLY_PROPERTY_METADATA(int, TextWidth)
ADD_READONLY_PROPERTY_METADATA(int, UnelidedTextWidth)
ADD_READONLY_PROPERTY_METADATA(int, Width)
ADD_READONLY_PROPERTY_METADATA(std::u16string, SelectedText)
END_METADATA
