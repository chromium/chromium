// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_service.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/browser/text_selection/selection_span_selector.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_keyboard_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_pointer_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

namespace text_selection {
namespace {

constexpr int kMaxBoundsRetries = 10;
constexpr base::TimeDelta kBoundsRetryDelay = base::Milliseconds(50);
constexpr int kMaxSurroundingContextCharsHardCap = 1000;
constexpr size_t kSurroundingLengthSlack = 64;

bool IsEligibleSelectionFrame(content::RenderFrameHost* render_frame_host,
                              content::WebContents* web_contents) {
  if (!render_frame_host || !web_contents ||
      render_frame_host != web_contents->GetFocusedFrame() ||
      !render_frame_host->IsRenderFrameLive() ||
      !render_frame_host->IsActive() ||
      !render_frame_host->GetPage().IsPrimary() ||
      render_frame_host->IsErrorDocument() ||
      content::WebContents::FromRenderFrameHost(render_frame_host) !=
          web_contents) {
    return false;
  }
  content::RenderFrameHost* primary_main_frame =
      web_contents->GetPrimaryMainFrame();
  return primary_main_frame && !primary_main_frame->IsErrorDocument();
}

bool IsLeftNonContextClick(blink::WebPointerProperties::Button button,
                           int modifiers) {
  if (button != blink::WebPointerProperties::Button::kLeft) {
    return false;
  }
#if BUILDFLAG(IS_MAC)
  return (modifiers & blink::WebInputEvent::kControlKey) == 0;
#else
  return true;
#endif
}

bool IsNavigationKey(int windows_key_code) {
  switch (windows_key_code) {
    case ui::VKEY_LEFT:
    case ui::VKEY_RIGHT:
    case ui::VKEY_UP:
    case ui::VKEY_DOWN:
    case ui::VKEY_HOME:
    case ui::VKEY_END:
    case ui::VKEY_PRIOR:
    case ui::VKEY_NEXT:
      return true;
    default:
      return false;
  }
}

bool IsKeyboardSelectionShortcut(const blink::WebKeyboardEvent& key_event) {
#if BUILDFLAG(IS_MAC)
  constexpr int kSelectAllModifier = blink::WebInputEvent::kMetaKey;
#else
  constexpr int kSelectAllModifier = blink::WebInputEvent::kControlKey;
#endif
  const int input_modifiers =
      key_event.GetModifiers() & blink::WebInputEvent::kInputModifiers;
  if (input_modifiers == kSelectAllModifier &&
      key_event.windows_key_code == ui::VKEY_A) {
    return true;
  }
  const bool is_shift =
      (key_event.GetModifiers() & blink::WebInputEvent::kShiftKey) != 0;
  return is_shift && IsNavigationKey(key_event.windows_key_code);
}

bool ShouldKeyDownHideUI(const blink::WebKeyboardEvent& key_event) {
  const int code = key_event.windows_key_code;
  if (code == ui::VKEY_ESCAPE || code == ui::VKEY_APPS ||
      code == ui::VKEY_SPACE || code == ui::VKEY_BACK ||
      code == ui::VKEY_DELETE || code == ui::VKEY_RETURN) {
    return true;
  }
  const bool is_shift =
      (key_event.GetModifiers() & blink::WebInputEvent::kShiftKey) != 0;
  if (is_shift && code == ui::VKEY_F10) {
    return true;
  }
  return IsNavigationKey(code);
}

int CountLines(std::u16string_view text) {
  int lines = 1;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == u'\r') {
      ++lines;
      if (i + 1 < text.size() && text[i + 1] == u'\n') {
        ++i;
      }
    } else if (text[i] == u'\n') {
      ++lines;
    }
  }
  return lines;
}

// Normalizes cross-IPC serialization differences between
// `WebLocalFrameImpl::SelectionAsText()` (which calls
// `SelectedTextForClipboard()`, stripping `'\0'`, normalizing line endings to
// `\r\n` on Windows, and replacing `U+00A0` NBSP with `U+0020`) and Blink's
// `SurroundingText` (`PlainText()`, which retains `U+00A0` and `\n`).
// Selections whose text diverges due to CSS `text-transform` or
// `user-select: none` are still conservatively rejected.
std::u16string NormalizeSelectionForComparison(std::u16string_view text) {
  std::u16string normalized;
  normalized.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const char16_t ch = text[i];
    if (ch == u'\0') {
      continue;
    }
    if (ch == u'\r') {
      normalized.push_back(u'\n');
      if (i + 1 < text.size() && text[i + 1] == u'\n') {
        ++i;
      }
      continue;
    }
    normalized.push_back(ch == u'\u00A0' ? u' ' : ch);
  }
  return std::u16string(base::TrimWhitespace(normalized, base::TRIM_ALL));
}

