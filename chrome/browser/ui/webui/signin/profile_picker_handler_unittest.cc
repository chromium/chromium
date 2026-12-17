// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/profile_picker_handler.h"

#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/json/values_util.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "build/buildflag.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/profiles/profile_picker_flow_delegate.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/webui/signin/signin_ui_error.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/profile_waiter.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/subscription_eligibility/ai_subscription_tier_names.h"
#include "components/supervised_user/core/browser/supervised_user_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/test_web_ui.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

void VerifyProfileEntry(const base::DictValue& dict,
                        ProfileAttributesEntry* entry) {
  EXPECT_EQ(*dict.Find("profilePath"), base::FilePathToValue(entry->GetPath()));
  EXPECT_EQ(*dict.FindString("localProfileName"),
            base::UTF16ToUTF8(entry->GetLocalProfileName()));
  EXPECT_EQ(*dict.FindBool("isSyncing"),
            entry->GetSigninState() ==
                SigninState::kSignedInWithConsentedPrimaryAccount);
  EXPECT_EQ(*dict.FindBool("needsSignin"), entry->IsSigninRequired());
  EXPECT_EQ(*dict.FindString("gaiaName"),
            base::UTF16ToUTF8(entry->GetGAIANameToDisplay()));
  EXPECT_EQ(*dict.FindString("userName"),
            base::UTF16ToUTF8(entry->GetUserName()));
  EXPECT_EQ(dict.FindString("avatarBadge")->empty(),
            entry->GetIsManaged() != signin::Tribool::kTrue &&
                !entry->IsSupervised());
  std::u16string expected_label = l10n_util::GetStringFUTF16(
      entry->IsSupervised() ? IDS_PROFILE_PICKER_PROFILE_CARD_LABEL_SUPERVISED
                            : IDS_PROFILE_PICKER_PROFILE_CARD_LABEL,
      entry->GetLocalProfileName());
  // Profiles with an AI subscription tier show a gradient avatar ring, and
  // their label mentions the membership.
  const bool expect_ring =
      GetAvatarAiDecorationForTier(entry->GetAiSubscriptionTier())
          .show_decoration;
  EXPECT_EQ(*dict.FindBool("hasAvatarRing"), expect_ring);
  if (expect_ring) {
    expected_label = l10n_util::GetStringFUTF16(
        IDS_PROFILE_AVATAR_NAME_WITH_AI_MEMBERSHIP, expected_label);
  }
  EXPECT_EQ(*dict.FindString("profileCardButtonLabel"),
            base::UTF16ToUTF8(expected_label));
}

}  // namespace

class ProfilePickerHandlerTest : public testing::Test {
 public:
  explicit ProfilePickerHandlerTest(ProfilePickerHandler::Version version =
                                        ProfilePickerHandler::Version::kRegular)
      : version_(version),
        profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());

    handler_ = std::make_unique<ProfilePickerHandler>(version_);
    web_ui_profile_ = GetWebUIProfile();
    web_ui_.set_web_contents(
        web_contents_factory_.CreateWebContents(web_ui_profile_));
    handler_->set_web_ui(&web_ui_);
    handler_->RegisterMessages();
  }

  virtual Profile* GetWebUIProfile() {
    return profile_manager()->CreateSystemProfile();
  }

  void VerifyProfileListWasPushed(
      const std::vector<ProfileAttributesEntry*>& ordered_profile_entries) {
    ASSERT_TRUE(!web_ui()->call_data().empty());
    const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
    ASSERT_EQ("cr.webUIListenerCallback", data.function_name());
    ASSERT_EQ("profiles-list-changed", data.arg1()->GetString());
    size_t size = data.arg2()->GetList().size();
    ASSERT_EQ(size, ordered_profile_entries.size());
    for (size_t i = 0; i < size; ++i) {
      ASSERT_TRUE(data.arg2()->GetList()[i].is_dict());
      VerifyProfileEntry(data.arg2()->GetList()[i].GetDict(),
                         ordered_profile_entries[i]);
    }
  }

  void VerifyIfGuestModeUpdateWasCalled(bool expected_guest_mode) {
    auto it = std::ranges::find_if(web_ui()->call_data(), [](auto& data_ptr) {
      return data_ptr->function_name() == "cr.webUIListenerCallback" &&
             data_ptr->arg1()->GetString() == "guest-mode-availability-updated";
    });

    std::optional<bool> guest_mode_update_value;
    if (it != web_ui()->call_data().end()) {
      CHECK(it->get()->arg2()->is_bool());
      guest_mode_update_value = it->get()->arg2()->GetBool();
    }

    EXPECT_EQ(guest_mode_update_value, expected_guest_mode);
  }

  void VerifyProfileWasRemoved(const base::FilePath& profile_path) {
    ASSERT_TRUE(!web_ui()->call_data().empty());
    const content::TestWebUI::CallData& data = *web_ui()->call_data().back();
    ASSERT_EQ("cr.webUIListenerCallback", data.function_name());
    ASSERT_EQ("profile-removed", data.arg1()->GetString());
    ASSERT_EQ(*data.arg2(), base::FilePathToValue(profile_path));
  }

  void InitializeMainViewAndVerifyProfileList(
      const std::vector<ProfileAttributesEntry*>& ordered_profile_entries) {
    base::ListValue empty_args;
    web_ui()->HandleReceivedMessage("mainViewInitialize", empty_args);
    VerifyProfileListWasPushed(ordered_profile_entries);
  }

  // Creates a new testing profile and returns its `ProfileAttributesEntry`.
  ProfileAttributesEntry* CreateTestingProfile(
      const std::string& profile_name) {
    auto* profile = profile_manager()->CreateTestingProfile(
        profile_name, IdentityTestEnvironmentProfileAdaptor::
                          GetIdentityTestEnvironmentFactories());
    ProfileAttributesEntry* entry =
        profile_manager()
            ->profile_attributes_storage()
            ->GetProfileAttributesWithPath(profile->GetPath());
    CHECK(entry);
    return entry;
  }

  TestingProfileManager* profile_manager() { return &profile_manager_; }
  content::TestWebUI* web_ui() { return &web_ui_; }
  ProfilePickerHandler* handler() { return handler_.get(); }
  std::vector<ProfileAttributesEntry*> GetProfilesAttributesForDisplay() {
    return handler()->GetProfilesAttributesForDisplay();
  }
  void CallOnProfileLoadedForSwitchToReauth(Profile* profile) {
    handler()->OnProfileLoadedForSwitchToReauth(profile);
  }

 private:
  const ProfilePickerHandler::Version version_;

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<Profile> web_ui_profile_ = nullptr;
  content::TestWebUI web_ui_;
  std::unique_ptr<ProfilePickerHandler> handler_;
};

