// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_selection_observer.h"

#include <functional>
#include <optional>
#include <string_view>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/glic/browser_ui/glic_selection_widget_controller.h"
#include "chrome/browser/glic/common/glic_locked_fullscreen.h"
#include "chrome/browser/glic/host/context/glic_sharing_utils.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/selection/quick_answers_tool.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/glic/selection/selection_context_sender.h"
#include "chrome/browser/glic/selection/shake_trigger.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/events/keycodes/keyboard_codes.h"

namespace glic {

namespace {

// The maximum length of the selection text sent as a suggested prompt.
// Longer selections are not shown in Inline Cue or Text Selection in Glic.
constexpr size_t kMaxSelectionLength = 1000;

// The minimum length of the selection text sent as a suggested prompt.
// Shorter selections are not shown in Inline Cue or Text Selection in Glic.
constexpr size_t kMinSelectionLength = 3;

// Returns true if `text` has at least `kMinSelectionLength` non-whitespace
// characters.
bool HasMinSelectionLength(std::u16string_view text) {
  size_t non_whitespace_count = 0;
  for (char16_t c : text) {
    if (!base::IsUnicodeWhitespace(c) &&
        ++non_whitespace_count == kMinSelectionLength) {
      return true;
    }
  }
  return false;
}

bool DismissesSelectionAffordance(blink::WebInputEvent::Type type) {
  switch (type) {
    case blink::WebInputEvent::Type::kMouseDown:
    case blink::WebInputEvent::Type::kPointerDown:
    case blink::WebInputEvent::Type::kGestureTapDown:
    case blink::WebInputEvent::Type::kTouchStart:
    case blink::WebInputEvent::Type::kRawKeyDown:
    case blink::WebInputEvent::Type::kKeyDown:
    case blink::WebInputEvent::Type::kGestureScrollBegin:
    case blink::WebInputEvent::Type::kMouseWheel:
      return true;
    default:
      return false;
  }
}

bool IsListenedToInputEvent(blink::WebInputEvent::Type type) {
  if (DismissesSelectionAffordance(type)) {
    return true;
  }
  switch (type) {
    case blink::WebInputEvent::Type::kMouseUp:
    case blink::WebInputEvent::Type::kPointerUp:
    case blink::WebInputEvent::Type::kPointerCancel:
    case blink::WebInputEvent::Type::kTouchEnd:
    case blink::WebInputEvent::Type::kTouchCancel:
    case blink::WebInputEvent::Type::kGestureTapCancel:
    case blink::WebInputEvent::Type::kKeyUp:
    case blink::WebInputEvent::Type::kMouseMove:
      return true;
    default:
      return false;
  }
}

}  // namespace

DEFINE_USER_DATA(GlicSelectionObserver);

// static
GlicSelectionObserver* GlicSelectionObserver::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

GlicSelectionObserver::GlicSelectionObserver(tabs::TabInterface& tab)
    : tab_(tab),
      selection_context_sender_(
          SelectionContextSender::From(base::PassKey<GlicSelectionObserver>(),
                                       &tab)),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  content::WebContents* contents = tab_->GetContents();
  CHECK(contents);
  EnsureSidePanelStateSubscription();

  if (auto* service = GlicKeyedService::Get(
          Profile::FromBrowserContext(contents->GetBrowserContext()))) {
    // Safe because `panel_state_subscription_` unsubscribes on destruction.
    panel_state_subscription_ =
        service->instance_coordinator().AddGlobalShowHideCallback(
            base::BindRepeating(&GlicSelectionObserver::OnGlobalPanelShowHide,
                                base::Unretained(this)));
  }

  // Safe because `discard_contents_subscription_` unsubscribes on destruction.
  discard_contents_subscription_ =
      tab_->RegisterWillDiscardContents(base::BindRepeating(
          &GlicSelectionObserver::WillDiscardContents, base::Unretained(this)));

  BindToWebContents(contents);
}

GlicSelectionObserver::~GlicSelectionObserver() {
  widget_controller_.reset();
  DetachInputEventObservers();
}