bool HasFocusedWidgetView(content::RenderFrameHost* frame) {
  content::RenderWidgetHostView* view = frame->GetView();
  return view && view->HasFocus();
}

// Returns true if `selected_frame` and all of its ancestors have HTTP(S)
// committed URLs and none match `features::kBlockedCanvasHosts`. Requires
// `selected_frame` to be a non-null primary-page frame.
bool HasEligibleFrameUrlChain(content::RenderFrameHost* selected_frame) {
  // `selected_frame` is on the primary page, so walking `GetParent()` reaches
  // the primary main frame. Conservatively excludes `about:blank` and
  // `about:srcdoc` subframes because their committed URL is not HTTP(S).
  for (content::RenderFrameHost* frame = selected_frame; frame;
       frame = frame->GetParent()) {
    if (!frame->GetLastCommittedURL().SchemeIsHTTPOrHTTPS()) {
      return false;
    }
  }

  // Parse the blocked-host list once before walking the ancestor chain so
  // nested iframes do not repeatedly read, lowercase, and split the param.
  const std::string blocked_hosts =
      base::ToLowerASCII(features::kBlockedCanvasHosts.Get());
  if (blocked_hosts.empty()) {
    return true;
  }
  std::vector<std::string_view> hosts = base::SplitStringPiece(
      blocked_hosts, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  for (std::string_view& host : hosts) {
    host = base::TrimString(host, ".", base::TRIM_ALL);
  }
  std::erase_if(hosts, [](std::string_view host) { return host.empty(); });
  if (hosts.empty()) {
    return true;
  }

  for (content::RenderFrameHost* frame = selected_frame; frame;
       frame = frame->GetParent()) {
    const GURL& url = frame->GetLastCommittedURL();
    if (std::ranges::any_of(hosts, [&url](std::string_view host) {
          return url.DomainIs(host);
        })) {
      return false;
    }
  }
  return true;
}

}  // namespace

DEFINE_USER_DATA(TextSelectionActionTabHelper);

// static
TextSelectionActionTabHelper* TextSelectionActionTabHelper::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

TextSelectionActionTabHelper::MatchedState::MatchedState(
    ClassifiedSelection selection,
    std::u16string selection_text)
    : selection(std::move(selection)),
      selection_text(std::move(selection_text)) {}

TextSelectionActionTabHelper::MatchedState::MatchedState(
    MatchedState&&) noexcept = default;

TextSelectionActionTabHelper::MatchedState&
TextSelectionActionTabHelper::MatchedState::operator=(MatchedState&&) noexcept =
    default;

TextSelectionActionTabHelper::MatchedState::~MatchedState() = default;

TextSelectionActionTabHelper::TextSelectionActionTabHelper(
    tabs::TabInterface& tab,
    content::WebContents* web_contents,
    base::RepeatingClosure on_showing_ui_callback,
    std::unique_ptr<SelectionActionPresenter> presenter)
    : content::WebContentsObserver(web_contents),
      tab_(tab),
      on_showing_ui_callback_(std::move(on_showing_ui_callback)),
      presenter_(std::move(presenter)),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  CHECK(web_contents);
  last_web_contents_size_ = web_contents->GetSize();
  tab_will_deactivate_subscription_ = tab_->RegisterWillDeactivate(
      base::BindRepeating(&TextSelectionActionTabHelper::OnTabWillDeactivate,
                          base::Unretained(this)));
  tab_will_detach_subscription_ = tab_->RegisterWillDetach(base::BindRepeating(
      &TextSelectionActionTabHelper::OnTabWillDetach, base::Unretained(this)));
  web_contents->ForEachRenderFrameHost(
      [this](content::RenderFrameHost* render_frame_host) {
        ObserveRenderWidgetHost(render_frame_host);
      });
}

TextSelectionActionTabHelper::~TextSelectionActionTabHelper() {
  Observe(nullptr);
  input_event_observations_.RemoveAllObservations();
  rwh_observations_.RemoveAllObservations();
  tab_will_deactivate_subscription_ = {};
  tab_will_detach_subscription_ = {};
  active_input_rwh_ = nullptr;
  weak_factory_.InvalidateWeakPtrs();
  bounds_retry_timer_.Stop();
  std::unique_ptr<SelectionActionPresenter> presenter = std::move(presenter_);
  if (std::exchange(is_ui_shown_, false) && presenter) {
    presenter->Hide();
  }
}

base::optional_ref<const ClassifiedSelection>
TextSelectionActionTabHelper::GetCurrentMatch() const {
  const auto* matched = std::get_if<MatchedState>(&sequence_state_);
  return matched
             ? base::optional_ref<const ClassifiedSelection>(matched->selection)
             : std::nullopt;
}

bool TextSelectionActionTabHelper::MatchesSelectedDocument(
    const content::RenderFrameHost& render_frame_host) const {
  return selected_document_.AsRenderFrameHostIfValid() == &render_frame_host;
}

