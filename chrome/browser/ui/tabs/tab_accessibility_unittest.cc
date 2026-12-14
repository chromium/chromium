// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_accessibility.h"

#include <memory>
#include <string>
#include <vector>

#include "base/byte_size.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/location_bar/location_bar_override_data.h"
#include "chrome/browser/ui/performance_controls/tab_resource_usage_tab_helper.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_controller.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/collaboration_messaging_tab_data.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_data.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/window_metadata/window_metadata_controller.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/collaboration/public/messaging/message.h"
#include "components/data_sharing/public/group_data.h"
#include "components/prefs/pref_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/strings/grit/components_strings.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_network_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/text/bytes_formatting.h"
#include "ui/gfx/image/image.h"

namespace tabs {
namespace {

using collaboration::messaging::CollaborationEvent;
using collaboration::messaging::PersistentMessage;
using collaboration::messaging::PersistentNotificationType;
using ::testing::NiceMock;
using ::testing::Return;

PersistentMessage CreateCollaborationMessage(const std::string& given_name,
                                             CollaborationEvent event) {
  data_sharing::GroupMember user;
  user.given_name = given_name;

  collaboration::messaging::MessageAttribution attr;
  attr.triggering_user = user;

  PersistentMessage message;
  message.collaboration_event = event;
  message.attribution = attr;
  message.type = PersistentNotificationType::CHIP;
  return message;
}

class FakePermissionLocationBar : public LocationBar {
 public:
  FakePermissionLocationBar() : LocationBar(/*command_updater=*/nullptr) {}
  ~FakePermissionLocationBar() override = default;

  void set_permission_prompt_chip_visible(bool visible) {
    permission_prompt_chip_visible_ = visible;
  }

  // LocationBar:
  bool IsPermissionPromptChipVisible() const override {
    return permission_prompt_chip_visible_;
  }
  void FocusLocation(bool is_user_initiated,
                     bool clear_focus_if_failed) override {}
  void FocusSearch() override {}
  void UpdateFocusBehavior(bool toolbar_visible) override {}
  void UpdateContentSettingsIcons() override {}
  void SaveStateToContents(content::WebContents* contents) override {}
  void Revert() override {}
  OmniboxView* GetOmniboxView() override { return nullptr; }
  OmniboxPopupView* GetOmniboxPopupView() override { return nullptr; }
  OmniboxController* GetOmniboxController() override { return nullptr; }
  bool ShouldCloseOmniboxPopup(ui::MouseEvent* event) override { return false; }
  ChipController* GetChipController() override { return nullptr; }
  void AnnounceAlert(const std::u16string& announcement) override {}
  content::WebContents* GetWebContents() override { return nullptr; }
  LocationBarModel* GetLocationBarModel() override { return nullptr; }
  std::optional<bubble_anchor_util::AnchorConfiguration> GetChipAnchor()
      override {
    return std::nullopt;
  }
  void OnChanged() override {}
  void UpdateWithoutTabRestore() override {}
  ui::TrackedElement* GetAnchorOrNull() override { return nullptr; }
  BrowserWindowInterface* GetBrowser() override { return nullptr; }
  Profile* GetProfile() override { return nullptr; }
  bool IsInitialized() const override { return true; }
  bool IsVisible() const override { return true; }
  bool IsDrawn() const override { return true; }
  bool IsFullscreen() const override { return false; }
  bool IsEditingOrEmpty() const override { return false; }
  bool IsMouseHovered() const override { return false; }
  bool IsFocusWithin() const override { return false; }
  void InvalidateLayout() override {}
  gfx::Rect Bounds() const override { return gfx::Rect(); }
  gfx::Rect BoundsInScreen() const override { return gfx::Rect(); }
  gfx::Size MinimumSize() const override { return gfx::Size(); }
  gfx::Size PreferredSize() const override { return gfx::Size(); }
  void Update(content::WebContents* contents) override {}
  void ResetTabState(content::WebContents* contents) override {}
  bool HasSecurityStateChanged() override { return false; }
  LocationBarTesting* GetLocationBarForTesting() override { return nullptr; }