TEST_F(ProfilePickerHandlerTest, OrderedAlphabeticallyOnInit) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, AddProfile) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList({profile_a, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  // A new profile should be added to the end of the list.
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  VerifyProfileListWasPushed({profile_a, profile_c, profile_d, profile_b});
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, AddProfileToEmptyList) {
  InitializeMainViewAndVerifyProfileList({});
  web_ui()->ClearTrackedCalls();

  ProfileAttributesEntry* profile = CreateTestingProfile("Profile");
  VerifyProfileListWasPushed({profile});
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, RenameProfile) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  // The profile list doesn't get re-ordered after a rename.
  profile_b->SetLocalProfileName(u"X", false);
  VerifyProfileListWasPushed({profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, UpdateAiSubscriptionTier) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");

  InitializeMainViewAndVerifyProfileList({profile_a, profile_b});
  web_ui()->ClearTrackedCalls();

  // Changing the AI subscription tier updates the profile avatar and pushes a
  // profile list update.
  profile_a->SetAiSubscriptionTier(1);
  VerifyProfileListWasPushed({profile_a, profile_b});
  web_ui()->ClearTrackedCalls();

  // Setting the same AI subscription tier does not trigger an update.
  profile_a->SetAiSubscriptionTier(1);
  EXPECT_TRUE(web_ui()->call_data().empty());
  web_ui()->ClearTrackedCalls();

  // Updating another profile's AI tier also pushes an update.
  profile_b->SetAiSubscriptionTier(2);
  VerifyProfileListWasPushed({profile_a, profile_b});
  web_ui()->ClearTrackedCalls();

  // Resetting the tier back to 0 pushes an update.
  profile_a->SetAiSubscriptionTier(0);
  VerifyProfileListWasPushed({profile_a, profile_b});
}

TEST_F(ProfilePickerHandlerTest, RemoveProfile) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  base::FilePath b_path = profile_b->GetPath();
  profile_manager()->DeleteTestingProfile("B");
  VerifyProfileWasRemoved(b_path);
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();

  // Verify that the next profile push is correct.
  ProfileAttributesEntry* profile_e = CreateTestingProfile("E");
  VerifyProfileListWasPushed({profile_a, profile_c, profile_d, profile_e});
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, CloseProfileStatisticsBeforeLoadCompletes) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  InitializeMainViewAndVerifyProfileList({profile_a});
  web_ui()->ClearTrackedCalls();

  // Closing statistics when statistics have not finished loading (e.g. for an
  // unloaded profile path) should not crash.
  base::ListValue args;
  args.Append(base::FilePathToValue(
      profile_manager()->profiles_dir().AppendASCII("UnloadedProfile")));
  web_ui()->HandleReceivedMessage("getProfileStatistics", args);
  base::ListValue empty_args;
  web_ui()->HandleReceivedMessage("closeProfileStatistics", empty_args);
}

TEST_F(ProfilePickerHandlerTest, RemoveOmittedProfile) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  profile_b->SetIsEphemeral(true);
  profile_b->SetIsOmitted(true);

  InitializeMainViewAndVerifyProfileList({profile_a, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  profile_manager()->DeleteTestingProfile("B");
  // No callbacks should be called.
  ASSERT_TRUE(web_ui()->call_data().empty());
  web_ui()->ClearTrackedCalls();

  // Verify that the next profile push is correct.
  ProfileAttributesEntry* profile_e = CreateTestingProfile("E");
  VerifyProfileListWasPushed({profile_a, profile_c, profile_d, profile_e});
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, MarkProfileAsOmitted) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  profile_b->SetIsEphemeral(true);
  profile_b->SetIsOmitted(true);
  VerifyProfileWasRemoved(profile_b->GetPath());
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();

  // Omitted profile is appended to the end of the profile list.
  profile_b->SetIsOmitted(false);
  VerifyProfileListWasPushed({profile_a, profile_c, profile_d, profile_b});
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, OmittedProfileOnInit) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");
  profile_b->SetIsEphemeral(true);
  profile_b->SetIsOmitted(true);

  InitializeMainViewAndVerifyProfileList({profile_a, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  profile_b->SetIsOmitted(false);
  VerifyProfileListWasPushed({profile_a, profile_c, profile_d, profile_b});
  web_ui()->ClearTrackedCalls();
}

// Tests the behavior of the profile picker handler in presence of supervised
// profiles.
class SupervisedProfilePickerHandlerTest : public ProfilePickerHandlerTest {
 protected:
  signin::IdentityManager* GetIdentityManagerForProfile(
      const ProfileAttributesEntry* entry) {
    Profile* profile = profile_manager()->profile_manager()->GetProfileByPath(
        entry->GetPath());
    CHECK(profile);
    return IdentityManagerFactory::GetForProfile(profile);
  }
};

TEST_F(SupervisedProfilePickerHandlerTest,
       AddSupervisedProfileDisablesGuestMode) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  // During Profile Picker sign-in, a new profile is omitted from the picker
  // until sign-in completes.
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  profile_b->SetIsEphemeral(true);
  profile_b->SetIsOmitted(true);

  InitializeMainViewAndVerifyProfileList({profile_a});
  web_ui()->ClearTrackedCalls();

  // Signing into a supervised account while the profile is still omitted keeps
  // guest mode enabled until the profile is revealed.
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      GetIdentityManagerForProfile(profile_b));
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();

  // Revealing the newly signed-in supervised profile should disable guest mode.
  profile_b->SetIsOmitted(false);
  VerifyProfileListWasPushed({profile_a, profile_b});
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/false);
  web_ui()->ClearTrackedCalls();
}