bool TextSelectionActionTabHelper::HasActiveEntityForSelection(
    std::u16string_view selected_text) const {
  const auto* matched = std::get_if<MatchedState>(&sequence_state_);
  if (!matched) {
    return false;
  }
  return NormalizeSelectionForComparison(selected_text) ==
         NormalizeSelectionForComparison(matched->selection_text);
}

bool TextSelectionActionTabHelper::IsClassificationInFlightForSelection(
    std::u16string_view selected_text) const {
  const auto* in_flight = std::get_if<InFlightState>(&sequence_state_);
  if (!in_flight) {
    return false;
  }
  return NormalizeSelectionForComparison(selected_text) ==
         NormalizeSelectionForComparison(in_flight->selection_text);
}

base::CallbackListSubscription
TextSelectionActionTabHelper::RegisterClassificationCompleteCallback(
    base::RepeatingClosure callback) {
  return classification_complete_callbacks_.Add(std::move(callback));
}

void TextSelectionActionTabHelper::HideUI() {
  bounds_retry_timer_.Stop();
  if (std::exchange(is_ui_shown_, false) && presenter_) {
    presenter_->Hide();
  }
}

void TextSelectionActionTabHelper::DismissUIForCurrentSelection() {
  ui_dismissed_for_sequence_ = true;
  HideUI();
}

void TextSelectionActionTabHelper::SetPresenterForTesting(
    std::unique_ptr<SelectionActionPresenter> presenter) {
  HideUI();
  presenter_ = std::move(presenter);
}

void TextSelectionActionTabHelper::SetSelectionBoundsProviderForTesting(
    SelectionBoundsProvider provider) {
  selection_bounds_provider_ = std::move(provider);
}

// static
TextSelectionActionTabHelper::SelectionLimits
TextSelectionActionTabHelper::ReadSelectionLimits() {
  return {
      .min_chars =
          static_cast<size_t>(std::max(1, features::kMinSelectionChars.Get())),
      .max_chars =
          static_cast<size_t>(std::max(1, features::kMaxSelectionChars.Get())),
      .max_lines = std::max(1, features::kMaxSelectionLines.Get()),
  };
}

// static
bool TextSelectionActionTabHelper::IsWithinSelectionLimits(
    std::u16string_view text,
    const SelectionLimits& limits) {
  return text.size() >= limits.min_chars && text.size() <= limits.max_chars &&
         CountLines(text) <= limits.max_lines;
}

void TextSelectionActionTabHelper::OnTextSelectionChanged(
    content::RenderFrameHost* render_frame_host,
    std::u16string_view selected_text) {
  if (!render_frame_host) {
    return;
  }
  if (render_frame_host != web_contents()->GetFocusedFrame()) {
    if (selected_document_.AsRenderFrameHostIfValid() == render_frame_host) {
      ResetSelectionState();
    }
    return;
  }
  if (!IsEligibleSelectionFrame(render_frame_host, web_contents())) {
    return;
  }

  const content::WeakDocumentPtr frame_doc =
      render_frame_host->GetWeakDocumentPtr();
  base::WeakPtr<TextSelectionActionTabHelper> weak_this =
      weak_factory_.GetWeakPtr();
  ResetSequenceState();
  const uint64_t cleared_sequence_id = selection_sequence_id_;
  HideUI();
  content::RenderFrameHost* current_frame =
      frame_doc.AsRenderFrameHostIfValid();
  if (!weak_this || selection_sequence_id_ != cleared_sequence_id ||
      !IsEligibleSelectionFrame(current_frame, web_contents())) {
    return;
  }

  const std::u16string_view trimmed =
      base::TrimWhitespace(selected_text, base::TRIM_ALL);
  const SelectionLimits limits = ReadSelectionLimits();
  if (web_contents()->IsFocusedElementEditable() ||
      !IsWithinSelectionLimits(trimmed, limits)) {
    ClearPendingSelection();
    return;
  }

  if (is_selecting_ || is_key_selection_) {
    if (!HasEligibleFrameUrlChain(current_frame)) {
      ClearPendingSelection();
      return;
    }
    pending_selection_text_.assign(trimmed);
    selected_document_ = frame_doc;
    has_unprocessed_selection_ = true;
    return;
  }

  has_unprocessed_selection_ = false;
  selected_document_ = frame_doc;
  std::optional<ClassificationRequest> request =
      BuildClassificationRequest(trimmed);
  if (!request.has_value()) {
    ClearPendingSelection();
    return;
  }
  pending_selection_text_.assign(trimmed);
  DispatchClassificationRequest(BeginInFlightClassification(),
                                std::move(*request));
}

