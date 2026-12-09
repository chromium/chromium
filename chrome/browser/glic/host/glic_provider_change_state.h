// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_PROVIDER_CHANGE_STATE_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_PROVIDER_CHANGE_STATE_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/glic/public/glic_provider_change.h"
#include "components/prefs/pref_change_registrar.h"

class Profile;

namespace glic {

// Tracks which provider change panel a Glic instance shows: the relaunch
// prompt for a pending provider change, or the provider switch notice.
//
// Computed once when the instance's `Host` is created, and kept for the
// `Host`'s lifetime, including across hibernation and reloads. Provider
// changes after that (e.g. a policy update) don't affect this instance; the
// next new instance picks them up. Only the user's own responses update it,
// e.g. acknowledging the notice here or in another instance.
class GlicProviderChangeState {
 public:
  // `profile` must be non-null and must outlive this instance.
  explicit GlicProviderChangeState(Profile* profile);
  GlicProviderChangeState(const GlicProviderChangeState&) = delete;
  GlicProviderChangeState& operator=(const GlicProviderChangeState&) = delete;
  ~GlicProviderChangeState();

  // The provider change that was pending when this state was created.
  GlicProviderChange pending_provider_change() const {
    return pending_provider_change_;
  }

  // Whether the user had completed the FRE of the latched provider when this
  // state was created, i.e. had already used it.
  bool onboarded_to_latched_provider() const {
    return onboarded_to_latched_provider_;
  }

  // The provider switch to tell the user about, or `kNone`. Set unless a
  // provider change is pending, and cleared once the user acknowledges it, in
  // this or another instance.
  GlicProviderChange provider_switch_notice() const {
    return provider_switch_notice_;
  }

  // Records that the user acknowledged the provider switch notice, so that
  // it's no longer shown in this or later instances. No-op if there's no
  // notice. Doesn't run the changed callbacks, since the caller already knows.
  void AcknowledgeProviderSwitchNotice();

  // Registers `callback` to run when the state changes because of something
  // the user did elsewhere, e.g. continued from the notice in another
  // instance.
  base::CallbackListSubscription AddChangedCallback(
      base::RepeatingClosure callback);

 private:
  // Clears the notice once it's no longer due.
  void OnKnownProviderChanged();

  const raw_ref<Profile> profile_;
  const GlicProviderChange pending_provider_change_;
  const bool onboarded_to_latched_provider_;

  GlicProviderChange provider_switch_notice_;
  // Watches the known provider while `provider_switch_notice_` is set.
  PrefChangeRegistrar known_provider_registrar_;

  base::RepeatingClosureList changed_callbacks_;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_PROVIDER_CHANGE_STATE_H_
