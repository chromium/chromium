// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_BROWSER_UI_GLIC_SPLIT_BUTTON_UI_HELPERS_H_
#define CHROME_BROWSER_GLIC_BROWSER_UI_GLIC_SPLIT_BUTTON_UI_HELPERS_H_

#include "base/functional/function_ref.h"

namespace gfx {
struct VectorIcon;
}  // namespace gfx

class Profile;

namespace glic {

class GlicSplitButtonDelegate;
struct GlicSplitButtonUiState;

// Returns the vector icon for the secondary half of the Glic split button: the
// chevron when `state.secondary_action` is `kChevron`, otherwise the icon for
// `state.secondary_icon` (the cursor spark for `SecondaryIcon::kNone`).
const gfx::VectorIcon& GetGlicSecondaryButtonVectorIcon(
    const GlicSplitButtonUiState& state);

// Returns the localized string ID for the secondary button's default tooltip
// when no nudge label is shown.
int GetGlicSecondaryButtonDefaultTooltipMessageId(Profile* profile);

// Applies `state` to the secondary button via `set_icon` and
// `reset_to_default`, and notifies `delegate` to show, hide, or trigger/update
// its nudge label.
void ApplyGlicSplitButtonUiState(
    const GlicSplitButtonUiState& state,
    GlicSplitButtonDelegate& delegate,
    base::FunctionRef<void(const gfx::VectorIcon&)> set_icon,
    base::FunctionRef<void()> reset_to_default);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_BROWSER_UI_GLIC_SPLIT_BUTTON_UI_HELPERS_H_