void TextSelectionActionTabHelper::RenderFrameCreated(
    content::RenderFrameHost* render_frame_host) {
  ObserveRenderWidgetHost(render_frame_host);
}

void TextSelectionActionTabHelper::RenderFrameHostChanged(
    content::RenderFrameHost* old_host,
    content::RenderFrameHost* new_host) {
  // `ForEachRenderFrameHost()` in the constructor skips pre-existing
  // speculative, `kPendingCommit`, and prewarmed frames whose
  // `RenderFrameCreated()` already fired; observe them on swap/commit.
  ObserveRenderWidgetHost(new_host);
}

void TextSelectionActionTabHelper::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (selected_document_.AsRenderFrameHostIfValid() == render_frame_host) {
    ResetSelectionState();
  }
}

void TextSelectionActionTabHelper::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  // The primary main frame's `RenderWidgetHost` is reused across crashes, so
  // `RenderWidgetHostDestroyed()` does not fire to clear an in-progress drag.
  if (content::RenderFrameHost* main_frame =
          web_contents()->GetPrimaryMainFrame();
      main_frame && active_input_rwh_ == main_frame->GetRenderWidgetHost()) {
    ClearGestureState();
  }
}

void TextSelectionActionTabHelper::RenderFrameHostStateChanged(
    content::RenderFrameHost* render_frame_host,
    content::RenderFrameHost::LifecycleState old_state,
    content::RenderFrameHost::LifecycleState new_state) {
  if (new_state != content::RenderFrameHost::LifecycleState::kActive &&
      selected_document_.AsRenderFrameHostIfValid() == render_frame_host) {
    ResetSelectionState();
  }
}

void TextSelectionActionTabHelper::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  const bool has_state = !pending_selection_text_.empty() ||
                         !std::holds_alternative<IdleState>(sequence_state_);
  if (!has_state) {
    return;
  }
  content::RenderFrameHost* selected_frame =
      selected_document_.AsRenderFrameHostIfValid();
  if (!selected_frame ||
      selected_frame == navigation_handle->GetRenderFrameHost()) {
    ResetSelectionState();
  }
}

void TextSelectionActionTabHelper::PrimaryPageChanged(content::Page& page) {
  ResetSelectionState();
}

void TextSelectionActionTabHelper::PrimaryMainFrameWasResized(
    bool width_changed) {
  const gfx::Size current_size = web_contents()->GetSize();
  if (current_size == last_web_contents_size_) {
    return;
  }
  last_web_contents_size_ = current_size;
  DismissUIForCurrentSelection();
}

void TextSelectionActionTabHelper::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility != content::Visibility::VISIBLE) {
    ClearGestureState();
    DismissUIForCurrentSelection();
  }
}

void TextSelectionActionTabHelper::OnWebContentsLostFocus(
    content::RenderWidgetHost* render_widget_host) {
  if (web_contents()->IsBeingDestroyed()) {
    return;
  }
  ClearGestureState();
  DismissUIForCurrentSelection();
}

void TextSelectionActionTabHelper::DidStartDrag(
    content::RenderFrameHost* source_rfh,
    const content::DropData& drop_data) {
  // Native drag-and-drop can consume the mouse release without delivering
  // `kMouseUp` to `InputEventObserver`.
  ClearGestureState();
}