TEST_F(SupervisedProfilePickerHandlerTest,
       RemoveLastSupervisedProfileEnablesGuestMode) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      GetIdentityManagerForProfile(profile_b));
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      GetIdentityManagerForProfile(profile_c));

  InitializeMainViewAndVerifyProfileList({profile_a, profile_b, profile_c});
  web_ui()->ClearTrackedCalls();

  base::FilePath b_path = profile_b->GetPath();
  profile_manager()->DeleteTestingProfile("B");
  VerifyProfileWasRemoved(b_path);
  // Guest mode is still set to disabled, as there are more supervised profiles.
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/false);
  web_ui()->ClearTrackedCalls();

  base::FilePath c_path = profile_c->GetPath();
  profile_manager()->DeleteTestingProfile("C");
  VerifyProfileWasRemoved(c_path);
  // Guest mode should be re-enabled after last supervised profile deletion.
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/true);
  web_ui()->ClearTrackedCalls();
}

TEST_F(SupervisedProfilePickerHandlerTest,
       SettingSupervisedProfileRemovesGuestMode) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");

  InitializeMainViewAndVerifyProfileList({profile_a, profile_b});
  web_ui()->ClearTrackedCalls();

  // Make Profile B supervised.
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      GetIdentityManagerForProfile(profile_b));

  // Guest mode should be set to disabled.
  VerifyIfGuestModeUpdateWasCalled(/*expected_guest_mode=*/false);
  web_ui()->ClearTrackedCalls();
}

// Regression test for crbug.com/378067760.
TEST_F(SupervisedProfilePickerHandlerTest,
       RemovingSupervisionFromProfileTriggersProfileUpdate) {
  ProfileAttributesEntry* profile = CreateTestingProfile("A");
  signin::IdentityManager* identity_manager =
      GetIdentityManagerForProfile(profile);

  // Make the profile supervised.
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      identity_manager);

  InitializeMainViewAndVerifyProfileList({profile});
  web_ui()->ClearTrackedCalls();

  // Remove supervision from the profile.
  supervised_user::SupervisedUserTestEnvironment::EnableRegularAccount(
      identity_manager);

  // An update of of the profile was triggered.
  // The method contains checks for the avatar badge.
  VerifyProfileListWasPushed({profile});
  web_ui()->ClearTrackedCalls();
}

TEST_F(SupervisedProfilePickerHandlerTest, SupervisedProfileWithAiRing) {
  base::test::ScopedFeatureList feature_list{
      switches::kEnableAiSubscriptionAvatarRing};
  ProfileAttributesEntry* profile = CreateTestingProfile("A");
  supervised_user::SupervisedUserTestEnvironment::EnableSupervisedAccount(
      GetIdentityManagerForProfile(profile));

  InitializeMainViewAndVerifyProfileList({profile});
  web_ui()->ClearTrackedCalls();

  // A supervised profile with an AI subscription shows both the supervision
  // badge and the AI ring, and its label mentions both.
  profile->SetAiSubscriptionTier(1);
  // Checks the supervised + AI membership label, badge and ring state.
  VerifyProfileListWasPushed({profile});

  // Make sure this test actually covers the AI ring.
  const base::DictValue& profile_state =
      web_ui()->call_data().back()->arg2()->GetList()[0].GetDict();
  EXPECT_TRUE(*profile_state.FindBool("hasAvatarRing"));
}

TEST_F(ProfilePickerHandlerTest, UpdateProfileOrder) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kProfilesReordering};
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  ProfileAttributesStorage* storage =
      profile_manager()->profile_attributes_storage();
  ASSERT_EQ(storage->GetAllProfilesAttributesSortedForDisplay(),
            std::vector<ProfileAttributesEntry*>(
                {profile_a, profile_b, profile_c, profile_d}));

  base::HistogramTester histogram_tester;

  // Perform first changes via drag and drop.
  {
    base::ListValue args;
    args.Append(0);  // `from_index`
    args.Append(2);  // `to_index`
    args.Append(static_cast<int>(ProfilePickerOrderUpdateType::kDragAndDrop));
    web_ui()->HandleReceivedMessage("updateProfileOrder", args);

    std::vector<ProfileAttributesEntry*> expected_profile_order{
        profile_b, profile_c, profile_a, profile_d};
    EXPECT_EQ(storage->GetAllProfilesAttributesSortedForDisplay(),
              expected_profile_order);
    EXPECT_EQ(GetProfilesAttributesForDisplay(), expected_profile_order);
    VerifyProfileListWasPushed(expected_profile_order);
    web_ui()->ClearTrackedCalls();
    histogram_tester.ExpectBucketCount("Profile.ProfilesOrderChanged",
                                       ProfileOrderUpdateType::kDragAndDrop,
                                       1u);
  }

  // Perform second changes via context menu button.
  {
    base::ListValue args;
    args.Append(1);  // `from_index`
    args.Append(3);  // `to_index`
    args.Append(
        static_cast<int>(ProfilePickerOrderUpdateType::kContextMenuButton));
    web_ui()->HandleReceivedMessage("updateProfileOrder", args);

    std::vector<ProfileAttributesEntry*> expected_profile_order{
        profile_b, profile_a, profile_d, profile_c};
    EXPECT_EQ(storage->GetAllProfilesAttributesSortedForDisplay(),
              expected_profile_order);
    EXPECT_EQ(GetProfilesAttributesForDisplay(), expected_profile_order);
    VerifyProfileListWasPushed(expected_profile_order);
    web_ui()->ClearTrackedCalls();
    histogram_tester.ExpectBucketCount(
        "Profile.ProfilesOrderChanged",
        ProfileOrderUpdateType::kContextMenuButton, 1u);
    histogram_tester.ExpectTotalCount("Profile.ProfilesOrderChanged", 2u);
  }
}

