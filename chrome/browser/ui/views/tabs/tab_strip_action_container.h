// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_TAB_STRIP_ACTION_CONTAINER_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_TAB_STRIP_ACTION_CONTAINER_H_

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_delegate.h"
#include "chrome/browser/ui/views/glic/glic_button_interface.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_actor_task_icon.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/common/buildflags.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/view.h"

namespace agents {
class AgentToolbarButtonsContainer;
}  // namespace agents
namespace gfx {
class Insets;
}
namespace glic {
class TabStripGlicActorTaskIcon;
class GlicSplitButtonController;
class GlicActivityListBubble;
}  // namespace glic
class BrowserWindowInterface;
class GlicAndActorButtonsContainer;
class ScopedTabStripModalUI;

enum class LockedExpansionMode {
  kNone = 0,
  kWillShow,
  kWillHide,
};

class TabStripActionContainer : public views::View,
                                public views::MouseWatcherListener,
                                public glic::GlicSplitButtonDelegate {
  METADATA_HEADER(TabStripActionContainer, views::View)

 public:
  explicit TabStripActionContainer(
      BrowserWindowInterface* browser_window_interface);
  TabStripActionContainer(const TabStripActionContainer&) = delete;
  TabStripActionContainer& operator=(const TabStripActionContainer&) = delete;
  ~TabStripActionContainer() override;

  views::LabelButton* GetGlicButtonForTesting() { return glic_button_; }
  views::Separator* GetSeparatorForTesting() { return separator_; }
  agents::AgentToolbarButtonsContainer* agent_buttons_container() {
    return agent_buttons_container_;
  }

  // Disables mouse-hover expansion locking for testing while the returned
  // object is alive.
  [[nodiscard]] static base::AutoReset<bool> DisableHoverLockForTesting();

  glic::TabStripGlicActorTaskIcon* glic_secondary_button() {
    return glic_secondary_button_;
  }

  // views::View:
  void AddedToWidget() override;
  void ChildVisibilityChanged(views::View* child) override;
  void OnThemeChanged() override;
  void OnDeviceScaleFactorChanged(float old_device_scale_factor,
                                  float new_device_scale_factor) override;

  // views::MouseWatcherListener:
  void MouseMovedOutOfHost() override;

  // GlicSplitButtonDelegate:
  void SetGlicShowState(bool show) override;
  void SetGlicPanelIsOpen(bool open) override;
  void OnTriggerGlicNudgeUI(glic::NudgeParams params) override;
  void OnHideGlicNudgeUI() override;
  bool GetIsShowingGlicNudge() override;
  void ShowGlicSecondaryButton() override;
  void HideGlicSecondaryButton() override;
  bool GetIsShowingGlicSecondaryNudge() override;
  void SetGlicSecondaryNudgeLabel(const std::u16string& nudge_label) override;
  void TriggerGlicSecondaryNudge(const std::u16string& nudge_label) override;
  void SetGlicSecondaryButtonPressedState(bool pressed) override;
  void UpdateGlicSplitButtonUi(
      const glic::GlicSplitButtonUiState& state) override;
  bool CanPlayGlicWayfindingCue() const override;
  void SetHoldingGlicWayfindingOpenLook(bool hold) override;
  void PlayGlicWayfindingCue() override;
  void ShowActivityListBubble() override;
  void UpdateActivityListBubble() override;
  void CloseActivityListBubble() override;
  bool IsActivityListBubbleShowing() override;

  views::FlexLayoutView* glic_actor_button_container();
  void ShowGlicSecondaryNudge(const std::u16string& nudge_label);

  void UpdateButtonBorders(gfx::Insets button_insets);

  // Returns the width to reserve in the horizontal tab strip's right grab
  // handle when `kGlicHorizontalTabToolbarButtonWhitespace` is enabled with
  // `reserve_space=true` and the Gemini button would otherwise be shown in the
  // tab strip.
  int reserved_glic_width() const { return reserved_glic_width_; }

  base::CallbackListSubscription RegisterReservedGlicWidthChangedCallback(
      base::RepeatingCallback<void(int)> callback);

 private:
  friend class TabStripActionContainerBrowserTest;

  void ShowTabStripNudge(TabStripNudgeButton* button);
  void HideTabStripNudge(TabStripNudgeButton* button);

  // Update the expansion mode to be executed once the mouse is no longer over
  // the nudge.
  void SetLockedExpansionMode(LockedExpansionMode mode,
                              TabStripNudgeButton* button);

  std::unique_ptr<glic::TabStripGlicButton> CreateGlicButton();
  void OnGlicButtonClicked();
  void OnGlicButtonDismissed();
  void OnGlicButtonAnimationEnded();

  std::unique_ptr<glic::TabStripGlicActorTaskIcon> CreateGlicSecondaryButton();
  void OnGlicSecondaryButtonClicked();
  void OnGlicSecondaryButtonAnimationEnded();

  // TODO(crbug.com/431015299): Clean up when GlicButton and GlicActorTaskIcon
  // have been combined.
  // Container to store the GlicButton and GlicActorTaskIcon when a task is
  // active.
  // Adds a toggle-like background.
  std::unique_ptr<GlicAndActorButtonsContainer>
  CreateGlicActorButtonContainer();
  // Update the Glic and GlicActor button borders when showing or hiding the
  // task icon container.
  void UpdateGlicActorButtonContainerBorders();

  // Updates borders and outer margins of the agent buttons container to match
  // `glic_button_` spacing whether or not `glic_button_` is visible.
  void UpdateAgentButtonsContainerBorders();

  // View where, if the mouse is currently over its bounds, the expansion state
  // will not change. Changes will be staged until after the mouse exits the
  // bounds of this View.
  raw_ptr<View> locked_expansion_view_ = nullptr;

  // MouseWatcher is used to lock and unlock the expansion state of this
  // container.
  std::unique_ptr<views::MouseWatcher> mouse_watcher_;

  void ExecuteShowTabStripNudge(TabStripNudgeButton* button);
  void ExecuteHideTabStripNudge(TabStripNudgeButton* button);

  bool CanAnimateSecondaryButton() const;
  bool IsSecondaryButtonInNudgeState() const;
  void AttachGlicSecondaryButton();
  void AnimateSecondaryButton(
      glic::TabStripGlicActorTaskIcon::WidthState state);
  void UpdateModalUiLock();
  void ClearLockedExpansionForSecondaryButton();

  // Helper to handles teardown logic when the secondary button is fully gone.
  void FinalizeHideGlicSecondaryButton();

  // Returns true if `glic_button_` and `glic_secondary_button_` are currently
  // grouped in `glic_actor_button_container_`.
  bool IsShowingGlicSecondaryButton() const;

  // Update visibility of glic secondary button
  void UpdateGlicSecondaryButtonVisibility(bool should_show);

  // Update visibility of glic button and action container
  void UpdateGlicButtonVisibility();

  // Update visibility of separator.
  void UpdateSeparatorVisibility();

  int CalculateReservedGlicWidth() const;
  void UpdateReservedGlicWidth();

  bool should_show_glic_button_ = false;
  int reserved_glic_width_ = 0;
  base::RepeatingCallbackList<void(int)> reserved_glic_width_changed_callbacks_;

  // The button currently holding the lock to be shown/hidden.
  raw_ptr<TabStripNudgeButton> locked_expansion_button_ = nullptr;

  raw_ptr<views::Separator> separator_ = nullptr;

  raw_ptr<agents::AgentToolbarButtonsContainer> agent_buttons_container_ =
      nullptr;
  raw_ptr<GlicAndActorButtonsContainer> glic_actor_button_container_ = nullptr;
  raw_ptr<glic::TabStripGlicButton> glic_button_ = nullptr;
  raw_ptr<glic::TabStripGlicActorTaskIcon> glic_secondary_button_ = nullptr;

  const raw_ptr<BrowserWindowInterface> browser_window_interface_ = nullptr;
  base::WeakPtr<glic::GlicSplitButtonController> glic_split_button_controller_;

  // When locked, the container is unable to change its expanded state.
  // Changes will be staged until after this is unlocked.
  LockedExpansionMode locked_expansion_mode_ = LockedExpansionMode::kNone;

  // Prevents other features from showing tabstrip-modal UI.
  std::unique_ptr<ScopedTabStripModalUI> scoped_tab_strip_modal_ui_;

  std::unique_ptr<glic::GlicActivityListBubble> activity_list_bubble_;

  // Border insets as passed down from the HorizontalTabStripRegionView, used to
  // update button view borders.
  gfx::Insets border_insets_;

  base::WeakPtrFactory<TabStripActionContainer> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_TAB_STRIP_ACTION_CONTAINER_H_
