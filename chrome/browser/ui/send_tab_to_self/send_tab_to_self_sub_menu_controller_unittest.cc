// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "content/public/browser/browser_context.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "base/notreached.h"
#include "chrome/grit/branded_strings.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/vector_icons/vector_icons.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace send_tab_to_self {

namespace {

using syncer::RemoteDeviceInfo;
using testing::ElementsAre;
using testing::Field;
using testing::Values;
using testing::WithParamInterface;
using Item = SendTabToSelfSubMenuController::Item;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
using testing::IsEmpty;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

MATCHER_P3(IsItem,
           type,
           label,
           icon,
           "is an item of the given type, label and icon") {
  return arg.type == type && arg.label == label && arg.icon == icon;
}

ui::ImageModel GetMenuIcon(const gfx::VectorIcon& icon) {
  return ui::ImageModel::FromVectorIcon(icon, ui::kColorMenuIcon,
                                        ui::SimpleMenuModel::kDefaultIconSize);
}

// Returns the label of the submenu row for `device`.
std::u16string GetDeviceLabel(const RemoteDeviceInfo& device) {
  return l10n_util::GetStringFUTF16(IDS_SEND_TAB_TO_SELF_DEVICE_LABEL,
                                    base::UTF8ToUTF16(device.device_name),
                                    device.GetLastActiveTimeForDisplay());
}

RemoteDeviceInfo CreateDevice(const std::string& guid,
                              syncer::DeviceInfo::FormFactor form_factor =
                                  syncer::DeviceInfo::FormFactor::kDesktop) {
  return RemoteDeviceInfo("Device " + guid, guid, form_factor,
                          syncer::DeviceInfo::OsType::kLinux, base::Time::Now(),
                          /*has_high_precision_timestamp=*/false);
}

class SendTabToSelfSubMenuControllerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<StubSendTabToSelfSyncService>();
            }));
  }

 protected:
  StubSendTabToSelfSyncService* sync_service() {
    return static_cast<StubSendTabToSelfSyncService*>(
        SendTabToSelfSyncServiceFactory::GetForProfile(profile()));
  }

  FakeSendTabToSelfModel* model() {
    return sync_service()->GetFakeSendTabToSelfModel();
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      kSendTabToSelfEnhancedDesktopUIv2};
};

// Tests that no controller is created without a tab to share.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForTabReturnsNullForNullWebContents) {
  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForTab(
                /*web_contents=*/nullptr, ShareEntryPoint::kContentMenu),
            nullptr);
}

// Tests that a valid `target_url` (e.g. a right-clicked link) is checked
// instead of the tab's committed URL.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForTabChecksValidTargetUrl) {
  NavigateAndCommit(GURL("https://example.com/page"));
  const GURL kLinkUrl("https://example.com/link");

  ASSERT_TRUE(SendTabToSelfSubMenuController::MaybeCreateForTab(
      web_contents(), ShareEntryPoint::kLinkMenu, kLinkUrl));

  EXPECT_EQ(sync_service()->last_url_to_share(), kLinkUrl);
}

class SendTabToSelfSubMenuControllerInvalidTargetUrlTest
    : public SendTabToSelfSubMenuControllerTest,
      public WithParamInterface<GURL> {};

// Tests that an empty or malformed `target_url` falls back to checking the
// tab's committed URL.
TEST_P(SendTabToSelfSubMenuControllerInvalidTargetUrlTest,
       MaybeCreateForTabChecksCommittedUrl) {
  const GURL kPageUrl("https://example.com/page");
  NavigateAndCommit(kPageUrl);
  ASSERT_FALSE(GetParam().is_valid());

  ASSERT_TRUE(SendTabToSelfSubMenuController::MaybeCreateForTab(
      web_contents(), ShareEntryPoint::kContentMenu, GetParam()));

  EXPECT_EQ(sync_service()->last_url_to_share(), kPageUrl);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SendTabToSelfSubMenuControllerInvalidTargetUrlTest,
                         Values(GURL(), GURL("not a url")));

// Tests that no controller is created when Send Tab to Self is not offered for
// the tab at all.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForTabReturnsNullWithoutDisplayReason) {
  sync_service()->SetEntryPointDisplayReason(std::nullopt);

  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);
}

// Tests that no controller is created when the feature is offered but the last
// target device expired before the device list was read.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForTabReturnsNullWhenTargetDevicesExpired) {
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);
  model()->SetTargetDeviceInfoSortedList({});

  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);
}

// Tests that the controller snapshots at most `kMaxDevices` target devices in
// model order and keeps that snapshot when the model changes afterwards.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForTabSnapshotsDevicesCappedAtMaxDevices) {
  model()->SetTargetDeviceInfoSortedList(
      {CreateDevice("guid0"), CreateDevice("guid1"), CreateDevice("guid2"),
       CreateDevice("guid3"), CreateDevice("guid4"), CreateDevice("guid5")});

  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid6")});

  EXPECT_EQ(controller->display_reason(),
            EntryPointDisplayReason::kOfferFeature);
  EXPECT_THAT(controller->devices(),
              ElementsAre(Field(&RemoteDeviceInfo::cache_guid, "guid0"),
                          Field(&RemoteDeviceInfo::cache_guid, "guid1"),
                          Field(&RemoteDeviceInfo::cache_guid, "guid2"),
                          Field(&RemoteDeviceInfo::cache_guid, "guid3"),
                          Field(&RemoteDeviceInfo::cache_guid, "guid4")));
}