 private:
  bool permission_prompt_chip_visible_ = false;
};

struct AttachedTabHelpers {
  std::unique_ptr<TabUIHelper> ui_helper;
  std::unique_ptr<TabAlertController> alert_controller;
  std::unique_ptr<TabResourceUsageTabHelper> resource_usage_helper;
  std::unique_ptr<tab_groups::CollaborationMessagingTabData>
      collaboration_messaging;
};

}  // namespace

class TabAccessibilityTest : public testing::Test {
 public:
  TabAccessibilityTest() {
    ON_CALL(bwi_, GetProfile()).WillByDefault(Return(&profile_));
    ON_CALL(std::as_const(bwi_), GetProfile()).WillByDefault(Return(&profile_));
    ON_CALL(bwi_, GetType())
        .WillByDefault(Return(BrowserWindowInterface::Type::TYPE_NORMAL));

    delegate_.SetBrowserWindowInterface(&bwi_);
    tab_strip_model_ = std::make_unique<TabStripModel>(&delegate_, &profile_);
    ON_CALL(bwi_, GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));
    ON_CALL(std::as_const(bwi_), GetTabStripModel())
        .WillByDefault(Return(tab_strip_model_.get()));

    window_metadata_controller_ =
        std::make_unique<WindowMetadataController>(bwi_, "");
  }

  ~TabAccessibilityTest() override {
    tab_helpers_.clear();
    tab_strip_model_->CloseAllTabs();
  }

  TabInterface* AppendTabWithTitle(const std::u16string& title) {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    content::WebContentsTester::For(web_contents.get())->SetTitle(title);

    auto tab_model =
        std::make_unique<TabModel>(std::move(web_contents), tab_strip_model());
    TabInterface* tab = tab_model.get();
    tab_strip_model_->AppendTab(std::move(tab_model), /*foreground=*/true);

    AttachedTabHelpers helpers;
    helpers.ui_helper = std::make_unique<TabUIHelper>(*tab);
    helpers.alert_controller = std::make_unique<TabAlertController>(*tab);
    helpers.resource_usage_helper =
        std::make_unique<TabResourceUsageTabHelper>(*tab);
    helpers.collaboration_messaging =
        std::make_unique<tab_groups::CollaborationMessagingTabData>(tab);
    helpers.collaboration_messaging->set_mocked_avatar_for_testing(
        gfx::Image());
    tab_helpers_.push_back(std::move(helpers));
    return tab;
  }

  TestingProfile* profile() { return &profile_; }
  MockBrowserWindowInterface& bwi() { return bwi_; }
  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }
  void ResetWindowUserTitle(const std::string& user_title) {
    window_metadata_controller_.reset();
    window_metadata_controller_ =
        std::make_unique<WindowMetadataController>(bwi_, user_title);
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  const TabModel::PreventFeatureInitializationForTesting prevent_;
  NiceMock<MockBrowserWindowInterface> bwi_;
  TestTabStripModelDelegate delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<WindowMetadataController> window_metadata_controller_;
  std::vector<AttachedTabHelpers> tab_helpers_;
};

TEST_F(TabAccessibilityTest, NullOrDetachedTabReturnsEmpty) {
  EXPECT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&bwi()));
  EXPECT_EQ(u"", GetAccessibleTabLabel(nullptr, /*is_for_tab=*/true));

  TestTabStripModelDelegate detached_delegate;
  TabStripModel detached_model(&detached_delegate, profile());
  detached_model.AppendTab(
      std::make_unique<TabModel>(
          content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
          &detached_model),
      /*foreground=*/true);
  EXPECT_EQ(nullptr,
            detached_model.GetTabAtIndex(0)->GetBrowserWindowInterface());
  EXPECT_EQ(u"", GetAccessibleTabLabel(detached_model.GetTabAtIndex(0),
                                       /*is_for_tab=*/true));
  detached_model.CloseAllTabs();
}

TEST_F(TabAccessibilityTest, ShouldUpdateAccessibleName) {
  TabInterface* tab = AppendTabWithTitle(u"Initial");
  TabData old_data = TabData::FromTabInterface(tab);
  TabData new_data = old_data;
  EXPECT_FALSE(ShouldUpdateAccessibleName(old_data, new_data));

  new_data.title = u"Updated";
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  new_data.pinned = true;
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  new_data.is_crashed = true;
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  new_data.network_state = TabNetworkState::kError;
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  new_data.alert_state = TabAlert::kAudioPlaying;
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  new_data.should_show_discard_status = true;
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  new_data.discarded_memory_savings = base::MiB(50);
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
  new_data = old_data;

  auto usage = base::MakeRefCounted<TabResourceUsage>();
  usage->SetMemoryUsage(base::MiB(100));
  new_data.tab_resource_usage = usage;
  EXPECT_TRUE(ShouldUpdateAccessibleName(old_data, new_data));
}