void TextSelectionActionTabHelper::OnInputEvent(
    const content::RenderWidgetHost& host,
    const blink::WebInputEvent& event,
    content::RenderWidgetHost::InputEventObserver::InputEventSource source) {
  // Update selection-in-progress state synchronously so subsequent renderer
  // `OnTextSelectionChanged` Mojo IPCs never race ahead of a posted input
  // handler, while posting widget/IPC side effects so they never run
  // re-entrantly inside `RenderWidgetHost`'s observer iteration.
  switch (event.GetType()) {
    case blink::WebInputEvent::Type::kMouseDown: {
      const auto& mouse_event = static_cast<const blink::WebMouseEvent&>(event);
      HandlePointerDown(host,
                        IsLeftNonContextClick(mouse_event.button,
                                              mouse_event.GetModifiers()));
      break;
    }
    case blink::WebInputEvent::Type::kPointerDown: {
      const auto& pointer_event =
          static_cast<const blink::WebPointerEvent&>(event);
      HandlePointerDown(host,
                        IsLeftNonContextClick(pointer_event.button,
                                              pointer_event.GetModifiers()));
      break;
    }
    case blink::WebInputEvent::Type::kTouchStart:
      HandlePointerDown(host, /*is_left_non_context_click=*/true);
      break;
    case blink::WebInputEvent::Type::kMouseUp: {
      const auto& mouse_event = static_cast<const blink::WebMouseEvent&>(event);
      if (mouse_event.button == blink::WebPointerProperties::Button::kLeft) {
        EndPointerSelection();
      }
      break;
    }
    case blink::WebInputEvent::Type::kPointerUp: {
      const auto& pointer_event =
          static_cast<const blink::WebPointerEvent&>(event);
      if (pointer_event.button == blink::WebPointerProperties::Button::kLeft) {
        EndPointerSelection();
      }
      break;
    }
    case blink::WebInputEvent::Type::kPointerCancel:
    case blink::WebInputEvent::Type::kTouchEnd:
    case blink::WebInputEvent::Type::kTouchCancel:
    case blink::WebInputEvent::Type::kGestureTapCancel:
      EndPointerSelection();
      break;
    case blink::WebInputEvent::Type::kRawKeyDown:
    case blink::WebInputEvent::Type::kKeyDown: {
      const auto& key_event =
          static_cast<const blink::WebKeyboardEvent&>(event);
      if (IsKeyboardSelectionShortcut(key_event)) {
        if (!is_key_selection_) {
          is_key_selection_ = true;
          active_input_rwh_ = &host;
          if (!is_selecting_) {
            has_unprocessed_selection_ = false;
          }
          PostDismissUIForCurrentSequence();
        }
      } else if (ShouldKeyDownHideUI(key_event)) {
        PostDismissUIForCurrentSequence();
      }
      break;
    }
    case blink::WebInputEvent::Type::kKeyUp: {
      if (!is_key_selection_) {
        break;
      }
      const auto& key_event =
          static_cast<const blink::WebKeyboardEvent&>(event);
      const bool is_shift_release =
          key_event.windows_key_code == ui::VKEY_SHIFT ||
          key_event.windows_key_code == ui::VKEY_LSHIFT ||
          key_event.windows_key_code == ui::VKEY_RSHIFT;
      if (!is_shift_release &&
          (key_event.GetModifiers() & blink::WebInputEvent::kShiftKey) != 0) {
        break;
      }
      is_key_selection_ = false;
      if (!is_selecting_) {
        active_input_rwh_ = nullptr;
      }
      CompleteSelectionIfUnprocessed();
      break;
    }
    case blink::WebInputEvent::Type::kMouseWheel:
    case blink::WebInputEvent::Type::kGestureScrollBegin:
      PostDismissUIForCurrentSequence();
      break;
    default:
      break;
  }
}

void TextSelectionActionTabHelper::RenderWidgetHostDestroyed(
    content::RenderWidgetHost* widget_host) {
  if (active_input_rwh_ == widget_host) {
    ClearGestureState();
  }
  input_event_observations_.RemoveObservation(widget_host);
  rwh_observations_.RemoveObservation(widget_host);
}

void TextSelectionActionTabHelper::ObserveRenderWidgetHost(
    content::RenderFrameHost* render_frame_host) {
  // Keep observations strictly scoped to `web_contents()` because
  // `ForEachRenderFrameHost()` also descends into inner `WebContents` whose
  // `RenderWidgetHost` outlives `DetachUnownedInnerWebContents()`.
  if (!render_frame_host || !render_frame_host->IsRenderFrameLive() ||
      content::WebContents::FromRenderFrameHost(render_frame_host) !=
          web_contents()) {
    return;
  }
  content::RenderWidgetHost* rwh = render_frame_host->GetRenderWidgetHost();
  if (!rwh || input_event_observations_.IsObservingSource(rwh)) {
    return;
  }
  input_event_observations_.AddObservation(rwh);
  rwh_observations_.AddObservation(rwh);
}

void TextSelectionActionTabHelper::OnTabWillDeactivate(
    tabs::TabInterface* tab) {
  ClearGestureState();
  DismissUIForCurrentSelection();
}

void TextSelectionActionTabHelper::OnTabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  ClearGestureState();
  DismissUIForCurrentSelection();
}

TextSelectionService* TextSelectionActionTabHelper::GetService() const {
  Profile* profile = tab_->GetProfile();
  return profile ? TextSelectionServiceFactory::GetForProfile(profile)
                 : nullptr;
}

std::optional<SelectionAction> TextSelectionActionTabHelper::BuildPrimaryAction(
    const ClassifiedSelection& selection) const {
  TextSelectionService* service = GetService();
  return service ? service->BuildPrimaryAction(*tab_, selection) : std::nullopt;
}

void TextSelectionActionTabHelper::HandlePointerDown(
    const content::RenderWidgetHost& host,
    bool is_left_non_context_click) {
  if (is_left_non_context_click) {
    BeginPointerSelection(host);
    PostHideUIForCurrentSequence();
  } else {
    // Hide the floating pill immediately on right-click (and macOS Ctrl+click)
    // or auxiliary buttons while preserving the active match so the
    // context-menu observer can inspect it.
    PostDismissUIForCurrentSequence();
  }
}

