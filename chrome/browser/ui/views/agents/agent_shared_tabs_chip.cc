// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_shared_tabs_chip.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/message_formatter.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/grit/generated_resources.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_types.h"
#include "ui/color/color_id.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/menu_button_controller.h"

namespace agents {

namespace {

constexpr int kChipIconSizeDip = 14;
constexpr int kChipVerticalPaddingDip = 4;
constexpr int kChipHorizontalPaddingDip = 10;

std::u16string FormatChipLabel(size_t count) {
  return l10n_util::GetPluralStringFUTF16(IDS_AGENTS_SHARED_TABS_CHIP_LABEL,
                                          base::checked_cast<int>(count));
}

std::u16string FormatChipTooltip(size_t count,
                                 std::u16string_view agent_title) {
  const int checked_count = base::checked_cast<int>(count);
  if (agent_title.empty()) {
    return l10n_util::GetPluralStringFUTF16(
        IDS_AGENTS_SHARED_TABS_CHIP_TOOLTIP_DEFAULT_AGENT, checked_count);
  }
  return base::i18n::MessageFormatter::FormatWithNamedArgs(
      l10n_util::GetStringUTF16(IDS_AGENTS_SHARED_TABS_CHIP_TOOLTIP), "COUNT",
      checked_count, "AGENT_NAME", std::u16string(agent_title));
}

}  // namespace

AgentSharedTabsChip::AgentSharedTabsChip()
    : views::MdTextButton(Button::PressedCallback()) {
  SetStyle(ui::ButtonStyle::kTonal);
  SetCustomPadding(
      gfx::Insets::VH(kChipVerticalPaddingDip, kChipHorizontalPaddingDip));
  SetImageModel(
      ButtonState::STATE_NORMAL,
      ui::ImageModel::FromVectorIcon(kTabIcon, ui::kColorButtonForegroundTonal,
                                     kChipIconSizeDip));

  // Use a MenuButtonController so the chip activates on press, stays pressed
  // while the bubble is open, and suppresses immediate re-open when clicking
  // the chip dismisses the bubble via deactivation.
  SetButtonController(std::make_unique<views::MenuButtonController>(
      this,
      base::BindRepeating(&AgentSharedTabsChip::OnPressed,
                          base::Unretained(this)),
      std::make_unique<views::Button::DefaultButtonControllerDelegate>(this)));
  GetViewAccessibility().SetHasPopup(ax::mojom::HasPopup::kDialog);
  GetViewAccessibility().SetIsCollapsed();

  Update(/*shared_tab_count=*/0, /*agent_title=*/{});
}

AgentSharedTabsChip::~AgentSharedTabsChip() = default;

void AgentSharedTabsChip::SetPressedCallback(
    base::RepeatingClosure on_pressed) {
  on_pressed_ = std::move(on_pressed);
}

void AgentSharedTabsChip::Update(size_t shared_tab_count,
                                 std::u16string_view agent_title) {
  const std::u16string label = FormatChipLabel(shared_tab_count);
  // Avoid calling `SetText()` when the label is unchanged, since
  // `LabelButton::SetText()` overwrites the cached accessible name and
  // `MdTextButton::SetText()` recreates padding.
  if (label != GetText()) {
    SetText(label);
  }
  const std::u16string description =
      FormatChipTooltip(shared_tab_count, agent_title);
  SetTooltipText(description);
  GetViewAccessibility().SetName(description);
}

void AgentSharedTabsChip::SetBubbleOpen(bool open) {
  if (open) {
    GetViewAccessibility().SetIsExpanded();
  } else {
    GetViewAccessibility().SetIsCollapsed();
  }
}

std::unique_ptr<views::MenuButtonController::PressedLock>
AgentSharedTabsChip::TakePressedLock() {
  return static_cast<views::MenuButtonController*>(button_controller())
      ->TakeLock();
}

void AgentSharedTabsChip::OnPressed() {
  if (on_pressed_) {
    on_pressed_.Run();
  }
}

BEGIN_METADATA(AgentSharedTabsChip)
END_METADATA

}  // namespace agents
