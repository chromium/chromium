// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_model.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_page_handler.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "components/signin/public/base/signin_switches.h"
#endif

namespace send_tab_to_self {

namespace {

using FormFactor = syncer::DeviceInfo::FormFactor;
using OsType = syncer::DeviceInfo::OsType;
using syncer::RemoteDeviceInfo;

using testing::ElementsAre;
using testing::Field;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::UnorderedElementsAre;

class SendTabToSelfSubMenuModelTest : public ChromeRenderViewHostTestHarness {
 public:
  SendTabToSelfSubMenuModelTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    feature_list_.InitAndEnableFeature(kSendTabToSelfEnhancedDesktopUIv2);
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(), base::BindRepeating(
                       &SendTabToSelfSubMenuModelTest::BuildStubSyncService,
                       base::Unretained(this)));
  }

  void TearDown() override { ChromeRenderViewHostTestHarness::TearDown(); }

  std::unique_ptr<KeyedService> BuildStubSyncService(
      content::BrowserContext* context) {
    return std::make_unique<StubSendTabToSelfSyncService>();
  }

  StubSendTabToSelfSyncService* sync_service() {
    return static_cast<StubSendTabToSelfSyncService*>(
        SendTabToSelfSyncServiceFactory::GetForProfile(profile()));
  }

  FakeSendTabToSelfModel* model() {
    return sync_service()->GetFakeSendTabToSelfModel();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the submenu model truncates the device list to a maximum of 5
// devices.
TEST_F(SendTabToSelfSubMenuModelTest, GetDevicesForDisplayLimitsToFive) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  for (int i = 0; i < 10; ++i) {
    devices.emplace_back("Device " + base::NumberToString(i),
                         "guid" + base::NumberToString(i), FormFactor::kDesktop,
                         OsType::kLinux, now,
                         /*has_high_precision_timestamp=*/false);
  }
  model()->SetTargetDeviceInfoSortedList(devices);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  // The submenu should contain 5 devices + separator + manage item.
  EXPECT_EQ(submenu->GetItemCount(), 7u);
  EXPECT_EQ(submenu->GetCommandIdAt(0),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1);
  EXPECT_EQ(submenu->GetCommandIdAt(4),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE_LAST);
}

// Tests that `ExecuteCommand` triggers the underlying send operation with the
// expected device information.
TEST_F(SendTabToSelfSubMenuModelTest, ExecuteCommandSendsToDevice) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  const GURL kExampleUrl("https://example.com");
  const std::u16string kExampleTitle = u"Example Title";
  NavigateAndCommit(kExampleUrl);
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  web_contents()->UpdateTitleForEntry(entry, kExampleTitle);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  const SendTabToSelfEntry* sent_entry = future.Get();
  ASSERT_TRUE(sent_entry);
  ASSERT_EQ(model()->GetAllGuids().size(), 1u);
  EXPECT_EQ(sent_entry->GetTargetDeviceSyncCacheGuid(), "guid0");
  EXPECT_EQ(sent_entry->GetURL(), kExampleUrl);
  EXPECT_EQ(sent_entry->GetTitle(), base::UTF16ToUTF8(kExampleTitle));
}

// Tests that `ExecuteCommand` maps a non-first device command ID to the
// corresponding target device.
TEST_F(SendTabToSelfSubMenuModelTest, ExecuteCommandSendsToNonFirstDevice) {
  base::Time now = base::Time::Now();
  model()->SetTargetDeviceInfoSortedList(
      {RemoteDeviceInfo("Device 0", "guid0", FormFactor::kDesktop,
                        OsType::kLinux, now,
                        /*has_high_precision_timestamp=*/false),
       RemoteDeviceInfo("Device 1", "guid1", FormFactor::kPhone,
                        OsType::kAndroid, now,
                        /*has_high_precision_timestamp=*/false)});

  const GURL kExampleUrl("https://example.com");
  NavigateAndCommit(kExampleUrl);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 + 1, 0);

  const SendTabToSelfEntry* sent_entry = future.Get();
  ASSERT_TRUE(sent_entry);
  EXPECT_EQ(sent_entry->GetTargetDeviceSyncCacheGuid(), "guid1");
  EXPECT_EQ(sent_entry->GetURL(), kExampleUrl);
}