TEST_F(TabAccessibilityTest, BasicPinnedGroupAndSplitLabelsWithoutBrowserView) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&bwi()));

  TabInterface* tab0 = AppendTabWithTitle(u"Docs");
  TabInterface* tab1 = AppendTabWithTitle(u"Sheets");

  // Implicit TabData lookup (`tab_data == nullptr`) works without BrowserView.
  EXPECT_EQ(u"Docs", GetAccessibleTabLabel(tab0, /*is_for_tab=*/true));

  // Window title (`is_for_tab == false`) respects custom window user title.
  ResetWindowUserTitle("Work Window");
  EXPECT_EQ(u"Work Window", GetAccessibleTabLabel(tab0, /*is_for_tab=*/false));
  ResetWindowUserTitle("");

  // Split tab (side-by-side and stacked).
  split_tabs::SplitTabId split_id = tab_strip_model()->AddToNewSplit(
      {0},
      split_tabs::SplitTabVisualData(split_tabs::SplitTabLayout::kSideBySide),
      split_tabs::SplitTabCreatedSource::kToolbarButton);
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_LABEL_SPLIT_TAB_LEFT_VIEW_FORMAT, u"Docs"),
            GetAccessibleTabLabel(tab0, /*is_for_tab=*/true));
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_LABEL_SPLIT_TAB_RIGHT_VIEW_FORMAT, u"Sheets"),
            GetAccessibleTabLabel(tab1, /*is_for_tab=*/true));

  tab_strip_model()->UpdateSplitLayout(split_id,
                                       split_tabs::SplitTabLayout::kStacked);
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_LABEL_SPLIT_TAB_TOP_VIEW_FORMAT, u"Docs"),
            GetAccessibleTabLabel(tab0, /*is_for_tab=*/true));
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_LABEL_SPLIT_TAB_BOTTOM_VIEW_FORMAT, u"Sheets"),
            GetAccessibleTabLabel(tab1, /*is_for_tab=*/true));

  // Group formatting (unnamed then named).
  tab_groups::TabGroupId group_id = tab_strip_model()->AddToNewGroup({0, 1});
  std::u16string expected_split_top = l10n_util::GetStringFUTF16(
      IDS_TAB_AX_LABEL_SPLIT_TAB_TOP_VIEW_FORMAT, u"Docs");
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_LABEL_UNNAMED_GROUP_FORMAT,
                                       expected_split_top),
            GetAccessibleTabLabel(tab0, /*is_for_tab=*/true));

  tab_strip_model()->group_model()->GetTabGroup(group_id)->SetVisualData(
      tab_groups::TabGroupVisualData(u"Q4 Planning",
                                     tab_groups::TabGroupColorId::kBlue));
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_LABEL_NAMED_GROUP_FORMAT,
                                       expected_split_top, u"Q4 Planning"),
            GetAccessibleTabLabel(tab0, /*is_for_tab=*/true));

  // Pinned tab formatting.
  TabInterface* tab2 = AppendTabWithTitle(u"Mail");
  int mail_index = tab_strip_model()->GetIndexOfTab(tab2);
  tab_strip_model()->SetTabPinned(mail_index, true);
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_LABEL_PINNED_FORMAT, u"Mail"),
            GetAccessibleTabLabel(tab2, /*is_for_tab=*/true));
}

TEST_F(TabAccessibilityTest, Stage5ShortCircuitPrecedence) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&bwi()));

  TabInterface* tab = AppendTabWithTitle(u"Example");
  TabAlertController::From(tab)->MediaPictureInPictureChanged(true);

  FakePermissionLocationBar fake_location_bar;
  location_bar::LocationBarOverrideData::CreateForWebContents(
      tab->GetContents(), &fake_location_bar);

  TabData data = TabData::FromTabInterface(tab);
  data.is_crashed = true;
  data.network_state = TabNetworkState::kError;
  data.should_show_discard_status = true;
  fake_location_bar.set_permission_prompt_chip_visible(true);

  // Crash short-circuits before network error, permission prompt, alerts, and
  // discard state.
  EXPECT_EQ(
      l10n_util::GetStringFUTF16(IDS_TAB_AX_LABEL_CRASHED_FORMAT, u"Example"),
      GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  // Network error short-circuits before permission prompt, alerts, and discard.
  data.is_crashed = false;
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_LABEL_NETWORK_ERROR_FORMAT,
                                       u"Example"),
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  // Permission prompt chip short-circuits before alerts and discard.
  data.network_state = TabNetworkState::kNone;
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_LABEL_PERMISSION_REQUESTED_FORMAT, u"Example"),
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  // Once permission prompt chip is hidden, Stage 6 alert + Stage 7 discard
  // compose cleanly.
  fake_location_bar.set_permission_prompt_chip_visible(false);
  std::u16string alert_title = l10n_util::GetStringFUTF16(
      IDS_TAB_AX_LABEL_PIP_PLAYING_FORMAT, u"Example");
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_INACTIVE_TAB, alert_title),
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));
}

