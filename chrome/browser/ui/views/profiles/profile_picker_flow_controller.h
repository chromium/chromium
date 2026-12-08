// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PROFILES_PROFILE_PICKER_FLOW_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_PROFILES_PROFILE_PICKER_FLOW_CONTROLLER_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_picker_flow_delegate.h"
#include "chrome/browser/ui/views/profiles/profile_management_flow_controller_impl.h"
#include "chrome/browser/ui/views/profiles/profile_management_types.h"
#include "chrome/browser/ui/views/profiles/profile_picker_web_contents_host.h"
#include "components/signin/public/base/signin_buildflags.h"

struct CoreAccountInfo;
class BrowserWindowInterface;
class Profile;
class ProfilePickerPostSignInAdapter;
class ForceSigninUIError;

namespace base {
class FilePath;
}

namespace signin {
enum class DeviceSignalsDisclaimerResult;
}

class ProfilePickerFlowController : public ProfileManagementFlowControllerImpl,
                                    public ProfilePickerFlowDelegate {
 public:
  ProfilePickerFlowController(ProfilePickerWebContentsHost* host,
                              ClearHostClosure clear_host_callback,
                              ProfilePicker::EntryPoint entry_point,
                              const GURL& selected_profile_target_url,
                              const std::string& initial_email = std::string());
  ~ProfilePickerFlowController() override;

  // ProfileManagementFlowControllerImpl:
  void Init() override;
  void CancelSigninFlow() override;
  std::u16string GetFallbackAccessibleWindowTitle() const override;
  void OnWindowClosing() override;
  void ShowSigninError(Profile* profile, const SigninUIError& error) override;

  // ProfilePickerFlowDelegate:
  void PickProfile(
      const base::FilePath& profile_path,
      ProfilePicker::ProfilePickingArgs args,
      base::OnceCallback<void(bool)> pick_profile_complete_callback) override;
  void SwitchToSignIn(
      ProfilePicker::ProfileInfo profile_info,
      base::OnceCallback<void(bool)> switch_finished_callback) override;
  void SwitchToReauth(Profile* profile,
                      base::OnceCallback<void(bool)> switch_finished_callback,
                      base::OnceCallback<void(const ForceSigninUIError&)>
                          on_error_callback) override;
  void SwitchToSignedOutPostIdentityFlow(
      std::optional<SkColor> profile_color) override;
  void CancelSignInFlow() override;
  void ConfirmProfileSwitchToLockedProfile(
      const base::FilePath& profile_path) override;

 protected:
  // ProfileManagementFlowControllerImpl
  base::queue<ProfileManagementFlowController::Step> RegisterPostIdentitySteps(
      PostHostClearedCallback post_host_cleared_callback) override;

 private:
  void OnLocalProfileInitialized(std::optional<SkColor> profile_color,
                                 Profile* profile);

  void OnReauthCompleted(
      Profile* profile,
      base::OnceCallback<void(const ForceSigninUIError&)> on_error_callback,
      bool success,
      const ForceSigninUIError& error);

  void OnProfilePickerStepShownReauthError(
      base::OnceCallback<void(const ForceSigninUIError&)> on_error_callback,
      const ForceSigninUIError& error,
      bool switch_step_success);

  void OnResetForLockedProfileSwitch(const base::FilePath& profile_path,
                                     bool switch_step_success);

  std::unique_ptr<ProfilePickerPostSignInAdapter> CreatePostSignInAdapter(
      Profile* signed_in_profile,
      const CoreAccountInfo& account_info,
      std::unique_ptr<content::WebContents> contents) override;

  // Callback after loading the profile but before opening the browser.
  void OnProfileLoadedForPicking(
      bool open_command_line_urls,
      base::OnceCallback<void(BrowserWindowInterface*)>
          pick_profile_complete_callback,
      Profile* profile);

  // Callback after loading the profile and opening the browser.
  void OnSwitchToProfileComplete(
      bool open_edit_profile,
      bool exit_flow_after_profile_picked,
      base::OnceCallback<void(bool)> pick_profile_complete_callback,
      BrowserWindowInterface* browser);

  void OnDeviceSignalsDisclaimerResult(
      Profile* profile,
      bool open_command_line_urls,
      base::OnceCallback<void(BrowserWindowInterface*)>
          pick_profile_complete_callback,
      signin::DeviceSignalsDisclaimerResult result);

  void ExitDeviceSignalsDisclaimerStep(
      base::OnceCallback<void(BrowserWindowInterface*)>
          pick_profile_complete_callback);

  const ProfilePicker::EntryPoint entry_point_;
  const GURL selected_profile_target_url_;

  // Color provided when a profile creation is initiated, that may be used to
  // tint screens of the profile creation flow (currently this only affects the
  // profile type choice screen, which is the one picking the color). It will
  // also be passed to the finishing steps of the profile creation, as a default
  // color choice that the user would be able to override.
  std::optional<SkColor> suggested_profile_color_;

  // TODO(crbug.com/40942098): To be refactored out.
  // This is used to get the web contents that is used in this structure.
  base::WeakPtr<ProfilePickerPostSignInAdapter> weak_post_sign_in_adapter_;

  base::WeakPtr<Profile> created_profile_;

  // Time when the user picked a profile to open, to measure browser startup
  // performance. Only set when the picker is shown on startup.
  base::TimeTicks profile_picked_time_on_startup_;

  // Email to be prefilled in the profile creation flow.
  std::string initial_email_;

  bool signals_disclaimer_result_recorded_ = false;

  ProfilePickerFlowDelegate::ScopedBinding flow_delegate_binding_;

  base::WeakPtrFactory<ProfilePickerFlowController> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_PROFILES_PROFILE_PICKER_FLOW_CONTROLLER_H_