void GlicSelectionObserver::BindToWebContents(
    content::WebContents* web_contents) {
  CHECK(web_contents);
  Observe(web_contents);
  last_web_contents_size_ = web_contents->GetSize();
  shake_trigger_ = std::make_unique<ShakeTrigger>(web_contents, *this);
  widget_controller_ =
      std::make_unique<GlicSelectionWidgetController>(web_contents, *this);

  web_contents->ForEachRenderFrameHost(
      [this](content::RenderFrameHost* render_frame_host) {
        RenderFrameCreated(render_frame_host);
      });
}

void GlicSelectionObserver::DetachInputEventObservers() {
  base::flat_set<content::RenderWidgetHost*> unique_rwhs;
  for (const auto& frame_token : observed_frames_) {
    content::RenderFrameHost* rfh =
        content::RenderFrameHost::FromFrameToken(frame_token);
    if (rfh && rfh->GetRenderWidgetHost()) {
      unique_rwhs.insert(rfh->GetRenderWidgetHost());
    }
  }
  for (auto* rwh : unique_rwhs) {
    rwh->RemoveInputEventObserver(this);
  }
  observed_frames_.clear();
}

void GlicSelectionObserver::WillDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  weak_ptr_factory_.InvalidateWeakPtrs();
  entity_classification_subscription_ = {};
  widget_controller_.reset();
  shake_trigger_.reset();
  DetachInputEventObservers();
  last_selection_ = {};
  ResetPendingSelection();
  is_key_selection_ = false;
  bounds_retry_count_ = 0;
  is_selecting_ = false;
  ResetFollowUpSelection();
  BindToWebContents(new_contents);
}

void GlicSelectionObserver::OnTextSelectionChanged(
    content::RenderFrameHost* render_frame_host,
    std::u16string_view selected_text) {
  if (!IsTextSelectionSharingEnabled() && !has_sent_selection_context()) {
    return;
  }

  // On unshareable pages (such as chrome:// URLs), automatic selection sharing
  // is disabled. However, if context was explicitly sent (e.g. via the context
  // menu), any deselection must clear that context from the panel.
  if (!IsTabValidForSharing(web_contents())) {
    if (has_sent_selection_context()) {
      UpdateSelectionState(std::u16string(), /*is_pending_selection=*/false,
                           SelectionSource::kAutomatic);
    }
    return;
  }

  // Any selection counts as a wiggle follow-up, including the editable and
  // long ones the inline cue ignores. Hashed, as these can be large.
  if (shake_trigger_->IsCounting()) {
    std::u16string_view follow_up_text =
        base::TrimWhitespace(selected_text, base::TRIM_ALL);
    follow_up_selection_hash_ =
        HasMinSelectionLength(follow_up_text)
            ? std::make_optional(
                  std::hash<std::u16string_view>{}(follow_up_text))
            : std::nullopt;
  }

  bounds_retry_count_ = 0;

  std::u16string_view trimmed_text =
      base::TrimWhitespace(selected_text, base::TRIM_ALL);
  const bool eligible_for_display =
      !trimmed_text.empty() && !web_contents()->IsFocusedElementEditable() &&
      trimmed_text.length() <= kMaxSelectionLength &&
      HasMinSelectionLength(trimmed_text);

  std::u16string stored_text;
  if (eligible_for_display) {
    stored_text = std::u16string(trimmed_text);
  } else if (!trimmed_text.empty()) {
    stored_text = ElideSelectedText(trimmed_text);
  }
  std::optional<content::GlobalRenderFrameHostToken> frame_token;
  if (render_frame_host && !trimmed_text.empty()) {
    frame_token = render_frame_host->GetGlobalFrameToken();
  }
  // If //content already recognizes the field as password-like,
  // it passes an empty string to OnTextSelectionChanged().
  pending_selection_ =
      SelectionState{.text = std::move(stored_text),
                     .frame_token = frame_token,
                     .eligible_for_display = eligible_for_display};

  // If not in the process of selecting, process the selection immediately.
  if (!is_selecting_) {
    ProcessPendingSelection();
  }
}

content::RenderFrameHost* GlicSelectionObserver::GetSelectedFrame() const {
  if (!web_contents() || !last_selection_.frame_token.has_value()) {
    return nullptr;
  }
  return content::RenderFrameHost::FromFrameToken(*last_selection_.frame_token);
}

