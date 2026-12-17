// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_controller.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_entry.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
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
using testing::HasSubstr;
using testing::IsEmpty;
using testing::NiceMock;
using testing::Pointee;
using testing::Property;
using testing::ResultOf;
using testing::Return;
using testing::ReturnRef;
using testing::SizeIs;
using testing::UnorderedElementsAre;
using testing::Values;
using testing::WithParamInterface;
using ui::mojom::WindowOpenDisposition;
using Item = SendTabToSelfSubMenuController::Item;
using OpenManageDevicesPageCallback =
    SendTabToSelfSubMenuController::OpenManageDevicesPageCallback;

MATCHER_P3(IsItem,
           type,
           label,
           icon,
           "is an item of the given type, label and icon") {
  return arg.type == type && arg.label == label && arg.icon == icon;
}

// Matches an item whose label contains `text`.
auto LabelContains(std::string_view text) {
  return Field(&Item::label, ResultOf(
                                 [](const std::u16string& label) {
                                   return base::UTF16ToUTF8(label);
                                 },
                                 HasSubstr(std::string(text))));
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

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElements(BrowserWindowInterface& browser,
                      ui::ElementContext context)
      : BrowserElements(browser), context_(context) {}
  ~TestBrowserElements() override = default;

  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

class SendTabToSelfSubMenuControllerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  SendTabToSelfSubMenuControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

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
// model order and keeps sending to that snapshot when the model changes
// afterwards.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForTabSnapshotsDevicesCappedAtMaxDevices) {
  NavigateAndCommit(GURL("https://example.com"));
  model()->SetTargetDeviceInfoSortedList(
      {CreateDevice("guid0"), CreateDevice("guid1"), CreateDevice("guid2"),
       CreateDevice("guid3"), CreateDevice("guid4"), CreateDevice("guid5")});

  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid6")});

  EXPECT_THAT(controller->items(),
              ElementsAre(LabelContains("guid0"), LabelContains("guid1"),
                          LabelContains("guid2"), LabelContains("guid3"),
                          LabelContains("guid4"),
                          Field(&Item::type, Item::Type::kSeparator),
                          Field(&Item::type, Item::Type::kManageDevices)));

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());
  controller->ExecuteItem(4, WindowOpenDisposition::kNewForegroundTab);
  ASSERT_TRUE(future.Get());
  EXPECT_EQ(future.Get()->GetTargetDeviceSyncCacheGuid(), "guid4");
}

// Tests that a device item sends the target URL and title it was created with
// (e.g. a hyperlink and its text) to its device and records the invoked entry
// point.
TEST_F(SendTabToSelfSubMenuControllerTest, ExecuteItemSendsTargetUrlAndTitle) {
  const GURL kLinkUrl("https://example.com/link");
  const std::string kLinkTitle = "Link Text";
  NavigateAndCommit(GURL("https://example.com/page"));
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kLinkMenu, kLinkUrl, kLinkTitle);
  ASSERT_TRUE(controller);
  base::HistogramTester histogram_tester;

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());
  controller->ExecuteItem(0, WindowOpenDisposition::kNewForegroundTab);

  const SendTabToSelfEntry* sent_entry = future.Get();
  ASSERT_TRUE(sent_entry);
  EXPECT_EQ(sent_entry->GetTargetDeviceSyncCacheGuid(), "guid0");
  EXPECT_EQ(sent_entry->GetURL(), kLinkUrl);
  EXPECT_EQ(sent_entry->GetTitle(), kLinkTitle);
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kLinkMenu, 1);
}

