// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/browser_ui/glic_split_button_ui_helpers.h"

#include "base/notreached.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_delegate.h"
#include "chrome/browser/glic/browser_ui/glic_split_button_ui_state.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/ui_base_features.h"

namespace glic {

// LINT.IfChange
const gfx::VectorIcon& GetGlicSecondaryButtonVectorIcon(
    const GlicSplitButtonUiState& state) {
  switch (state.secondary_action) {
    case GlicSplitButtonUiState::SecondaryAction::kChevron:
      return vector_icons::kKeyboardArrowDownIcon;
    case GlicSplitButtonUiState::SecondaryAction::kNone:
    case GlicSplitButtonUiState::SecondaryAction::kText:
      switch (state.secondary_icon) {
        case GlicSplitButtonUiState::SecondaryIcon::kNone:
        case GlicSplitButtonUiState::SecondaryIcon::kCursorSpark:
          return kCursorSparkIcon;
        case GlicSplitButtonUiState::SecondaryIcon::kTaskSpark:
          return features::IsRoundedIconsEnabled() ? kTaskSparkIcon
                                                   : kTaskSparkOldIcon;
        case GlicSplitButtonUiState::SecondaryIcon::kChatSpark:
          return vector_icons::kChatSparkIcon;
      }
  }
  NOTREACHED();
}
// LINT.ThenChange(//chrome/browser/ui/webui/webui_toolbar/icon_table.cc)

int GetGlicSecondaryButtonDefaultTooltipMessageId(Profile* profile) {
  return GetGlicProviderSpec(profile).SupportsFeature(GlicFeature::kActivityHub)
             ? IDS_GLIC_ACTIVITY_INDICATOR_TOOLTIP
             : IDS_ACTOR_TASK_INDICATOR_TOOLTIP;
}

void ApplyGlicSplitButtonUiState(
    const GlicSplitButtonUiState& state,
    GlicSplitButtonDelegate& delegate,
    base::FunctionRef<void(const gfx::VectorIcon&)> set_icon,
    base::FunctionRef<void()> reset_to_default) {
  switch (state.secondary_action) {
    case GlicSplitButtonUiState::SecondaryAction::kChevron:
      set_icon(GetGlicSecondaryButtonVectorIcon(state));
      reset_to_default();
      delegate.ShowGlicSecondaryButton();
      break;
    case GlicSplitButtonUiState::SecondaryAction::kText:
      set_icon(GetGlicSecondaryButtonVectorIcon(state));
      if (state.secondary_label.empty()) {
        reset_to_default();
        delegate.ShowGlicSecondaryButton();
      } else if (delegate.GetIsShowingGlicSecondaryNudge()) {
        delegate.SetGlicSecondaryNudgeLabel(state.secondary_label);
      } else {
        delegate.TriggerGlicSecondaryNudge(state.secondary_label);
      }
      break;
    case GlicSplitButtonUiState::SecondaryAction::kNone:
      delegate.HideGlicSecondaryButton();
      break;
  }
}

}  // namespace glic
