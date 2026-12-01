// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_GLIC_TAB_STRIP_GLIC_ACTOR_TASK_ICON_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_GLIC_TAB_STRIP_GLIC_ACTOR_TASK_ICON_H_

#include <string>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/views/glic/glic_actor_task_icon.h"
#include "chrome/browser/ui/views/tabs/tab_strip_nudge_button.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/controls/button/menu_button_controller.h"

class BrowserWindowInterface;

namespace glic {

class TabStripGlicActorTaskIcon
    : public GlicActorTaskIcon<TabStripNudgeButton> {
  METADATA_HEADER(TabStripGlicActorTaskIcon, TabStripNudgeButton)

 public:
  // Supersedes `GlicActorTaskIcon`'s `AnimationMode` / `width_factor_` for the
  // tab strip button.
  enum class WidthState {
    kHidden,
    kIcon,
    kNudge,
  };

  explicit TabStripGlicActorTaskIcon(
      BrowserWindowInterface* browser_window_interface,
      PressedCallback pressed_callback,
      base::RepeatingClosure animation_done_callback = base::DoNothing());
  TabStripGlicActorTaskIcon(const TabStripGlicActorTaskIcon&) = delete;
  TabStripGlicActorTaskIcon& operator=(const TabStripGlicActorTaskIcon&) =
      delete;
  ~TabStripGlicActorTaskIcon() override;

  void AnimateToWidthState(WidthState new_state, bool animate = true);
  WidthState target_width_state() const { return target_width_state_; }
  bool IsAnimating() const { return width_animation_.is_animating(); }
  bool IsAnimatingEntryOrExit() const {
    return IsAnimating() && is_entry_or_exit_animation_;
  }

  // GlicActorTaskIcon<TabStripNudgeButton>:
  void SetSecondaryIcon(const gfx::VectorIcon& icon) override;
  void ShowNudgeLabel(const std::u16string& nudge_label) override;
  void SetTaskIconToDefault() override;

  // TabStripNudgeButton:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  bool GetIsShowingNudge() const override;
  void SetIsShowingNudge(bool is_showing) override;
  gfx::SlideAnimation* GetExpansionAnimationForTesting() override;
  float GetLabelOpacityForTesting() const;

  // Sets the task icon back to its default colors.
  void SetDefaultColors() override;

  // GetBoundsInScreen() gives a rect with some padding that extends beyond the
  // visible edges of the button. This function returns a rect without that
  // padding in order to anchor the ActorTaskListBubble on the edge of the
  // button.
  gfx::Rect GetAnchorBoundsInScreen() const override;

 private:
  class WidthAnimationDelegate : public views::AnimationDelegateViews {
   public:
    explicit WidthAnimationDelegate(TabStripGlicActorTaskIcon& icon);
    ~WidthAnimationDelegate() override;
    void AnimationProgressed(const gfx::Animation* animation) override;
    void AnimationEnded(const gfx::Animation* animation) override;
    void AnimationCanceled(const gfx::Animation* animation) override;

   private:
    const raw_ref<TabStripGlicActorTaskIcon> icon_;
  };

  void NotifyClick(const ui::Event& event) override;
  void ApplyPendingVisualState(WidthState state);
  gfx::Size GetTargetPreferredSize(
      WidthState state,
      const views::SizeBounds& available_size) const;
  void UpdateLabelOpacity();
  void HandleAnimationEnded();

  // Whether or not to use the same background as the alt icon, which may be
  // enabled as part of GlicEntrypointVariations. Should be kept in sync with
  // TapStripGlicButton::ShouldUseAltIcon.
  bool ShouldUseGlicButtonAltIconBackgroundColor();

  const raw_ptr<BrowserWindowInterface> browser_window_interface_;
  base::RepeatingClosure animation_done_callback_;
  WidthState target_width_state_ = WidthState::kHidden;
  raw_ptr<const gfx::VectorIcon> pending_icon_ = nullptr;
  raw_ptr<const gfx::VectorIcon> icon_state_icon_ = nullptr;
  std::u16string pending_nudge_label_;
  int start_width_ = 0;
  bool is_entry_or_exit_animation_ = false;
  bool is_resetting_animation_ = false;
  WidthAnimationDelegate width_animation_delegate_{*this};
  gfx::SlideAnimation width_animation_{&width_animation_delegate_};
};

}  // namespace glic

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_GLIC_TAB_STRIP_GLIC_ACTOR_TASK_ICON_H_