// Tests that sending a device item falls back to the tab's title when
// `target_title` is empty.
TEST_F(SendTabToSelfSubMenuControllerTest,
       ExecuteItemFallsBackToPageTitleWhenTargetTitleEmpty) {
  const GURL kLinkUrl("https://example.com/link");
  const std::u16string kPageTitle = u"Page Title";
  NavigateAndCommit(GURL("https://example.com/page"));
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  web_contents()->UpdateTitleForEntry(entry, kPageTitle);
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});

  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kLinkMenu, kLinkUrl);
  ASSERT_TRUE(controller);

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());
  controller->ExecuteItem(0, WindowOpenDisposition::kNewForegroundTab);

  const SendTabToSelfEntry* sent_entry = future.Get();
  ASSERT_TRUE(sent_entry);
  EXPECT_EQ(sent_entry->GetURL(), kLinkUrl);
  EXPECT_EQ(sent_entry->GetTitle(), base::UTF16ToUTF8(kPageTitle));
}

// Tests that sending a tab notifies `kSendTabToSelfSentEventId`, while sending
// a right-clicked hyperlink does not.
TEST_F(SendTabToSelfSubMenuControllerTest,
       ExecuteItemNotifiesSentEventForTabOnly) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});

  constexpr ui::ElementContext kTestContext =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::UnownedUserDataHost user_data_host;
  NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(std::as_const(mock_browser), GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(user_data_host));

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(Return(&mock_browser));

  std::unique_ptr<content::WebContents> owned_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContents* tab_contents = owned_contents.get();
  content::WebContentsTester::For(tab_contents)
      ->NavigateAndCommit(GURL("https://example.com/page"));
  tabs::TabLookupFromWebContents::CreateForWebContents(tab_contents, &mock_tab);

  TestBrowserElements browser_elements(mock_browser, kTestContext);
  ui::test::TestElement browser_element(kBrowserViewElementId, kTestContext);
  browser_element.Show();

  int event_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kSendTabToSelfSentEventId,
              base::BindRepeating(
                  [](int* count, ui::TrackedElement*) { ++(*count); },
                  &event_count));

  std::unique_ptr<SendTabToSelfSubMenuController> tab_controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          tab_contents, ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(tab_controller);
  tab_controller->ExecuteItem(0, WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(event_count, 1);

  std::unique_ptr<SendTabToSelfSubMenuController> link_controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          tab_contents, ShareEntryPoint::kLinkMenu,
          GURL("https://example.com/link"), "Link");
  ASSERT_TRUE(link_controller);
  link_controller->ExecuteItem(0, WindowOpenDisposition::kNewForegroundTab);
  EXPECT_EQ(event_count, 1);
}

// Tests that `MaybeCreateForMultipleTabs` returns nullptr when
// `primary_web_contents` is null or ineligible.
TEST_F(SendTabToSelfSubMenuControllerTest,
       MaybeCreateForMultipleTabsReturnsNullWhenIneligible) {
  std::vector<content::WebContents*> tabs = {web_contents()};
  EXPECT_EQ(
      SendTabToSelfSubMenuController::MaybeCreateForMultipleTabs(
          /*primary_web_contents=*/nullptr, tabs, ShareEntryPoint::kTabMenu),
      nullptr);

  sync_service()->SetEntryPointDisplayReason(std::nullopt);
  EXPECT_EQ(SendTabToSelfSubMenuController::MaybeCreateForMultipleTabs(
                web_contents(), tabs, ShareEntryPoint::kTabMenu),
            nullptr);
}