// Tests that `ExecuteCommand` ignores unknown or absent command IDs on an open
// tab.
TEST_F(SendTabToSelfSubMenuModelTest,
       ExecuteCommandIgnoresUnknownOrAbsentCommandIds) {
  base::Time now = base::Time::Now();
  model()->SetTargetDeviceInfoSortedList({RemoteDeviceInfo(
      "Device 0", "guid0", FormFactor::kDesktop, OsType::kLinux, now,
      /*has_high_precision_timestamp=*/false)});
  NavigateAndCommit(GURL("https://example.com"));

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);
  base::HistogramTester histogram_tester;

  submenu->ExecuteCommand(IDC_COPY, 0);
  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 + 1, 0);
  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN, 0);

  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);
  EXPECT_THAT(model()->GetAllGuids(), IsEmpty());
}

// Tests that `ExecuteCommand` uses the target URL and target title passed to
// `MaybeCreateForTab` when sending to a device (e.g., when right-clicking a
// hyperlink).
TEST_F(SendTabToSelfSubMenuModelTest,
       ExecuteCommandSendsTargetUrlAndTitleWhenProvided) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  const GURL kPageUrl("https://example.com/page");
  const GURL kLinkUrl("https://example.com/link");
  const std::string kLinkTitle = "Link Anchor Text";
  NavigateAndCommit(kPageUrl);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kLinkMenu, kLinkUrl, kLinkTitle);
  ASSERT_TRUE(submenu);

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  std::vector<std::string> guids = model()->GetAllGuids();
  ASSERT_EQ(guids.size(), 1u);
  const SendTabToSelfEntry* sent_entry = model()->GetEntryByGUID(guids[0]);
  EXPECT_EQ(sent_entry->GetTargetDeviceSyncCacheGuid(), "guid0");
  EXPECT_EQ(sent_entry->GetURL(), kLinkUrl);
  EXPECT_EQ(sent_entry->GetTitle(), kLinkTitle);
}

// Tests that when target title is empty, `ExecuteCommand` falls back to the
// parent web contents page title.
TEST_F(SendTabToSelfSubMenuModelTest,
       ExecuteCommandSendsTitleFallbackWhenTitleEmpty) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  const GURL kPageUrl("https://example.com/page");
  const std::u16string kPageTitle = u"Page Title";
  const GURL kLinkUrl("https://example.com/link");
  NavigateAndCommit(kPageUrl);
  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  web_contents()->UpdateTitleForEntry(entry, kPageTitle);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kLinkMenu, kLinkUrl);
  ASSERT_TRUE(submenu);

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  std::vector<std::string> guids = model()->GetAllGuids();
  ASSERT_EQ(guids.size(), 1u);
  const SendTabToSelfEntry* sent_entry = model()->GetEntryByGUID(guids[0]);
  EXPECT_EQ(sent_entry->GetURL(), kLinkUrl);
  EXPECT_EQ(sent_entry->GetTitle(), base::UTF16ToUTF8(kPageTitle));
}