std::optional<gfx::Rect> GlicSelectionObserver::GetCurrentSelectionBounds()
    const {
  if (auto* selected_frame = GetSelectedFrame()) {
    std::optional<gfx::Rect> bounds =
        web_contents()->GetTextSelectionBounds(selected_frame);
    if (bounds.has_value() && !bounds->IsEmpty()) {
      return bounds;
    }
  }
  return std::nullopt;
}

const std::u16string& GlicSelectionObserver::GetSelectedText() const {
  return last_selection_.text;
}

bool GlicSelectionObserver::IsSelectionEligibleForDisplay() const {
  return last_selection_.eligible_for_display;
}

base::ScopedClosureRunner GlicSelectionObserver::GetScopedSelectionContext() {
  if (last_selection_.eligible_for_display || last_selection_.text.empty()) {
    return base::ScopedClosureRunner();
  }
  auto* sender = GetSelectionContextSender();
  if (!sender) {
    return base::ScopedClosureRunner();
  }
  const std::u16string text = last_selection_.text;
  sender->SetText(text);
  return base::ScopedClosureRunner(
      base::BindOnce(&GlicSelectionObserver::ClearScopedSelectionContext,
                     weak_ptr_factory_.GetWeakPtr(), text));
}

void GlicSelectionObserver::ClearScopedSelectionContext(
    const std::u16string& text) {
  if (auto* sender = GetSelectionContextSender();
      !last_selection_.eligible_for_display && sender &&
      sender->GetText() == text) {
    sender->SetText(u"");
  }
}

void GlicSelectionObserver::UpdateSelectionStateFromContextMenu(
    content::RenderFrameHost* render_frame_host,
    const std::u16string& selected_text,
    SelectionSource source) {
  bounds_retry_count_ = 0;
  entity_classification_subscription_ = {};
  ResetPendingSelection();
  if (render_frame_host && !selected_text.empty()) {
    last_selection_.frame_token = render_frame_host->GetGlobalFrameToken();
  } else {
    last_selection_.frame_token.reset();
  }
  if (source == SelectionSource::kAutomatic &&
      last_selection_.eligible_for_display &&
      last_selection_.text == selected_text && has_sent_selection_context()) {
    return;
  }
  UpdateSelectionState(selected_text, /*is_pending_selection=*/false, source);
}

bool GlicSelectionObserver::has_sent_selection_context() const {
  auto* sender = GetSelectionContextSender();
  return sender && sender->has_sent_selection_context();
}

SelectionContextSender* GlicSelectionObserver::GetSelectionContextSender()
    const {
  if (selection_context_sender_) {
    return selection_context_sender_;
  }
  return SelectionContextSender::From(base::PassKey<GlicSelectionObserver>(),
                                      &*tab_);
}

void GlicSelectionObserver::OnGlobalPanelShowHide() {
  auto* sender = GetSelectionContextSender();
  if (sender && sender->IsPanelShowing()) {
    CloseSelectionAffordance();
  }
}

void GlicSelectionObserver::DismissUI(DismissReason reason) {
  bounds_retry_count_ = 0;
  entity_classification_subscription_ = {};
  ResetPendingSelection();
  widget_controller_->Dismiss(reason);
}

void GlicSelectionObserver::SuppressAffordanceForEntityAction() {
  bounds_retry_count_ = 0;
  ResetPendingSelection();
  CloseSelectionAffordance();
}

bool GlicSelectionObserver::IsShowingWidgetForTesting() const {
  return widget_controller_->IsShowingWidgetForTesting();
}

bool GlicSelectionObserver::IsTextSelectionSharingEnabled() const {
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return false;
  }
  return GlicEnabling::IsEnabledForProfile(profile);
}

bool GlicSelectionObserver::IsSidePanelOpen() const {
  return GlicSidePanelCoordinator::IsShowing(&*tab_);
}

void GlicSelectionObserver::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  if (auto* rwh = render_frame_host->GetRenderWidgetHost()) {
    bool already_observing = false;
    for (const auto& frame_token : observed_frames_) {
      content::RenderFrameHost* rfh =
          content::RenderFrameHost::FromFrameToken(frame_token);
      if (rfh && rfh->GetRenderWidgetHost() == rwh) {
        already_observing = true;
        break;
      }
    }
    if (observed_frames_.insert(render_frame_host->GetGlobalFrameToken())
            .second) {
      if (!already_observing) {
        rwh->AddInputEventObserver(this);
      }
    }
  }
}