// Tests that the separator and the device and manage items of a closed tab do
// nothing.
TEST_F(SendTabToSelfSubMenuControllerTest,
       ExecuteItemIgnoresSeparatorAndClosedTab) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});
  std::unique_ptr<content::WebContents> closed_tab =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  std::unique_ptr<SendTabToSelfSubMenuController> closed_tab_controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          closed_tab.get(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  ASSERT_TRUE(closed_tab_controller);
  base::MockCallback<OpenManageDevicesPageCallback> open_manage_devices;
  EXPECT_CALL(open_manage_devices, Run).Times(0);
  controller->SetOpenManageDevicesPageCallbackForTesting(
      open_manage_devices.Get());
  closed_tab_controller->SetOpenManageDevicesPageCallbackForTesting(
      open_manage_devices.Get());
  closed_tab.reset();
  base::HistogramTester histogram_tester;

  // Items are: device, separator, "Manage your devices".
  controller->ExecuteItem(1, WindowOpenDisposition::kNewForegroundTab);
  closed_tab_controller->ExecuteItem(0,
                                     WindowOpenDisposition::kNewForegroundTab);
  closed_tab_controller->ExecuteItem(2,
                                     WindowOpenDisposition::kNewForegroundTab);

  // Sending records the invoked entry point synchronously before the entry is
  // created asynchronously, so a missing sample proves that nothing was sent.
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);
  EXPECT_THAT(model()->GetAllGuids(), IsEmpty());
}

struct ManageDevicesDispositionTestCase {
  WindowOpenDisposition input;
  WindowOpenDisposition expected;
};

class SendTabToSelfSubMenuControllerManageDevicesDispositionTest
    : public SendTabToSelfSubMenuControllerTest,
      public WithParamInterface<ManageDevicesDispositionTestCase> {};

// Tests that executing the "Manage your devices" item opens the device
// management page for the tab's profile, mapping `kCurrentTab` and `kUnknown`
// to `kNewForegroundTab` and preserving other dispositions.
TEST_P(SendTabToSelfSubMenuControllerManageDevicesDispositionTest,
       ExecuteItemOpensManageDevicesPageWithMappedDisposition) {
  const ManageDevicesDispositionTestCase& test_case = GetParam();
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  base::MockCallback<OpenManageDevicesPageCallback> open_manage_devices;
  controller->SetOpenManageDevicesPageCallbackForTesting(
      open_manage_devices.Get());
  base::HistogramTester histogram_tester;

  // Items are: device, separator, "Manage your devices".
  EXPECT_CALL(open_manage_devices, Run(profile(), test_case.expected));
  controller->ExecuteItem(2, test_case.input);

  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);
  EXPECT_THAT(model()->GetAllGuids(), IsEmpty());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SendTabToSelfSubMenuControllerManageDevicesDispositionTest,
    Values(
        ManageDevicesDispositionTestCase{
            WindowOpenDisposition::kCurrentTab,
            WindowOpenDisposition::kNewForegroundTab},
        ManageDevicesDispositionTestCase{
            WindowOpenDisposition::kUnknown,
            WindowOpenDisposition::kNewForegroundTab},
        ManageDevicesDispositionTestCase{
            WindowOpenDisposition::kNewForegroundTab,
            WindowOpenDisposition::kNewForegroundTab},
        ManageDevicesDispositionTestCase{
            WindowOpenDisposition::kNewBackgroundTab,
            WindowOpenDisposition::kNewBackgroundTab},
        ManageDevicesDispositionTestCase{WindowOpenDisposition::kNewWindow,
                                         WindowOpenDisposition::kNewWindow}));

// Tests that a tab strip controller sends every selected tab that is still
// open to the chosen device, skips null and closed entries, and records the
// invoked entry point once.
TEST_F(SendTabToSelfSubMenuControllerTest,
       ExecuteItemSendsEveryOpenTabForMultipleTabs) {
  NavigateAndCommit(GURL("https://example.com/first"));
  std::unique_ptr<content::WebContents> second_tab =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContentsTester::For(second_tab.get())
      ->NavigateAndCommit(GURL("https://example.com/second"));
  std::unique_ptr<content::WebContents> closed_tab =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});

  std::vector<content::WebContents*> tabs = {
      web_contents(), nullptr, second_tab.get(), closed_tab.get()};
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForMultipleTabs(
          web_contents(), tabs, ShareEntryPoint::kTabMenu);
  ASSERT_TRUE(controller);
  closed_tab.reset();
  base::HistogramTester histogram_tester;

  // Each open tab is sent asynchronously, so wait for both entries.
  base::test::TestFuture<std::vector<const SendTabToSelfEntry*>> future;
  model()->SetSendEntryCallback(
      base::BarrierCallback<const SendTabToSelfEntry*>(2,
                                                       future.GetCallback()));
  controller->ExecuteItem(0, WindowOpenDisposition::kNewForegroundTab);

  EXPECT_THAT(future.Get(),
              UnorderedElementsAre(
                  Pointee(Property(&SendTabToSelfEntry::GetURL,
                                   GURL("https://example.com/first"))),
                  Pointee(Property(&SendTabToSelfEntry::GetURL,
                                   GURL("https://example.com/second")))));
  EXPECT_THAT(model()->GetAllGuids(), SizeIs(2));
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kTabMenu, 1);
}

