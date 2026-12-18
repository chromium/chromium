// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/profile_dynamic_menu.h"

#include <memory>
#include <string>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_test_base.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/webauthn/passkey_unlock_error_strings.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/sync/test/test_sync_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/color/color_id.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/widget/widget.h"

class ProfileDynamicMenuTest : public ActionAppMenuTestBase {
 public:
  ProfileDynamicMenuTest() = default;
  ~ProfileDynamicMenuTest() override = default;

  void SetUp() override {
    ActionAppMenuTestBase::SetUp();

    SyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
  }
};

TEST_F(ProfileDynamicMenuTest, BuildSyncSection_GuestProfile) {
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(guest_profile.get()));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildSyncSection(parent_item.get());

  // For guest profile, sync section is omitted.
  EXPECT_TRUE(parent_item->GetChildren().children().empty());
}

TEST_F(ProfileDynamicMenuTest, BuildSyncSection_IncognitoProfile) {
  Profile* incognito_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(incognito_profile));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildSyncSection(parent_item.get());

  // For incognito profile, sync section is omitted.
  EXPECT_TRUE(parent_item->GetChildren().children().empty());
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ProfileDynamicMenuTest, BuildSyncSection_StandardProfile) {
  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildSyncSection(parent_item.get());

  EXPECT_FALSE(parent_item->GetChildren().children().empty());
  // Verify the sync section divider is added.
  EXPECT_EQ(parent_item->GetChildren().children().back()->GetProperty(
                AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
}

TEST_F(ProfileDynamicMenuTest, BuildSyncSection_SignedInProfile) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  signin::MakePrimaryAccountAvailable(identity_manager, "test@example.com",
                                      signin::ConsentLevel::kSignin);

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildSyncSection(parent_item.get());

  // When signed in, sync section header should show the signed-in message with
  // email.
  EXPECT_FALSE(parent_item->GetChildren().children().empty());
  EXPECT_EQ(
      parent_item->GetChildren().children().front()->GetActionItem()->GetText(),
      l10n_util::GetStringFUTF16(IDS_PROFILE_ROW_SIGNED_IN_MESSAGE_WITH_EMAIL,
                                 {u"test@example.com"}));
}

TEST_F(ProfileDynamicMenuTest, BuildSyncSection_SyncError) {
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<syncer::TestSyncService>();
            service->SetPassphraseRequired();
            return service;
          }));

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  signin::MakePrimaryAccountAvailable(identity_manager, "test@example.com",
                                      signin::ConsentLevel::kSignin);

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildSyncSection(parent_item.get());

  // When Sync has a passphrase error, the passphrase dialog action row should
  // be populated.
  EXPECT_NE(FindBaseAction(parent_item.get(), kActionShowSyncPassphraseDialog),
            nullptr);
}

