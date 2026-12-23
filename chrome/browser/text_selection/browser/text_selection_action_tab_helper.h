// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_ACTION_TAB_HELPER_H_
#define CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_ACTION_TAB_HELPER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "base/callback_list.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/scoped_multi_source_observation.h"
#include "base/timer/timer.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace base {
class ScopedClosureRunner;
}  // namespace base

namespace blink {
class WebInputEvent;
}  // namespace blink

namespace content {
class NavigationHandle;
class Page;
class WebContents;
struct DropData;
}  // namespace content

namespace text_selection {

class TextSelectionService;
struct SelectionAction;

// Per-tab coordinator owned by `tabs::TabFeatures` that watches completed
// webpage text selections, enforces tab/frame/length/blocklist gates, queries
// Blink for surrounding text, runs on-device classification via
// `TextSelectionService`, and drives `SelectionActionPresenter` while
// coexisting with `GlicSelectionObserver`.
class TextSelectionActionTabHelper
    : public content::WebContentsObserver,
      public content::RenderWidgetHost::InputEventObserver,
      public content::RenderWidgetHostObserver {
 public:
  DECLARE_USER_DATA(TextSelectionActionTabHelper);

  using SelectionBoundsProvider =
      base::RepeatingCallback<std::optional<gfx::Rect>(
          content::RenderFrameHost*)>;

  static TextSelectionActionTabHelper* From(tabs::TabInterface* tab);

  // Callers owning this helper in `tabs::TabFeatures` must destroy the old
  // instance before constructing a replacement inside `WillDiscardContents()`,
  // because this helper binds `ScopedUnownedUserData` on `tab` and observes
  // only the supplied `web_contents`.
  TextSelectionActionTabHelper(
      tabs::TabInterface& tab,
      content::WebContents* web_contents,
      base::RepeatingClosure on_showing_ui_callback,
      std::unique_ptr<SelectionActionPresenter> presenter = nullptr);
  TextSelectionActionTabHelper(const TextSelectionActionTabHelper&) = delete;
  TextSelectionActionTabHelper& operator=(const TextSelectionActionTabHelper&) =
      delete;
  ~TextSelectionActionTabHelper() override;

  // Returns the latest active classified entity for the current selection, if
  // any. Preserved across right-click so context menus can inspect it.
  base::optional_ref<const ClassifiedSelection> GetCurrentMatch() const;

  // Returns true if a UI presenter is wired into this helper.
  bool HasPresenter() const { return presenter_ != nullptr; }

  // Returns true if the current active or in-flight selection belongs to
  // `render_frame_host`.
  bool MatchesSelectedDocument(
      const content::RenderFrameHost& render_frame_host) const;

  // Returns true when this helper currently holds a classified entity matching
  // `selected_text` (compared after cross-IPC NBSP/newline/whitespace
  // normalization).
  bool HasActiveEntityForSelection(std::u16string_view selected_text) const;

  // Returns true while surrounding-text lookup or classification is still in
  // flight (or queued on the UI thread) for `selected_text` (compared after
  // cross-IPC NBSP/newline/whitespace normalization).
  bool IsClassificationInFlightForSelection(
      std::u16string_view selected_text) const;

  // Registers a callback invoked whenever an in-flight classification attempt
  // finishes (whether it matched an entity or not) or is canceled by a reset
  // (posted asynchronously on reset to avoid observer re-entrancy). Used by
  // coexisting UI surfaces such as `GlicSelectionObserver` and the context-menu
  // observer. Subscribers must not synchronously destroy this helper or its
  // owning tab.
  base::CallbackListSubscription RegisterClassificationCompleteCallback(
      base::RepeatingClosure callback);

  // Hides any visible action UI and suppresses showing it for the current
  // selection sequence while keeping the active match intact.
  void DismissUIForCurrentSelection();

  void SetPresenterForTesting(
      std::unique_ptr<SelectionActionPresenter> presenter);

  void SetSelectionBoundsProviderForTesting(SelectionBoundsProvider provider);

 private:
  struct SelectionLimits {
    size_t min_chars = 1;
    size_t max_chars = 1;
    int max_lines = 1;
  };
  struct IdleState {};
  struct InFlightState {
    std::u16string selection_text;
  };
  struct MatchedState {
    MatchedState(ClassifiedSelection selection, std::u16string selection_text);
    MatchedState(MatchedState&&) noexcept;
    MatchedState& operator=(MatchedState&&) noexcept;
    ~MatchedState();

    ClassifiedSelection selection;
    std::u16string selection_text;
    int bounds_retry_count = 0;
  };
  using SequenceState = std::variant<IdleState, InFlightState, MatchedState>;
  struct ClassificationRequest {
    ClassificationRequest(content::RenderFrameHost* selected_frame,
                          base::flat_set<SelectionCategory> eligible_categories,
                          SelectionLimits limits,
                          int max_surrounding_length);
    ClassificationRequest(ClassificationRequest&&) noexcept;
    ClassificationRequest& operator=(ClassificationRequest&&) noexcept;
    ~ClassificationRequest();

    raw_ptr<content::RenderFrameHost> selected_frame;
    base::flat_set<SelectionCategory> eligible_categories;
    SelectionLimits limits;
    int max_surrounding_length = 0;
  };

  // content::WebContentsObserver:
  void OnTextSelectionChanged(content::RenderFrameHost* render_frame_host,
                              std::u16string_view selected_text) override;
  void RenderFrameCreated(content::RenderFrameHost* render_frame_host) override;
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void RenderFrameHostStateChanged(
      content::RenderFrameHost* render_frame_host,
      content::RenderFrameHost::LifecycleState old_state,
      content::RenderFrameHost::LifecycleState new_state) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void PrimaryPageChanged(content::Page& page) override;
  void PrimaryMainFrameWasResized(bool width_changed) override;
  void OnVisibilityChanged(content::Visibility visibility) override;
  void OnWebContentsLostFocus(
      content::RenderWidgetHost* render_widget_host) override;
  void DidStartDrag(content::RenderFrameHost* source_rfh,
                    const content::DropData& drop_data) override;

  // content::RenderWidgetHost::InputEventObserver:
  void OnInputEvent(
      const content::RenderWidgetHost& host,
      const blink::WebInputEvent& event,
      content::RenderWidgetHost::InputEventObserver::InputEventSource source)
      override;

  // content::RenderWidgetHostObserver:
  void RenderWidgetHostDestroyed(
      content::RenderWidgetHost* widget_host) override;

  void ObserveRenderWidgetHost(content::RenderFrameHost* render_frame_host);
  void OnTabWillDeactivate(tabs::TabInterface* tab);
  void OnTabWillDetach(tabs::TabInterface* tab,
                       tabs::TabInterface::DetachReason reason);

  TextSelectionService* GetService() const;
  std::optional<SelectionAction> BuildPrimaryAction(
      const ClassifiedSelection& selection) const;

  void HandlePointerDown(const content::RenderWidgetHost& host,
                         bool is_left_non_context_click);
  void BeginPointerSelection(const content::RenderWidgetHost& host);
  void EndPointerSelection();
  void ClearGestureState();
  void ClearPendingSelection();
  void CompleteSelectionIfUnprocessed();
  uint64_t BeginInFlightClassification();
  void HideUI();
  void PostHideUIForCurrentSequence();
  void PostDismissUIForCurrentSequence();
  void HideUIForSequence(uint64_t expected_sequence_id);
  void StartClassificationForSequence(uint64_t expected_sequence_id);
  void DispatchClassificationRequest(uint64_t sequence_id,
                                     ClassificationRequest request);
  std::optional<ClassificationRequest> BuildClassificationRequest(
      std::u16string_view selection_text) const;
  bool IsValidSurroundingText(std::u16string_view expected_selected_text,
                              std::u16string_view surrounding_text,
                              uint32_t start_offset,
                              uint32_t end_offset,
                              const SelectionLimits& limits,
                              int max_surrounding_length) const;
  void OnSurroundingTextReceived(
      uint64_t sequence_id,
      base::flat_set<SelectionCategory> eligible_categories,
      SelectionLimits limits,
      int max_surrounding_length,
      base::ScopedClosureRunner cancel_guard,
      const std::u16string& surrounding_text,
      uint32_t start_offset,
      uint32_t end_offset);
  void OnClassificationComplete(uint64_t sequence_id,
                                base::ScopedClosureRunner cancel_guard,
                                std::optional<ClassifiedSelection> result);
  void FinishInFlightClassification(uint64_t sequence_id);
  void NotifyClassificationComplete();
  bool CanShowActionUI() const;
  void TryShowActionUI(uint64_t sequence_id,
                       std::optional<SelectionAction> prebuilt_action);
  void ResetSequenceState();
  void ResetSelectionState();

  static SelectionLimits ReadSelectionLimits();
  static bool IsWithinSelectionLimits(std::u16string_view text,
                                      const SelectionLimits& limits);

  const raw_ref<tabs::TabInterface> tab_;
  base::RepeatingClosure on_showing_ui_callback_;
  std::unique_ptr<SelectionActionPresenter> presenter_;
  SelectionBoundsProvider selection_bounds_provider_;

  base::ScopedMultiSourceObservation<
      content::RenderWidgetHost,
      content::RenderWidgetHost::InputEventObserver>
      input_event_observations_{this};
  base::ScopedMultiSourceObservation<content::RenderWidgetHost,
                                     content::RenderWidgetHostObserver>
      rwh_observations_{this};

  base::CallbackListSubscription tab_will_deactivate_subscription_;
  base::CallbackListSubscription tab_will_detach_subscription_;

  bool is_selecting_ = false;
  bool is_key_selection_ = false;
  raw_ptr<const content::RenderWidgetHost> active_input_rwh_ = nullptr;
  bool has_unprocessed_selection_ = false;
  std::u16string pending_selection_text_;
  content::WeakDocumentPtr selected_document_;

  uint64_t selection_sequence_id_ = 0;
  bool ui_dismissed_for_sequence_ = false;
  bool is_ui_shown_ = false;
  SequenceState sequence_state_;
  base::RepeatingClosureList classification_complete_callbacks_;

  base::OneShotTimer bounds_retry_timer_;
  gfx::Size last_web_contents_size_;

  ui::ScopedUnownedUserData<TextSelectionActionTabHelper>
      scoped_unowned_user_data_;
  base::WeakPtrFactory<TextSelectionActionTabHelper> weak_factory_{this};
};

}  // namespace text_selection

#endif  // CHROME_BROWSER_TEXT_SELECTION_BROWSER_TEXT_SELECTION_ACTION_TAB_HELPER_H_
