// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/action_app_menu_manager.h"

#include <algorithm>
#include <memory>

#include "base/functional/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/defaults.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/actions_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/profiles/profile_view_utils.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service_factory.h"
#include "chrome/browser/ui/safety_hub/safe_browsing_result.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_test_base.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/bookmarks/common/bookmark_bar_visibility_state.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/history/core/common/pref_names.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/skills/features.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/user_education/common/tutorial/tutorial_description.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/view_class_properties.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/signin/public/base/signin_switches.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "base/test/scoped_command_line.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#endif

namespace {

using testing::IsEmpty;
using testing::Return;

send_tab_to_self::StubSendTabToSelfSyncService*
InstallStubSendTabToSelfSyncService(Profile* profile) {
  return static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
      SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile,
          base::BindRepeating(
              [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
                return std::make_unique<
                    send_tab_to_self::StubSendTabToSelfSyncService>();
              })));
}

actions::BaseAction* FindSendTabToSelfAction(actions::ActionItem* root) {
  for (const auto& section : root->GetChildren().children()) {
    for (const auto& item : section->GetChildren().children()) {
      if (item->GetActionItem()->GetActionId() != kActionSaveAndShareSubmenu) {
        continue;
      }
      for (const auto& child : item->GetChildren().children()) {
        if (child->GetActionItem()->GetActionId() == kActionSendTabToSelf) {
          return child.get();
        }
      }
    }
  }
  return nullptr;
}

class ActionAppMenuManagerTest : public ActionAppMenuTestBase {
 protected:
  actions::ActionItem* GetBlockSection(actions::ActionItem* root) {
    for (const auto& child : root->GetChildren().children()) {
      if (child->GetProperty(AppMenuActionItem::kDisplayTypeKey) ==
          AppMenuActionItem::DisplayType::kBlock) {
        return child->GetActionItem();
      }
    }
    return nullptr;
  }

  actions::ActionItem* GetYourChromeSection(actions::ActionItem* root) {
    for (const auto& child : root->GetChildren().children()) {
      if (child->GetProperty(AppMenuActionItem::kContainerColorKey) ==
          kColorAppMenuYourChromeBackground) {
        return child->GetActionItem();
      }
    }
    return nullptr;
  }

  signin::IdentityManager* SignIn(
      signin::ConsentLevel consent_level = signin::ConsentLevel::kSignin,
      Profile* profile = nullptr) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile ? profile
                                                      : profile_.get());
    signin::MakePrimaryAccountAvailable(identity_manager, "test@example.com",
                                        consent_level);
    return identity_manager;
  }
};

class ActionAppMenuManagerIsolatedModeTest : public ActionAppMenuManagerTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

TEST_F(ActionAppMenuManagerTest, ProxySyncsWithDelegateAndInvokes) {
  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* delegate = actions::ActionManager::Get().FindAction(
      kActionShowPasswordManager, nullptr);
  ASSERT_NE(delegate, nullptr);

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  actions::BaseAction* passwords_submenu = nullptr;
  for (const auto& child : your_chrome_section->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() ==
        kActionPasswordsAndAutofillSubmenu) {
      passwords_submenu = child.get();
      break;
    }
  }
  ASSERT_NE(passwords_submenu, nullptr);
  actions::ActionItem* passwords_proxy =
      passwords_submenu->GetChildren().children()[0]->GetActionItem();

  // Test dynamic synchronization.
  EXPECT_EQ(passwords_proxy->GetText(), u"Password Manager");
  delegate->SetText(u"Passwords Title");
  EXPECT_EQ(passwords_proxy->GetText(), u"Passwords Title");

  EXPECT_TRUE(passwords_proxy->GetEnabled());
  delegate->SetEnabled(false);
  EXPECT_FALSE(passwords_proxy->GetEnabled());

  // Re-enable the delegate so that InvokeAction() can execute the callback.
  delegate->SetEnabled(true);
  EXPECT_TRUE(passwords_proxy->GetEnabled());

  EXPECT_CALL(mock_action_invoked_,
              Call(kActionShowPasswordManager, testing::_, testing::_))
      .Times(1);
  passwords_proxy->InvokeAction();
  testing::Mock::VerifyAndClearExpectations(&mock_action_invoked_);
}

