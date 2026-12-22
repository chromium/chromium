// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/send_tab_to_self_dynamic_menu.h"

#include <cstddef>
#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/views/app_menu/action_app_menu_test_base.h"
#include "chrome/browser/ui/views/app_menu/app_menu_action_item.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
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
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/grit/branded_strings.h"
#include "components/signin/public/base/signin_switches.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace {

using send_tab_to_self::EntryPointDisplayReason;
using send_tab_to_self::FakeSendTabToSelfModel;
using send_tab_to_self::SendTabToSelfDeviceCount;
using send_tab_to_self::SendTabToSelfEntry;
using send_tab_to_self::ShareEntryPoint;
using send_tab_to_self::StubSendTabToSelfSyncService;
using syncer::DeviceInfo;
using syncer::RemoteDeviceInfo;
using testing::AllOf;
using testing::ElementsAre;
using testing::ExplainMatchResult;
using testing::HasSubstr;
using testing::IsEmpty;
using testing::Not;
using testing::Pointee;
using testing::Property;
using testing::Return;
using testing::SizeIs;

constexpr char kPageUrl[] = "https://example.com/";
constexpr char16_t kPageTitle[] = u"Example page";

MATCHER(IsDivider, "is a divider") {
  return arg->GetProperty(AppMenuActionItem::kDisplayTypeKey) ==
         AppMenuActionItem::DisplayType::kDivider;
}

MATCHER_P(IsHeader, text, "is a header with the given text") {
  return arg->GetProperty(AppMenuActionItem::kDisplayTypeKey) ==
             AppMenuActionItem::DisplayType::kHeader &&
         arg->GetActionItem()->GetText() == text;
}

// Matches a row whose label contains `text` and that shows `icon`.
MATCHER_P2(IsRow,
           text,
           icon,
           "is a row whose label contains the text and that shows the icon") {
  const actions::ActionItem* item = arg->GetActionItem();
  return arg->GetProperty(AppMenuActionItem::kDisplayTypeKey) ==
             AppMenuActionItem::DisplayType::kRow &&
         ExplainMatchResult(HasSubstr(text), base::UTF16ToUTF8(item->GetText()),
                            result_listener) &&
         item->GetImage() == icon;
}

ui::ImageModel GetMenuIcon(const gfx::VectorIcon& icon) {
  return ui::ImageModel::FromVectorIcon(icon, ui::kColorMenuIcon,
                                        ui::SimpleMenuModel::kDefaultIconSize);
}

RemoteDeviceInfo CreateDevice(
    const std::string& name,
    DeviceInfo::FormFactor form_factor = DeviceInfo::FormFactor::kDesktop) {
  return RemoteDeviceInfo(name, "guid " + name, form_factor,
                          DeviceInfo::OsType::kLinux, base::Time::Now(),
                          /*has_high_precision_timestamp=*/false);
}

class SendTabToSelfDynamicMenuTest : public ActionAppMenuTestBase {
 public:
  SendTabToSelfDynamicMenuTest() {
    // Rounded icons are pinned so that tests can expect concrete icons.
    feature_list_.InitWithFeatures(
        {send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2,
         features::kRoundedIcons},
        {});
  }

  void SetUp() override {
    ActionAppMenuTestBase::SetUp();
    SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<StubSendTabToSelfSyncService>();
            }));
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL(kPageUrl));
    web_contents_->UpdateTitleForEntry(
        web_contents_->GetController().GetLastCommittedEntry(), kPageTitle);
    ON_CALL(mock_tab_, GetContents())
        .WillByDefault(Return(web_contents_.get()));
    ON_CALL(mock_window_interface_, GetActiveTabInterface())
        .WillByDefault(Return(&mock_tab_));
  }

  void TearDown() override {
    web_contents_.reset();
    ActionAppMenuTestBase::TearDown();
  }

 protected:
  StubSendTabToSelfSyncService* sync_service() {
    return static_cast<StubSendTabToSelfSyncService*>(
        SendTabToSelfSyncServiceFactory::GetForProfile(profile_.get()));
  }

  FakeSendTabToSelfModel* model() {
    return sync_service()->GetFakeSendTabToSelfModel();
  }

  // Returns a parent action with search synonyms, like `kActionSendTabToSelf`.
  static std::unique_ptr<actions::ActionItem> CreateParentItem() {
    return actions::ActionItem::Builder()
        .AddSynonyms({u"share", u"phone"})
        .Build();
  }

  static actions::ActionItem* GetChildAt(actions::BaseAction* parent,
                                         size_t index) {
    return parent->GetChildren().children()[index]->GetActionItem();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<content::WebContents> web_contents_;
};