// Tests that `BuildMenu` adds the device items and the "Manage Devices" item
// to the submenu model with mnemonics disabled and literal accessible names
// preserved on all device rows (including device names containing '&'), and
// without icons on device and "Manage Devices" rows.
TEST_F(SendTabToSelfSubMenuModelTest, BuildMenuAddsDevicesAndManageItem) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  devices.emplace_back("Work & Home", "guid1", FormFactor::kPhone,
                       OsType::kAndroid, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  // Expect: 2 device items + 1 separator + 1 manage devices item = 4 items.
  ASSERT_EQ(submenu->GetItemCount(), 4u);
  EXPECT_EQ(submenu->GetCommandIdAt(0),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1);
  EXPECT_FALSE(submenu->MayHaveMnemonicsAt(0));
  EXPECT_EQ(submenu->GetAccessibleNameAt(0), submenu->GetLabelAt(0));
  EXPECT_TRUE(submenu->GetIconAt(0).IsEmpty());

  EXPECT_EQ(submenu->GetCommandIdAt(1),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1 + 1);
  EXPECT_FALSE(submenu->MayHaveMnemonicsAt(1));
  EXPECT_EQ(submenu->GetAccessibleNameAt(1), submenu->GetLabelAt(1));
  EXPECT_TRUE(submenu->GetIconAt(1).IsEmpty());
  EXPECT_THAT(base::UTF16ToUTF8(submenu->GetLabelAt(1)),
              HasSubstr("Work & Home"));
  EXPECT_THAT(base::UTF16ToUTF8(submenu->GetAccessibleNameAt(1)),
              HasSubstr("Work & Home"));

  EXPECT_EQ(submenu->GetTypeAt(2), ui::MenuModel::TYPE_SEPARATOR);
  EXPECT_EQ(submenu->GetCommandIdAt(3),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_MANAGE_DEVICES);
  EXPECT_TRUE(submenu->MayHaveMnemonicsAt(3));
  EXPECT_TRUE(submenu->GetAccessibleNameAt(3).empty());
  EXPECT_TRUE(submenu->GetIconAt(3).IsEmpty());
  EXPECT_EQ(submenu->GetLabelAt(3),
            l10n_util::GetStringUTF16(
                IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_MANAGE_DEVICES));
}

// Tests that `BuildMenu` uses sentence case for the three-dot share menu
// across all platforms including macOS.
TEST_F(SendTabToSelfSubMenuModelTest, BuildMenuUsesSentenceCaseForShareMenu) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(web_contents(),
                                                   ShareEntryPoint::kShareMenu);
  ASSERT_TRUE(submenu);

  ASSERT_EQ(submenu->GetItemCount(), 3u);
  EXPECT_EQ(submenu->GetLabelAt(2),
            l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_MANAGE_DEVICES));
}

// Tests that `OnMenuWillShow` records device count metrics.
TEST_F(SendTabToSelfSubMenuModelTest, OnMenuWillShowRecordsMetrics) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  devices.emplace_back("Device 1", "guid1", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  base::HistogramTester histogram_tester;

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  submenu->OnMenuWillShow(submenu.get());

  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      static_cast<int>(SendTabToSelfDeviceCount::kTwoDevices), 1);
}

// Tests that `ExecuteCommand` sends all selected tabs when created via
// `MaybeCreateForMultipleTabs`.
TEST_F(SendTabToSelfSubMenuModelTest, ExecuteCommandSendsMultipleTabsToDevice) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  // Set up first tab (default web_contents()).
  const GURL kUrl1("https://example1.com");
  const std::u16string kTitle1 = u"Title 1";
  NavigateAndCommit(kUrl1);
  content::NavigationEntry* entry1 =
      web_contents()->GetController().GetLastCommittedEntry();
  web_contents()->UpdateTitleForEntry(entry1, kTitle1);

  // Set up second tab.
  std::unique_ptr<content::WebContents> web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  const GURL kUrl2("https://example2.com");
  const std::u16string kTitle2 = u"Title 2";
  content::WebContentsTester::For(web_contents2.get())
      ->NavigateAndCommit(kUrl2);
  content::NavigationEntry* entry2 =
      web_contents2->GetController().GetLastCommittedEntry();
  web_contents2->UpdateTitleForEntry(entry2, kTitle2);

  std::vector<content::WebContents*> web_contents_list = {web_contents(),
                                                          web_contents2.get()};

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForMultipleTabs(
          web_contents(), web_contents_list, ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  std::vector<std::tuple<std::string, GURL, std::string>> sent_entries;
  for (size_t i = 0; i < web_contents_list.size(); ++i) {
    const SendTabToSelfEntry* entry = future.Take();
    sent_entries.emplace_back(entry->GetTargetDeviceSyncCacheGuid(),
                              entry->GetURL(), entry->GetTitle());
  }
  EXPECT_THAT(sent_entries,
              UnorderedElementsAre(
                  std::make_tuple("guid0", kUrl1, base::UTF16ToUTF8(kTitle1)),
                  std::make_tuple("guid0", kUrl2, base::UTF16ToUTF8(kTitle2))));
}