TEST_F(ActionAppMenuManagerTest, BlockActionsGuestSessionExcludesIncognito) {
  profile_->SetGuestSession(true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* block_section = GetBlockSection(root);
  ASSERT_NE(block_section, nullptr);

  // Only New Tab and New Window should be present for a guest session.
  EXPECT_EQ(block_section->GetChildren().children().size(), 2u);
}

// Profile submenu is disabled for ChromeOS
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ProfileSubmenu DISABLED_ProfileSubmenu
#define MAYBE_ProfileSubmenuSingleProfile DISABLED_ProfileSubmenuSingleProfile
#else
#define MAYBE_ProfileSubmenu ProfileSubmenu
#define MAYBE_ProfileSubmenuSingleProfile ProfileSubmenuSingleProfile
#endif
TEST_F(ActionAppMenuManagerTest, MAYBE_ProfileSubmenu) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("Profile 1");
  profile_manager.CreateTestingProfile("Profile 2");

  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile1, BrowserContextKeyedServiceFactory::TestingFactory());
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      profile1,
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<syncer::TestSyncService>();
          }));

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile1));

  SignIn(signin::ConsentLevel::kSignin, profile1);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  const auto& section_children = your_chrome_section->GetChildren().children();
  ASSERT_GE(section_children.size(), 2u);
  actions::BaseAction* profile_submenu = section_children[0].get();
  actions::BaseAction* item_after_profile = section_children[1].get();

  EXPECT_EQ(profile_submenu->GetActionItem()->GetActionId(),
            kActionProfileSubmenu);
  EXPECT_EQ(profile_submenu->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(profile_submenu->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kExtraLarge);
  EXPECT_NE(profile_submenu->GetProperty(AppMenuActionItem::kIconOverrideKey),
            nullptr);
  ASSERT_NE(profile_submenu->GetProperty(AppMenuActionItem::kChipTextKey),
            nullptr);
  EXPECT_EQ(*profile_submenu->GetProperty(AppMenuActionItem::kChipTextKey),
            l10n_util::GetStringUTF16(IDS_PROFILE_ROW_SIGNED_IN_MESSAGE));

  EXPECT_EQ(item_after_profile->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(item_after_profile->GetProperty(AppMenuActionItem::kSeparatorKey),
            ui::MenuSeparatorType::MENU_ITEM_SEPARATOR);

  // It should contain sync header, divider, primary actions, divider, header,
  // other profiles, divider, and footer actions.
  const auto& children = profile_submenu->GetChildren().children();
  ASSERT_EQ(children.size(), 12u);
  EXPECT_EQ(children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(
      children[0]->GetActionItem()->GetText(),
      l10n_util::GetStringFUTF16(IDS_PROFILE_ROW_SIGNED_IN_MESSAGE_WITH_EMAIL,
                                 {u"test@example.com"}));
  EXPECT_EQ(children[1]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[2]->GetActionItem()->GetActionId(),
            kActionManageGoogleAccount);
  EXPECT_EQ(children[2]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(children[3]->GetActionItem()->GetActionId(),
            kActionCustomizeChrome);
  EXPECT_EQ(children[3]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(children[4]->GetActionItem()->GetActionId(), kActionCloseProfile);
  EXPECT_EQ(children[4]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(*children[4]->GetProperty(AppMenuActionItem::kTextOverrideKey),
            l10n_util::GetPluralStringFUTF16(IDS_CLOSE_PROFILE,
                                             CountBrowsersFor(profile_.get())));
  EXPECT_EQ(children[5]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[6]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(children[6]->GetActionItem()->GetText(),
            l10n_util::GetStringUTF16(IDS_OTHER_CHROME_PROFILES_TITLE));
  EXPECT_EQ(children[7]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(children[7]->GetActionItem()->GetText(), u"Profile 2");
  EXPECT_EQ(children[8]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[9]->GetActionItem()->GetActionId(), kActionAddNewProfile);
  EXPECT_EQ(children[9]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(children[10]->GetActionItem()->GetActionId(),
            kActionOpenGuestProfile);
  EXPECT_EQ(children[10]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(children[11]->GetActionItem()->GetActionId(),
            kActionManageChromeProfiles);
  EXPECT_EQ(children[11]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kRow);
}

TEST_F(ActionAppMenuManagerTest, MAYBE_ProfileSubmenuSingleProfile) {
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile1 = profile_manager.CreateTestingProfile("Profile 1");

  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile1, BrowserContextKeyedServiceFactory::TestingFactory());
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      profile1,
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<syncer::TestSyncService>();
          }));

  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile1));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  actions::BaseAction* profile_submenu = nullptr;
  for (const auto& child : your_chrome_section->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() == kActionProfileSubmenu) {
      profile_submenu = child.get();
      break;
    }
  }
  ASSERT_NE(profile_submenu, nullptr);

  // With a single profile and signed out, sync header and signin button are
  // present, followed by primary actions, divider, header, but no other
  // profiles and no trailing divider.
  const auto& children = profile_submenu->GetChildren().children();
  ASSERT_EQ(children.size(), 11u);
  EXPECT_EQ(children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(children[0]->GetActionItem()->GetText(),
            l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE));
  EXPECT_EQ(children[1]->GetActionItem()->GetActionId(), kActionShowSignin);
  EXPECT_EQ(children[2]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[3]->GetActionItem()->GetActionId(),
            kActionManageGoogleAccount);
  EXPECT_EQ(children[4]->GetActionItem()->GetActionId(),
            kActionCustomizeChrome);
  EXPECT_EQ(children[5]->GetActionItem()->GetActionId(), kActionCloseProfile);
  EXPECT_EQ(children[6]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[7]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kHeader);
  EXPECT_EQ(children[7]->GetActionItem()->GetText(),
            l10n_util::GetStringUTF16(IDS_OTHER_CHROME_PROFILES_TITLE));
  EXPECT_EQ(children[8]->GetActionItem()->GetActionId(), kActionAddNewProfile);
  EXPECT_EQ(children[9]->GetActionItem()->GetActionId(),
            kActionOpenGuestProfile);
  EXPECT_EQ(children[10]->GetActionItem()->GetActionId(),
            kActionManageChromeProfiles);
}

TEST_F(ActionAppMenuManagerIsolatedModeTest,
       BlockActionsEnterpriseIsolatedModeReplacesIncognito) {
  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* block_section = GetBlockSection(root);
  ASSERT_NE(block_section, nullptr);

  // When isolated mode replaces incognito, it should replace the New Incognito
  // Window action rather than adding a fourth item.
  ASSERT_EQ(block_section->GetChildren().children().size(), 3u);
  EXPECT_EQ(block_section->GetChildren()
                .children()[0]
                ->GetActionItem()
                ->GetActionId(),
            kActionNewTab);
  EXPECT_EQ(block_section->GetChildren()
                .children()[1]
                ->GetActionItem()
                ->GetActionId(),
            kActionNewWindow);
  EXPECT_EQ(block_section->GetChildren()
                .children()[2]
                ->GetActionItem()
                ->GetActionId(),
            kActionNewIsolatedWindow);
}

TEST_F(ActionAppMenuManagerTest, BlockActionsIncognitoNewTabTextOverride) {
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(otr_profile->IsIncognitoProfile());
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(otr_profile));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* block_section =
      root->GetChildren().children()[1]->GetActionItem();
  ASSERT_NE(block_section, nullptr);
  ASSERT_FALSE(block_section->GetChildren().children().empty());

  actions::BaseAction* new_tab_action =
      block_section->GetChildren().children()[0].get();
  ASSERT_NE(new_tab_action, nullptr);
  EXPECT_EQ(new_tab_action->GetActionItem()->GetActionId(), kActionNewTab);

  std::u16string* text_override =
      new_tab_action->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(text_override, nullptr);
  EXPECT_EQ(
      *text_override,
      chrome::GetCleanText(l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_TAB),
                           chrome::CleanTextOptions::kEllipses));

  ASSERT_GE(block_section->GetChildren().children().size(), 3u);
  actions::BaseAction* incognito_window_action =
      block_section->GetChildren().children()[2].get();
  ASSERT_NE(incognito_window_action, nullptr);
  EXPECT_EQ(incognito_window_action->GetActionItem()->GetActionId(),
            kActionNewIncognitoWindow);

  std::u16string* incognito_window_text_override =
      incognito_window_action->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(incognito_window_text_override, nullptr);
  EXPECT_EQ(
      *incognito_window_text_override,
      chrome::GetCleanText(l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_WINDOW),
                           chrome::CleanTextOptions::kEllipses));
}

