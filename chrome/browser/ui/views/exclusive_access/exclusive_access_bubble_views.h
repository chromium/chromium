// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_BUBBLE_VIEWS_H_
#define CHROME_BROWSER_UI_VIEWS_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_BUBBLE_VIEWS_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_bubble_hide_callback.h"
#include "ui/gfx/animation/animation_delegate.h"
#include "ui/views/widget/widget_observer.h"

class ExclusiveAccessBubbleViewsContext;
namespace gfx {
class SlideAnimation;
}
namespace views {
class View;
class Widget;
}  // namespace views

namespace viz {
class FrameTimingDetails;
}

class SubtleNotificationView;

// ExclusiveAccessBubbleViews is shows a bubble informing users of fullscreen,
// keyboard lock, and pointer lock modes, with instructions for exiting.
class ExclusiveAccessBubbleViews : public ExclusiveAccessBubble,
                                   public gfx::AnimationDelegate,
                                   public views::WidgetObserver {
 public:
  ExclusiveAccessBubbleViews(
      ExclusiveAccessBubbleViewsContext* context,
      const ExclusiveAccessBubbleParams& params,
      ExclusiveAccessBubbleHideCallback first_hide_callback);

  ExclusiveAccessBubbleViews(const ExclusiveAccessBubbleViews&) = delete;
  ExclusiveAccessBubbleViews& operator=(const ExclusiveAccessBubbleViews&) =
      delete;

  ~ExclusiveAccessBubbleViews() override;

  void Update(const ExclusiveAccessBubbleParams& params,
              ExclusiveAccessBubbleHideCallback first_hide_callback);

  // Repositions |popup_| if it is visible.
  void RepositionIfVisible();

  // If popup is visible, hides |popup_| before the bubble automatically hides
  // itself.
  void HideImmediately();

  // Returns true if the popup is being shown (and not fully shown).
  bool IsShowing() const;

  // Returns whether the popup is visible.
  bool IsVisible() const;

  views::View* GetView();

  gfx::SlideAnimation* animation_for_test() { return animation_.get(); }

  static void set_skip_presentation_delay_for_testing(bool skip) {
    skip_presentation_delay_for_testing_ = skip;
  }

  static void set_simulate_gpu_hang_for_testing(bool simulate) {
    simulate_gpu_hang_for_testing_ = simulate;
  }

  // Simulates the browser window never being presented, e.g. because the
  // system compositor considers it hidden.
  static void set_simulate_unpresented_browser_window_for_testing(
      bool simulate) {
    simulate_unpresented_browser_window_for_testing_ = simulate;
  }

  // Simulates the browser window being presented for the first time.
  void SimulateBrowserWindowPresentedForTesting();

 private:
  // Updates |popup|'s bounds given |animation_| and |animated_attribute_|.
  void UpdateBounds();

  void UpdateViewContent(ExclusiveAccessBubbleType bubble_type);

  // Returns the desired rect for the popup window in screen coordinates.
  gfx::Rect GetPopupRect() const;

  // gfx::AnimationDelegate:
  void AnimationProgressed(const gfx::Animation* animation) override;
  void AnimationEnded(const gfx::Animation* animation) override;

  // ExclusiveAccessBubble:
  void Show() override;
  void Hide() override;
  void ShowAndStartTimers() override;

  // views::WidgetObserver:
  void OnWidgetDestroyed(views::Widget* widget) override;

  void RunHideCallbackIfNeeded(ExclusiveAccessBubbleHideReason reason);

  void RequestPresentationFeedback();
  void OnFirstPresentation(const viz::FrameTimingDetails& details);

  // Arms `presentation_watchdog_timer_` once the browser window is presented.
  void ArmPresentationWatchdog();
  void OnBrowserWindowPresented(const viz::FrameTimingDetails& details);
  void StartPresentationWatchdogTimer();
  void OnPresentationTimeout();

  const raw_ptr<ExclusiveAccessBubbleViewsContext> bubble_view_context_;

  raw_ptr<views::Widget> popup_;

  // Callback that runs the first time the bubble hides.
  ExclusiveAccessBubbleHideCallback first_hide_callback_;

  // Animation controlling showing/hiding of the exit bubble.
  std::unique_ptr<gfx::SlideAnimation> animation_;

  // The contents of the popup.
  raw_ptr<SubtleNotificationView> view_;
  std::u16string browser_fullscreen_exit_accelerator_;

  // Invalidated when the notification parameters change.
  std::optional<int> last_client_area_width_;

  // Whether the bubble was updated for a download while showing.
  bool notify_overridden_ = false;

  // If set, don't bother waiting for the compositor to present a frame with the
  // bubble visible.
  static bool skip_presentation_delay_for_testing_;

  // If set, simulates a GPU hang by never running the presentation callback.
  static bool simulate_gpu_hang_for_testing_;

  // If set, never request presentation feedback for the browser window.
  static bool simulate_unpresented_browser_window_for_testing_;

  // If set, will be called during the 'show' animation.
  base::OnceCallback<void(const viz::FrameTimingDetails&)> presentation_cb_;

  // True from when the bubble is shown until it is first presented.
  bool waiting_for_bubble_presentation_ = false;

  base::OneShotTimer presentation_watchdog_timer_;

  // Invalidated on hide or re-show so superseded compositor presentation
  // callbacks cannot arm `hide_timeout_` for a newer notice.
  base::WeakPtrFactory<ExclusiveAccessBubbleViews> presentation_weak_factory_{
      this};

  base::WeakPtrFactory<ExclusiveAccessBubbleViews> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_EXCLUSIVE_ACCESS_EXCLUSIVE_ACCESS_BUBBLE_VIEWS_H_