// Tests that `ExecuteCommand` skips any `WebContents` destroyed while the menu
// was open.
TEST_F(SendTabToSelfSubMenuModelTest, ExecuteCommandSkipsDestroyedWebContents) {
  base::Time now = base::Time::Now();
  std::vector<RemoteDeviceInfo> devices;
  devices.emplace_back("Device 0", "guid0", FormFactor::kDesktop,
                       OsType::kLinux, now,
                       /*has_high_precision_timestamp=*/false);
  model()->SetTargetDeviceInfoSortedList(devices);

  const GURL kUrl1("https://example1.com");
  NavigateAndCommit(kUrl1);

  // Create a second tab and then immediately destroy it.
  auto web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  const GURL kUrl2("https://example2.com");
  content::WebContentsTester::For(web_contents2.get())
      ->NavigateAndCommit(kUrl2);

  std::vector<content::WebContents*> web_contents_list = {web_contents(),
                                                          web_contents2.get()};

  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForMultipleTabs(
          web_contents(), web_contents_list, ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  // Destroy the second tab.
  web_contents2.reset();

  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());

  // Executing command should not crash and should send only the valid first
  // tab.
  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  const SendTabToSelfEntry* sent_entry = future.Get();
  ASSERT_TRUE(sent_entry);
  ASSERT_EQ(model()->GetAllGuids().size(), 1u);
  EXPECT_EQ(sent_entry->GetURL(), kUrl1);
}

// Tests that `IsCommandIdEnabled` returns true only for Send Tab to Self
// submenu commands.
TEST_F(SendTabToSelfSubMenuModelTest, IsCommandIdEnabled) {
  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);

  // Command IDs handled by the Send Tab to Self submenu model.
  EXPECT_TRUE(submenu->IsCommandIdEnabled(
      IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1));
  EXPECT_TRUE(submenu->IsCommandIdEnabled(
      IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE_LAST));
  EXPECT_TRUE(submenu->IsCommandIdEnabled(
      IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_MANAGE_DEVICES));
  EXPECT_TRUE(submenu->IsCommandIdEnabled(
      IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN));

  // Examples of command IDs not handled by this submenu model.
  EXPECT_FALSE(submenu->IsCommandIdEnabled(IDC_COPY));
  EXPECT_FALSE(
      submenu->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_SHARING_SUBMENU));
}

// Tests that `MaybeCreateForTab` and `MaybeCreateForMultipleTabs` return
// nullptr when any precondition for showing the submenu is not met.
TEST_F(SendTabToSelfSubMenuModelTest,
       MaybeCreateReturnsNullWhenPreconditionsNotMet) {
  EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                /*web_contents=*/nullptr, ShareEntryPoint::kContentMenu),
            nullptr);

  std::vector<content::WebContents*> web_contents_list = {web_contents()};
  EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForMultipleTabs(
                /*primary_web_contents=*/nullptr, web_contents_list,
                ShareEntryPoint::kTabMenu),
            nullptr);

  // Returns nullptr when `GetEntryPointDisplayReason` is `std::nullopt`.
  sync_service()->SetEntryPointDisplayReason(std::nullopt);
  EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);

  // Returns nullptr when `ShouldShowSubmenu` is false for the display reason.
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);

  // Returns nullptr when `kOfferFeature` is returned but no target devices are
  // available.
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);
  model()->SetTargetDeviceInfoSortedList({});
  EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);
}