TEST_F(ActionAppMenuManagerIsolatedModeTest,
       BlockActionsEnterpriseIsolatedModeNewTabTextOverride) {
  Profile* isolated_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(isolated_profile));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* block_section =
      root->GetChildren().children()[1]->GetActionItem();
  ASSERT_NE(block_section, nullptr);
  ASSERT_FALSE(block_section->GetChildren().children().empty());

  actions::BaseAction* new_tab_action =
      block_section->GetChildren().children()[0].get();
  ASSERT_NE(new_tab_action, nullptr);
  EXPECT_EQ(new_tab_action->GetActionItem()->GetActionId(), kActionNewTab);

  std::u16string* text_override =
      new_tab_action->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(text_override, nullptr);
  EXPECT_EQ(*text_override, chrome::GetCleanText(
                                l10n_util::GetStringUTF16(IDS_NEW_ISOLATED_TAB),
                                chrome::CleanTextOptions::kEllipses));

  ASSERT_GE(block_section->GetChildren().children().size(), 3u);
  actions::BaseAction* isolated_window_action =
      block_section->GetChildren().children()[2].get();
  ASSERT_NE(isolated_window_action, nullptr);
  EXPECT_EQ(isolated_window_action->GetActionItem()->GetActionId(),
            kActionNewIsolatedWindow);

  std::u16string* isolated_window_text_override =
      isolated_window_action->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(isolated_window_text_override, nullptr);
  EXPECT_EQ(
      *isolated_window_text_override,
      chrome::GetCleanText(l10n_util::GetStringUTF16(IDS_NEW_ISOLATED_WINDOW),
                           chrome::CleanTextOptions::kEllipses));
}

// Profile submenu is disabled for ChromeOS.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ProfileSubmenuEnterpriseIsolatedModeTitle \
  DISABLED_ProfileSubmenuEnterpriseIsolatedModeTitle
#else
#define MAYBE_ProfileSubmenuEnterpriseIsolatedModeTitle \
  ProfileSubmenuEnterpriseIsolatedModeTitle
#endif
TEST_F(ActionAppMenuManagerIsolatedModeTest,
       MAYBE_ProfileSubmenuEnterpriseIsolatedModeTitle) {
  Profile* isolated_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(isolated_profile));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  ASSERT_FALSE(your_chrome_section->GetChildren().children().empty());

  actions::BaseAction* profile_submenu =
      your_chrome_section->GetChildren().children()[0].get();
  EXPECT_EQ(profile_submenu->GetActionItem()->GetActionId(),
            kActionProfileSubmenu);

  std::u16string* text_override =
      profile_submenu->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(text_override, nullptr);
  EXPECT_EQ(*text_override,
            l10n_util::GetStringUTF16(IDS_ISOLATED_MODE_PROFILE_MENU_TITLE));
  EXPECT_NE(*text_override,
            l10n_util::GetStringUTF16(IDS_INCOGNITO_PROFILE_MENU_TITLE));
}

TEST_F(ActionAppMenuManagerTest, BookmarkBarSubmenuCheckItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      ntp_features::kNtpSimplificationBookmarkBar);

  profile_->GetPrefs()->SetInteger(
      bookmarks::prefs::kBookmarkBarVisibilityState,
      static_cast<int>(bookmarks::BookmarkBarVisibilityState::kAlwaysShow));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* your_chrome_section =
      root->GetChildren().children()[2]->GetActionItem();
  ASSERT_NE(your_chrome_section, nullptr);

  actions::BaseAction* bookmarks_submenu = nullptr;
  for (const auto& child : your_chrome_section->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() == kActionBookmarksSubmenu) {
      bookmarks_submenu = child.get();
      break;
    }
  }
  ASSERT_NE(bookmarks_submenu, nullptr);

  actions::BaseAction* bookmark_bar_submenu = nullptr;
  for (const auto& child : bookmarks_submenu->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() == kActionBookmarkBarSubmenu) {
      bookmark_bar_submenu = child.get();
      break;
    }
  }
  ASSERT_NE(bookmark_bar_submenu, nullptr);

  const auto& bookmark_bar_children =
      bookmark_bar_submenu->GetChildren().children();
  ASSERT_EQ(bookmark_bar_children.size(), 3u);

  EXPECT_EQ(bookmark_bar_children[0]->GetActionItem()->GetActionId(),
            kActionBookmarkBarSubmenuAlwaysHide);
  EXPECT_TRUE(bookmark_bar_children[0]->GetProperty(
      AppMenuActionItem::kIsCheckableKey));

  EXPECT_EQ(bookmark_bar_children[1]->GetActionItem()->GetActionId(),
            kActionBookmarkBarSubmenuAlwaysShow);
  EXPECT_TRUE(bookmark_bar_children[1]->GetProperty(
      AppMenuActionItem::kIsCheckableKey));

  EXPECT_EQ(bookmark_bar_children[2]->GetActionItem()->GetActionId(),
            kActionBookmarkBarSubmenuOnlyOnNtp);
  EXPECT_TRUE(bookmark_bar_children[2]->GetProperty(
      AppMenuActionItem::kIsCheckableKey));
}