TEST_F(ProfilePickerHandlerTest, UpdateProfileOrderAndRename) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kProfilesReordering};
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  // Move `profile_a` from index 0 to index 2.
  {
    base::ListValue args;
    args.Append(0);  // `from_index`
    args.Append(2);  // `to_index`
    args.Append(static_cast<int>(ProfilePickerOrderUpdateType::kDragAndDrop));
    web_ui()->HandleReceivedMessage("updateProfileOrder", args);
    VerifyProfileListWasPushed({profile_b, profile_c, profile_a, profile_d});
    web_ui()->ClearTrackedCalls();
  }

  // Rename `profile_a` and verify that the updated profile order is preserved
  // when the new profile list is pushed.
  profile_a->SetLocalProfileName(u"X", false);
  VerifyProfileListWasPushed({profile_b, profile_c, profile_a, profile_d});
  web_ui()->ClearTrackedCalls();

  // Move `profile_a` (now at index 2) to index 1.
  {
    base::ListValue args;
    args.Append(2);  // `from_index`
    args.Append(1);  // `to_index`
    args.Append(
        static_cast<int>(ProfilePickerOrderUpdateType::kContextMenuButton));
    web_ui()->HandleReceivedMessage("updateProfileOrder", args);
    VerifyProfileListWasPushed({profile_b, profile_a, profile_c, profile_d});
    web_ui()->ClearTrackedCalls();
  }

  // Rename `profile_a` again and verify the new order is preserved.
  profile_a->SetLocalProfileName(u"Y", false);
  VerifyProfileListWasPushed({profile_b, profile_a, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();
}

TEST_F(ProfilePickerHandlerTest, ProfilesOrderChangedExternally) {
  base::test::ScopedFeatureList scoped_feature_list{
      switches::kProfilesReordering};
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");
  ProfileAttributesEntry* profile_c = CreateTestingProfile("C");
  ProfileAttributesEntry* profile_d = CreateTestingProfile("D");

  InitializeMainViewAndVerifyProfileList(
      {profile_a, profile_b, profile_c, profile_d});
  web_ui()->ClearTrackedCalls();

  ProfileAttributesStorage* storage =
      profile_manager()->profile_attributes_storage();

  // Updating the profile order directly in storage should notify the handler
  // and push the updated profile list to the WebUI.
  storage->UpdateProfilesOrderPref(0, 2, ProfileOrderUpdateType::kDragAndDrop);
  VerifyProfileListWasPushed({profile_b, profile_c, profile_a, profile_d});
  web_ui()->ClearTrackedCalls();
}

class ProfilePickerHandlerGlicVersionTest : public ProfilePickerHandlerTest {
 public:
  ProfilePickerHandlerGlicVersionTest()
      : ProfilePickerHandlerTest(ProfilePickerHandler::Version::kGlic) {}
};

TEST_F(ProfilePickerHandlerGlicVersionTest, FilteringProfileEntries) {
  ProfileAttributesEntry* eligible_1 = CreateTestingProfile("E1");
  eligible_1->SetIsGlicEligible(true);
  ProfileAttributesEntry* eligible_2 = CreateTestingProfile("E2");
  eligible_2->SetIsGlicEligible(true);

  ProfileAttributesEntry* ineligible_1 = CreateTestingProfile("I1");
  ineligible_1->SetIsGlicEligible(false);

  InitializeMainViewAndVerifyProfileList({eligible_1, eligible_2});
}

TEST_F(ProfilePickerHandlerGlicVersionTest, ChangeGlicEligibility) {
  ProfileAttributesEntry* eligible_1 = CreateTestingProfile("E1");
  eligible_1->SetIsGlicEligible(true);
  ProfileAttributesEntry* ineligible_1 = CreateTestingProfile("I1");
  ineligible_1->SetIsGlicEligible(false);

  InitializeMainViewAndVerifyProfileList({eligible_1});
  web_ui()->ClearTrackedCalls();

  // Test that regular updates that trigger PushProfilesList() work.
  eligible_1->SetLocalProfileName(u"E1 Renamed", false);
  VerifyProfileListWasPushed({eligible_1});
  web_ui()->ClearTrackedCalls();

  // Profile becomes Glic eligible: added to list and pushed.
  ineligible_1->SetIsGlicEligible(true);
  VerifyProfileListWasPushed({eligible_1, ineligible_1});
  web_ui()->ClearTrackedCalls();

  // Test that regular updates that trigger PushProfilesList() work with
  // multiple profiles.
  ineligible_1->SetLocalProfileName(u"I1 Renamed", false);
  VerifyProfileListWasPushed({eligible_1, ineligible_1});
  web_ui()->ClearTrackedCalls();

  // Profile becomes ineligible: removed from list.
  ineligible_1->SetIsGlicEligible(false);
  VerifyProfileWasRemoved(ineligible_1->GetPath());
  web_ui()->ClearTrackedCalls();

  // Trigger PushProfilesList() after removal to verify profiles_order_ remains
  // consistent.
  eligible_1->SetLocalProfileName(u"E1 Renamed Again", false);
  VerifyProfileListWasPushed({eligible_1});
  web_ui()->ClearTrackedCalls();

  // Last profile becomes ineligible: removed from list.
  eligible_1->SetIsGlicEligible(false);
  VerifyProfileWasRemoved(eligible_1->GetPath());
  web_ui()->ClearTrackedCalls();

  // Trigger PushProfilesList() on empty list to verify no crash.
  eligible_1->SetLocalProfileName(u"E1 Final", false);
  VerifyProfileListWasPushed({});
}

TEST_F(ProfilePickerHandlerGlicVersionTest, ChangeAiSubscriptionTier) {
  ProfileAttributesEntry* eligible_1 = CreateTestingProfile("E1");
  eligible_1->SetIsGlicEligible(true);
  ProfileAttributesEntry* ineligible_1 = CreateTestingProfile("I1");
  ineligible_1->SetIsGlicEligible(false);

  InitializeMainViewAndVerifyProfileList({eligible_1});
  web_ui()->ClearTrackedCalls();

  // Changing the AI subscription tier on an eligible profile pushes an update.
  eligible_1->SetAiSubscriptionTier(1);
  VerifyProfileListWasPushed({eligible_1});
  web_ui()->ClearTrackedCalls();

  // Changing the AI subscription tier on an ineligible profile does not add it
  // to the Glic profile picker list, and does not crash.
  ineligible_1->SetAiSubscriptionTier(1);
  VerifyProfileListWasPushed({eligible_1});
  web_ui()->ClearTrackedCalls();
}

// Regression test for crbug.com/580195900: if a locked profile's primary
// account is cleared while loading for reauth (or has an empty GAIA ID),
// `OnProfileLoadedForSwitchToReauth` should not proceed to
// `ProfilePickerReauthProvider` and should show `ReauthNotAllowed` for an
// active profile.
TEST_F(ProfilePickerHandlerTest,
       LockedProfileMissingGaiaIdOnLoadShowsReauthNotAllowed) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  ProfileAttributesEntry* entry = CreateTestingProfile("LockedProfile");
  InitializeMainViewAndVerifyProfileList({entry});

  entry->SetActiveTimeToNow();
  entry->LockForceSigninProfile(true);
  // Simulate `ProfileAttributesEntry` having a username without a GAIA ID so
  // `GetSigninState() != SigninState::kNotSignedIn` triggers the reauth load
  // path, while reauth itself cannot proceed without a GAIA ID.
  entry->SetAuthInfo(GaiaId(), u"user@gmail.com",
                     /*is_consented_primary_account=*/false);
  web_ui()->ClearTrackedCalls();

  base::ListValue args;
  args.Append(base::FilePathToValue(entry->GetPath()));
  web_ui()->HandleReceivedMessage("launchSelectedProfile", args);

  ForceSigninUIError::UiTexts expected_error =
      ForceSigninUIError::ReauthNotAllowed().GetErrorTexts();

  ASSERT_GE(web_ui()->call_data().size(), 2u);
  const content::TestWebUI::CallData& dialog_call =
      *web_ui()->call_data()[web_ui()->call_data().size() - 2];
  EXPECT_EQ("cr.webUIListenerCallback", dialog_call.function_name());
  EXPECT_EQ("display-signin-error-dialog", dialog_call.arg1()->GetString());
  EXPECT_EQ(base::UTF16ToUTF8(expected_error.first),
            dialog_call.arg2()->GetString());
  EXPECT_EQ(base::UTF16ToUTF8(expected_error.second),
            dialog_call.arg3()->GetString());
  EXPECT_TRUE(dialog_call.arg4()->GetString().empty());

  const content::TestWebUI::CallData& reset_call =
      *web_ui()->call_data().back();
  EXPECT_EQ("cr.webUIListenerCallback", reset_call.function_name());
  EXPECT_EQ("reset-picker-buttons", reset_call.arg1()->GetString());
  EXPECT_FALSE(reset_call.arg2()->GetBool());
}