void TextSelectionActionTabHelper::BeginPointerSelection(
    const content::RenderWidgetHost& host) {
  is_selecting_ = true;
  is_key_selection_ = false;
  active_input_rwh_ = &host;
  ClearPendingSelection();
  ResetSequenceState();
}

void TextSelectionActionTabHelper::EndPointerSelection() {
  if (!is_selecting_) {
    return;
  }
  is_selecting_ = false;
  if (!is_key_selection_) {
    active_input_rwh_ = nullptr;
  }
  CompleteSelectionIfUnprocessed();
}

void TextSelectionActionTabHelper::ClearGestureState() {
  is_selecting_ = false;
  is_key_selection_ = false;
  active_input_rwh_ = nullptr;
  has_unprocessed_selection_ = false;
  pending_selection_text_.clear();
}

void TextSelectionActionTabHelper::ClearPendingSelection() {
  pending_selection_text_.clear();
  selected_document_ = content::WeakDocumentPtr();
  has_unprocessed_selection_ = false;
}

void TextSelectionActionTabHelper::CompleteSelectionIfUnprocessed() {
  if (is_selecting_ || is_key_selection_ || !has_unprocessed_selection_) {
    return;
  }
  has_unprocessed_selection_ = false;
  if (!BuildClassificationRequest(pending_selection_text_).has_value()) {
    ClearPendingSelection();
    return;
  }
  const uint64_t expected_sequence_id = BeginInFlightClassification();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &TextSelectionActionTabHelper::StartClassificationForSequence,
          weak_factory_.GetWeakPtr(), expected_sequence_id));
}

uint64_t TextSelectionActionTabHelper::BeginInFlightClassification() {
  const uint64_t sequence_id = ++selection_sequence_id_;
  ui_dismissed_for_sequence_ = false;
  std::u16string selection_text;
  selection_text.swap(pending_selection_text_);
  sequence_state_.emplace<InFlightState>(std::move(selection_text));
  return sequence_id;
}

void TextSelectionActionTabHelper::PostHideUIForCurrentSequence() {
  if (!is_ui_shown_ && !bounds_retry_timer_.IsRunning()) {
    return;
  }
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&TextSelectionActionTabHelper::HideUIForSequence,
                     weak_factory_.GetWeakPtr(), selection_sequence_id_));
}

void TextSelectionActionTabHelper::PostDismissUIForCurrentSequence() {
  ui_dismissed_for_sequence_ = true;
  PostHideUIForCurrentSequence();
}

void TextSelectionActionTabHelper::HideUIForSequence(
    uint64_t expected_sequence_id) {
  if (expected_sequence_id != selection_sequence_id_) {
    return;
  }
  HideUI();
}

void TextSelectionActionTabHelper::StartClassificationForSequence(
    uint64_t expected_sequence_id) {
  const auto* in_flight = std::get_if<InFlightState>(&sequence_state_);
  if (expected_sequence_id != selection_sequence_id_ || !in_flight) {
    return;
  }
  std::optional<ClassificationRequest> request =
      BuildClassificationRequest(in_flight->selection_text);
  if (!request.has_value()) {
    FinishInFlightClassification(expected_sequence_id);
    return;
  }
  DispatchClassificationRequest(expected_sequence_id, std::move(*request));
}

TextSelectionActionTabHelper::ClassificationRequest::ClassificationRequest(
    content::RenderFrameHost* selected_frame,
    base::flat_set<SelectionCategory> eligible_categories,
    SelectionLimits limits,
    int max_surrounding_length)
    : selected_frame(selected_frame),
      eligible_categories(std::move(eligible_categories)),
      limits(limits),
      max_surrounding_length(max_surrounding_length) {}

TextSelectionActionTabHelper::ClassificationRequest::ClassificationRequest(
    ClassificationRequest&&) noexcept = default;

TextSelectionActionTabHelper::ClassificationRequest&
TextSelectionActionTabHelper::ClassificationRequest::operator=(
    ClassificationRequest&&) noexcept = default;

TextSelectionActionTabHelper::ClassificationRequest::~ClassificationRequest() =
    default;

std::optional<TextSelectionActionTabHelper::ClassificationRequest>
TextSelectionActionTabHelper::BuildClassificationRequest(
    std::u16string_view selection_text) const {
  if (!web_contents() || web_contents()->IsFocusedElementEditable() ||
      selection_text.empty()) {
    return std::nullopt;
  }

  content::RenderFrameHost* selected_frame =
      selected_document_.AsRenderFrameHostIfValid();
  if (!IsEligibleSelectionFrame(selected_frame, web_contents())) {
    return std::nullopt;
  }

  if (!HasEligibleFrameUrlChain(selected_frame)) {
    return std::nullopt;
  }

  const SelectionLimits limits = ReadSelectionLimits();
  if (!IsWithinSelectionLimits(selection_text, limits)) {
    return std::nullopt;
  }

  TextSelectionService* service = GetService();
  if (!service) {
    return std::nullopt;
  }

  base::flat_set<SelectionCategory> eligible_categories =
      service->GetEligibleCategories(*tab_);
  if (eligible_categories.empty()) {
    return std::nullopt;
  }

  const int surrounding_chars =
      std::clamp(features::kSurroundingContextChars.Get(), 0,
                 kMaxSurroundingContextCharsHardCap);
  const int max_surrounding_length = 2 * surrounding_chars;
  return ClassificationRequest(selected_frame, std::move(eligible_categories),
                               limits, max_surrounding_length);
}