// Tests that the submenu lists one row per device with its form factor icon,
// followed by a divider and "Manage your devices" with a settings icon.
TEST_F(SendTabToSelfDynamicMenuTest, BuildShowsIconsOnAllRows) {
  model()->SetTargetDeviceInfoSortedList(
      {CreateDevice("Phone", DeviceInfo::FormFactor::kPhone),
       CreateDevice("Laptop", DeviceInfo::FormFactor::kDesktop)});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();

  menu.BuildSendTabToSelfActions(parent.get());

  EXPECT_THAT(parent->GetChildren().children(),
              ElementsAre(IsRow("Phone", GetMenuIcon(kMobileIcon)),
                          IsRow("Laptop", GetMenuIcon(kComputerCustomIcon)),
                          IsDivider(),
                          IsRow(base::UTF16ToUTF8(l10n_util::GetStringUTF16(
                                    IDS_SEND_TAB_TO_SELF_MANAGE_DEVICES)),
                                GetMenuIcon(kSettingsIcon))));
}

// Tests that a '&' in a device name is escaped in the row label, so that it is
// shown literally instead of as a mnemonic, and that the accessible name keeps
// the literal name.
TEST_F(SendTabToSelfDynamicMenuTest, BuildEscapesAmpersandInDeviceLabel) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("Work & Home")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();

  menu.BuildSendTabToSelfActions(parent.get());

  // Rows are: device, divider, "Manage your devices".
  ASSERT_THAT(parent->GetChildren().children(), SizeIs(3));
  // `GetTextWithMnemonic()` is the raw label, `GetText()` the displayed one.
  actions::ActionItem* device_row = GetChildAt(parent.get(), 0);
  EXPECT_THAT(base::UTF16ToUTF8(device_row->GetTextWithMnemonic()),
              HasSubstr("Work && Home"));
  EXPECT_THAT(base::UTF16ToUTF8(device_row->GetText()),
              AllOf(HasSubstr("Work & Home"), Not(HasSubstr("&&"))));
  EXPECT_THAT(base::UTF16ToUTF8(device_row->GetAccessibleName()),
              AllOf(HasSubstr("Work & Home"), Not(HasSubstr("&&"))));
}

// Tests that only device rows inherit the search synonyms of the parent
// action, so that searching e.g. "phone" finds the devices.
TEST_F(SendTabToSelfDynamicMenuTest, BuildAddsParentSynonymsOnlyToDeviceRows) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("Laptop")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();

  menu.BuildSendTabToSelfActions(parent.get());

  // Rows are: device, divider, "Manage your devices".
  ASSERT_THAT(parent->GetChildren().children(), SizeIs(3));
  EXPECT_THAT(GetChildAt(parent.get(), 0)->GetSynonyms(),
              ElementsAre(u"share", u"phone"));
  EXPECT_THAT(GetChildAt(parent.get(), 2)->GetSynonyms(), IsEmpty());
}

// Tests that invoking a device row sends the active tab to that device from
// the app menu entry point.
TEST_F(SendTabToSelfDynamicMenuTest, InvokeDeviceRowSendsActiveTab) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("Laptop")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();
  menu.BuildSendTabToSelfActions(parent.get());
  ASSERT_THAT(parent->GetChildren().children(), SizeIs(3));
  base::HistogramTester histogram_tester;
  base::test::TestFuture<const SendTabToSelfEntry*> future;
  model()->SetSendEntryCallback(future.GetRepeatingCallback());

  GetChildAt(parent.get(), 0)->InvokeAction();

  EXPECT_THAT(
      future.Get(),
      Pointee(AllOf(Property(&SendTabToSelfEntry::GetURL, GURL(kPageUrl)),
                    Property(&SendTabToSelfEntry::GetTitle,
                             base::UTF16ToUTF8(kPageTitle)),
                    Property(&SendTabToSelfEntry::GetTargetDeviceSyncCacheGuid,
                             "guid Laptop"))));
  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kShareMenu, 1);
}

// Tests that rows of a previous build do nothing once the submenu is rebuilt,
// since they belong to a device snapshot that may be outdated, while rows of
// the current build still send.
TEST_F(SendTabToSelfDynamicMenuTest, InvokeRowFromPreviousBuildDoesNothing) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("Laptop")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> previous_parent = CreateParentItem();
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();
  menu.BuildSendTabToSelfActions(previous_parent.get());
  menu.BuildSendTabToSelfActions(parent.get());
  ASSERT_THAT(previous_parent->GetChildren().children(), SizeIs(3));
  ASSERT_THAT(parent->GetChildren().children(), SizeIs(3));
  base::HistogramTester histogram_tester;

  GetChildAt(previous_parent.get(), 0)->InvokeAction();

  // Sending records the invoked entry point synchronously, so a missing sample
  // proves that nothing was sent.
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);

  GetChildAt(parent.get(), 0)->InvokeAction();

  histogram_tester.ExpectUniqueSample("Sharing.SendTabToSelf.InvokedEntryPoint",
                                      ShareEntryPoint::kShareMenu, 1);
}