TEST_F(TabAccessibilityTest, Stage7MutualExclusionWithoutBrowserView) {
  ASSERT_EQ(nullptr, BrowserView::GetBrowserViewForBrowser(&bwi()));

  TabInterface* tab = AppendTabWithTitle(u"Article");

  auto* collab = tab_groups::CollaborationMessagingTabData::From(tab);
  ASSERT_TRUE(collab);
  collab->SetMessage(
      CreateCollaborationMessage("Alice", CollaborationEvent::TAB_ADDED));

  auto normal_usage = base::MakeRefCounted<TabResourceUsage>();
  normal_usage->SetMemoryUsage(base::MiB(120));

  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kHoverCardMemoryUsageEnabled, true);

  TabData data = TabData::FromTabInterface(tab);
  data.should_show_discard_status = true;
  data.discarded_memory_savings = base::MiB(80);
  data.tab_resource_usage = normal_usage;
  data.collaboration_messaging = collab->GetWeakPtr();

  // 1. Discard status (with memory savings) wins over active memory usage and
  // collaboration messaging.
  std::u16string expected_discard = l10n_util::GetStringFUTF16(
      IDS_TAB_AX_MEMORY_SAVINGS,
      l10n_util::GetStringFUTF16(IDS_TAB_AX_INACTIVE_TAB, u"Article"),
      ui::FormatBytes(base::MiB(80)));
  EXPECT_EQ(expected_discard,
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  // 2. Memory usage wins over collaboration messaging when not discarded.
  data.should_show_discard_status = false;
  EXPECT_EQ(l10n_util::GetStringFUTF16(IDS_TAB_AX_MEMORY_USAGE, u"Article",
                                       ui::FormatBytes(base::MiB(120))),
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  // Normal memory usage is omitted for window titles (`is_for_tab == false`) or
  // when `kHoverCardMemoryUsageEnabled` is false (note: the `else if` branch
  // still claims Stage 7 when `memory_usage().is_positive()`).
  EXPECT_EQ(u"Article",
            GetAccessibleTabLabel(tab, /*is_for_tab=*/false, &data));
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      prefs::kHoverCardMemoryUsageEnabled, false);
  EXPECT_EQ(u"Article", GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  // High memory usage is announced regardless of `kHoverCardMemoryUsageEnabled`
  // or `is_for_tab`.
  auto high_usage = base::MakeRefCounted<TabResourceUsage>();
  high_usage->SetMemoryUsage(TabResourceUsage::kHighMemoryUsageThreshold +
                             base::MiB(50));
  ASSERT_TRUE(high_usage->is_high_memory_usage());
  data.tab_resource_usage = high_usage;
  std::u16string expected_high_mem =
      l10n_util::GetStringFUTF16(IDS_TAB_AX_HIGH_MEMORY_USAGE, u"Article",
                                 ui::FormatBytes(high_usage->memory_usage()));
  EXPECT_EQ(expected_high_mem,
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));
  EXPECT_EQ(expected_high_mem,
            GetAccessibleTabLabel(tab, /*is_for_tab=*/false, &data));

  // 3. Collaboration messaging is used when neither discard nor positive memory
  // usage applies.
  data.tab_resource_usage = nullptr;
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_DATA_SHARING_RECENT_ACTIVITY_MEMBER_ADDED_THIS_TAB,
                u"Alice", u"Article"),
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));

  collab->SetMessage(
      CreateCollaborationMessage("Bob", CollaborationEvent::TAB_UPDATED));
  EXPECT_EQ(l10n_util::GetStringFUTF16(
                IDS_TAB_AX_DATA_SHARING_RECENT_ACTIVITY_MEMBER_CHANGED_THIS_TAB,
                u"Bob", u"Article"),
            GetAccessibleTabLabel(tab, /*is_for_tab=*/true, &data));
}

}  // namespace tabs
