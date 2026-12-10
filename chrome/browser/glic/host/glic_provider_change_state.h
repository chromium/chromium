// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_PROVIDER_CHANGE_STATE_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_PROVIDER_CHANGE_STATE_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace glic {

// Tracks which provider change panel a Glic instance shows: the relaunch
// prompt for a pending provider change, the assistant choice prompt, or the
// provider switch notice.
//
// Computed once when the instance's `Host` is created, and kept for the
// `Host`'s lifetime, including across hibernation and reloads. Provider
// changes after that (e.g. a policy update) don't affect this instance; the
// next new instance picks them up. Only the user's own responses update it,
// e.g. choosing a provider or acknowledging the notice here, in another
// instance, or in Settings.
class GlicProviderChangeState {
 public:
  // `profile` must be non-null and must outlive this instance.
  explicit GlicProviderChangeState(Profile* profile);
  GlicProviderChangeState(const GlicProviderChangeState&) = delete;
  GlicProviderChangeState& operator=(const GlicProviderChangeState&) = delete;
  ~GlicProviderChangeState();

  // The provider change that was pending when this state was created, or
  // `kNone` if `assistant_choice()` wasn't `kNone`, since the user's choice
  // decides it.
  GlicProviderChange pending_provider_change() const {
    return pending_provider_change_;
  }

  // Whether the user had completed the FRE of the latched provider when this
  // state was created, i.e. had already used it.
  bool onboarded_to_latched_provider() const {
    return onboarded_to_latched_provider_;
  }

  // Where the user is in choosing between Gemini Enterprise and consumer
  // Gemini. Set on creation, and only updated as the user responds, in this or
  // another instance or in Settings: `kPrompt` moves to a relaunch state if the
  // user chose the provider they aren't latched to, and to `kNone` otherwise.
  // Takes priority over the provider switch notice, and the relaunch states
  // replace the relaunch prompt for a pending provider change.
  AssistantChoiceState assistant_choice() const { return assistant_choice_; }

  // Chooses Gemini Enterprise. No-op if not asking the user to choose.
  void AcceptAssistantChoice();

  // Chooses consumer Gemini, so that the assistant choice prompt is no longer
  // shown in this or later instances. No-op if not asking the user to choose.
  void DeclineAssistantChoice();

  // The provider switch to tell the user about, or `kNone`. Set unless a
  // provider change is pending or the assistant choice prompt is shown, and
  // cleared once the user acknowledges it, in this or another instance.
  GlicProviderChange provider_switch_notice() const {
    return provider_switch_notice_;
  }

  // Records that the user acknowledged the provider switch notice, so that
  // it's no longer shown in this or later instances. No-op if there's no
  // notice. Doesn't run the changed callbacks, since the caller already knows.
  void AcknowledgeProviderSwitchNotice();

  // Registers `callback` to run when the state changes because of the user's
  // assistant choice (here, in another instance, or in Settings) or because the
  // provider switch notice was cleared in another instance.
  base::CallbackListSubscription AddChangedCallback(
      base::RepeatingClosure callback);

  // Whether to keep the instance's web client from connecting while a provider
  // change panel is showing. Clearing the panel reloads the guest, which
  // connects the client then.
  bool BlocksWebClient() const {
    return pending_provider_change_ != GlicProviderChange::kNone ||
           assistant_choice_ != AssistantChoiceState::kNone ||
           provider_switch_notice_ != GlicProviderChange::kNone;
  }

 private:
  // Clears the notice once it's no longer due.
  void OnKnownProviderChanged();

  // Updates `assistant_choice_` as the user responds, e.g. here, in another
  // instance, or in Settings.
  void OnAssistantSelectionChanged();

  const raw_ref<Profile> profile_;
  // Declared before `pending_provider_change_` so the constructor can suppress
  // it while a choice is active.
  AssistantChoiceState assistant_choice_;
  // Watches the assistant selection while `assistant_choice_` isn't `kNone`.
  PrefChangeRegistrar assistant_selection_registrar_;

  const GlicProviderChange pending_provider_change_;
  const bool onboarded_to_latched_provider_;

  GlicProviderChange provider_switch_notice_;
  // Watches the known provider while `provider_switch_notice_` is set.
  PrefChangeRegistrar known_provider_registrar_;

  base::RepeatingClosureList changed_callbacks_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_PROVIDER_CHANGE_STATE_H_