void GlicSelectionObserver::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (!observed_frames_.contains(render_frame_host->GetGlobalFrameToken())) {
    return;
  }

  content::RenderWidgetHost* rwh = render_frame_host->GetRenderWidgetHost();
  observed_frames_.erase(render_frame_host->GetGlobalFrameToken());

  bool still_observing = false;
  for (const auto& frame_token : observed_frames_) {
    content::RenderFrameHost* rfh =
        content::RenderFrameHost::FromFrameToken(frame_token);
    if (rfh && rfh->GetRenderWidgetHost() == rwh) {
      still_observing = true;
      break;
    }
  }
  if (!still_observing && rwh) {
    rwh->RemoveInputEventObserver(this);
  }
}

void GlicSelectionObserver::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility != content::Visibility::VISIBLE) {
    entity_classification_subscription_ = {};
  }
  if (visibility == content::Visibility::HIDDEN) {
    widget_controller_->Close();
  }
}

void GlicSelectionObserver::PrimaryPageChanged(content::Page& page) {
  ResetSelectionState();
}

void GlicSelectionObserver::PrimaryMainFrameWasResized(bool width_changed) {
  // Ignore notifications where the WebContents size is unchanged (e.g., when
  // `SynchronizeVisualProperties()` fires for non-size changes such as surface
  // ID or screen info updates).
  const gfx::Size current_size = web_contents()->GetSize();
  if (current_size == last_web_contents_size_) {
    return;
  }
  last_web_contents_size_ = current_size;
  DismissUI(DismissReason::kExternal);
}

void GlicSelectionObserver::OnWebContentsLostFocus(
    content::RenderWidgetHost* render_widget_host) {
  if (web_contents()->IsBeingDestroyed()) {
    ResetPendingSelection();
    return;
  }

  // If the web contents loses focus, process any pending selection immediately.
  ProcessPendingSelection();
}

void GlicSelectionObserver::OnInputEvent(
    const content::RenderWidgetHost& host,
    const blink::WebInputEvent& event,
    content::RenderWidgetHost::InputEventObserver::InputEventSource source) {
  if (!IsListenedToInputEvent(event.GetType())) {
    return;
  }
  // Only the shake trigger uses mouse moves. Skip them when it doesn't need
  // them, so that each mouse move doesn't post a task.
  if (event.GetType() == blink::WebInputEvent::Type::kMouseMove &&
      !shake_trigger_->ShouldObserveMouseMoves()) {
    return;
  }
  if (DismissesSelectionAffordance(event.GetType())) {
    // Cancel synchronously before posting `ProcessInputEvent()`:
    // `TextSelectionActionTabHelper` observes `RenderWidgetHost` input events
    // earlier and may already have posted a classification-completion
    // notification on pointer down (or an IPC reply may already be queued) that
    // would otherwise show and immediately dismiss the chip.
    entity_classification_subscription_ = {};
  }
  // If text selection context was previously sent to the panel (e.g. via the
  // "Ask Gemini" context menu), we must still process input events even on
  // unshareable pages (such as chrome:// URLs) so that clicking away can clear
  // the selection chip from the panel.
  if (!IsTabValidForSharing(web_contents()) && !has_sent_selection_context()) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&GlicSelectionObserver::ProcessInputEvent,
                                weak_ptr_factory_.GetWeakPtr(), event.Clone()));
}

void GlicSelectionObserver::UpdateSelectionState(
    const std::u16string& selected_text,
    bool is_pending_selection,
    SelectionSource source) {
  last_selection_.text = selected_text;
  last_selection_.eligible_for_display = !selected_text.empty();
  entity_classification_subscription_ = {};

  auto* sender = GetSelectionContextSender();
  if (source == SelectionSource::kContextMenu) {
    if (sender) {
      sender->MarkTextSent(selected_text, SelectionTextLength::kFull);
    }
    return;
  }

  if (selected_text.empty()) {
    CloseSelectionAffordance();
    if (sender) {
      sender->SetText(u"");
    }
    last_selection_.frame_token.reset();
    return;
  }

  BrowserWindowInterface* bwi = tab_->GetBrowserWindowInterface();
  if (!bwi) {
    if (sender) {
      sender->SetText(selected_text);
    }
    return;
  }

  bool panel_showing = sender && sender->IsPanelShowing();
  bool show_widget =
      is_pending_selection && IsInlineCueEnabled() &&
      (base::FeatureList::IsEnabled(features::kSmartSelectionInlineCue) ||
       IsQuickAnswersEligible()) &&
      // Only normal browser windows show the widget, not popups or app windows.
      bwi->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL &&
      !IsAnyBrowserLockedFullscreen();

  if (show_widget) {
    ShowSelectionAffordance(selected_text);
  } else if (panel_showing) {
    CloseSelectionAffordance();
  }

  if (sender) {
    sender->SetText(selected_text);
  }
}

