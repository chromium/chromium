// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_provider_change_state.h"

#include <utility>

#include "base/callback_list.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic_assistant_switcher.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/profiles/profile.h"

namespace glic {

GlicProviderChangeState::GlicProviderChangeState(Profile* profile)
    : profile_(CHECK_DEREF(profile)),
      assistant_choice_(GetAssistantChoiceState(*profile_)),
      // Ignored while a choice is active; any unrelated change (e.g.
      // `kGeicToOtherGeic`) is left to the next opened panel.
      pending_provider_change_(
          assistant_choice_ == AssistantChoiceState::kNone
              ? GlicEnabling::GetPendingProviderChange(profile)
              : GlicProviderChange::kNone),
      onboarded_to_latched_provider_(
          GlicEnabling::HasConsentedForProfile(profile)),
      // The relaunch prompt and the assistant choice take priority over the
      // notice.
      provider_switch_notice_(
          pending_provider_change_ == GlicProviderChange::kNone &&
                  assistant_choice_ == AssistantChoiceState::kNone
              ? GetProviderSwitchNotice(*profile_)
              : GlicProviderChange::kNone) {
  if (assistant_choice_ != AssistantChoiceState::kNone) {
    // Follows the user's response, here, in another instance or in Settings.
    assistant_selection_registrar_.Init(profile_->GetPrefs());
    assistant_selection_registrar_.Add(
        prefs::kGlicAssistantSelection,
        base::BindRepeating(
            &GlicProviderChangeState::OnAssistantSelectionChanged,
            base::Unretained(this)));
  }
  if (provider_switch_notice_ != GlicProviderChange::kNone) {
    // Drops the notice if the user continues from it in another instance.
    known_provider_registrar_.Init(profile_->GetPrefs());
    known_provider_registrar_.Add(
        prefs::kGlicProviderSwitchNoticeKnownProviderKey,
        base::BindRepeating(&GlicProviderChangeState::OnKnownProviderChanged,
                            base::Unretained(this)));
  }
}

GlicProviderChangeState::~GlicProviderChangeState() = default;

// `OnAssistantSelectionChanged()` updates this and every other instance with
// the user's response. It also runs directly afterwards, in case the response
// was ignored because the profile can no longer choose (e.g. the policy was
// removed), so that the prompt doesn't stay up with buttons that do nothing.
void GlicProviderChangeState::AcceptAssistantChoice() {
  if (assistant_choice_ != AssistantChoiceState::kPrompt) {
    return;
  }
  glic::AcceptAssistantChoice(*profile_);
  if (assistant_choice_ == AssistantChoiceState::kPrompt) {
    OnAssistantSelectionChanged();
  }
}

void GlicProviderChangeState::DeclineAssistantChoice() {
  if (assistant_choice_ != AssistantChoiceState::kPrompt) {
    return;
  }
  glic::DeclineAssistantChoice(*profile_);
  if (assistant_choice_ == AssistantChoiceState::kPrompt) {
    OnAssistantSelectionChanged();
  }
}

void GlicProviderChangeState::AcknowledgeProviderSwitchNotice() {
  if (provider_switch_notice_ == GlicProviderChange::kNone) {
    return;
  }
  provider_switch_notice_ = GlicProviderChange::kNone;
  known_provider_registrar_.RemoveAll();
  glic::AcknowledgeProviderSwitchNotice(*profile_);
}

base::CallbackListSubscription GlicProviderChangeState::AddChangedCallback(
    base::RepeatingClosure callback) {
  return changed_callbacks_.Add(std::move(callback));
}

void GlicProviderChangeState::OnKnownProviderChanged() {
  // The registrar only observes while there's a notice.
  CHECK_NE(provider_switch_notice_, GlicProviderChange::kNone);
  // Only ever clears the notice: one is never added to an existing instance.
  if (GetProviderSwitchNotice(*profile_) != GlicProviderChange::kNone) {
    return;
  }
  provider_switch_notice_ = GlicProviderChange::kNone;
  known_provider_registrar_.RemoveAll();
  changed_callbacks_.Notify();
}

void GlicProviderChangeState::OnAssistantSelectionChanged() {
  // The registrar only observes while there's a choice.
  CHECK_NE(assistant_choice_, AssistantChoiceState::kNone);
  AssistantChoiceState new_state = GetAssistantChoiceState(*profile_);
  if (new_state == assistant_choice_) {
    return;
  }
  // The prompt is never added to an existing instance: the user only sees it
  // when they open a new one.
  if (new_state == AssistantChoiceState::kPrompt) {
    new_state = AssistantChoiceState::kNone;
  }
  assistant_choice_ = new_state;
  if (assistant_choice_ == AssistantChoiceState::kNone) {
    assistant_selection_registrar_.RemoveAll();
  }
  changed_callbacks_.Notify();
}

}  // namespace glic