// Tests that showing a device list records the uncapped target device count.
TEST_F(SendTabToSelfSubMenuControllerTest,
       OnSubmenuWillShowRecordsTargetDeviceCount) {
  model()->SetTargetDeviceInfoSortedList(
      {CreateDevice("guid0"), CreateDevice("guid1"), CreateDevice("guid2"),
       CreateDevice("guid3"), CreateDevice("guid4"), CreateDevice("guid5")});
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  base::HistogramTester histogram_tester;

  controller->OnSubmenuWillShow();

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      SendTabToSelfDeviceCount::kMoreThanFiveDevices, 1);
}

// Tests that showing the submenu does not record target device count once the
// primary tab is closed.
TEST_F(SendTabToSelfSubMenuControllerTest,
       OnSubmenuWillShowDoesNotRecordWhenPrimaryTabIsClosed) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});
  std::unique_ptr<content::WebContents> closed_tab =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          closed_tab.get(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  closed_tab.reset();
  base::HistogramTester histogram_tester;

  controller->OnSubmenuWillShow();

  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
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
    EXPECT_THAT(controller->items(),
                ElementsAre(Field(&Item::type, Item::Type::kHeader),
                            Field(&Item::type, Item::Type::kSignIn)));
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

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Tests that showing a promo submenu does not record target device count even
// when target devices exist in the model.
TEST_P(SendTabToSelfSubMenuControllerPromoTest,
       OnSubmenuWillShowDoesNotRecordTargetDeviceCountForPromo) {
  base::test::ScopedFeatureList followup_enabled(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  sync_service()->SetEntryPointDisplayReason(GetParam());
  model()->SetTargetDeviceInfoSortedList({CreateDevice("guid0")});
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  base::HistogramTester histogram_tester;

  controller->OnSubmenuWillShow();

  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
}

// Tests that executing a promo header item or a promo sign-in item on a closed
// tab does nothing, while executing a promo sign-in item on an open tab opens
// the promo bubble and records the invoked entry point.
TEST_P(SendTabToSelfSubMenuControllerPromoTest, ExecuteItemHandlesPromoItems) {
  base::test::ScopedFeatureList followup_enabled(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  sync_service()->SetEntryPointDisplayReason(GetParam());
  std::unique_ptr<content::WebContents> closed_tab =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  std::unique_ptr<SendTabToSelfSubMenuController> controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  std::unique_ptr<SendTabToSelfSubMenuController> closed_tab_controller =
      SendTabToSelfSubMenuController::MaybeCreateForTab(
          closed_tab.get(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(controller);
  ASSERT_TRUE(closed_tab_controller);
  closed_tab.reset();
  base::HistogramTester histogram_tester;

  // Items are: promo header, sign-in promo action.
  controller->ExecuteItem(0, WindowOpenDisposition::kNewForegroundTab);
  closed_tab_controller->ExecuteItem(1,
                                     WindowOpenDisposition::kNewForegroundTab);
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);

  controller->ExecuteItem(1, WindowOpenDisposition::kNewForegroundTab);
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kContentMenu, 1);
  EXPECT_THAT(model()->GetAllGuids(), IsEmpty());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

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