TEST_F(ProfilePickerHandlerTest,
       OnProfileLoadedForSwitchToReauthHandlesSignedOutAndNullProfile) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  ProfileAttributesEntry* entry = CreateTestingProfile("SignedOutLocked");
  InitializeMainViewAndVerifyProfileList({entry});
  web_ui()->ClearTrackedCalls();

  // Null profile (failed load) resets picker buttons cleanly.
  CallOnProfileLoadedForSwitchToReauth(nullptr);
  ASSERT_EQ(web_ui()->call_data().size(), 1u);
  EXPECT_EQ("reset-picker-buttons",
            web_ui()->call_data().back()->arg1()->GetString());
  EXPECT_FALSE(web_ui()->call_data().back()->arg2()->GetBool());
  web_ui()->ClearTrackedCalls();

  // Active locked profile whose primary account was cleared during load shows
  // `ReauthNotAllowed` and resets picker buttons.
  Profile* profile =
      profile_manager()->profile_manager()->GetProfileByPath(entry->GetPath());
  ASSERT_TRUE(profile);
  entry->SetActiveTimeToNow();
  entry->LockForceSigninProfile(true);
  ASSERT_TRUE(entry->GetGAIAId().empty());

  CallOnProfileLoadedForSwitchToReauth(profile);
  ForceSigninUIError::UiTexts expected_error =
      ForceSigninUIError::ReauthNotAllowed().GetErrorTexts();
  ASSERT_EQ(web_ui()->call_data().size(), 2u);
  EXPECT_EQ("display-signin-error-dialog",
            web_ui()->call_data()[0]->arg1()->GetString());
  EXPECT_EQ(base::UTF16ToUTF8(expected_error.first),
            web_ui()->call_data()[0]->arg2()->GetString());
  EXPECT_EQ("reset-picker-buttons",
            web_ui()->call_data()[1]->arg1()->GetString());
  EXPECT_FALSE(web_ui()->call_data()[1]->arg2()->GetBool());
}