bool GlicSelectionObserver::IsInlineCueEnabled() const {
  if (!IsTextSelectionSharingEnabled()) {
    return false;
  }
  return GlicEnabling::IsInlineCueEnabledForProfile(
      Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
}

void GlicSelectionObserver::ShowSelectionAffordance(
    const std::u16string& selected_text) {
  entity_classification_subscription_ = {};
  if (auto* helper = text_selection::TextSelectionActionTabHelper::From(&*tab_);
      helper && helper->HasPresenter() && web_contents() &&
      !web_contents()->IsShowingContextMenu()) {
    if (helper->HasActiveEntityForSelection(selected_text)) {
      widget_controller_->Close();
      return;
    }
    if (helper->IsClassificationInFlightForSelection(selected_text)) {
      content::RenderFrameHost* selected_frame = GetSelectedFrame();
      if (selected_frame && selected_frame->IsActive() &&
          selected_frame->IsRenderFrameLive()) {
        // Defer showing Glic's chip until on-device entity classification
        // finishes so the chip does not flicker or skew shown/dismissed UMA.
        // Subscribe before `Close()` so any synchronous visibility change
        // during hide clears the subscription.
        entity_classification_subscription_ =
            helper->RegisterClassificationCompleteCallback(base::BindRepeating(
                &GlicSelectionObserver::OnEntityClassificationComplete,
                weak_ptr_factory_.GetWeakPtr(), selected_text,
                selected_frame->GetWeakDocumentPtr()));
      }
      widget_controller_->Close();
      return;
    }
  }
  GlicSelectionWidgetController::ShowResult result =
      widget_controller_->Show(selected_text);
  if (result == GlicSelectionWidgetController::ShowResult::kNoBounds &&
      bounds_retry_count_ < 5) {
    // Retry showing the widget, bounds might not be available yet due
    // to IPC timing (especially on double click).
    bounds_retry_count_++;
    pending_selection_ = last_selection_;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&GlicSelectionObserver::ProcessPendingSelection,
                       weak_ptr_factory_.GetWeakPtr()),
        base::Milliseconds(100));
  }
}

void GlicSelectionObserver::CloseSelectionAffordance() {
  entity_classification_subscription_ = {};
  widget_controller_->Close();
}

void GlicSelectionObserver::ProcessPendingSelection() {
  is_selecting_ = false;
  is_key_selection_ = false;
  if (!pending_selection_.has_value()) {
    return;
  }

  SelectionState pending = *std::exchange(pending_selection_, std::nullopt);
  // Bounds retries and keyboard re-seeds process the same selection again.
  if (follow_up_selection_hash_ &&
      follow_up_selection_hash_ != counted_follow_up_selection_hash_) {
    shake_trigger_->OnFollowUpAction();
  }
  counted_follow_up_selection_hash_ = follow_up_selection_hash_;

  if (pending.eligible_for_display) {
    last_selection_.frame_token = pending.frame_token;
    UpdateSelectionState(pending.text, /*is_pending_selection=*/true,
                         SelectionSource::kAutomatic);
    return;
  }

  // Clear Inline Cue and Text Selection in Glic state while keeping the elided
  // selection and frame for overlay pre-selection.
  UpdateSelectionState(std::u16string(), /*is_pending_selection=*/true,
                       SelectionSource::kAutomatic);
  if (!pending.text.empty()) {
    last_selection_ = std::move(pending);
  }
}

void GlicSelectionObserver::ResetPendingSelection() {
  pending_selection_.reset();
}