TEST_F(ActionAppMenuManagerTest, NotificationHeaderNoNotification) {
  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  ASSERT_FALSE(root->GetChildren().children().empty());
  actions::ActionItem* notification_section =
      root->GetChildren().children()[0]->GetActionItem();
  ASSERT_NE(notification_section, nullptr);
  EXPECT_TRUE(notification_section->GetChildren().children().empty());
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuManagerTest, NotificationHeaderUpgradeNotification) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(kActionUpgradeDialog, nullptr);
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  const auto& children = root->GetChildren().children();
  ASSERT_GE(children.size(), 2u);

  // The first item should be the notification section.
  actions::ActionItem* notification_section = children[0]->GetActionItem();
  ASSERT_NE(notification_section, nullptr);
  EXPECT_EQ(
      notification_section->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kSection);
  EXPECT_EQ(
      notification_section->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);

  const auto& section_children = notification_section->GetChildren().children();
  ASSERT_EQ(section_children.size(), 1u);
  EXPECT_EQ(section_children[0]->GetActionItem()->GetActionId(),
            kActionUpgradeDialog);
  EXPECT_TRUE(section_children[0]->GetActionItem()->GetVisible());
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kNotification);
  EXPECT_EQ(section_children[0]->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST_F(ActionAppMenuManagerTest,
       NotificationHeaderUpgradeAndScheduledRestartNotifications) {
  if (!browser_defaults::kShowUpgradeMenuItem) {
    GTEST_SKIP() << "Upgrade menu item is not supported on this platform.";
  }

  actions::ActionItem* upgrade_action =
      actions::ActionManager::Get().FindAction(kActionUpgradeDialog, nullptr);
  ASSERT_NE(upgrade_action, nullptr);
  upgrade_action->SetVisible(true);

  actions::ActionItem* scheduled_restart_action =
      actions::ActionManager::Get().FindAction(kActionScheduledRestartDialog,
                                               nullptr);
  ASSERT_NE(scheduled_restart_action, nullptr);
  scheduled_restart_action->SetVisible(true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  const auto& children = root->GetChildren().children();
  ASSERT_GE(children.size(), 2u);

  actions::ActionItem* notification_section = children[0]->GetActionItem();
  ASSERT_NE(notification_section, nullptr);
  const auto& section_children = notification_section->GetChildren().children();
  ASSERT_EQ(section_children.size(), 1u);

  EXPECT_EQ(section_children[0]->GetActionItem()->GetActionId(),
            kActionUpgradeSubmenu);
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kNotification);
  EXPECT_EQ(section_children[0]->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);
  EXPECT_EQ(section_children[0]->GetProperty(AppMenuActionItem::kMinorTextKey),
            nullptr);

  const auto& submenu_children = section_children[0]->GetChildren().children();
  ASSERT_EQ(submenu_children.size(), 2u);

  EXPECT_EQ(submenu_children[0]->GetActionItem()->GetActionId(),
            kActionUpgradeDialog);
  EXPECT_EQ(
      submenu_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kRow);
  const std::u16string* restart_now_text =
      submenu_children[0]->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(restart_now_text, nullptr);
  EXPECT_EQ(*restart_now_text,
            l10n_util::GetStringUTF16(IDS_RELAUNCH_RECOMMENDED_RESTART_NOW));

  EXPECT_EQ(submenu_children[1]->GetActionItem()->GetActionId(),
            kActionScheduledRestartDialog);
  EXPECT_EQ(
      submenu_children[1]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kRow);
  EXPECT_EQ(submenu_children[1]->GetProperty(views::kElementIdentifierKey),
            AppMenuModel::kScheduledRestartMenuItem);
  const std::u16string* schedule_later_text =
      submenu_children[1]->GetProperty(AppMenuActionItem::kTextOverrideKey);
  ASSERT_NE(schedule_later_text, nullptr);
  EXPECT_EQ(*schedule_later_text,
            l10n_util::GetStringUTF16(IDS_SCHEDULED_RESTART_SUBMENU_ITEM));
}

TEST_F(ActionAppMenuManagerTest,
       NotificationHeaderScheduledRestartHiddenWithoutUpgrade) {
  actions::ActionItem* scheduled_restart_action =
      actions::ActionManager::Get().FindAction(kActionScheduledRestartDialog,
                                               nullptr);
  ASSERT_NE(scheduled_restart_action, nullptr);
  scheduled_restart_action->SetVisible(true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  EXPECT_EQ(FindBaseAction(root, kActionScheduledRestartDialog), nullptr);
}
#endif

TEST_F(ActionAppMenuManagerTest, NotificationHeaderSafetyHubNotification) {
  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        Profile* profile = Profile::FromBrowserContext(context);
        auto service = std::make_unique<SafetyHubMenuNotificationService>(
            profile->GetPrefs(), nullptr,
#if !BUILDFLAG(IS_ANDROID)
            nullptr,
#endif
            profile);
        auto getter = base::BindRepeating(
            []() -> std::optional<std::unique_ptr<SafetyHubResult>> {
              return std::make_unique<SafetyHubSafeBrowsingResult>(
                  SafeBrowsingState::kDisabledByUser);
            });
        service->UpdateResultGetterForTesting(
            safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS, getter);
        return service;
      }));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  const auto& children = root->GetChildren().children();
  ASSERT_GE(children.size(), 2u);

  actions::ActionItem* notification_section = children[0]->GetActionItem();
  ASSERT_NE(notification_section, nullptr);
  const auto& section_children = notification_section->GetChildren().children();
  ASSERT_EQ(section_children.size(), 1u);

  EXPECT_EQ(section_children[0]->GetActionItem()->GetActionId(),
            kActionOpenSafetyHub);
  EXPECT_TRUE(section_children[0]->GetActionItem()->GetVisible());
  ASSERT_NE(
      section_children[0]->GetProperty(AppMenuActionItem::kTextOverrideKey),
      nullptr);
  EXPECT_EQ(
      *section_children[0]->GetProperty(AppMenuActionItem::kTextOverrideKey),
      l10n_util::GetStringUTF16(
          IDS_SETTINGS_SAFETY_HUB_SAFE_BROWSING_MENU_NOTIFICATION));
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kNotification);
  EXPECT_EQ(section_children[0]->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);
}

TEST_F(ActionAppMenuManagerTest, NotificationHeaderGlobalError) {
  actions::ActionItem* global_error_action =
      actions::ActionManager::Get().FindAction(kActionGlobalError, nullptr);
  ASSERT_NE(global_error_action, nullptr);
  global_error_action->SetVisible(true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  const auto& children = root->GetChildren().children();
  ASSERT_GE(children.size(), 2u);

  actions::ActionItem* notification_section = children[0]->GetActionItem();
  ASSERT_NE(notification_section, nullptr);
  EXPECT_EQ(
      notification_section->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kSection);
  EXPECT_EQ(
      notification_section->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);

  const auto& section_children = notification_section->GetChildren().children();
  ASSERT_EQ(section_children.size(), 1u);

  EXPECT_EQ(section_children[0]->GetActionItem()->GetActionId(),
            kActionGlobalError);
  EXPECT_TRUE(section_children[0]->GetActionItem()->GetVisible());
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kNotification);
  EXPECT_EQ(section_children[0]->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);
}