TEST_F(ProfileDynamicMenuTest, BuildSyncSection_PasskeysLockedError) {
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            auto service = std::make_unique<syncer::TestSyncService>();
            service->SetPasskeysLocked(true);
            return service;
          }));

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile_.get());
  signin::MakePrimaryAccountAvailable(identity_manager, "test@example.com",
                                      signin::ConsentLevel::kSignin);

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildSyncSection(parent_item.get());

  actions::BaseAction* passkey_action =
      FindBaseAction(parent_item.get(), kActionShowPasskeyUnlock);
  ASSERT_NE(passkey_action, nullptr);
  const std::u16string* text_override =
      passkey_action->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(text_override, nullptr);
  EXPECT_EQ(*text_override, webauthn::GetPasskeyErrorProfileMenuButtonLabel());
  const ui::ImageModel* icon_override =
      passkey_action->GetProperty(AppMenuActionItem::kIconOverrideKey);
  ASSERT_NE(icon_override, nullptr);
  EXPECT_FALSE(icon_override->IsEmpty());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(ProfileDynamicMenuTest, BuildOtherProfiles_MultipleProfiles) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("Profile 1");
  profile_manager.CreateTestingProfile("Profile 2");

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile1));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildOtherProfiles(parent_item.get());

  const auto& children = parent_item->GetChildren().children();
  ASSERT_EQ(children.size(), 4u);
  EXPECT_EQ(children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[1]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(children[1]->GetActionItem()->GetText(),
            l10n_util::GetStringUTF16(IDS_OTHER_CHROME_PROFILES_TITLE));
  EXPECT_EQ(children[2]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(children[2]->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  EXPECT_EQ(children[2]->GetActionItem()->GetText(), u"Profile 2");
  ASSERT_NE(children[2]->GetProperty(AppMenuActionItem::kSearchContextKey),
            nullptr);
  EXPECT_EQ(*children[2]->GetProperty(AppMenuActionItem::kSearchContextKey),
            l10n_util::GetStringUTF16(IDS_OTHER_CHROME_PROFILES_TITLE));
  EXPECT_EQ(children[3]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
}

TEST_F(ProfileDynamicMenuTest, BuildOtherProfiles_SingleProfile) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("Profile 1");

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile1));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildOtherProfiles(parent_item.get());

  // With a single profile, divider and header are present, but no entries and
  // no trailing separator.
  const auto& children = parent_item->GetChildren().children();
  ASSERT_EQ(children.size(), 2u);
  EXPECT_EQ(children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[1]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(children[1]->GetActionItem()->GetText(),
            l10n_util::GetStringUTF16(IDS_OTHER_CHROME_PROFILES_TITLE));
}

TEST_F(ProfileDynamicMenuTest, BuildOtherProfiles_GuestProfile) {
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(guest_profile.get()));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildOtherProfiles(parent_item.get());

  EXPECT_TRUE(parent_item->GetChildren().children().empty());
}

TEST_F(ProfileDynamicMenuTest,
       BuildOtherProfiles_AmpersandInProfileNameNotMnemonic) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("Profile 1");
  profile_manager.CreateTestingProfile("Jane&Doe");

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile1));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildOtherProfiles(parent_item.get());

  const auto& children = parent_item->GetChildren().children();
  ASSERT_EQ(children.size(), 4u);
  // GetProfileMenuDisplayName escapes '&' once; BuildOtherProfiles must not
  // escape it a second time.
  EXPECT_EQ(children[2]->GetActionItem()->GetTextWithMnemonic(), u"Jane&&Doe");
  EXPECT_EQ(children[2]->GetActionItem()->GetText(), u"Jane&Doe");
}

TEST_F(ProfileDynamicMenuTest, BuildOtherProfiles_AiSubscriptionAvatarRing) {
  base::test::ScopedFeatureList feature_list(
      switches::kEnableAiSubscriptionAvatarRing);
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("Profile 1");
  TestingProfile* profile2 = profile_manager.CreateTestingProfile("Profile 2");
  ProfileAttributesEntry* profile2_entry =
      profile_manager.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile2->GetPath());
  ASSERT_NE(profile2_entry, nullptr);
  profile2_entry->SetAiSubscriptionTier(1);

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile1));

  ProfileDynamicMenu menu(&mock_window_interface_);
  auto parent_item = actions::ActionItem::Builder().Build();

  menu.BuildOtherProfiles(parent_item.get());

  const auto& children = parent_item->GetChildren().children();
  ASSERT_EQ(children.size(), 4u);
  actions::BaseAction* profile_row = children[2].get();
  EXPECT_EQ(profile_row->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  const int avatar_size =
      GetLayoutConstant(LayoutConstant::kAppMenuProfileRowAvatarIconSize);
  const int expected_ringed_size =
      avatar_size +
      2 * (kAvatarRingGapDip + GetAvatarRingThickness(avatar_size));
  EXPECT_EQ(profile_row->GetActionItem()->GetImage().Size(),
            gfx::Size(expected_ringed_size, expected_ringed_size));
  EXPECT_EQ(profile_row->GetActionItem()->GetAccessibleName(),
            l10n_util::GetStringFUTF16(
                IDS_PROFILE_AVATAR_NAME_WITH_AI_MEMBERSHIP, u"Profile 2"));
}
