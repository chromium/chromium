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
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "chrome/browser/glic/public/glic_provider_switch_notice.h"
#include "chrome/browser/profiles/profile.h"

namespace glic {

GlicProviderChangeState::GlicProviderChangeState(Profile* profile)
    : profile_(CHECK_DEREF(profile)),
      pending_provider_change_(GlicEnabling::GetPendingProviderChange(profile)),
      onboarded_to_latched_provider_(
          GlicEnabling::HasConsentedForProfile(profile)),
      // The relaunch prompt takes priority over the notice.
      provider_switch_notice_(pending_provider_change_ ==
                                      GlicProviderChange::kNone
                                  ? GetProviderSwitchNotice(*profile_)
                                  : GlicProviderChange::kNone) {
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

}  // namespace glic
