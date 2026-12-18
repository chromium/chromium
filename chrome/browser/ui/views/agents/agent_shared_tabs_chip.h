// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_CHIP_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_CHIP_H_

#include <cstddef>
#include <memory>
#include <string_view>

#include "base/functional/callback.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/menu_button_controller.h"

namespace agents {

// Pure pill-shaped chip button shown in an agent co-browse side panel header
// indicating how many tabs are shared with the pane's active conversation
// (including "0 tabs" when none are shared). Driven by
// `AgentSharedTabsController`.
class AgentSharedTabsChip : public views::MdTextButton {
  METADATA_HEADER(AgentSharedTabsChip, views::MdTextButton)

 public:
  AgentSharedTabsChip();
  AgentSharedTabsChip(const AgentSharedTabsChip&) = delete;
  AgentSharedTabsChip& operator=(const AgentSharedTabsChip&) = delete;
  ~AgentSharedTabsChip() override;

  // Sets the callback invoked when the chip is pressed. Use this instead of
  // `views::Button::SetCallback()`, which is ignored while
  // `views::MenuButtonController` is installed.
  void SetPressedCallback(base::RepeatingClosure on_pressed);

  // Updates the chip's label, tooltip, and accessible name.
  void Update(size_t shared_tab_count, std::u16string_view agent_title);

  // Reflects whether the anchored shared-tabs bubble is currently open in the
  // chip's accessibility state.
  void SetBubbleOpen(bool open);

  // Acquires a pressed lock on the underlying `MenuButtonController` so the
  // chip stays visually pressed while its bubble is open and suppresses
  // immediate re-open on deactivation clicks.
  std::unique_ptr<views::MenuButtonController::PressedLock> TakePressedLock();

 private:
  void OnPressed();

  base::RepeatingClosure on_pressed_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_SHARED_TABS_CHIP_H_
