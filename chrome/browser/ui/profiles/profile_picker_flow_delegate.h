// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_PROFILES_PROFILE_PICKER_FLOW_DELEGATE_H_
#define CHROME_BROWSER_UI_PROFILES_PROFILE_PICKER_FLOW_DELEGATE_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "third_party/skia/include/core/SkColor.h"

class ForceSigninUIError;
class Profile;
class ProfilePickerHandler;

namespace base {
class FilePath;
}

namespace content {
class WebContents;
}

// Handles actions requested by the `chrome://profile-picker` WebUI for the
// specific `content::WebContents` it is hosted in.
//
// Bound per `WebContents` via `ScopedBinding` so WebUI messages only affect
// the hosting flow controller; unbound pages remain inert.
class ProfilePickerFlowDelegate {
 public:
  // Binds `delegate` to `web_contents` and automatically detaches when either
  // this handle or `web_contents` is destroyed. Both pointers must be non-null,
  // and `web_contents` must not already have a bound delegate.
  class ScopedBinding {
   public:
    ScopedBinding(content::WebContents* web_contents,
                  ProfilePickerFlowDelegate* delegate);
    ScopedBinding(const ScopedBinding&) = delete;
    ScopedBinding& operator=(const ScopedBinding&) = delete;
    ~ScopedBinding();

   private:
    base::WeakPtr<content::WebContents> web_contents_;
  };

  virtual ~ProfilePickerFlowDelegate();

  // Returns the delegate bound to `web_contents`, or `nullptr` if none.
  // Restricted to `ProfilePickerHandler` so other callers cannot look up or
  // drive the picker flow through `WebContents`.
  static ProfilePickerFlowDelegate* FromWebContents(
      base::PassKey<ProfilePickerHandler>,
      content::WebContents* web_contents);
  static ProfilePickerFlowDelegate* FromWebContentsForTesting(
      content::WebContents* web_contents);

  // Opens `profile_path` (or loads it for the current flow) and invokes
  // `pick_profile_complete_callback` with whether the operation succeeded.
  virtual void PickProfile(
      const base::FilePath& profile_path,
      ProfilePicker::ProfilePickingArgs args,
      base::OnceCallback<void(bool)> pick_profile_complete_callback) = 0;

  // Starts the sign-in flow for a new profile (theme `SkColor`, or
  // `std::nullopt` for the default theme) or an existing profile
  // (`base::FilePath`), and notifies `switch_finished_callback` whether
  // switching succeeded. Ignored without invoking the callback if the main
  // picker step is inactive.
  // Default implementation hits `NOTREACHED`.
  virtual void SwitchToSignIn(
      ProfilePicker::ProfileInfo profile_info,
      base::OnceCallback<void(bool)> switch_finished_callback);

  // Starts reauth for the primary account in `profile`. Unlocks and opens
  // `profile` on success, or returns to the picker and invokes
  // `on_error_callback` on failure. Notifies `switch_finished_callback` whether
  // switching to the reauth step succeeded. Ignored without invoking either
  // callback if the main picker step is inactive.
  // Default implementation hits `NOTREACHED`.
  virtual void SwitchToReauth(
      Profile* profile,
      base::OnceCallback<void(bool)> switch_finished_callback,
      base::OnceCallback<void(const ForceSigninUIError&)> on_error_callback);

  // Starts signed-out profile creation using `profile_color` (or the default
  // theme if `std::nullopt`). Ignored if the main picker step is inactive.
  // Default implementation hits `NOTREACHED`.
  virtual void SwitchToSignedOutPostIdentityFlow(
      std::optional<SkColor> profile_color);

  // Cancels an in-progress sign-in flow, deleting any temporary sign-in profile
  // and returning to the main picker screen (or closing the picker if opened
  // directly for profile creation).
  // Default implementation hits `NOTREACHED`.
  virtual void CancelSignInFlow();

  // Resets from the profile-switch screen back to the main picker, cleaning up
  // the temporary sign-in profile, and runs the locked-profile launch flow for
  // `profile_path`.
  // Default implementation hits `NOTREACHED`.
  virtual void ConfirmProfileSwitchToLockedProfile(
      const base::FilePath& profile_path);
};

#endif  // CHROME_BROWSER_UI_PROFILES_PROFILE_PICKER_FLOW_DELEGATE_H_