// Tests that the submenu stays empty instead of showing a lone divider and
// "Manage your devices" when the last device expires after
// `ShouldShowSubmenu()` was checked.
TEST_F(SendTabToSelfDynamicMenuTest, BuildIsEmptyWhenDevicesExpired) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("Laptop")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  ASSERT_TRUE(menu.ShouldShowSubmenu());
  model()->SetTargetDeviceInfoSortedList({});
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();

  menu.BuildSendTabToSelfActions(parent.get());

  EXPECT_THAT(parent->GetChildren().children(), IsEmpty());
}

// Tests that the submenu is neither offered nor built without a sync service,
// e.g. for profiles that do not support Send Tab to Self.
TEST_F(SendTabToSelfDynamicMenuTest, BuildIsEmptyWithoutSyncService) {
  SendTabToSelfSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BrowserContextKeyedServiceFactory::TestingFactory());
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();

  EXPECT_FALSE(menu.ShouldShowSubmenu());
  menu.BuildSendTabToSelfActions(parent.get());

  EXPECT_THAT(parent->GetChildren().children(), IsEmpty());
}

// Tests that the submenu is not offered without an active tab.
TEST_F(SendTabToSelfDynamicMenuTest, ShouldShowSubmenuIsFalseWithoutActiveTab) {
  ON_CALL(mock_window_interface_, GetActiveTabInterface())
      .WillByDefault(Return(nullptr));
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);

  EXPECT_FALSE(menu.ShouldShowSubmenu());
}

// Tests that building actions eagerly does not log target device count, while
// `OnSubmenuWillShow()` logs the uncapped target device count.
TEST_F(SendTabToSelfDynamicMenuTest,
       OnSubmenuWillShowRecordsUncappedTargetDeviceCount) {
  model()->SetTargetDeviceInfoSortedList(
      {CreateDevice("Device 1"), CreateDevice("Device 2"),
       CreateDevice("Device 3"), CreateDevice("Device 4"),
       CreateDevice("Device 5"), CreateDevice("Device 6")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();
  base::HistogramTester histogram_tester;

  menu.BuildSendTabToSelfActions(parent.get());
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);

  menu.OnSubmenuWillShow();
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount",
      SendTabToSelfDeviceCount::kMoreThanFiveDevices, 1);
  histogram_tester.ExpectUniqueSample(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu",
      SendTabToSelfDeviceCount::kMoreThanFiveDevices, 1);
}

// Tests that `OnSubmenuWillShow()` is a no-op before building actions and after
// `OnMenuClosed()` clears the controller, and that stale rows do not send after
// `OnMenuClosed()`.
TEST_F(SendTabToSelfDynamicMenuTest,
       OnSubmenuWillShowIsNoOpBeforeBuildAndAfterMenuClosed) {
  model()->SetTargetDeviceInfoSortedList({CreateDevice("Laptop")});
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  base::HistogramTester histogram_tester;

  menu.OnSubmenuWillShow();
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);

  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();
  menu.BuildSendTabToSelfActions(parent.get());
  ASSERT_THAT(parent->GetChildren().children(), SizeIs(3));
  menu.OnMenuClosed();

  menu.OnSubmenuWillShow();
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);

  GetChildAt(parent.get(), 0)->InvokeAction();
  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.InvokedEntryPoint",
                                    0);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Tests that a signed out user gets a header and a sign-in row with an icon
// and without device synonyms.
TEST_F(SendTabToSelfDynamicMenuTest, BuildShowsSignInPromo) {
  base::test::ScopedFeatureList feature_list(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();

  menu.BuildSendTabToSelfActions(parent.get());

  ASSERT_THAT(
      parent->GetChildren().children(),
      ElementsAre(
          IsHeader(l10n_util::GetStringUTF16(IDS_PROFILES_LOCAL_PROFILE_STATE)),
          IsRow(base::UTF16ToUTF8(l10n_util::GetStringUTF16(
                    IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_BUTTON_LABEL)),
                GetMenuIcon(kAccountCircleFilledIcon))));
  EXPECT_THAT(GetChildAt(parent.get(), 1)->GetSynonyms(), IsEmpty());
}

// Tests that `OnSubmenuWillShow()` does not record target device count when the
// submenu is showing a sign-in promo instead of target devices.
TEST_F(SendTabToSelfDynamicMenuTest,
       OnSubmenuWillShowDoesNotRecordTargetDeviceCountInPromoMode) {
  base::test::ScopedFeatureList feature_list(
      switches::kCrossDeviceSigninFromDesktopFollowup);
  sync_service()->SetEntryPointDisplayReason(
      EntryPointDisplayReason::kOfferSignIn);
  SendTabToSelfDynamicMenu menu(&mock_window_interface_);
  std::unique_ptr<actions::ActionItem> parent = CreateParentItem();
  base::HistogramTester histogram_tester;

  menu.BuildSendTabToSelfActions(parent.get());
  menu.OnSubmenuWillShow();

  histogram_tester.ExpectTotalCount("Sharing.SendTabToSelf.TargetDeviceCount",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Sharing.SendTabToSelf.TargetDeviceCount.ShareMenu", 0);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

}  // namespace
