// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PAGE_ACTION_PAGE_ACTION_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_PAGE_ACTION_PAGE_ACTION_VIEW_H_

#include <memory>
#include <optional>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/page_action/page_action_model_observer.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/browser/ui/views/page_action/anchored_message_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/actions/actions.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_variant.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget.h"

namespace page_actions {

class PageActionModelInterface;
struct PageActionViewParams;

// PageActionView is the view displaying the page action. There is one per
// browser, per page action.
class PageActionView : public IconLabelBubbleView,
                       public PageActionViewInterface,
                       public PageActionModelObserver,
                       public PageActionController::Delegate,
                       public AnchoredMessageBubbleView::Delegate {
  METADATA_HEADER(PageActionView, IconLabelBubbleView)
 public:
  PageActionView(actions::ActionItem* action_item,
                 const PageActionViewParams& params,
                 PageActionIconType type,
                 ui::ElementIdentifier element_identifier);
  PageActionView(const PageActionView&) = delete;
  PageActionView& operator=(const PageActionView&) = delete;
  ~PageActionView() override;

  // PageActionViewInterface:
  views::BubbleAnchor GetBubbleAnchor() override;
  std::u16string GetTooltipText() const override;
  std::u16string GetAccessibleName() const override;
  void SetVisible(bool visible) override;

  // Sets the controller for this view, and attaches this view in the
  // controller.
  void OnNewActiveController(PageActionController* controller);

  // As an alternative to OnNewActiveController(), just set the observed model.
  // TODO(crbug.com/388524315): Merge OnNewActiveController and this method.
  void SetModel(PageActionModelInterface* model);

  // Indicates whether this view is showing a suggestion chip.
  // A chip is considered showing even if it is mid-animation (i.e. while
  // expanding and collapsing).
  bool IsChipVisible() const;

  // Indicates whether this view is showing an anchored message. A message is
  // not considered showing while it animates out.
  bool IsAnchoredMessageVisible() const;

  // Returns whether this view is declared visible in its model.
  bool GetDeclaredVisible() const;

  // Returns whether this view is currently playing its visibility exit
  // animation.
  bool IsAnimatingOut() const;

  // Reports the chip visibility change state at the beginning of the animation.
  using ChipVisibilityChanged = base::RepeatingCallback<void(PageActionView*)>;
  base::CallbackListSubscription AddChipVisibilityChangedCallback(
      ChipVisibilityChanged callback);

  // Reports the anchored message visibility change state
  using AnchoredMessageVisibilityCallback =
      base::RepeatingCallback<void(PageActionView*)>;
  base::CallbackListSubscription AddAnchoredMessageVisibilityChangedCallback(
      AnchoredMessageVisibilityCallback callback);

  // Reports when the declared visibility changes in the model.
  using VisibilityChangedCallback =
      base::RepeatingCallback<void(PageActionView*)>;
  base::CallbackListSubscription AddVisibilityChangedCallback(
      VisibilityChangedCallback callback);

  // Reports when a visibility exit completes, or immediately when hidden
  // without animation.
  using AnimateOutFinishedCallback =
      base::RepeatingCallback<void(PageActionView*)>;
  base::CallbackListSubscription AddAnimateOutFinishedCallback(
      AnimateOutFinishedCallback callback);

  // PageActionController::Delegate:
  // Reports the chip visibility change state at the end of the animation.
  void SetIsChipShowingChangedCallback(
      IsChipShowingChangedCallback callback) override;
  void SetImageAnimationStartedCallback(
      ImageAnimationStartedCallback callback) override;
  void SetVisibilityAnimationStartedCallback(
      VisibilityAnimationStartedCallback callback) override;
  void SetAnchoredMessageCloseCallback(
      base::RepeatingClosure callback) override;
  void SetAnchoredMessageExpandCallback(
      base::RepeatingClosure callback) override;
  void SetAnchoredMessageCollapseCallback(
      base::RepeatingClosure callback) override;
  void SetClickCallback(
      base::RepeatingCallback<void(PageActionTrigger)> callback) override;
  void SetAnchoredMessageDowngradeCallback(
      base::RepeatingClosure callback) override;

  // PageActionModelObserver:
  void OnPageActionModelChanged(const PageActionModelInterface& model) override;
  void OnPageActionModelWillBeDeleted(
      const PageActionModelInterface& model) override;

  // IconLabelBubbleView:
  void ViewHierarchyChanged(
      const views::ViewHierarchyChangedDetails& details) override;
  void OnThemeChanged() override;
  void OnTouchUiChanged() override;
  void UpdateBorder() override;
  bool ShouldShowLabelAfterAnimation() const override;
  bool ShouldShowSeparator() const override;
  bool ShouldUpdateInkDropOnClickCanceled() const override;
  void NotifyClick(const ui::Event& event) override;
  views::ProposedLayout CalculateProposedLayout(
      const views::SizeBounds& size_bounds) const override;
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  gfx::Size GetMinimumSize() const override;
  bool IsBubbleShowing() const override;
  bool IsTriggerableEvent(const ui::Event& event) override;
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;
  void AnimationCanceled(const gfx::Animation* animation) override;

  // views::LayoutDelegate:
  void BeforeApplyLayout(const views::ProposedLayout& layout) override;

  // AnchoredMessageBubbleView::Delegate:
  void AnchoredMessageChipClick() override;
  void CloseAnchoredMessage() override;
  void AnchoredMessageExpanded() override;
  void AnchoredMessageCollapsed() override;

  actions::ActionId GetActionId() const;

  views::View* GetLabelForTesting();
  gfx::SlideAnimation& GetSlideAnimationForTesting();
  gfx::SlideAnimation& GetVisibilityAnimationForTesting();
  AnchoredMessageBubbleView* GetAnchoredMessageForTesting();
  SkColor GetForegroundColorForTesting() const { return GetForegroundColor(); }
  SkColor GetBackgroundColorForTesting() const { return GetBackgroundColor(); }

  // IconLabelBubbleView:
  gfx::RoundedCornersF GetCornerRadii() const override;
  void UpdateBackground() override;

  static PageActionPassKey PassKeyForTesting() { return PageActionPassKey(); }

 protected:
  static PageActionPassKey PassKey() { return PageActionPassKey(); }

  // IconLabelBubbleView:
  SkColor GetBackgroundColor() const override;
  SkColor GetForegroundColor() const override;
  std::optional<ui::ColorVariant> GetDisabledForegroundColor() const override;
  bool PaintedOnSolidBackground() const override;

 private:
  // The image associated with the `action_item_` size may be different from the
  // size needed for the location bar page action icon. Therefore, we should to
  // update the image size if needed.
  void UpdateIconImage();
  void UpdateTooltipText();

  void AnimateImage(const page_actions::PageActionAnimationParams& params,
                    SkColor icon_color);

  const gfx::Insets GetInsetsForNonVectorIcon() const;

  // Changes to label visibility indicate that the chip state of this page
  // action changed. This handler ensures the view is updated accordingly.
  void OnLabelVisibilityChanged();

  // Runs `is_chip_showing_changed_callback_` asynchronously to ensure that this
  // notification will happen after PageActionModel::NotifyChange().
  void NotifyIsChipShowingChange();

  void MaybeRecordCollapsedMetrics(int label_width);

  void OnAnchoredMessageWidgetClose(views::Widget::ClosedReason closed_reason);
  void OnAnchoredMessageClosed();
  void SetIsShowingBubble(bool showing);

  void UpdateAnchoredMessage(const PageActionModelInterface& model);
  void CreateAndShowAnchoredMessage(const PageActionModelInterface& model);

  void UpdateAnimationState(const PageActionModelInterface& model);
  void UpdateVisibility(const PageActionModelInterface& model);
  bool ShouldAnimateVisibility() const;
  int ScaleWidthForVisibilityAnimation(int width) const;
  void EnsureVisibilityAnimationLayer();
  void FinishVisibilityAnimation();
  void SetExitInputBlocked(bool blocked);
  void ResetVisibilityAnimation(double value);
  void HideImmediately();
  void NotifyAnimateOutFinished();
  void HandleSlideAndCrossfadeTransition(const PageActionModelInterface& model);
  void HandleSuggestionChipTransition(const PageActionModelInterface& model);
  void CloseWidgetDeferred(base::WeakPtr<views::Widget> widget_to_close);

  // Safe because the ActionItem tree is owned by BrowserActions (via
  // BrowserWindowFeatures), which is owned by Browser. PageActionView is owned
  // by BrowserView -> BrowserWindow, which Browser::~Browser() destroys before
  // BrowserWindowFeatures, ensuring `action_item_` outlives this view.
  const raw_ref<actions::ActionItem> action_item_;
  raw_ptr<PageActionController> current_controller_ = nullptr;
  base::ScopedObservation<PageActionModelInterface, PageActionModelObserver>
      observation_{this};

  // The view creates and holds the current controller's subscription to
  // ActionItem updates. This ensures that updates aren't unnecessarily
  // propagated to every tab's controller.
  base::CallbackListSubscription action_item_controller_subscription_;

  const int icon_size_;
  const gfx::Insets icon_insets_;

  // Subscription to changes in label visibility, used for updating properties
  // dependent on label visibility and notifying others of chip state changes.
  base::CallbackListSubscription label_visibility_changed_subscription_;

  // Client-provided callbacks for changes to chip state.
  base::RepeatingCallbackList<void(PageActionView*)>
      chip_visibility_changed_callbacks_;

  // Client-provided callbacks for changes to anchored message state.
  base::RepeatingCallbackList<void(PageActionView*)>
      anchored_message_visibility_changed_callbacks_;

  // Client-provided callbacks for changes to declared visibility.
  base::RepeatingCallbackList<void(PageActionView*)>
      visibility_changed_callbacks_;

  base::RepeatingCallbackList<void(PageActionView*)>
      animate_out_finished_callbacks_;

  // Used to notify when the chip state changes (expanded/hidden). The state is
  // only reported when there is not an ongoing animation. It's initialized to
  // base::DoNothing() for testing purpose.
  IsChipShowingChangedCallback is_chip_showing_changed_callback_ =
      base::DoNothing();

  // Client-provided callbacks for when image animation starts.
  ImageAnimationStartedCallback image_animation_started_callback_ =
      base::DoNothing();

  // Client-provided callback run when a pending visibility entrance is
  // consumed, whether or not the view animates it.
  VisibilityAnimationStartedCallback visibility_animation_started_callback_ =
      base::DoNothing();

  // The last "chip showing" state that was sent for a notification.
  std::optional<bool> last_notified_is_chip_showing_;

  PageActionIconType type_;
  bool chip_shown_metric_recorded_ = false;
  // Logical visibility. GetVisible() can be overridden by layouts/animations.
  bool declared_visible_ = false;
  // Ensures each hide notifies `animate_out_finished_callbacks_` at most once.
  bool is_shown_or_exiting_ = false;
  // Suppresses visibility and suggestion-chip slide animations during
  // `OnNewActiveController()`.
  bool suppress_animations_ = false;
  gfx::SlideAnimation visibility_animation_{this};

  // Used to record click event histogram. It's initialized to base::DoNothing()
  // for testing purpose.
  base::RepeatingCallback<void(PageActionTrigger)> click_callback_ =
      base::DoNothing();

  // If set, ensures this view is highlighted.
  std::optional<views::Button::ScopedAnchorHighlight> highlight_;

  base::RepeatingClosure anchored_message_close_callback_ = base::DoNothing();
  base::RepeatingClosure anchored_message_expand_callback_ = base::DoNothing();
  base::RepeatingClosure anchored_message_collapse_callback_ =
      base::DoNothing();
  base::RepeatingClosure anchored_message_downgrade_callback_ =
      base::DoNothing();

  // Declared after the callbacks above so the widget is destroyed first, since
  // destroying it can run them.
  raw_ptr<AnchoredMessageBubbleView> anchored_message_ = nullptr;
  std::unique_ptr<views::Widget> anchored_message_widget_;

  base::WeakPtrFactory<PageActionView> weak_factory_{this};
};

}  // namespace page_actions

#endif  // CHROME_BROWSER_UI_VIEWS_PAGE_ACTION_PAGE_ACTION_VIEW_H_