TEST_F(ProfilePickerHandlerTest,
       ConfirmProfileSwitchIgnoresMissingOmittedAndClosedPicker) {
  ProfileAttributesEntry* entry = CreateTestingProfile("LockedSwitchProfile");
  ProfileAttributesEntry* omitted_entry =
      CreateTestingProfile("OmittedSwitchProfile");
  omitted_entry->SetIsEphemeral(true);
  omitted_entry->SetIsOmitted(true);
  InitializeMainViewAndVerifyProfileList({entry});

  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  entry->SetActiveTimeToNow();
  entry->LockForceSigninProfile(true);
  omitted_entry->SetActiveTimeToNow();
  omitted_entry->LockForceSigninProfile(true);
  web_ui()->ClearTrackedCalls();

  // Unknown profile path is ignored without crashing or firing WebUI callbacks.
  base::ListValue missing_args;
  missing_args.Append(base::FilePathToValue(
      profile_manager()->profiles_dir().AppendASCII("MissingProfile")));
  web_ui()->HandleReceivedMessage("confirmProfileSwitch", missing_args);
  EXPECT_TRUE(web_ui()->call_data().empty());

  // Omitted profile path is ignored without crashing or firing WebUI callbacks.
  base::ListValue omitted_args;
  omitted_args.Append(base::FilePathToValue(omitted_entry->GetPath()));
  web_ui()->HandleReceivedMessage("confirmProfileSwitch", omitted_args);
  EXPECT_TRUE(web_ui()->call_data().empty());

  // When `ProfilePicker` is not open, confirming a switch to a locked profile
  // is a safe no-op.
  ASSERT_FALSE(ProfilePicker::IsOpen());
  base::ListValue args;
  args.Append(base::FilePathToValue(entry->GetPath()));
  web_ui()->HandleReceivedMessage("confirmProfileSwitch", args);
  EXPECT_TRUE(web_ui()->call_data().empty());
}

TEST_F(ProfilePickerHandlerTest,
       TryLaunchLockedProfileWhenInitializedDefersUntilMainViewInitialize) {
  ProfileAttributesEntry* entry = CreateTestingProfile("DeferredLockedProfile");
  ProfileAttributesEntry* omitted_entry =
      CreateTestingProfile("OmittedLockedProfile");
  omitted_entry->SetIsEphemeral(true);
  omitted_entry->SetIsOmitted(true);
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  entry->SetActiveTimeToNow();
  entry->LockForceSigninProfile(true);
  omitted_entry->SetActiveTimeToNow();
  omitted_entry->LockForceSigninProfile(true);
  web_ui()->ClearTrackedCalls();

  // Before `mainViewInitialize`, the launch is deferred.
  handler()->TryLaunchLockedProfileWhenInitialized(entry->GetPath());
  EXPECT_TRUE(web_ui()->call_data().empty());

  base::ListValue empty_args;
  web_ui()->HandleReceivedMessage("mainViewInitialize", empty_args);

  ForceSigninUIError::UiTexts expected_error =
      ForceSigninUIError::ReauthNotAllowed().GetErrorTexts();
  ASSERT_EQ(web_ui()->call_data().size(), 3u);
  EXPECT_EQ(web_ui()->call_data()[0]->arg1()->GetString(),
            "profiles-list-changed");
  EXPECT_EQ(web_ui()->call_data()[1]->arg1()->GetString(),
            "display-signin-error-dialog");
  EXPECT_EQ(web_ui()->call_data()[1]->arg2()->GetString(),
            base::UTF16ToUTF8(expected_error.first));
  EXPECT_EQ(web_ui()->call_data()[2]->arg1()->GetString(),
            "reset-picker-buttons");
  EXPECT_FALSE(web_ui()->call_data()[2]->arg2()->GetBool());

  // Omitted locked profiles are ignored even after `mainViewInitialize`.
  web_ui()->ClearTrackedCalls();
  handler()->TryLaunchLockedProfileWhenInitialized(omitted_entry->GetPath());
  EXPECT_TRUE(web_ui()->call_data().empty());

  // Disallowing JavaScript resets `main_view_initialized_` and clears any
  // pending locked-profile switch path.
  web_ui()->ClearTrackedCalls();
  handler()->DisallowJavascript();
  handler()->AllowJavascriptForTesting();
  handler()->TryLaunchLockedProfileWhenInitialized(entry->GetPath());
  EXPECT_TRUE(web_ui()->call_data().empty());
  handler()->DisallowJavascript();
  web_ui()->HandleReceivedMessage("mainViewInitialize", empty_args);
  ASSERT_EQ(web_ui()->call_data().size(), 1u);
  EXPECT_EQ(web_ui()->call_data()[0]->arg1()->GetString(),
            "profiles-list-changed");
}

TEST_F(ProfilePickerHandlerTest, ResetPickerButtons) {
  // Before JavaScript is allowed, `ResetPickerButtons()` is a no-op and does
  // not enable JavaScript prematurely.
  ASSERT_FALSE(handler()->IsJavascriptAllowed());
  handler()->ResetPickerButtons();
  EXPECT_FALSE(handler()->IsJavascriptAllowed());
  EXPECT_TRUE(web_ui()->call_data().empty());

  ProfileAttributesEntry* entry = CreateTestingProfile("ResetButtonsProfile");
  InitializeMainViewAndVerifyProfileList({entry});
  web_ui()->ClearTrackedCalls();

  handler()->ResetPickerButtons();
  ASSERT_EQ(web_ui()->call_data().size(), 2u);
  EXPECT_EQ(web_ui()->call_data()[0]->function_name(),
            "cr.webUIListenerCallback");
  EXPECT_EQ(web_ui()->call_data()[0]->arg1()->GetString(),
            "load-signin-finished");
  EXPECT_FALSE(web_ui()->call_data()[0]->arg2()->GetBool());
  EXPECT_EQ(web_ui()->call_data()[1]->function_name(),
            "cr.webUIListenerCallback");
  EXPECT_EQ(web_ui()->call_data()[1]->arg1()->GetString(),
            "reset-picker-buttons");
  EXPECT_FALSE(web_ui()->call_data()[1]->arg2()->GetBool());

  // After JavaScript is disallowed, `ResetPickerButtons()` is again a no-op.
  handler()->DisallowJavascript();
  web_ui()->ClearTrackedCalls();
  handler()->ResetPickerButtons();
  EXPECT_FALSE(handler()->IsJavascriptAllowed());
  EXPECT_TRUE(web_ui()->call_data().empty());
}

