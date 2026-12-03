// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"

class BrowserWindowInterface;

namespace views {
class BubbleDialogDelegate;
class View;
class Widget;
}  // namespace views

namespace context_hub {

class SkillRecordingHudView;
class SkillRecordingService;

// Owns the floating HUD `views::Widget` and its `views::BubbleDialogDelegate`
// under `CLIENT_OWNS_WIDGET` ownership, destroying `widget_` before
// `delegate_`.
class SkillRecordingHud {
 public:
  // Resolves the viewport container view to anchor the HUD pill within
  // `browser`, or returns `nullptr` if unavailable.
  static views::View* GetAnchorViewForBrowser(BrowserWindowInterface* browser);

  // Creates the floating HUD pill anchored to `anchor_view` without showing it
  // yet. Callers should store the returned `SkillRecordingHud` before calling
  // `Show()` so any synchronous close triggered during `Show()` can be matched
  // against the stored handle. `on_done_clicked` must be non-null and is
  // invoked when the user clicks the "Done" button. `service` may be null; if
  // non-null, it is observed for live audio waveform and mute state updates.
  // If `on_closed` is non-null, it is registered via `MakeCloseSynchronous()`
  // before `Show()` is called. Returns `nullptr` if `anchor_view`, its widget,
  // or its native view is unavailable or closing.
  static std::unique_ptr<SkillRecordingHud> Create(
      views::View* anchor_view,
      base::RepeatingClosure on_done_clicked,
      SkillRecordingService* service = nullptr,
      base::OnceCallback<void(SkillRecordingHud*)> on_closed = {});

  SkillRecordingHud(const SkillRecordingHud&) = delete;
  SkillRecordingHud& operator=(const SkillRecordingHud&) = delete;
  ~SkillRecordingHud();

  // Shows the HUD widget without activating it.
  void Show();

  // Detaches the bubble from its anchor and hides `widget_` prior to deferred
  // destruction.
  void Hide();

  views::Widget* widget_for_testing() { return widget_.get(); }
  SkillRecordingHudView* view_for_testing() { return hud_view_; }
  views::View* anchor_view();
  const views::Widget* initial_anchor_widget() const;

 private:
  // `delegate`, `widget`, and `initial_anchor_widget` must be non-null.
  // `hud_view` must be owned by `widget`'s `RootView` (or be `nullptr`).
  SkillRecordingHud(std::unique_ptr<views::BubbleDialogDelegate> delegate,
                    std::unique_ptr<views::Widget> widget,
                    SkillRecordingHudView* hud_view,
                    views::Widget* initial_anchor_widget);

  std::unique_ptr<views::BubbleDialogDelegate> delegate_;
  std::unique_ptr<views::Widget> widget_;
  // Owned by `widget_`'s `RootView`; destroyed before `widget_` via reverse
  // member destruction order.
  raw_ptr<SkillRecordingHudView> hud_view_ = nullptr;
  base::WeakPtr<views::Widget> initial_anchor_widget_;
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_H_