// Tests that the items list one row per device with its form factor icon,
// then a separator, then "Manage your devices" with the settings icon, and
// that device labels keep a literal '&'.
TEST_F(SendTabToSelfSubMenuControllerTest,
       ItemsListDevicesThenSeparatorThenManageDevices) {
  base::test::ScopedFeatureList rounded_icons(features::kRoundedIcons);
  RemoteDeviceInfo phone =
      CreateDevice("guid0", syncer::DeviceInfo::FormFactor::kPhone);
  phone.device_name = "Work & Home";
  RemoteDeviceInfo tablet =
      CreateDevice("guid1", syncer::DeviceInfo::FormFactor::kTablet);
  model()->SetTargetDeviceInfoSortedList({phone, tablet});

  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kShareMenu);
  ASSERT_TRUE(controller);

  EXPECT_THAT(
      controller->items(),
      ElementsAre(
          IsItem(Item::Type::kDevice, GetDeviceLabel(phone),
                 GetMenuIcon(
                     GetDeviceIcon(syncer::DeviceInfo::FormFactor::kPhone))),
          IsItem(Item::Type::kDevice, GetDeviceLabel(tablet),
                 GetMenuIcon(
                     GetDeviceIcon(syncer::DeviceInfo::FormFactor::kTablet))),
          IsItem(Item::Type::kSeparator, std::u16string(), ui::ImageModel()),
          IsItem(Item::Type::kManageDevices,
                 l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_MANAGE_DEVICES),
                 GetMenuIcon(kSettingsIcon))));
}

// Tests that context menus use their own "Manage your devices" string and
// that the settings icon falls back to the legacy icon without rounded icons.
TEST_F(SendTabToSelfSubMenuControllerTest,
       ItemsUseContextMenuStringAndLegacyIcon) {
  base::test::ScopedFeatureList legacy_icons;
  legacy_icons.InitWithFeatures(
      {}, {features::kRoundedIcons, features::kDesktopGlowUp});

  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);

  EXPECT_THAT(controller->items().back(),
              IsItem(Item::Type::kManageDevices,
                     l10n_util::GetStringUTF16(
                         IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_MANAGE_DEVICES),
                     GetMenuIcon(kSettingsMenuOldIcon)));
}

struct EntryPointTestCase {
  ShareEntryPoint entry_point;
  bool offered_with_enhanced_ui;
  bool offered_without_enhanced_ui;
};

class SendTabToSelfSubMenuControllerEntryPointTest
    : public SendTabToSelfSubMenuControllerTest,
      public WithParamInterface<EntryPointTestCase> {};

// Tests that the submenu is offered on context and tab menus, on link and share
// menus only with `kSendTabToSelfEnhancedDesktopUIv2`, and never on entry
// points that show other Send Tab to Self UI.
TEST_P(SendTabToSelfSubMenuControllerEntryPointTest,
       MaybeCreateForTabRespectsEntryPoint) {
  const EntryPointTestCase& test_case = GetParam();

  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForTab(
                web_contents(), test_case.entry_point) != nullptr,
            test_case.offered_with_enhanced_ui);

  base::test::ScopedFeatureList enhanced_ui_disabled;
  enhanced_ui_disabled.InitAndDisableFeature(kSendTabToSelfEnhancedDesktopUIv2);
  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForTab(
                web_contents(), test_case.entry_point) != nullptr,
            test_case.offered_without_enhanced_ui);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SendTabToSelfSubMenuControllerEntryPointTest,
    Values(EntryPointTestCase{ShareEntryPoint::kContentMenu, true, true},
           EntryPointTestCase{ShareEntryPoint::kTabMenu, true, true},
           EntryPointTestCase{ShareEntryPoint::kLinkMenu, true, false},
           EntryPointTestCase{ShareEntryPoint::kShareMenu, true, false},
           EntryPointTestCase{ShareEntryPoint::kToolbarIcon, false, false},
           EntryPointTestCase{ShareEntryPoint::kOmniboxMenu, false, false},
           EntryPointTestCase{ShareEntryPoint::kShareSheet, false, false},
           EntryPointTestCase{ShareEntryPoint::kShareSheetDirectShare, false,
                              false},
           EntryPointTestCase{ShareEntryPoint::kGlic, false, false},
           EntryPointTestCase{ShareEntryPoint::kTabsFromOtherDevicesSidePanel,
                              false, false}));

class SendTabToSelfSubMenuControllerPromoTest
    : public SendTabToSelfSubMenuControllerTest,
      public WithParamInterface<EntryPointDisplayReason> {};