class ProfilePickerHandlerOmniboxEverywhereVersionTest
    : public ProfilePickerHandlerTest {
 public:
  ProfilePickerHandlerOmniboxEverywhereVersionTest()
      : ProfilePickerHandlerTest(
            ProfilePickerHandler::Version::kOmniboxEverywhere) {}
};

TEST_F(ProfilePickerHandlerOmniboxEverywhereVersionTest, AllProfilesDisplayed) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  ProfileAttributesEntry* profile_b = CreateTestingProfile("B");

  InitializeMainViewAndVerifyProfileList({profile_a, profile_b});
}

TEST_F(ProfilePickerHandlerOmniboxEverywhereVersionTest,
       LockedProfileReauthShowsNotSupportedError) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  ProfileAttributesEntry* entry = CreateTestingProfile("LockedProfile");
  InitializeMainViewAndVerifyProfileList({entry});

  entry->SetActiveTimeToNow();
  entry->LockForceSigninProfile(true);
  entry->SetAuthInfo(GaiaId("gaia_id"), u"user@gmail.com",
                     /*is_consented_primary_account=*/false);
  web_ui()->ClearTrackedCalls();

  base::ListValue args;
  args.Append(base::FilePathToValue(entry->GetPath()));
  web_ui()->HandleReceivedMessage("launchSelectedProfile", args);

  ForceSigninUIError::UiTexts expected_error =
      ForceSigninUIError::ReauthNotSupportedByOmniboxEverywhereFlow()
          .GetErrorTexts();
  ASSERT_EQ(web_ui()->call_data().size(), 2u);
  EXPECT_EQ("display-signin-error-dialog",
            web_ui()->call_data()[0]->arg1()->GetString());
  EXPECT_EQ(base::UTF16ToUTF8(expected_error.first),
            web_ui()->call_data()[0]->arg2()->GetString());
  EXPECT_EQ("reset-picker-buttons",
            web_ui()->call_data()[1]->arg1()->GetString());
  EXPECT_FALSE(web_ui()->call_data()[1]->arg2()->GetBool());
}

TEST_F(ProfilePickerHandlerOmniboxEverywhereVersionTest,
       UnusedLockedDefaultProfileShowsNotSupportedError) {
  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  ProfileAttributesEntry* entry = CreateTestingProfile("UnusedDefaultProfile");
  InitializeMainViewAndVerifyProfileList({entry});

  entry->LockForceSigninProfile(true);
  ASSERT_TRUE(entry->GetActiveTime().is_null());
  web_ui()->ClearTrackedCalls();

  base::ListValue args;
  args.Append(base::FilePathToValue(entry->GetPath()));
  web_ui()->HandleReceivedMessage("launchSelectedProfile", args);

  ForceSigninUIError::UiTexts expected_error =
      ForceSigninUIError::ReauthNotSupportedByOmniboxEverywhereFlow()
          .GetErrorTexts();
  ASSERT_EQ(web_ui()->call_data().size(), 2u);
  EXPECT_EQ("display-signin-error-dialog",
            web_ui()->call_data()[0]->arg1()->GetString());
  EXPECT_EQ(base::UTF16ToUTF8(expected_error.first),
            web_ui()->call_data()[0]->arg2()->GetString());
  EXPECT_EQ("reset-picker-buttons",
            web_ui()->call_data()[1]->arg1()->GetString());
  EXPECT_FALSE(web_ui()->call_data()[1]->arg2()->GetBool());
}

TEST_F(ProfilePickerHandlerOmniboxEverywhereVersionTest,
       DisabledActionsAreNoOps) {
  ProfileAttributesEntry* profile_a = CreateTestingProfile("A");
  InitializeMainViewAndVerifyProfileList({profile_a});
  web_ui()->ClearTrackedCalls();

  web_ui()->HandleReceivedMessage("selectNewAccount", base::ListValue());
  web_ui()->HandleReceivedMessage("continueWithoutAccount", base::ListValue());
  web_ui()->HandleReceivedMessage("launchGuestProfile", base::ListValue());
  web_ui()->HandleReceivedMessage("cancelProfileSwitch", base::ListValue());

  EXPECT_TRUE(web_ui()->call_data().empty());
}

namespace {

class MockProfilePickerFlowDelegate : public ProfilePickerFlowDelegate {
 public:
  MOCK_METHOD(void,
              PickProfile,
              (const base::FilePath& profile_path,
               ProfilePicker::ProfilePickingArgs args,
               base::OnceCallback<void(bool)> pick_profile_complete_callback),
              (override));
  MOCK_METHOD(void,
              SwitchToSignIn,
              (ProfilePicker::ProfileInfo profile_info,
               base::OnceCallback<void(bool)> switch_finished_callback),
              (override));
  MOCK_METHOD(
      void,
      SwitchToReauth,
      (Profile * profile,
       base::OnceCallback<void(bool)> switch_finished_callback,
       base::OnceCallback<void(const ForceSigninUIError&)> on_error_callback),
      (override));
  MOCK_METHOD(void,
              SwitchToSignedOutPostIdentityFlow,
              (std::optional<SkColor> profile_color),
              (override));
  MOCK_METHOD(void, CancelSignInFlow, (), (override));
  MOCK_METHOD(void,
              ConfirmProfileSwitchToLockedProfile,
              (const base::FilePath& profile_path),
              (override));
};

}  // namespace

