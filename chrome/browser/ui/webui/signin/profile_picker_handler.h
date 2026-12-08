// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIGNIN_PROFILE_PICKER_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SIGNIN_PROFILE_PICKER_HANDLER_H_

#include <memory>
#include <optional>
#include <unordered_map>

#include "base/files/file_path.h"
#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/buildflag.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_statistics_common.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui_message_handler.h"

class ScopedProfileKeepAlive;

class ForceSigninUIError;
class ProfilePickerFlowDelegate;
class SigninUIError;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ProfilePickerAction)
enum class ProfilePickerAction {
  kLaunchExistingProfile = 0,
  kLaunchExistingProfileToEdit = 1,
  kLaunchGuestProfile = 2,
  kLaunchNewProfile = 3,
  kDeleteProfile = 4,
  kMaxValue = kDeleteProfile,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/profile/enums.xml:ProfilePickerAction)

void RecordProfilePickerAction(ProfilePickerAction action);

// Sub-enum of `ProfileOrderUpdateType`. This enum is not directly recorded in
// metrics; its values are mapped to `ProfileOrderUpdateType` before recording.
//
// LINT.IfChange(ProfilePickerOrderUpdateType)
enum class ProfilePickerOrderUpdateType {
  kDragAndDrop = 0,
  kContextMenuButton = 1,
  kMaxValue = kContextMenuButton,
};
// LINT.ThenChange(//chrome/browser/resources/signin/profile_picker/manage_profiles_browser_proxy.ts:ProfilePickerOrderUpdateType)

