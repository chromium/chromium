// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_BROWSER_UI_GLIC_SPLIT_BUTTON_DELEGATE_H_
#define CHROME_BROWSER_GLIC_BROWSER_UI_GLIC_SPLIT_BUTTON_DELEGATE_H_

#include <optional>
#include <string>

#include "chrome/browser/glic/browser_ui/activity_list_bubble/glic_activity_list_bubble_controller_delegate.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"

namespace glic {

// Details needed for showing a nudge.
struct NudgeParams {
  ~NudgeParams();
  NudgeParams(NudgeParams&&);
  NudgeParams& operator=(NudgeParams&&);

  explicit NudgeParams(std::string label);
  explicit NudgeParams(std::string label,
                       std::string anchored_message_text,
                       std::optional<std::string> prompt_suggestion);

  // Action label. This string appears on the clickable part of the nudge.
  std::string label;

  // Longer description, shown in the anchored message UI.
  std::string anchored_message_text;

  // Optional prompt to be filled in to Glic if the nudge is clicked.
  std::optional<std::string> prompt_suggestion;
};

// Delegate interface for the UI container that houses GlicButton and
// GlicActorTaskIcon.
class GlicSplitButtonDelegate
    : public GlicActivityListBubbleControllerDelegate {
 public:
  ~GlicSplitButtonDelegate() override;

  // Methods related to glic nudge.

  // Show the glic nudge.
  virtual void OnTriggerGlicNudgeUI(NudgeParams params);
  // Called when the glic nudge UI needs to be hidden.
  virtual void OnHideGlicNudgeUI();
  // Called when we want to check if the UI is currently showing.
  virtual bool GetIsShowingGlicNudge();

  // Methods related to secondary button visibility, nudge, highlight, and
  // activity list bubble.

  // Show the secondary button with no nudge text.
  virtual void ShowGlicSecondaryButton();

  // Hide the secondary button.
  virtual void HideGlicSecondaryButton();

  // Returns true if the secondary button is showing with nudge text.
  virtual bool GetIsShowingGlicSecondaryNudge();

  // Update the secondary nudge label.
  virtual void SetGlicSecondaryNudgeLabel(const std::u16string& nudge_label);

  // Show the secondary nudge with text.
  virtual void TriggerGlicSecondaryNudge(const std::u16string& nudge_label);

  // Update the secondary button "pressed state".
  virtual void SetGlicSecondaryButtonPressedState(bool pressed);

  // Update the secondary split button UI state.
  virtual void UpdateGlicSplitButtonUi(const GlicSplitButtonUiState& state);

  // Whether the glic button can play the Wayfinding cue.
  virtual bool CanPlayGlicWayfindingCue() const;
  // Keeps the button's Gemini-open look while Wayfinding waits for its tip to
  // decide.
  virtual void SetHoldingGlicWayfindingOpenLook(bool hold);
  // Briefly draws attention to the glic button.
  virtual void PlayGlicWayfindingCue();

  // GlicActivityListBubbleControllerDelegate:
  void ShowActivityListBubble() override;
  void UpdateActivityListBubble() override;
  void CloseActivityListBubble() override;
  bool IsActivityListBubbleShowing() override;

  // Methods related to glic button visibility and glic panel visibility

  // Set the show state of the button
  virtual void SetGlicShowState(bool show);

  // Update the button when glic panel shows or hides.
  virtual void SetGlicPanelIsOpen(bool open);
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_BROWSER_UI_GLIC_SPLIT_BUTTON_DELEGATE_H_