// Tests that `MaybeCreateForTab` allows `kOfferFeature` unconditionally and
// gates `kOfferSignIn`, `kOfferReauth`, and `kInformNoTargetDevice` behind
// `switches::kCrossDeviceSigninFromDesktopFollowup`.
TEST_F(SendTabToSelfSubMenuModelTest, MaybeCreateForTabByDisplayReason) {
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferFeature);
  EXPECT_NE(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);

  {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
    base::test::ScopedFeatureList disabled_feature_list;
    disabled_feature_list.InitAndDisableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

    sync_service()->SetEntryPointDisplayReason(
        EntryPointDisplayReason::kOfferSignIn);
    EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                  web_contents(), ShareEntryPoint::kContentMenu),
              nullptr);

    sync_service()->SetEntryPointDisplayReason(
        EntryPointDisplayReason::kInformNoTargetDevice);
    EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                  web_contents(), ShareEntryPoint::kContentMenu),
              nullptr);

    sync_service()->SetEntryPointDisplayReason(
        EntryPointDisplayReason::kOfferReauth);
    EXPECT_EQ(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                  web_contents(), ShareEntryPoint::kContentMenu),
              nullptr);
  }

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  base::test::ScopedFeatureList feature_list(
      switches::kCrossDeviceSigninFromDesktopFollowup);

  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  EXPECT_NE(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);

  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferReauth);
  EXPECT_NE(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);

  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kInformNoTargetDevice);
  EXPECT_NE(SendTabToSelfSubMenuModel::MaybeCreateForTab(
                web_contents(), ShareEntryPoint::kContentMenu),
            nullptr);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
class SendTabToSelfSubMenuModelSigninPromosTest
    : public SendTabToSelfSubMenuModelTest {
 public:
  SendTabToSelfSubMenuModelSigninPromosTest() {
    feature_list_.InitAndEnableFeature(
        switches::kCrossDeviceSigninFromDesktopFollowup);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that `BuildMenu` adds the "Not signed in" title and "Sign in to
// Chrome" action item with an icon for `kOfferSignIn`, using context-menu
// capitalization for context menus and sentence case for the three-dot share
// menu, and that `OnMenuWillShow` does not record target device count metrics.
TEST_F(SendTabToSelfSubMenuModelSigninPromosTest, BuildMenuForOfferSignIn) {
  base::HistogramTester histogram_tester;
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);

  std::unique_ptr<SendTabToSelfSubMenuModel> content_menu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(content_menu);
  ASSERT_EQ(content_menu->GetItemCount(), 2u);
  EXPECT_EQ(content_menu->GetTypeAt(0), ui::MenuModel::TYPE_TITLE);
  EXPECT_EQ(content_menu->GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE));
  EXPECT_EQ(content_menu->GetCommandIdAt(1),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN);
  EXPECT_EQ(
      content_menu->GetLabelAt(1),
      l10n_util::GetStringUTF16(IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_SIGN_IN));
  EXPECT_TRUE(content_menu->MayHaveMnemonicsAt(1));
  EXPECT_FALSE(content_menu->GetIconAt(1).IsEmpty());
  content_menu->OnMenuWillShow(content_menu.get());
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);

  std::unique_ptr<SendTabToSelfSubMenuModel> share_menu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(web_contents(),
                                                   ShareEntryPoint::kShareMenu);
  ASSERT_TRUE(share_menu);
  ASSERT_EQ(share_menu->GetItemCount(), 2u);
  EXPECT_EQ(share_menu->GetLabelAt(1),
            l10n_util::GetStringUTF16(
                IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL));
  EXPECT_TRUE(share_menu->MayHaveMnemonicsAt(1));
}

// Tests that `BuildMenu` adds the "Not signed in" title and "Sign in to
// Chrome" action item with an icon for `kOfferReauth`.
TEST_F(SendTabToSelfSubMenuModelSigninPromosTest, BuildMenuForOfferReauth) {
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferReauth);

  std::unique_ptr<SendTabToSelfSubMenuModel> menu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(menu);
  ASSERT_EQ(menu->GetItemCount(), 2u);
  EXPECT_EQ(menu->GetTypeAt(0), ui::MenuModel::TYPE_TITLE);
  EXPECT_EQ(menu->GetLabelAt(0),
            l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE));
  EXPECT_EQ(menu->GetCommandIdAt(1),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN);
  EXPECT_EQ(
      menu->GetLabelAt(1),
      l10n_util::GetStringUTF16(IDS_CONTEXT_MENU_SEND_TAB_TO_SELF_SIGN_IN));
  EXPECT_FALSE(menu->GetIconAt(1).IsEmpty());
}

