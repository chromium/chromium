// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_ACTUATION_OVERLAY_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_ACTUATION_OVERLAY_VIEW_H_

#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/gfx/animation/throb_animation.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"
#include "ui/views/view_targeter_delegate.h"
#include "ui/views/view_tracker.h"

class BrowserWindowInterface;

namespace blink {
class WebInputEvent;
}  // namespace blink

namespace views {
class MdTextButton;
class WebView;
}  // namespace views

namespace agents {

// Content-area overlay rendered over `ContentsWebView` while an agent task is
// actively actuating (or user-paused on) the displayed tab.
//
// - `kWorking`: paints a pulsing gradient border and subtle translucent scrim,
//   blocks page input via `WebContents::IgnoreInputEvents`, and floats a
//   "Take over task" pill at top center.
// - `kPausedByUser`: hides the border and scrim, passes pointer events outside
//   the floating pill through to the page, and switches the pill to "Give task
//   back".
// - `kIdle`, `kReading`, `kPausedByAgent`: releases any input lock, stops
//   animations, and hides itself.
//
// When `prefs::kAgentsShowActuationOverlay` is disabled, `kWorking` tabs stay
// unlocked with the overlay hidden; tabs already in `kPausedByUser` keep
// showing the "Give task back" pill so they can still be resumed.
class AgentActuationOverlayView : public views::View,
                                  public views::ViewTargeterDelegate,
                                  public views::AnimationDelegateViews,
                                  public AgentService::Observer,
                                  public TabStripModelObserver {
  METADATA_HEADER(AgentActuationOverlayView, views::View)

 public:
  // `browser` and `contents_view` may be null (for example, in unit tests).
  // If non-null, `browser` must outlive this view; `contents_view` destruction
  // is tracked safely via `views::ViewTracker`.
  AgentActuationOverlayView(BrowserWindowInterface* browser,
                            views::WebView* contents_view);
  AgentActuationOverlayView(const AgentActuationOverlayView&) = delete;
  AgentActuationOverlayView& operator=(const AgentActuationOverlayView&) =
      delete;
  ~AgentActuationOverlayView() override;

  // Returns whether `event` should bypass the overlay's page input block
  // (admits debugger-injected events from WebDriver BiDi / CDP while blocking
  // OS user input).
  static bool ShouldAllowWebInputEvent(const blink::WebInputEvent& event);

  void SetRoundedCorners(const gfx::RoundedCornersF& radii);

  // Refreshes the displayed state for the `WebContents` currently hosted in
  // `contents_view_tracker_`, or for an explicit test tab binding.
  void RefreshForCurrentTab();

  // Binds this overlay to a specific service/tab/WebContents in unit tests.
  void BindForTesting(AgentService* service,
                      tabs::TabHandle tab,
                      content::WebContents* web_contents);

  views::MdTextButton* handoff_button_for_testing() { return handoff_button_; }
  bool is_pulsing_for_testing() const {
    return pulse_animation_.is_animating();
  }

  // views::View:
  void Layout(PassKey) override;
  void OnPaint(gfx::Canvas* canvas) override;
  void AddedToWidget() override;
  void RemovedFromWidget() override;
  void VisibilityChanged(views::View* starting_from, bool is_visible) override;
  void OnThemeChanged() override;

  // views::ViewTargeterDelegate:
  bool DoesIntersectRect(const views::View* target,
                         const gfx::Rect& rect) const override;

  // views::AnimationDelegateViews:
  void AnimationProgressed(const gfx::Animation* animation) override;

  // AgentService::Observer:
  void OnAgentsChanged() override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

 private:
  void OnHandoffButtonPressed();
  void OnWebContentsDetached();
  void OnContentsViewDeleting();
  void UpdatePulseAnimation();
  void ApplyActivityState(TabActivityState state,
                          bool input_locked,
                          content::WebContents* target_contents);
  void ReleaseInputBlock();
  std::pair<tabs::TabHandle, content::WebContents*> ResolveTargetTab();

  const raw_ptr<BrowserWindowInterface> browser_;
  const bool tracks_contents_view_;
  views::ViewTracker contents_view_tracker_;
  std::optional<views::View::FocusBehavior> saved_contents_focus_behavior_;
  raw_ptr<AgentService> agent_service_ = nullptr;
  raw_ptr<views::MdTextButton> handoff_button_ = nullptr;

  bool has_test_binding_ = false;
  tabs::TabHandle bound_tab_ = tabs::TabHandle::Null();
  base::WeakPtr<content::WebContents> bound_web_contents_;
  base::WeakPtr<content::WebContents> ignored_web_contents_;

  TabActivityState state_ = TabActivityState::kIdle;
  bool input_locked_ = true;
  gfx::RoundedCornersF rounded_corners_;
  gfx::ThrobAnimation pulse_animation_{this};
  std::optional<content::WebContents::ScopedIgnoreInputEvents>
      scoped_ignore_input_events_;

  base::ScopedObservation<AgentService, AgentService::Observer>
      agent_service_observation_{this};
  PrefChangeRegistrar pref_change_registrar_;
  base::CallbackListSubscription web_contents_attached_subscription_;
  base::CallbackListSubscription web_contents_detached_subscription_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_ACTUATION_OVERLAY_VIEW_H_