TEST_F(ActionAppMenuManagerTest, ZoomSubmenuHasLargeHeightProperty) {
  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::BaseAction* zoom_action = FindBaseAction(root, kActionZoomSubmenu);
  ASSERT_NE(zoom_action, nullptr);
  EXPECT_EQ(zoom_action->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kLarge);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(ActionAppMenuManagerTest, NotificationHeaderDefaultBrowserPrompt) {
  actions::ActionItem* default_browser_action =
      actions::ActionManager::Get().FindAction(kActionSetBrowserAsDefault,
                                               nullptr);
  ASSERT_NE(default_browser_action, nullptr);
  default_browser_action->SetVisible(true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  const auto& children = root->GetChildren().children();
  ASSERT_GE(children.size(), 2u);

  actions::ActionItem* notification_section = children[0]->GetActionItem();
  ASSERT_NE(notification_section, nullptr);
  EXPECT_EQ(
      notification_section->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kSection);
  EXPECT_EQ(
      notification_section->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);

  const auto& section_children = notification_section->GetChildren().children();
  ASSERT_EQ(section_children.size(), 1u);

  EXPECT_EQ(section_children[0]->GetActionItem()->GetActionId(),
            kActionSetBrowserAsDefault);
  EXPECT_TRUE(section_children[0]->GetActionItem()->GetVisible());
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
      AppMenuActionItem::DisplayType::kNotification);
  EXPECT_EQ(section_children[0]->GetProperty(AppMenuActionItem::kItemHeightKey),
            AppMenuActionItem::ItemHeight::kMedium);
  EXPECT_EQ(
      section_children[0]->GetProperty(AppMenuActionItem::kContainerColorKey),
      ui::kColorAppMenuUpgradeRowBackground);
}
#endif

TEST_F(ActionAppMenuManagerTest,
       SkillsAndExtensionsSubmenuAndNewBadgeProperty) {
  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  actions::BaseAction* skills_and_extensions_submenu = nullptr;
  for (const auto& child : your_chrome_section->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() ==
        kActionSkillsAndExtensionsSubmenu) {
      skills_and_extensions_submenu = child.get();
      break;
    }
  }
  ASSERT_NE(skills_and_extensions_submenu, nullptr);
  EXPECT_EQ(skills_and_extensions_submenu->GetProperty(
                AppMenuActionItem::kNewBadgeFeatureKey),
            &features::kSkillsAndExtensionsAppMenu);
  EXPECT_EQ(
      skills_and_extensions_submenu->GetProperty(views::kElementIdentifierKey),
      AppMenuModel::kSkillsAndExtensionsMenuItem);

  const auto& children =
      skills_and_extensions_submenu->GetChildren().children();
  ASSERT_EQ(children.size(), 4u);
  EXPECT_EQ(children[0]->GetActionItem()->GetActionId(),
            kActionExtensionsSubmenuManageExtensions);
  EXPECT_EQ(children[0]->GetProperty(views::kElementIdentifierKey),
            ExtensionsMenuModel::kManageExtensionsMenuItem);
  EXPECT_EQ(children[1]->GetActionItem()->GetActionId(), kActionManageSkills);
  EXPECT_EQ(children[1]->GetProperty(views::kElementIdentifierKey),
            SkillsAndExtensionsMenuModel::kManageSkillsMenuItem);
  EXPECT_EQ(children[2]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
            AppMenuActionItem::DisplayType::kDivider);
  EXPECT_EQ(children[2]->GetProperty(AppMenuActionItem::kSeparatorKey),
            ui::NORMAL_SEPARATOR);
  EXPECT_EQ(children[3]->GetActionItem()->GetActionId(),
            kActionExtensionsSubmenuVisitChromeWebStore);
  EXPECT_EQ(children[3]->GetProperty(views::kElementIdentifierKey),
            ExtensionsMenuModel::kVisitChromeWebStoreMenuItem);
}

#if !BUILDFLAG(CHROME_FOR_TESTING)
TEST_F(ActionAppMenuManagerTest, AlertedElementPropagatesToSubmenu) {
  UserEducationServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<UserEducationService>(
            Profile::FromBrowserContext(context), /*allows_promos=*/true);
      }));
  auto* const user_ed_service =
      UserEducationServiceFactory::GetForBrowserContext(profile_.get());
  user_education::TutorialDescription desc;
  desc.steps.push_back(user_education::TutorialDescription::BubbleStep(
                           AppMenuModel::kPasswordManagerMenuItem)
                           .SetBubbleBodyText(IDS_OK));
  desc.steps.push_back(
      user_education::TutorialDescription::BubbleStep("NamedElement")
          .SetBubbleBodyText(IDS_OK));
  user_ed_service->tutorial_registry().AddTutorial("TestTutorial",
                                                   std::move(desc));
  user_ed_service->tutorial_service()->StartTutorial(
      "TestTutorial", ui::ElementContext::CreateFakeContextForTesting(1));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  actions::BaseAction* passwords_submenu = nullptr;
  actions::BaseAction* show_downloads = nullptr;
  for (const auto& child : your_chrome_section->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() ==
        kActionPasswordsAndAutofillSubmenu) {
      passwords_submenu = child.get();
    } else if (child->GetActionItem()->GetActionId() ==
               kActionShowDownloadsPage) {
      show_downloads = child.get();
    }
  }
  ASSERT_NE(passwords_submenu, nullptr);
  EXPECT_TRUE(passwords_submenu->GetProperty(AppMenuActionItem::kIsAlertedKey));

  actions::BaseAction* show_passwords =
      passwords_submenu->GetChildren().children()[0].get();
  ASSERT_NE(show_passwords, nullptr);
  EXPECT_TRUE(show_passwords->GetProperty(AppMenuActionItem::kIsAlertedKey));

  // Items without an element_id (like Payment methods) must not match tutorial
  // steps that also have an empty element_id.
  actions::BaseAction* show_payment_methods =
      passwords_submenu->GetChildren().children()[1].get();
  ASSERT_NE(show_payment_methods, nullptr);
  EXPECT_FALSE(
      show_payment_methods->GetProperty(AppMenuActionItem::kIsAlertedKey));

  ASSERT_NE(show_downloads, nullptr);
  EXPECT_FALSE(show_downloads->GetProperty(AppMenuActionItem::kIsAlertedKey));
}
#endif  // !BUILDFLAG(CHROME_FOR_TESTING)

// Verifies that `kActionSendTabToSelf` populates a dynamic submenu when target
// devices or sign-in promo states (`kOfferSignIn` and `kInformNoTargetDevice`)
// are active, and falls back to a flat action item when no target devices are
// available under `kOfferFeature`.
TEST_F(ActionAppMenuManagerTest,
       SendTabToSelfEnhancedDesktopUIv2SubmenuAndPromos) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
       switches::kCrossDeviceSigninFromDesktopFollowup