// Tests that `BuildMenu` adds the "No other device found" title and "Sign
// in on your phone" action item with an icon for `kInformNoTargetDevice`, using
// context-menu capitalization for context menus and sentence case for the
// three-dot share menu.
TEST_F(SendTabToSelfSubMenuModelSigninPromosTest,
       BuildMenuForInformNoTargetDevice) {
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kInformNoTargetDevice);

  std::unique_ptr<SendTabToSelfSubMenuModel> content_menu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(content_menu);
  ASSERT_EQ(content_menu->GetItemCount(), 2u);
  EXPECT_EQ(content_menu->GetTypeAt(0), ui::MenuModel::TYPE_TITLE);
  EXPECT_EQ(content_menu->GetLabelAt(0),
            l10n_util::GetStringUTF16(
                IDS_SEND_TAB_TO_SELF_NO_OTHER_DEVICE_FOUND_TITLE));
  EXPECT_EQ(content_menu->GetCommandIdAt(1),
            IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN);
  EXPECT_EQ(
      content_menu->GetLabelAt(1),
      l10n_util::GetStringUTF16(IDS_PROFILE_MENU_SIGNIN_ON_PHONE_BUTTON_LABEL));
  EXPECT_FALSE(content_menu->GetIconAt(1).IsEmpty());

  std::unique_ptr<SendTabToSelfSubMenuModel> share_menu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(web_contents(),
                                                   ShareEntryPoint::kShareMenu);
  ASSERT_TRUE(share_menu);
  ASSERT_EQ(share_menu->GetItemCount(), 2u);
  EXPECT_EQ(share_menu->GetLabelAt(1),
            l10n_util::GetStringUTF16(IDS_SEND_TAB_TO_SELF_SIGN_IN_ON_PHONE));
}

// Tests that `ExecuteCommand` does not crash or record metrics when called for
// the sign-in promo command on a promo menu after `WebContents` is destroyed.
TEST_F(SendTabToSelfSubMenuModelSigninPromosTest,
       ExecuteCommandSignInWithDestroyedWebContentsDoesNotCrash) {
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  auto web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents2.get(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);
  // Destroy web contents before executing command.
  web_contents2.reset();
  base::HistogramTester histogram_tester;

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_SIGN_IN, 0);

  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Tests that `ExecuteCommand` does not crash when called for the "Manage
// Devices" command with a destroyed `WebContents`.
TEST_F(SendTabToSelfSubMenuModelTest,
       ExecuteCommandManageDevicesWithDestroyedWebContentsDoesNotCrash) {
  auto web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  std::unique_ptr<SendTabToSelfSubMenuModel> submenu =
      SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents2.get(), ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(submenu);
  // Destroy web contents before executing command.
  web_contents2.reset();

  submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_MANAGE_DEVICES,
                          0);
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

// Tests that sending a tab emits `kSendTabToSelfSentEventId`, while sending a
// right-clicked hyperlink does not.
TEST_F(SendTabToSelfSubMenuModelTest, ExecuteCommandEmitsSentEventForTabOnly) {
  base::Time now = base::Time::Now();
  model()->SetTargetDeviceInfoSortedList({RemoteDeviceInfo(
      "Device 0", "guid0", FormFactor::kDesktop, OsType::kLinux, now,
      /*has_high_precision_timestamp=*/false)});

  constexpr ui::ElementContext kTestContext =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::UnownedUserDataHost user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(std::as_const(mock_browser), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetBrowserWindowInterface())
      .WillByDefault(testing::Return(&mock_browser));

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

  auto tab_submenu = SendTabToSelfSubMenuModel::MaybeCreateForTab(
      tab_contents, ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(tab_submenu);
  tab_submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);
  EXPECT_EQ(event_count, 1);

  auto link_submenu = SendTabToSelfSubMenuModel::MaybeCreateForTab(
      tab_contents, ShareEntryPoint::kLinkMenu,
      GURL("https://example.com/other"), "Other Link");
  ASSERT_TRUE(link_submenu);
  link_submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);
  EXPECT_EQ(event_count, 1);
}

}  // namespace

}  // namespace send_tab_to_self