void TextSelectionActionTabHelper::DispatchClassificationRequest(
    uint64_t sequence_id,
    ClassificationRequest request) {
  base::ScopedClosureRunner cancel_guard(base::BindOnce(
      &TextSelectionActionTabHelper::FinishInFlightClassification,
      weak_factory_.GetWeakPtr(), sequence_id));
  request.selected_frame->RequestTextSurroundingSelection(
      base::BindOnce(&TextSelectionActionTabHelper::OnSurroundingTextReceived,
                     weak_factory_.GetWeakPtr(), sequence_id,
                     std::move(request.eligible_categories), request.limits,
                     request.max_surrounding_length, std::move(cancel_guard)),
      request.max_surrounding_length);
}

bool TextSelectionActionTabHelper::IsValidSurroundingText(
    std::u16string_view expected_selected_text,
    std::u16string_view surrounding_text,
    uint32_t start_offset,
    uint32_t end_offset,
    const SelectionLimits& limits,
    int max_surrounding_length) const {
  content::RenderFrameHost* selected_frame =
      selected_document_.AsRenderFrameHostIfValid();
  if (!IsEligibleSelectionFrame(selected_frame, web_contents()) ||
      web_contents()->IsFocusedElementEditable()) {
    return false;
  }

  // Blink returns an empty string when no selection exists or when either
  // selection endpoint is within a form control; drop those replies instead of
  // falling back to `expected_selected_text`. Also cap the untrusted renderer
  // reply size and confirm the trimmed selected slice matches what entered the
  // in-flight request and still satisfies the selection length/line limits.
  const size_t max_allowed_surrounding =
      limits.max_chars + static_cast<size_t>(max_surrounding_length) +
      kSurroundingLengthSlack;
  if (surrounding_text.empty() ||
      surrounding_text.size() > max_allowed_surrounding ||
      !IsValidNonEmptyRange(gfx::Range(start_offset, end_offset),
                            surrounding_text.size())) {
    return false;
  }

  const std::u16string_view selected_slice =
      surrounding_text.substr(start_offset, end_offset - start_offset);
  const std::u16string_view trimmed_slice =
      base::TrimWhitespace(selected_slice, base::TRIM_ALL);
  return IsWithinSelectionLimits(trimmed_slice, limits) &&
         (trimmed_slice == expected_selected_text ||
          NormalizeSelectionForComparison(trimmed_slice) ==
              NormalizeSelectionForComparison(expected_selected_text));
}

void TextSelectionActionTabHelper::OnSurroundingTextReceived(
    uint64_t sequence_id,
    base::flat_set<SelectionCategory> eligible_categories,
    SelectionLimits limits,
    int max_surrounding_length,
    base::ScopedClosureRunner cancel_guard,
    const std::u16string& surrounding_text,
    uint32_t start_offset,
    uint32_t end_offset) {
  const auto* in_flight = std::get_if<InFlightState>(&sequence_state_);
  if (sequence_id != selection_sequence_id_ || !in_flight) {
    return;
  }

  if (!IsValidSurroundingText(in_flight->selection_text, surrounding_text,
                              start_offset, end_offset, limits,
                              max_surrounding_length)) {
    return;
  }

  TextSelectionService* service = GetService();
  if (!service) {
    return;
  }

  service->classifier().ClassifySelection(
      surrounding_text, gfx::Range(start_offset, end_offset),
      eligible_categories,
      /*default_region_code=*/"",
      base::BindOnce(&TextSelectionActionTabHelper::OnClassificationComplete,
                     weak_factory_.GetWeakPtr(), sequence_id,
                     std::move(cancel_guard)));
}

void TextSelectionActionTabHelper::OnClassificationComplete(
    uint64_t sequence_id,
    base::ScopedClosureRunner cancel_guard,
    std::optional<ClassifiedSelection> result) {
  auto* in_flight = std::get_if<InFlightState>(&sequence_state_);
  if (sequence_id != selection_sequence_id_ || !in_flight) {
    return;
  }

  std::optional<SelectionAction> primary_action;
  if (result.has_value() &&
      IsEligibleSelectionFrame(selected_document_.AsRenderFrameHostIfValid(),
                               web_contents()) &&
      !web_contents()->IsFocusedElementEditable()) {
    primary_action = BuildPrimaryAction(*result);
  }
  if (!primary_action.has_value()) {
    return;
  }

  cancel_guard.ReplaceClosure(base::DoNothing());
  std::u16string matched_text = std::move(in_flight->selection_text);
  sequence_state_.emplace<MatchedState>(std::move(*result),
                                        std::move(matched_text));
  NotifyClassificationComplete();
  TryShowActionUI(sequence_id, std::move(*primary_action));
}