#endif
      },
      {});

  send_tab_to_self::StubSendTabToSelfSyncService* sync_service =
      InstallStubSendTabToSelfSyncService(profile_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(web_contents.get()));
  ON_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  // 1. kOfferFeature with empty devices falls back to a flat item.
  sync_service->SetEntryPointDisplayReason(
      send_tab_to_self::EntryPointDisplayReason::kOfferFeature);
  sync_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList({});
  root->ResetActionList();
  menu_manager.CreateMenuHierarchy();
  actions::BaseAction* stts_action = FindSendTabToSelfAction(root);
  ASSERT_NE(stts_action, nullptr);
  EXPECT_FALSE(stts_action->HasPopulateChildActionsCallback());
  EXPECT_THAT(stts_action->GetChildren().children(), IsEmpty());

  // 2. kOfferFeature with non-empty devices creates a dynamic submenu.
  sync_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList(
      {syncer::RemoteDeviceInfo(
          "My Phone", "guid1", syncer::DeviceInfo::FormFactor::kPhone,
          syncer::DeviceInfo::OsType::kAndroid, base::Time::Now(),
          /*has_high_precision_timestamp=*/false)});

  // Set synonyms on the global parent container before children are populated
  // during CreateMenuHierarchy().
  actions::ActionManager::Get()
      .FindAction(kActionSendTabToSelf, nullptr)
      ->AddSynonyms({u"share", u"phone"});

  root->ResetActionList();
  menu_manager.CreateMenuHierarchy();
  stts_action = FindSendTabToSelfAction(root);
  ASSERT_NE(stts_action, nullptr);

  EXPECT_TRUE(stts_action->HasPopulateChildActionsCallback());
  ASSERT_EQ(stts_action->GetChildren().children().size(), 3u);

  // Verify the device leaf item inherited the synonyms.
  EXPECT_EQ(
      stts_action->GetChildren().children()[0]->GetActionItem()->GetSynonyms(),
      stts_action->GetActionItem()->GetSynonyms());

  actions::ActionItem* const manage_devices_item =
      stts_action->GetChildren().children()[2]->GetActionItem();
  EXPECT_EQ(manage_devices_item->GetText(),
            l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_MANAGE_DEVICES));
  ASSERT_TRUE(manage_devices_item->GetImage().IsVectorIcon());
  EXPECT_EQ(manage_devices_item->GetImage().GetVectorIcon().vector_icon(),
            features::IsRoundedIconsEnabled() ? &kSettingsIcon
                                              : &kSettingsMenuOldIcon);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // 3. `kOfferSignIn` and `kOfferReauth` create a sign-in promo submenu.
  for (send_tab_to_self::EntryPointDisplayReason reason :
       {send_tab_to_self::EntryPointDisplayReason::kOfferSignIn,
        send_tab_to_self::EntryPointDisplayReason::kOfferReauth}) {
    sync_service->SetEntryPointDisplayReason(reason);
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    stts_action = FindSendTabToSelfAction(root);
    ASSERT_NE(stts_action, nullptr);
    EXPECT_TRUE(stts_action->HasPopulateChildActionsCallback());
    const auto& promo_children = stts_action->GetChildren().children();
    ASSERT_EQ(promo_children.size(), 2u);
    EXPECT_EQ(
        promo_children[0]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
        AppMenuActionItem::DisplayType::kHeader);
    EXPECT_EQ(promo_children[0]->GetActionItem()->GetText(),
              l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE));
    EXPECT_EQ(
        promo_children[1]->GetProperty(AppMenuActionItem::kDisplayTypeKey),
        AppMenuActionItem::DisplayType::kRow);
    EXPECT_EQ(promo_children[1]->GetActionItem()->GetText(),
              l10n_util::GetStringUTF16(
                  IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL));
    EXPECT_FALSE(promo_children[1]->GetActionItem()->GetImage().IsEmpty());
    EXPECT_THAT(promo_children[1]->GetActionItem()->GetSynonyms(), IsEmpty());
  }

  // 4. kInformNoTargetDevice creates a no-target-device promo submenu.
  sync_service->SetEntryPointDisplayReason(
      send_tab_to_self::EntryPointDisplayReason::kInformNoTargetDevice);
  root->ResetActionList();
  menu_manager.CreateMenuHierarchy();
  stts_action = FindSendTabToSelfAction(root);
  ASSERT_NE(stts_action, nullptr);
  EXPECT_TRUE(stts_action->HasPopulateChildActionsCallback());
  ASSERT_EQ(stts_action->GetChildren().children().size(), 2u);
  EXPECT_EQ(
      stts_action->GetChildren().children()[0]->GetActionItem()->GetText(),
      l10n_util::GetStringUTF16(
          IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
  EXPECT_EQ(
      stts_action->GetChildren().children()[1]->GetActionItem()->GetText(),
      l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE));
  EXPECT_THAT(
      stts_action->GetChildren().children()[1]->GetActionItem()->GetSynonyms(),
      IsEmpty());
#endif
}

// Verifies that Send Tab to Self promo display reasons fall back to a flat
// action item when `switches::kCrossDeviceSigninFromDesktopFollowup` is
// disabled.
TEST_F(ActionAppMenuManagerTest,
       SendTabToSelfSubmenuPromosHiddenWhenFollowupFlagDisabled) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2},
      {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
          switches::kCrossDeviceSigninFromDesktopFollowup,
#endif
      });

  send_tab_to_self::StubSendTabToSelfSyncService* sync_service =
      InstallStubSendTabToSelfSyncService(profile_.get());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(web_contents.get()));
  ON_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  for (send_tab_to_self::EntryPointDisplayReason reason :
       {send_tab_to_self::EntryPointDisplayReason::kOfferSignIn,
        send_tab_to_self::EntryPointDisplayReason::kOfferReauth,
        send_tab_to_self::EntryPointDisplayReason::kInformNoTargetDevice}) {
    sync_service->SetEntryPointDisplayReason(reason);
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    actions::BaseAction* stts_action = FindSendTabToSelfAction(root);
    ASSERT_NE(stts_action, nullptr);
    EXPECT_FALSE(stts_action->HasPopulateChildActionsCallback());
    EXPECT_THAT(stts_action->GetChildren().children(), IsEmpty());
  }
}