// Tests that sign-in and no-target-device promos are only offered with
// `switches::kCrossDeviceSigninFromDesktopFollowup` and never list devices.
TEST_P(SendTabToSelfSubMenuControllerPromoTest,
       MaybeCreateForTabGatesPromosBehindFollowupFlag) {
  sync_service()->SetEntryPointDisplayReason(GetParam());
  // The stub clears the device list for promo reasons, so a device is added
  // back to verify that promos never list devices on their own.
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  {
    base::test::ScopedFeatureList followup_enabled(
        switches::kCrossDeviceSigninFromDesktopFollowup);
    std::unique_ptr<SendTabToSelfSubMenuController> controller =
        SendTabToSelfSubMenuController::MaybeCreateForTab(
            web_contents(), ShareEntryPoint::kContentMenu);
    ASSERT_TRUE(controller);
    EXPECT_EQ(controller->display_reason(), GetParam());
    EXPECT_THAT(controller->devices(), IsEmpty());
  }

  base::test::ScopedFeatureList followup_disabled;
  followup_disabled.InitAndDisableFeature(
      switches::kCrossDeviceSigninFromDesktopFollowup);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

  // Without the followup flag (and on other platforms) promos are not shown.
  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SendTabToSelfSubMenuControllerPromoTest,
    Values(EntryPointDisplayReason::kOfferSignIn,
           EntryPointDisplayReason::kOfferReauth,
           EntryPointDisplayReason::kInformNoTargetDevice));

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
const gfx::VectorIcon& GetExpectedPromoActionIcon(
    EntryPointDisplayReason reason) {
  switch (reason) {
    case EntryPointDisplayReason::kOfferSignIn:
    case EntryPointDisplayReason::kOfferReauth:
      return features::IsRoundedIconsEnabled()
                 ? kAccountCircleFilledIcon
                 : vector_icons::kAccountCircleOldIcon;
    case EntryPointDisplayReason::kInformNoTargetDevice:
      return GetDeviceIcon(syncer::DeviceInfo::FormFactor::kPhone);
    case EntryPointDisplayReason::kOfferFeature:
      NOTREACHED();
  }
}

struct PromoItemsTestCase {
  EntryPointDisplayReason reason;
  ShareEntryPoint entry_point;
  int header_string_id;
  int action_string_id;
};

class SendTabToSelfSubMenuControllerPromoItemsTest
    : public SendTabToSelfSubMenuControllerTest,
      public WithParamInterface<PromoItemsTestCase> {
 private:
  base::test::ScopedFeatureList followup_enabled_{
      switches::kCrossDeviceSigninFromDesktopFollowup};
};

// Tests that promos list a title without an icon followed by a sign-in action
// with an icon, using sentence case for the share menu and context menu
// strings otherwise.
TEST_P(SendTabToSelfSubMenuControllerPromoItemsTest,
       ItemsListPromoTitleThenSignInAction) {
  const PromoItemsTestCase& test_case = GetParam();
  sync_service()->SetEntryPointDisplayReason(test_case.reason);

  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(web_contents(),
                                                        test_case.entry_point);
  ASSERT_TRUE(controller);

  EXPECT_THAT(
      controller->items(),
      ElementsAre(
          IsItem(Item::Type::kHeader,
                 l10n_util::GetStringUTF16(test_case.header_string_id),
                 ui::ImageModel()),
          IsItem(Item::Type::kSignIn,
                 l10n_util::GetStringUTF16(test_case.action_string_id),
                 GetMenuIcon(GetExpectedPromoActionIcon(test_case.reason)))));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SendTabToSelfSubMenuControllerPromoItemsTest,
    Values(PromoItemsTestCase{EntryPointDisplayReason::kOfferSignIn,
                              ShareEntryPoint::kShareMenu,
                              IDS_PROFILES_LOCAL_PROFILE_STATE,
                              IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL},
           PromoItemsTestCase{EntryPointDisplayReason::kOfferSignIn,
                              ShareEntryPoint::kContentMenu,
                              IDS_PROFILES_LOCAL_PROFILE_STATE,
                              IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_SIGN_IN},
           PromoItemsTestCase{EntryPointDisplayReason::kOfferReauth,
                              ShareEntryPoint::kShareMenu,
                              IDS_PROFILES_LOCAL_PROFILE_STATE,
                              IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL},
           PromoItemsTestCase{EntryPointDisplayReason::kOfferReauth,
                              ShareEntryPoint::kContentMenu,
                              IDS_PROFILES_LOCAL_PROFILE_STATE,
                              IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_SIGN_IN},
           PromoItemsTestCase{EntryPointDisplayReason::kInformNoTargetDevice,
                              ShareEntryPoint::kShareMenu,
                              IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE,
                              IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE},
           PromoItemsTestCase{EntryPointDisplayReason::kInformNoTargetDevice,
                              ShareEntryPoint::kTabMenu,
                              IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE,
                              IDS_PROFILE_MENU_SIGNIN_ON_PHONE_BUTTON_LABEL}));
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

}  // namespace

}  // namespace send_tab_to_self