void TextSelectionActionTabHelper::FinishInFlightClassification(
    uint64_t sequence_id) {
  if (sequence_id != selection_sequence_id_ ||
      !std::holds_alternative<InFlightState>(sequence_state_)) {
    return;
  }
  selected_document_ = content::WeakDocumentPtr();
  sequence_state_.emplace<IdleState>();
  NotifyClassificationComplete();
}

void TextSelectionActionTabHelper::NotifyClassificationComplete() {
  classification_complete_callbacks_.Notify();
}

bool TextSelectionActionTabHelper::CanShowActionUI() const {
  return presenter_ && web_contents() &&
         !web_contents()->IsFocusedElementEditable() && tab_->IsActivated() &&
         tab_->IsInNormalWindow() &&
         web_contents()->GetVisibility() == content::Visibility::VISIBLE &&
         !web_contents()->IsShowingContextMenu();
}

void TextSelectionActionTabHelper::TryShowActionUI(
    uint64_t sequence_id,
    std::optional<SelectionAction> prebuilt_action) {
  auto* matched = std::get_if<MatchedState>(&sequence_state_);
  if (sequence_id != selection_sequence_id_ || ui_dismissed_for_sequence_ ||
      !matched || !CanShowActionUI()) {
    return;
  }

  content::RenderFrameHost* selected_frame =
      selected_document_.AsRenderFrameHostIfValid();
  if (!IsEligibleSelectionFrame(selected_frame, web_contents()) ||
      !HasFocusedWidgetView(selected_frame)) {
    return;
  }

  // `GetTextSelectionBounds` returns global screen coordinates in DIPs.
  const std::optional<gfx::Rect> bounds_in_screen =
      selection_bounds_provider_
          ? selection_bounds_provider_.Run(selected_frame)
          : web_contents()->GetTextSelectionBounds(selected_frame);
  if (!bounds_in_screen.has_value() || bounds_in_screen->IsEmpty()) {
    if (matched->bounds_retry_count < kMaxBoundsRetries) {
      ++matched->bounds_retry_count;
      bounds_retry_timer_.Start(
          FROM_HERE, kBoundsRetryDelay,
          base::BindOnce(&TextSelectionActionTabHelper::TryShowActionUI,
                         weak_factory_.GetWeakPtr(), sequence_id,
                         std::nullopt));
    }
    return;
  }

  if (!prebuilt_action.has_value()) {
    prebuilt_action = BuildPrimaryAction(matched->selection);
    if (!prebuilt_action.has_value()) {
      ResetSelectionState();
      return;
    }
  }

  if (on_showing_ui_callback_) {
    base::WeakPtr<TextSelectionActionTabHelper> weak_this =
        weak_factory_.GetWeakPtr();
    on_showing_ui_callback_.Run();
    if (!weak_this || sequence_id != selection_sequence_id_ ||
        ui_dismissed_for_sequence_ || !CanShowActionUI()) {
      return;
    }
    matched = std::get_if<MatchedState>(&sequence_state_);
    selected_frame = selected_document_.AsRenderFrameHostIfValid();
    if (!matched || !IsEligibleSelectionFrame(selected_frame, web_contents()) ||
        !HasFocusedWidgetView(selected_frame)) {
      return;
    }
  }
  // Copy before calling `Show()` so a re-entrant mutation of `sequence_state_`
  // cannot invalidate the reference passed to `presenter_`.
  const ClassifiedSelection selection = matched->selection;
  is_ui_shown_ = true;
  presenter_->Show(*tab_, *selected_frame, *bounds_in_screen, *prebuilt_action,
                   selection);
}

void TextSelectionActionTabHelper::ResetSequenceState() {
  const bool was_in_flight =
      std::holds_alternative<InFlightState>(sequence_state_);
  ++selection_sequence_id_;
  ui_dismissed_for_sequence_ = false;
  sequence_state_.emplace<IdleState>();
  if (was_in_flight && !classification_complete_callbacks_.empty()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            &TextSelectionActionTabHelper::NotifyClassificationComplete,
            weak_factory_.GetWeakPtr()));
  }
}

void TextSelectionActionTabHelper::ResetSelectionState() {
  ClearGestureState();
  selected_document_ = content::WeakDocumentPtr();
  ResetSequenceState();
  HideUI();
}

}  // namespace text_selection