// Verifies that `OnWillShowSubMenu()` records Send Tab to Self target device
// count only for `kActionSendTabToSelf` while the menu is open, and that
// `OnMenuClosed()` clears the submenu controller.
TEST_F(ActionAppMenuManagerTest,
       OnWillShowSubMenuRecordsSendTabToSelfTargetDeviceCount) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  base::test::ScopedFeatureList scoped_feature_list(
      send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);

  send_tab_to_self::StubSendTabToSelfSyncService* sync_service =
      InstallStubSendTabToSelfSyncService(profile_.get());
  sync_service->SetEntryPointDisplayReason(
      send_tab_to_self::EntryPointDisplayReason::kOfferFeature);
  sync_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList(
      {syncer::RemoteDeviceInfo(
           "My Phone", "guid1", syncer::DeviceInfo::FormFactor::kPhone,
           syncer::DeviceInfo::OsType::kAndroid, base::Time::Now(),
           /*has_high_precision_timestamp=*/false),
       syncer::RemoteDeviceInfo(
           "Work Laptop", "guid2", syncer::DeviceInfo::FormFactor::kDesktop,
           syncer::DeviceInfo::OsType::kLinux, base::Time::Now(),
           /*has_high_precision_timestamp=*/false)});

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com"));
  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(web_contents.get()));
  ON_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillByDefault(Return(&mock_tab));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  base::HistogramTester histogram_tester;
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::BaseAction* stts_action = FindSendTabToSelfAction(root);
  ASSERT_NE(stts_action, nullptr);

  // Building the menu hierarchy eagerly does not log the device count.
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);

  // Null and non-SendTabToSelf submenus are ignored.
  menu_manager.OnWillShowSubMenu(nullptr);
  menu_manager.OnWillShowSubMenu(
      FindBaseAction(root, kActionSaveAndShareSubmenu));
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);

  menu_manager.OnWillShowSubMenu(stts_action);
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      send_tab_to_self::SendTabToSelfDeviceCount::kTwoDevices, 1);
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu",
      send_tab_to_self::SendTabToSelfDeviceCount::kTwoDevices, 1);

  // Closing the menu clears the active controller so subsequent notifications
  // do not log stale counts.
  menu_manager.OnMenuClosed();
  std::unique_ptr<actions::ActionItem> placeholder =
      actions::ActionItem::Builder().SetActionId(kActionSendTabToSelf).Build();
  menu_manager.OnWillShowSubMenu(placeholder.get());
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 1);
}

TEST_F(ActionAppMenuManagerTest, OtherDeviceTabsSubmenuPlacement) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  const auto& children = your_chrome_section->GetChildren().children();
  auto recent_tabs_it =
      std::find_if(children.begin(), children.end(), [](const auto& child) {
        return child->GetActionItem()->GetActionId() ==
               kActionRecentTabsSubmenu;
      });
  ASSERT_NE(recent_tabs_it, children.end());

  auto other_device_tabs_it =
      std::find_if(children.begin(), children.end(), [](const auto& child) {
        return child->GetActionItem()->GetActionId() ==
               kActionOtherDeviceTabsSubmenu;
      });
  ASSERT_NE(other_device_tabs_it, children.end());

  auto downloads_it =
      std::find_if(children.begin(), children.end(), [](const auto& child) {
        return child->GetActionItem()->GetActionId() ==
               kActionShowDownloadsPage;
      });
  ASSERT_NE(downloads_it, children.end());

  // "Other device tabs" sits directly below "History" and before "Downloads".
  EXPECT_EQ(recent_tabs_it + 1, other_device_tabs_it);
  EXPECT_EQ(other_device_tabs_it + 1, downloads_it);

  actions::BaseAction* other_device_tabs_action = other_device_tabs_it->get();
  EXPECT_TRUE(other_device_tabs_action->GetActionItem()->GetEnabled());
  EXPECT_TRUE(other_device_tabs_action->GetActionItem()->GetVisible());
  EXPECT_EQ(other_device_tabs_action->GetProperty(views::kElementIdentifierKey),
            AppMenuModel::kOtherDeviceTabsMenuItem);
  EXPECT_EQ(other_device_tabs_action->GetProperty(
                AppMenuActionItem::kNewBadgeFeatureKey),
            &syncer::kCrossDeviceTabsInAppMenu);
  EXPECT_TRUE(
      other_device_tabs_action->GetProperty(AppMenuActionItem::kIsSubmenuKey));
  EXPECT_TRUE(other_device_tabs_action->HasPopulateChildActionsCallback());
}

TEST_F(ActionAppMenuManagerTest, OtherDeviceTabsSubmenuFlagOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);

  const auto& children = your_chrome_section->GetChildren().children();
  auto recent_tabs_it =
      std::find_if(children.begin(), children.end(), [](const auto& child) {
        return child->GetActionItem()->GetActionId() ==
               kActionRecentTabsSubmenu;
      });
  ASSERT_NE(recent_tabs_it, children.end());
  auto downloads_it =
      std::find_if(children.begin(), children.end(), [](const auto& child) {
        return child->GetActionItem()->GetActionId() ==
               kActionShowDownloadsPage;
      });
  ASSERT_NE(downloads_it, children.end());
  EXPECT_EQ(recent_tabs_it + 1, downloads_it);
}

TEST_F(ActionAppMenuManagerTest, OtherDeviceTabsSubmenuIncognito) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(otr_profile));

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);

  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionRecentTabsSubmenu),
            nullptr);
}

