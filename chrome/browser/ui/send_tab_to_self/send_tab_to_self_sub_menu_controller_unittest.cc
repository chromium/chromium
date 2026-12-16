// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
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
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace send_tab_to_self {

namespace {

using syncer::RemoteDeviceInfo;
using testing::ElementsAre;
using testing::Field;
using testing::Values;
using testing::WithParamInterface;

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
using testing::IsEmpty;
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

RemoteDeviceInfo CreateDevice(const std::string& guid) {
  return RemoteDeviceInfo("Device " + guid, guid,
                          syncer::DeviceInfo::FormFactor::kDesktop,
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

}  // namespace

}  // namespace send_tab_to_self