void GlicSelectionObserver::ResetFollowUpSelection() {
  follow_up_selection_hash_.reset();
  counted_follow_up_selection_hash_.reset();
}

void GlicSelectionObserver::ProcessInputEvent(
    std::unique_ptr<blink::WebInputEvent> event) {
  if (!IsTextSelectionSharingEnabled() && !has_sent_selection_context()) {
    return;
  }

  EnsureSidePanelStateSubscription();
  shake_trigger_->OnInputEvent(*event);

  switch (event->GetType()) {
    case blink::WebInputEvent::Type::kMouseDown:
    case blink::WebInputEvent::Type::kPointerDown:
    case blink::WebInputEvent::Type::kGestureTapDown:
    case blink::WebInputEvent::Type::kTouchStart: {
      bool is_left_click_or_touch = true;
      if (event->GetType() == blink::WebInputEvent::Type::kMouseDown ||
          event->GetType() == blink::WebInputEvent::Type::kPointerDown) {
        const auto& mouse_event =
            static_cast<const blink::WebMouseEvent&>(*event);
        if (mouse_event.button != blink::WebPointerProperties::Button::kLeft) {
          is_left_click_or_touch = false;
        }
      }

      is_key_selection_ = false;
      bounds_retry_count_ = 0;
      DismissUI(DismissReason::kExternal);

      // Workaround for a bug in Blink: when a user single-clicks directly on
      // top of an existing selection, Blink collapses the selection on MouseUp
      // but fails to send the corresponding OnTextSelectionChanged(empty) IPC.
      // Since any left-click or touch tap invalidates the current static text
      // selection (by either placing the caret, clearing the selection, or
      // initiating a new drag), we preemptively clear the context here to
      // ensure it is not left hanging.
      if (is_left_click_or_touch) {
        is_selecting_ = true;
        ResetPendingSelection();
        ResetFollowUpSelection();
        if (has_sent_selection_context()) {
          UpdateSelectionState(std::u16string(),
                               /*is_pending_selection=*/false,
                               SelectionSource::kAutomatic);
        }
      }
      break;
    }

    case blink::WebInputEvent::Type::kMouseUp:
    case blink::WebInputEvent::Type::kPointerUp:
    case blink::WebInputEvent::Type::kPointerCancel:
    case blink::WebInputEvent::Type::kTouchEnd:
    case blink::WebInputEvent::Type::kTouchCancel:
    case blink::WebInputEvent::Type::kGestureTapCancel:
      // Process the selection received so far. If the final selection IPC is
      // delayed, OnTextSelectionChanged will handle it since `is_selecting_`
      // becomes false.
      ProcessPendingSelection();
      break;

    case blink::WebInputEvent::Type::kKeyUp:
      if (is_key_selection_) {
        ProcessPendingSelection();
      }
      break;

    case blink::WebInputEvent::Type::kRawKeyDown:
    case blink::WebInputEvent::Type::kKeyDown: {
      if (is_key_selection_) {
        break;
      }
      DismissUI(DismissReason::kExternal);
      const auto& keyboard_event =
          static_cast<const blink::WebKeyboardEvent&>(*event);
#if BUILDFLAG(IS_MAC)
      int select_all_modifier = blink::WebInputEvent::Modifiers::kMetaKey;
#else
      int select_all_modifier = blink::WebInputEvent::Modifiers::kControlKey;
#endif
      bool is_select_all = (event->GetModifiers() & select_all_modifier) &&
                           keyboard_event.windows_key_code == ui::VKEY_A;
      bool is_shift =
          event->GetModifiers() & blink::WebInputEvent::Modifiers::kShiftKey;
      bool is_navigation_key =
          keyboard_event.windows_key_code == ui::VKEY_LEFT ||
          keyboard_event.windows_key_code == ui::VKEY_RIGHT ||
          keyboard_event.windows_key_code == ui::VKEY_UP ||
          keyboard_event.windows_key_code == ui::VKEY_DOWN ||
          keyboard_event.windows_key_code == ui::VKEY_HOME ||
          keyboard_event.windows_key_code == ui::VKEY_END ||
          keyboard_event.windows_key_code == ui::VKEY_PRIOR ||
          keyboard_event.windows_key_code == ui::VKEY_NEXT;
      if ((is_shift && is_navigation_key) || is_select_all) {
        is_key_selection_ = true;
        is_selecting_ = true;
        if (!last_selection_.text.empty() &&
            last_selection_.eligible_for_display) {
          pending_selection_ = last_selection_;
        } else {
          ResetPendingSelection();
        }
      }
      break;
    }

    case blink::WebInputEvent::Type::kGestureScrollBegin:
    case blink::WebInputEvent::Type::kMouseWheel:
      DismissUI(DismissReason::kExternal);
      break;

    default:
      break;
  }
}

