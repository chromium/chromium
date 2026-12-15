// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TAB_STRIP_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TAB_STRIP_BUTTON_H_

#include <optional>

#include "chrome/browser/ui/views/agents/agent_button_base.h"
#include "chrome/browser/ui/views/tabs/tab_strip_control_button.h"
#include "ui/base/metadata/metadata_header_macros.h"

class BrowserWindowInterface;

namespace agents {

struct Agent;
class AgentToolbarButtonsContainer;

// Tab strip entry point for a single agent, styled to match TabStripGlicButton
// when Gemini is hosted in the horizontal tab strip.
class AgentTabStripButton : public TabStripControlButton,
                            public AgentButtonBase {
  METADATA_HEADER(AgentTabStripButton, TabStripControlButton)

 public:
  AgentTabStripButton(BrowserWindowInterface* browser,
                      const Agent& agent,
                      AgentToolbarButtonsContainer& container);
  AgentTabStripButton(const AgentTabStripButton&) = delete;
  AgentTabStripButton& operator=(const AgentTabStripButton&) = delete;
  ~AgentTabStripButton() override;

  // AgentButtonBase:
  void UpdateButtonBorder(const gfx::Insets& border_insets) override;
  views::LabelButton* GetLabelButton() override;

  // TabStripControlButton:
  int GetCornerRadius() const override;
  void UpdateIcon() override;
  void UpdateColors() override;
  void Layout(PassKey) override;
  void AddedToWidget() override;
  void OnThemeChanged() override;
  void OnMouseEntered(const ui::MouseEvent& event) override;
  void OnMouseExited(const ui::MouseEvent& event) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;

 protected:
  // TabStripControlButton:
  void NotifyClick(const ui::Event& event) override;

 private:
  // AgentButtonBase:
  void UpdateAgentIcon() override;
  gfx::Rect GetStatusOverlayBounds() const override;
  ui::ColorId GetStatusOverlayHaloColorId() override;

  void ButtonPressed(const ui::Event& event);
  bool ShouldApplyCustomThemeFallback() const;
  void ApplyThemeColorIds();

  std::optional<bool> using_custom_theme_fallback_;
  bool suppress_color_updates_ = false;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TAB_STRIP_BUTTON_H_
