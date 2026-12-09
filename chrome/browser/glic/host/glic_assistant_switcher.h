// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_ASSISTANT_SWITCHER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_ASSISTANT_SWITCHER_H_

#include <string>

#include "base/functional/callback_forward.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"

class Profile;

namespace glic {

// Returns whether `profile` is currently eligible to switch to another
// assistant provider via the in-panel switch API.
bool CanSwitchToAnyAssistant(Profile& profile);

// Returns whether `profile` is eligible to switch its active assistant
// provider to `target` via the in-panel switch API.
bool CanSwitchAssistant(Profile& profile, mojom::AssistantTarget target);

// Attempts to switch `profile`'s active assistant selection preference to
// `target` and restart Chrome. Invokes `callback` with the result before
// triggering the browser restart.
void SwitchAssistant(
    Profile& profile,
    mojom::AssistantTarget target,
    base::OnceCallback<void(mojom::SwitchAssistantResponsePtr)> callback);

// Relaunches Chrome if `profile` has a pending provider change.
void MaybeRelaunchForProviderChange(Profile* profile);

// With `features::kGeicSidePanelAssistantChoice`, a profile eligible to switch
// between Gemini providers chooses between Gemini Enterprise and consumer
// Gemini. The profile may be latched to either one before it chooses.
enum class AssistantChoiceState {
  // There's nothing to choose.
  kNone,
  // The user hasn't chosen yet: ask them whether to switch.
  kPrompt,
  // The user chose the provider they aren't latched to, which applies after a
  // relaunch. The side panel shows the relaunch panel for the pending provider
  // change, with copy for a user-initiated change instead of the generic copy.
  kRelaunchToGeminiEnterprise,
  kRelaunchToGemini,
};

// Returns where `profile` is in the assistant choice.
AssistantChoiceState GetAssistantChoiceState(Profile& profile);

// Sets `profile`'s assistant selection to Gemini Enterprise. Call when the user
// accepts the assistant choice prompt. Like any selection, it applies after a
// relaunch if `profile` is latched to another provider.
void AcceptAssistantChoice(Profile& profile);

// Sets `profile`'s assistant selection to consumer Gemini, so that the
// assistant choice prompt isn't shown again. Call when the user declines the
// prompt. Like any selection, it applies after a relaunch if `profile` is
// latched to another provider.
void DeclineAssistantChoice(Profile& profile);

// Returns the first paragraph of the assistant choice prompt, which names the
// organization that manages the browser.
std::u16string GetAssistantChoiceDescription();

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_ASSISTANT_SWITCHER_H_