// The handler for Javascript messages related to the profile picker main view.
class ProfilePickerHandler : public content::WebUIMessageHandler,
                             public content::WebContentsObserver,
                             public ProfileAttributesStorage::Observer {
 public:
  enum class Version {
    kRegular,
    kGlic,
    kOmniboxEverywhere,
  };

  explicit ProfilePickerHandler(Version version);

  ProfilePickerHandler(const ProfilePickerHandler&) = delete;
  ProfilePickerHandler& operator=(const ProfilePickerHandler&) = delete;

  ~ProfilePickerHandler() override;

  // Enables the startup performance metrics. Should only be called when the
  // profile picker is shown on startup.
  void EnableStartupMetrics();

  // Displays an error dialog on top of the profile picker based on the error
  // enum.
  // `profile_path` is only used when the error is `ForceSigninUIError`.
  // When `error` contains a `ForceSigninUIError`, using an empty `profile_path`
  // will not show an additional "Sign in" button that allows to reach reauth
  // step.
  void DisplaySigninErrorDialog(
      const base::FilePath& profile_path,
      const std::variant<ForceSigninUIError, SigninUIError>& error);

  // Launches the locked-profile flow for `profile_path` immediately if the
  // main picker view is already initialized, or defers it until
  // `HandleMainViewInitialize()` runs.
  void TryLaunchLockedProfileWhenInitialized(
      const base::FilePath& profile_path);

  // Re-enables picker WebUI buttons when returning to the picker screen.
  void ResetPickerButtons();

  // content::WebUIMessageHandler:
  void RegisterMessages() override;
  void OnJavascriptAllowed() override;
  void OnJavascriptDisallowed() override;

 private:
  friend class ProfilePickerHandlerTest;
  friend class ProfilePickerHandlerInUserProfileTest;
  friend class ProfilePickerCreationFlowBrowserTest;
  friend class ProfilePickerEnterpriseCreationFlowBrowserTest;
  friend class StartupBrowserCreatorPickerInfobarTest;
  friend class StartupBrowserCreatorOpenUrlsInNextProfileCreatedTest;
  friend class SupervisedProfilePickerHideGuestModeTest;
  FRIEND_TEST_ALL_PREFIXES(ProfilePickerHandlerInUserProfileTest,
                           HandleExtendedAccountInformation);
  FRIEND_TEST_ALL_PREFIXES(ProfilePickerCreationFlowBrowserTest,
                           CloseBrowserBeforeCreatingNewProfile);
  FRIEND_TEST_ALL_PREFIXES(ProfilePickerCreationFlowBrowserTest, DeleteProfile);
  FRIEND_TEST_ALL_PREFIXES(ProfilePickerCreationFlowBrowserTest,
                           DeleteUnloadedProfile);
  FRIEND_TEST_ALL_PREFIXES(ProfilePickerWithGlicParamBrowserTest,
                           GlicLearnMoreClicked);
  FRIEND_TEST_ALL_PREFIXES(
      ProfilePickerEnterpriseCreationFlowBrowserTest,
      CreateSignedInProfileSigninAlreadyExists_ConfirmSwitch);
  FRIEND_TEST_ALL_PREFIXES(
      ProfilePickerEnterpriseCreationFlowBrowserTest,
      CreateSignedInProfileSigninAlreadyExists_CancelSwitch);

  void HandleMainViewInitialize(const base::ListValue& args);
  void HandleLaunchSelectedProfile(bool open_edit_profile,
                                   const base::ListValue& args);
  void HandleLaunchGuestProfile(const base::ListValue& args);
  void HandleAskOnStartupChanged(const base::ListValue& args);
  void HandleRemoveProfile(const base::ListValue& args);
  void HandleGetProfileStatistics(const base::ListValue& args);
  void HandleCloseProfileStatistics(const base::ListValue& args);
  void HandleSetProfileName(const base::ListValue& args);
  void HandleUpdateProfileOrder(const base::ListValue& args);
  void HandleOnLearnMoreClicked(const base::ListValue& args);

  void HandleSelectNewAccount(const base::ListValue& args);
  void HandleGetNewProfileSuggestedThemeInfo(const base::ListValue& args);
  void HandleGetProfileThemeInfo(const base::ListValue& args);
  void HandleGetAvailableIcons(const base::ListValue& args);
  void HandleContinueWithoutAccount(const base::ListValue& args);
  void HandleGetProfileState(const base::ListValue& args);

  void DisplayForceSigninErrorDialog(const base::FilePath& profile_path,
                                     const ForceSigninUIError& error);

  // Profile switch screen:
  void HandleConfirmProfileSwitch(const base::ListValue& args);
  void HandleCancelProfileSwitch(const base::ListValue& args);

  // |args| is unused.
  void HandleRecordSignInPromoImpression(const base::ListValue& args);

  void OnLoadSigninFinished(bool success);
  void OnResetPickerButtons(bool success);
  void GatherProfileStatistics(Profile* profile);
  void OnProfileStatisticsReceived(const base::FilePath& profile_path,
                                   profiles::ProfileCategoryStats result);

  void PushProfilesList();
  base::ListValue GetProfilesList();
  // Adds a profile with `profile_path` to `profiles_order_` and notifies
  // the JS listeners on ui updates.
  void AddProfileToListAndPushUpdates(const base::FilePath& profile_path);
  // Removes a profile with `profile_path` from `profiles_order_` and notifies
  // the JS listeners on ui updates.
  void RemoveProfileFromListAndPushUpdates(const base::FilePath& profile_path);

  // ProfileAttributesStorage::Observer:
  void OnProfileAdded(const base::FilePath& profile_path) override;
  void OnProfileWasRemoved(const base::FilePath& profile_path,
                           const std::u16string& profile_name) override;
  void OnProfileIsOmittedChanged(const base::FilePath& profile_path) override;
  void OnProfileAvatarChanged(const base::FilePath& profile_path) override;
  void OnProfileHighResAvatarLoaded(
      const base::FilePath& profile_path) override;
  void OnProfileNameChanged(const base::FilePath& profile_path,
                            const std::u16string& old_profile_name) override;
  void OnProfileIsManagedChanged(const base::FilePath& profile_path) override;
  void OnProfileSupervisedUserIdChanged(
      const base::FilePath& profile_path) override;
  void OnProfileIsGlicEligibleChanged(
      const base::FilePath& profile_path) override;
  void OnProfileAiSubscriptionTierUpdated(const base::FilePath& profile_path,
                                          int tier) override;
  void OnProfilesOrderChanged() override;

  // content::WebContentsObserver:
  void DidFirstVisuallyNonEmptyPaint() override;
  void OnVisibilityChanged(content::Visibility visibility) override;

  // Sets 'profiles_order_' that is used to freeze the order of the profiles on
  // the picker when it was first shown.
  void SetProfilesOrder(const std::vector<ProfileAttributesEntry*>& entries);
  // Returns whether `profiles_order_` contains unique and valid indices in
  // `[0, profiles_order_.size())`.
  bool IsProfilesOrderValid() const;

  // Checks the state of `entry` to determine how to handle the locked state.
  // Either shows an error dialog with the appropriate information, or attempts
  // to run the signin/reauth flows.
  void TryLaunchLockedProfile(ProfileAttributesEntry& entry);
  void LaunchLockedProfileByPath(const base::FilePath& profile_path);
  // Callback with the loaded profile to start the reauth flow.
  void OnProfileLoadedForSwitchToReauth(Profile* profile);

  // Updates if guest mode is available following a profile addition, removal,
  // or changed supervision status.
  void MaybeUpdateGuestMode();

  // Returns the list of profiles in the same order as when the picker
  // was first shown.
  // Filters out profiles that are not eligible to be shown: e.g. omitted
  // profiles and glic ineligible profiles if applicable.
  std::vector<ProfileAttributesEntry*> GetProfilesAttributesForDisplay();

  // Returns the flow delegate bound to this handler's `WebContents`, or
  // `nullptr` if none is bound.
  ProfilePickerFlowDelegate* GetFlowDelegate();

  const Version version_;

  // Observes changes to profile attributes, and notifies the WebUI.
  base::ScopedObservation<ProfileAttributesStorage,
                          ProfileAttributesStorage::Observer>
      profile_attributes_storage_observation_{this};

  // Creation time of the handler, to measure performance on startup. Only set
  // when the picker is shown on startup.
  base::TimeTicks creation_time_on_startup_;

  // Keep alive used when displaying the profile statistics in the profile
  // deletion dialog. Released when the dialog or the Picker is closed, which
  // will unload the respective profile if this was the only keep alive. Since
  // the dialog and the statistics can be shown only for one single profile at
  // a time, only one ScopedProfileKeepAlive is needed for the Profile Picker.
  std::unique_ptr<ScopedProfileKeepAlive> profile_statistics_keep_alive_;

  // The order of the profiles when the picker was first shown. This is used
  // to freeze the order of profiles on the picker. Newly added profiles, will
  // be added to the end of the list.
  std::unordered_map<base::FilePath, size_t> profiles_order_;

  bool main_view_initialized_ = false;
  std::optional<base::FilePath> pending_locked_profile_switch_path_;

  // Used to cancel in-flight profile loading and statistics gathering when the
  // profile deletion confirmation dialog is closed or confirmed. Since the
  // confirmation dialog is modal and can only be shown for one profile at a
  // time, a single factory is sufficient for the Profile Picker.
  base::WeakPtrFactory<ProfilePickerHandler>
      gather_profile_statistics_weak_factory_{this};
  base::WeakPtrFactory<ProfilePickerHandler> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIGNIN_PROFILE_PICKER_HANDLER_H_