TEST_F(ProfilePickerHandlerTest, DispatchesActionsToBoundFlowDelegate) {
  ProfileAttributesEntry* unlocked_entry =
      CreateTestingProfile("UnlockedProfile");
  ProfileAttributesEntry* locked_entry = CreateTestingProfile("LockedProfile");
  ProfileAttributesEntry* fresh_locked_entry =
      CreateTestingProfile("FreshLockedProfile");
  ProfileAttributesEntry* reauth_entry = CreateTestingProfile("ReauthProfile");
  InitializeMainViewAndVerifyProfileList(
      {fresh_locked_entry, locked_entry, reauth_entry, unlocked_entry});
  web_ui()->ClearTrackedCalls();

  // Without a bound delegate, flow messages are safe no-ops and do not record
  // profile launch metrics.
  ASSERT_EQ(ProfilePickerFlowDelegate::FromWebContentsForTesting(
                web_ui()->GetWebContents()),
            nullptr);
  {
    base::HistogramTester histogram_tester;
    base::ListValue args;
    args.Append(base::Value());
    web_ui()->HandleReceivedMessage("selectNewAccount", args);
    web_ui()->HandleReceivedMessage("continueWithoutAccount", args);
    web_ui()->HandleReceivedMessage("cancelProfileSwitch", base::ListValue());
    ASSERT_TRUE(web_ui()->call_data().empty());
    histogram_tester.ExpectTotalCount("ProfilePicker.UserAction", 0);
  }

  testing::StrictMock<MockProfilePickerFlowDelegate> delegate;
  ProfilePickerFlowDelegate::ScopedBinding binding(web_ui()->GetWebContents(),
                                                   &delegate);

  // `launchSelectedProfile` routes to `PickProfile`.
  EXPECT_CALL(delegate,
              PickProfile(unlocked_entry->GetPath(), testing::_, testing::_));
  {
    base::ListValue args;
    args.Append(base::FilePathToValue(unlocked_entry->GetPath()));
    web_ui()->HandleReceivedMessage("launchSelectedProfile", args);
  }

  // `launchGuestProfile` routes to `PickProfile` for the guest path.
  EXPECT_CALL(delegate, PickProfile(ProfileManager::GetGuestProfilePath(),
                                    testing::_, testing::_));
  web_ui()->HandleReceivedMessage("launchGuestProfile", base::ListValue());

  // `selectNewAccount` routes to `SwitchToSignIn`.
  EXPECT_CALL(delegate,
              SwitchToSignIn(ProfilePicker::ProfileInfo(
                                 std::optional<SkColor>(SK_ColorBLUE)),
                             testing::_));
  {
    base::ListValue args;
    args.Append(static_cast<int>(SK_ColorBLUE));
    web_ui()->HandleReceivedMessage("selectNewAccount", args);
  }

  // `continueWithoutAccount` routes to `SwitchToSignedOutPostIdentityFlow`.
  EXPECT_CALL(delegate, SwitchToSignedOutPostIdentityFlow(
                            std::optional<SkColor>(SK_ColorGREEN)));
  {
    base::ListValue args;
    args.Append(static_cast<int>(SK_ColorGREEN));
    web_ui()->HandleReceivedMessage("continueWithoutAccount", args);
  }

  // `confirmProfileSwitch` routes to `PickProfile` for unlocked profiles and
  // `ConfirmProfileSwitchToLockedProfile` for locked profiles.
  EXPECT_CALL(delegate,
              PickProfile(unlocked_entry->GetPath(), testing::_, testing::_));
  {
    base::ListValue args;
    args.Append(base::FilePathToValue(unlocked_entry->GetPath()));
    web_ui()->HandleReceivedMessage("confirmProfileSwitch", args);
  }

  signin_util::ScopedForceSigninSetterForTesting force_signin_setter{true};
  locked_entry->SetActiveTimeToNow();
  locked_entry->LockForceSigninProfile(true);
  EXPECT_CALL(delegate,
              ConfirmProfileSwitchToLockedProfile(locked_entry->GetPath()));
  {
    base::ListValue args;
    args.Append(base::FilePathToValue(locked_entry->GetPath()));
    web_ui()->HandleReceivedMessage("confirmProfileSwitch", args);
  }

  // Launching a never-active locked profile routes to `SwitchToSignIn` with the
  // profile path.
  ASSERT_TRUE(fresh_locked_entry->GetActiveTime().is_null());
  fresh_locked_entry->LockForceSigninProfile(true);
  EXPECT_CALL(
      delegate,
      SwitchToSignIn(ProfilePicker::ProfileInfo(fresh_locked_entry->GetPath()),
                     testing::_));
  {
    base::ListValue args;
    args.Append(base::FilePathToValue(fresh_locked_entry->GetPath()));
    web_ui()->HandleReceivedMessage("launchSelectedProfile", args);
  }

  // Loading a signed-in locked profile for reauth routes to `SwitchToReauth`.
  Profile* reauth_profile =
      profile_manager()->profile_manager()->GetProfileByPath(
          reauth_entry->GetPath());
  ASSERT_TRUE(reauth_profile);
  reauth_entry->SetActiveTimeToNow();
  reauth_entry->SetAuthInfo(GaiaId("gaia_id"), u"reauth@gmail.com",
                            /*is_consented_primary_account=*/false);
  reauth_entry->LockForceSigninProfile(true);
  EXPECT_CALL(delegate, SwitchToReauth(reauth_profile, testing::_, testing::_));
  CallOnProfileLoadedForSwitchToReauth(reauth_profile);

  // `cancelProfileSwitch` routes to `CancelSignInFlow`.
  EXPECT_CALL(delegate, CancelSignInFlow());
  web_ui()->HandleReceivedMessage("cancelProfileSwitch", base::ListValue());
}