void GlicSelectionObserver::EnsureSidePanelStateSubscription() {
  if (side_panel_state_subscription_) {
    return;
  }
  auto* coordinator = GlicSidePanelCoordinator::GetForTab(&*tab_);
  if (coordinator) {
    last_side_panel_state_ = coordinator->state();
    // Safe because `side_panel_state_subscription_` unsubscribes on
    // destruction.
    side_panel_state_subscription_ = coordinator->AddStateCallback(
        base::BindRepeating(&GlicSelectionObserver::OnSidePanelStateChanged,
                            base::Unretained(this)));
  }
}

void GlicSelectionObserver::OnSidePanelStateChanged(
    GlicSidePanelCoordinator::State state) {
  GlicSidePanelCoordinator::State previous_state = last_side_panel_state_;
  last_side_panel_state_ = state;
  if (state != GlicSidePanelCoordinator::State::kShown) {
    return;
  }
  // The global show/hide hook fires before this tab's side panel is shown.
  CloseSelectionAffordance();
  // TODO(b:583899691): Also count region capture while the panel is open.
  if (shake_trigger_->IsCounting() &&
      previous_state != GlicSidePanelCoordinator::State::kShown &&
      previous_state != GlicSidePanelCoordinator::State::kBackgrounded) {
    shake_trigger_->OnFollowUpAction();
  }
}

void GlicSelectionObserver::ResetSelectionState() {
  widget_controller_->OnPrimaryPageChanged();
  // This should close the widget and clear most selection state.
  UpdateSelectionState(u"", /*is_pending_selection=*/false,
                       SelectionSource::kAutomatic);
  // This should clear the rest.
  ResetPendingSelection();
  ResetFollowUpSelection();
}

bool GlicSelectionObserver::IsQuickAnswersEligible() const {
  if (!base::FeatureList::IsEnabled(
          features::kQuickAnswersSelectionSuggestions)) {
    return true;
  }
  auto* tool = QuickAnswersTool::From(&*tab_);
  return tool && tool->IsEligible();
}

void GlicSelectionObserver::OnEntityClassificationComplete(
    const std::u16string& selected_text,
    content::WeakDocumentPtr selected_document) {
  content::RenderFrameHost* selected_frame =
      selected_document.AsRenderFrameHostIfValid();
  if (!web_contents() || web_contents()->IsBeingDestroyed() ||
      web_contents()->GetVisibility() != content::Visibility::VISIBLE ||
      web_contents()->IsFocusedElementEditable() ||
      !IsTabValidForSharing(web_contents()) ||
      selected_text != last_selection_.text || !selected_frame ||
      selected_frame != GetSelectedFrame() || !selected_frame->IsActive() ||
      !selected_frame->IsRenderFrameLive() ||
      !selected_frame->GetPage().IsPrimary() ||
      content::WebContents::FromRenderFrameHost(selected_frame) !=
          web_contents()) {
    entity_classification_subscription_ = {};
    return;
  }
  if (auto* helper = text_selection::TextSelectionActionTabHelper::From(&*tab_);
      helper && helper->HasPresenter()) {
    if (helper->IsClassificationInFlightForSelection(selected_text)) {
      return;
    }
    if (helper->HasActiveEntityForSelection(selected_text)) {
      entity_classification_subscription_ = {};
      return;
    }
  }
  // Copy before clearing the subscription so `selected_text` does not rely on
  // callback- or `last_selection_.text`-owned storage across
  // `UpdateSelectionState()`.
  const std::u16string text = selected_text;
  entity_classification_subscription_ = {};
  UpdateSelectionState(text, /*is_pending_selection=*/true,
                       SelectionSource::kAutomatic);
}

}  // namespace glic