TEST_F(ActionAppMenuManagerTest, OtherDeviceTabsSubmenuHiddenWhenSignedOut) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);

  // Web-only signed-in state also hides the top-level row.
  signin::MakeAccountAvailable(
      IdentityManagerFactory::GetForProfile(profile_.get()), "web@example.com");
  root->ResetActionList();
  menu_manager.CreateMenuHierarchy();
  your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenHistorySavingDisabled) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();
  profile_->GetPrefs()->SetBoolean(prefs::kSavingBrowserHistoryDisabled, true);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenSyncDisabledByPolicy) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(sync_service, nullptr);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  auto rebuild_and_find = [&]() {
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
    EXPECT_NE(your_chrome_section, nullptr);
    return FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu);
  };

  sync_service->SetAllowedByEnterprisePolicy(false);
  EXPECT_EQ(rebuild_and_find(), nullptr);

  sync_service->SetAllowedByEnterprisePolicy(true);
  EXPECT_NE(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetTypeIsManagedByPolicy(
      syncer::UserSelectableType::kTabs, true);
  EXPECT_EQ(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetTypeIsManagedByPolicy(
      syncer::UserSelectableType::kTabs, false);
  sync_service->GetUserSettings()->SetTypeIsManagedByPolicy(
      syncer::UserSelectableType::kHistory, true);
  EXPECT_EQ(rebuild_and_find(), nullptr);
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuVisibilityWhenUserDisablesTabOrHistorySync) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(sync_service, nullptr);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, false);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, false);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  actions::BaseAction* other_device_tabs =
      FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  ASSERT_NE(other_device_tabs, nullptr);
  EXPECT_TRUE(other_device_tabs->GetActionItem()->GetVisible());
#else
  EXPECT_EQ(other_device_tabs, nullptr);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenSignInPending) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  signin::IdentityManager* identity_manager = SignIn();
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);
}

TEST_F(ActionAppMenuManagerTest, OtherDeviceTabsSubmenuHiddenWhenSyncPaused) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  signin::IdentityManager* identity_manager =
      SignIn(signin::ConsentLevel::kSync);
  signin::SetInvalidRefreshTokenForPrimaryAccount(identity_manager);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenSyncingUserDisablesTabOrHistorySync) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn(signin::ConsentLevel::kSync);
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(sync_service, nullptr);
  sync_service->SetSignedIn(signin::ConsentLevel::kSync);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  auto rebuild_and_find = [&]() {
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
    EXPECT_NE(your_chrome_section, nullptr);
    return FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu);
  };

  EXPECT_NE(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kHistory});
  EXPECT_EQ(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, {syncer::UserSelectableType::kTabs});
  EXPECT_EQ(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/true, syncer::UserSelectableTypeSet::All());
  EXPECT_NE(rebuild_and_find(), nullptr);
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenPassphraseRequired) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(sync_service, nullptr);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  auto rebuild_and_find = [&]() {
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
    EXPECT_NE(your_chrome_section, nullptr);
    return FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu);
  };

  EXPECT_NE(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  sync_service->GetUserSettings()->SetPassphraseRequired("passphrase");
  ASSERT_TRUE(sync_service->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(rebuild_and_find(), nullptr);

  ASSERT_TRUE(
      sync_service->GetUserSettings()->SetDecryptionPassphrase("passphrase"));
  EXPECT_NE(rebuild_and_find(), nullptr);
}

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenPassphraseRequiredAndHistorySyncOff) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn();
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(sync_service, nullptr);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, false);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, false);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  auto rebuild_and_find = [&]() {
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
    EXPECT_NE(your_chrome_section, nullptr);
    return FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu);
  };

  // Passphrase-required takes precedence over the history-sync-off state.
  sync_service->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  sync_service->GetUserSettings()->SetPassphraseRequired("passphrase");
  ASSERT_TRUE(sync_service->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(rebuild_and_find(), nullptr);

  ASSERT_TRUE(
      sync_service->GetUserSettings()->SetDecryptionPassphrase("passphrase"));
  actions::BaseAction* other_device_tabs = rebuild_and_find();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  ASSERT_NE(other_device_tabs, nullptr);
  EXPECT_TRUE(other_device_tabs->GetActionItem()->GetVisible());
#else
  EXPECT_EQ(other_device_tabs, nullptr);
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenDiceDisabledAndHistorySyncOff) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  base::test::ScopedCommandLine command_line;
  command_line.GetProcessCommandLine()->AppendSwitchASCII(
      "allow-browser-signin", "false");

  TestingProfile dice_disabled_profile;
  ASSERT_FALSE(AccountConsistencyModeManager::IsDiceEnabledForProfile(
      &dice_disabled_profile));
  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      &dice_disabled_profile,
      BrowserContextKeyedServiceFactory::TestingFactory());
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      &dice_disabled_profile,
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<syncer::TestSyncService>();
          }));
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(&dice_disabled_profile));

  signin::IdentityManager* identity_manager =
      SignIn(signin::ConsentLevel::kSignin, &dice_disabled_profile);
  ASSERT_EQ(signin::SignedInState::kSignedIn,
            signin::GetSignedInState(identity_manager));
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(&dice_disabled_profile));
  ASSERT_NE(sync_service, nullptr);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kTabs, false);
  sync_service->GetUserSettings()->SetSelectedType(
      syncer::UserSelectableType::kHistory, false);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  menu_manager.CreateMenuHierarchy();

  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);
  actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
  ASSERT_NE(your_chrome_section, nullptr);
  EXPECT_EQ(FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu),
            nullptr);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

TEST_F(ActionAppMenuManagerTest,
       OtherDeviceTabsSubmenuHiddenWhenSyncingUserHasPassphraseRequired) {
  base::test::ScopedFeatureList feature_list(syncer::kCrossDeviceTabsInAppMenu);
  SignIn(signin::ConsentLevel::kSync);
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile_.get()));
  ASSERT_NE(sync_service, nullptr);
  sync_service->SetSignedIn(signin::ConsentLevel::kSync);

  ActionAppMenuManager menu_manager(&mock_window_interface_,
                                    &mock_drag_and_drop_host_);
  actions::ActionItem* root = menu_manager.GetAppMenuRoot();
  ASSERT_NE(root, nullptr);

  auto rebuild_and_find = [&]() {
    root->ResetActionList();
    menu_manager.CreateMenuHierarchy();
    actions::ActionItem* your_chrome_section = GetYourChromeSection(root);
    EXPECT_NE(your_chrome_section, nullptr);
    return FindBaseAction(your_chrome_section, kActionOtherDeviceTabsSubmenu);
  };

  EXPECT_NE(rebuild_and_find(), nullptr);

  sync_service->GetUserSettings()->SetIsUsingExplicitPassphrase(true);
  sync_service->GetUserSettings()->SetPassphraseRequired("passphrase");
  ASSERT_TRUE(sync_service->GetUserSettings()->IsPassphraseRequired());
  EXPECT_EQ(rebuild_and_find(), nullptr);

  ASSERT_TRUE(
      sync_service->GetUserSettings()->SetDecryptionPassphrase("passphrase"));
  EXPECT_NE(rebuild_and_find(), nullptr);
}

}  // namespace
