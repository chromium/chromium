// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/v2/tab_groups/tab_groups_page_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/uuid.h"
#include "base/values.h"
#include "chrome/browser/collaboration/collaboration_service_factory.h"
#include "chrome/browser/new_tab_page/modules/v2/tab_groups/tab_groups.mojom.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/views/data_sharing/data_sharing_bubble_controller.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/collaboration/test_support/mock_collaboration_service.h"
#include "components/data_sharing/public/features.h"
#include "components/data_sharing/public/group_data.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/public/versioning_message_controller.h"
#include "components/search/ntp_features.h"
#include "components/sync/base/data_type.h"
#include "components/sync/model/data_type_sync_bridge.h"
#include "components/sync_device_info/fake_device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_group.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/test/test_dialog_model_host.h"

using TabGroupsOptional =
    std::optional<std::vector<ntp::tab_groups::mojom::TabGroupPtr>>;

namespace tab_groups {

// This is a test-only mock as it cannot include TabGroupSyncDelegate legally.
class TabGroupSyncDelegate {
 public:
  virtual ~TabGroupSyncDelegate() = default;
};

class MockTabGroupSyncService : public TabGroupSyncService {
 public:
  MockTabGroupSyncService();
  ~MockTabGroupSyncService() override;

  MOCK_METHOD(void,
              SetTabGroupSyncDelegate,
              (std::unique_ptr<TabGroupSyncDelegate>));
  MOCK_METHOD(void, AddGroup, (SavedTabGroup));
  MOCK_METHOD(void, RemoveGroup, (const LocalTabGroupID&));
  MOCK_METHOD(void, RemoveGroup, (const base::Uuid&));
  MOCK_METHOD(void,
              UpdateVisualData,
              (const LocalTabGroupID, const tab_groups::TabGroupVisualData&));
  MOCK_METHOD(void,
              UpdateGroupPosition,
              (const base::Uuid& sync_id,
               std::optional<bool> is_pinned,
               std::optional<int> new_index));
  MOCK_METHOD(void,
              ReorderGroupBefore,
              (const base::Uuid& sync_id, const base::Uuid& next_sync_id));
  MOCK_METHOD(void,
              ReorderGroupAfter,
              (const base::Uuid& sync_id, const base::Uuid& prev_sync_id));
  MOCK_METHOD(void,
              UpdateBookmarkNodeId,
              (const base::Uuid&, std::optional<base::Uuid>));
  MOCK_METHOD(void,
              AddTab,
              (const LocalTabGroupID&,
               const LocalTabID&,
               const std::u16string&,
               const GURL&,
               std::optional<size_t>));
  MOCK_METHOD(void,
              AddUrl,
              (const base::Uuid&, const std::u16string&, const GURL&));
  MOCK_METHOD(void,
              NavigateTab,
              (const LocalTabGroupID&,
               const LocalTabID&,
               const GURL&,
               const std::u16string&));
  MOCK_METHOD(void,
              UpdateTabProperties,
              (const LocalTabGroupID&,
               const LocalTabID&,
               const SavedTabGroupTabBuilder&));
  MOCK_METHOD(void, RemoveTab, (const LocalTabGroupID&, const LocalTabID&));
  MOCK_METHOD(void, MoveTab, (const LocalTabGroupID&, const LocalTabID&, int));
  MOCK_METHOD(void,
              OnTabSelected,
              (const std::optional<LocalTabGroupID>&,
               const LocalTabID&,
               const std::u16string&));
  MOCK_METHOD(void, SaveGroup, (SavedTabGroup));
  MOCK_METHOD(void, UnsaveGroup, (const LocalTabGroupID&));
  MOCK_METHOD(void,
              MakeTabGroupShared,
              (const LocalTabGroupID&,
               const syncer::CollaborationId&,
               TabGroupSharingCallback));
  MOCK_METHOD(void,
              MakeTabGroupSharedForTesting,
              (const LocalTabGroupID&, const syncer::CollaborationId&));
  MOCK_METHOD(void, MakeTabGroupUnsharedForTesting, (const LocalTabGroupID&));
  MOCK_METHOD(void,
              AboutToUnShareTabGroup,
              (const LocalTabGroupID&, base::OnceClosure));
  MOCK_METHOD(void, OnTabGroupUnShareComplete, (const LocalTabGroupID&, bool));
  MOCK_METHOD(void, OnCollaborationRemoved, (const syncer::CollaborationId&));

  MOCK_METHOD(std::vector<const SavedTabGroup*>, ReadAllGroups, (), (const));
  MOCK_METHOD(std::vector<SavedTabGroup>, GetAllGroups, (), (const));
  MOCK_METHOD(std::optional<SavedTabGroup>,
              GetGroup,
              (const base::Uuid&),
              (const));
  MOCK_METHOD(std::optional<SavedTabGroup>,
              GetGroup,
              (const LocalTabGroupID&),
              (const));
  MOCK_METHOD(std::optional<SavedTabGroup>,
              GetGroup,
              (const EitherGroupID&),
              (const));
  MOCK_METHOD(std::vector<LocalTabGroupID>, GetDeletedGroupIds, (), (const));
  MOCK_METHOD(std::optional<std::u16string>,
              GetTitleForPreviouslyExistingSharedTabGroup,
              (const syncer::CollaborationId&),
              (const));

  MOCK_METHOD(std::optional<LocalTabGroupID>,
              OpenTabGroup,
              (const base::Uuid&, std::unique_ptr<TabGroupActionContext>));
  MOCK_METHOD(void,
              UpdateLocalTabGroupMapping,
              (const base::Uuid&, const LocalTabGroupID&, OpeningSource));
  MOCK_METHOD(void,
              RemoveLocalTabGroupMapping,
              (const LocalTabGroupID&, ClosingSource));
  MOCK_METHOD(void,
              UpdateLocalTabId,
              (const LocalTabGroupID&, const base::Uuid&, const LocalTabID&));
  MOCK_METHOD(void,
              ConnectLocalTabGroup,
              (const base::Uuid&, const LocalTabGroupID&, OpeningSource));
  MOCK_METHOD(bool,
              IsRemoteDevice,
              (const std::optional<std::string>&),
              (const));
  MOCK_METHOD(bool, IsSavedBridgeSyncing, (), (const));
  MOCK_METHOD(bool,
              WasTabGroupClosedLocally,
              (const base::Uuid& sync_id),
              (const));
  MOCK_METHOD(void, RecordTabGroupEvent, (const EventDetails&));
  MOCK_METHOD(void, UpdateArchivalStatus, (const base::Uuid&, bool));
  MOCK_METHOD(void,
              UpdateTabLastSeenTime,
              (const base::Uuid&, const base::Uuid&, TriggerSource));
  MOCK_METHOD(TabGroupSyncMetricsLogger*, GetTabGroupSyncMetricsLogger, ());

  MOCK_METHOD(syncer::DataTypeSyncBridge*, bridge, ());
  MOCK_METHOD(base::WeakPtr<syncer::DataTypeControllerDelegate>,
              GetSavedTabGroupControllerDelegate,
              ());
  MOCK_METHOD(base::WeakPtr<syncer::DataTypeControllerDelegate>,
              GetSharedTabGroupControllerDelegate,
              ());
  MOCK_METHOD(base::WeakPtr<syncer::DataTypeControllerDelegate>,
              GetSharedTabGroupAccountControllerDelegate,
              ());
  MOCK_METHOD(std::unique_ptr<ScopedLocalObservationPauser>,
              CreateScopedLocalObserverPauser,
              ());
  MOCK_METHOD(void,
              GetURLRestriction,
              (const GURL&, TabGroupSyncService::UrlRestrictionCallback));
  MOCK_METHOD(std::unique_ptr<std::vector<SavedTabGroup>>,
              TakeSharedTabGroupsAvailableAtStartupForMessaging,
              ());
  MOCK_METHOD(bool, HadSharedTabGroupsLastSession, (bool), (override));
  MOCK_METHOD(VersioningMessageController*,
              GetVersioningMessageController,
              (),
              (override));
  MOCK_METHOD(void, OnLastTabClosed, (const SavedTabGroup&));

  MOCK_METHOD(void, AddObserver, (Observer*));
  MOCK_METHOD(void, RemoveObserver, (Observer*));
};

}  // namespace tab_groups

namespace {

// A `TestTabStripModelDelegate` whose tab strip can be made uneditable.
class EditableTestTabStripModelDelegate : public TestTabStripModelDelegate {
 public:
  bool IsTabStripEditable() override { return is_tab_strip_editable_; }
  void set_is_tab_strip_editable(bool is_tab_strip_editable) {
    is_tab_strip_editable_ = is_tab_strip_editable;
  }

 private:
  bool is_tab_strip_editable_ = true;
};

}  // namespace

class TabGroupsPageHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  TabGroupsPageHandlerTest() = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    // Setup mock TabGroupSyncService.
    auto* tab_group_sync_service_factory =
        tab_groups::TabGroupSyncServiceFactory::GetInstance();
    tab_group_sync_service_factory->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              testing::NiceMock<tab_groups::MockTabGroupSyncService>>();
        }));
    mock_service_ = static_cast<tab_groups::MockTabGroupSyncService*>(
        tab_group_sync_service_factory->GetForProfile(profile()));

    // Setup fake DeviceInfoSyncService.
    auto* device_info_sync_service_factory =
        DeviceInfoSyncServiceFactory::GetInstance();
    device_info_sync_service_factory->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<syncer::FakeDeviceInfoSyncService>();
        }));
    fake_device_info_sync_service_ =
        static_cast<syncer::FakeDeviceInfoSyncService*>(
            device_info_sync_service_factory->GetForProfile(profile()));

    // Setup mock CollaborationService.
    auto* collaboration_service_factory =
        collaboration::CollaborationServiceFactory::GetInstance();
    collaboration_service_factory->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              testing::NiceMock<collaboration::MockCollaborationService>>();
        }));
    mock_collaboration_service_ =
        static_cast<collaboration::MockCollaborationService*>(
            collaboration_service_factory->GetForProfile(profile()));

    webui::SetBrowserWindowInterface(web_contents(),
                                     &mock_browser_window_interface_);
    test_tab_strip_model_delegate_.SetBrowserWindowInterface(
        &mock_browser_window_interface_);
    tab_strip_model_ = std::make_unique<TabStripModel>(
        &test_tab_strip_model_delegate_, profile());
    ON_CALL(mock_browser_window_interface_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));

    handler_ = std::make_unique<TabGroupsPageHandler>(
        mojo::PendingReceiver<ntp::tab_groups::mojom::PageHandler>(),
        web_contents());

    // Setup tab groups data.
    owned_groups_ = BuildTabGroups();
    for (const auto& group : owned_groups_) {
      saved_tab_groups_.push_back(&group);
    }
  }

  void TearDown() override {
    owned_groups_.clear();
    saved_tab_groups_.clear();
    fake_device_info_sync_service_ = nullptr;
    handler_.reset();
    test_tab_strip_model_delegate_.set_is_tab_strip_editable(true);
    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    mock_service_ = nullptr;
    mock_collaboration_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

  // Synchronously fetches tab groups data from
  // `TabGroupsPageHandler::GetTabGroups()`. The actual mojo call is async, and
  // this helper blocks the current thread until the page handler responds to
  // achieve synchronization.
  TabGroupsOptional RunGetTabGroups() {
    TabGroupsOptional tab_groups_mojom;
    base::RunLoop wait_loop;
    handler_->GetTabGroups(base::BindOnce(
        [](base::OnceClosure stop_waiting, TabGroupsOptional* tab_groups,
           TabGroupsOptional tab_groups_arg, bool show_zero_state) {
          *tab_groups = std::move(tab_groups_arg);
          std::move(stop_waiting).Run();
        },
        wait_loop.QuitClosure(), &tab_groups_mojom));
    wait_loop.Run();
    return tab_groups_mojom;
  }

  std::vector<tab_groups::SavedTabGroup> BuildTabGroups() {
    std::vector<tab_groups::SavedTabGroup> groups;

    std::vector<tab_groups::SavedTabGroupTab> tabs1;
    tabs1.emplace_back(GURL("https://a.com/"), u"Title A",
                       base::Uuid::GenerateRandomV4(), 0);
    tab_groups::SavedTabGroup group1(u"Third Group",
                                     tab_groups::TabGroupColorId::kGrey,
                                     std::move(tabs1), 0);
    group1.SetCollaborationId(syncer::CollaborationId("collaboration_id"));
    groups.emplace_back(group1);
    groups.back().SetUpdateTime(base::Time::Now() -
                                base::Days(8));  // Used 1 week ago

    std::vector<tab_groups::SavedTabGroupTab> tabs2;
    tabs2.emplace_back(GURL("https://b.com/"), u"Title B",
                       base::Uuid::GenerateRandomV4(), 0);
    tabs2.emplace_back(GURL("https://c.com/"), u"Title C",
                       base::Uuid::GenerateRandomV4(), 0);
    tab_groups::SavedTabGroup group2(u"Second Group",
                                     tab_groups::TabGroupColorId::kGreen,
                                     std::move(tabs2), 1);
    group2.SetCollaborationId(syncer::CollaborationId("collaboration_id"));
    groups.emplace_back(group2);
    groups.back().SetUpdateTime(base::Time::Now() -
                                base::Hours(25));  // Used 1 day ago

    std::vector<tab_groups::SavedTabGroupTab> tabs3;
    tabs3.emplace_back(GURL("https://d.com/"), u"Title D",
                       base::Uuid::GenerateRandomV4(), 0);
    tabs3.emplace_back(GURL("https://e.com/"), u"Title E",
                       base::Uuid::GenerateRandomV4(), 0);
    tabs3.emplace_back(GURL("https://f.com/"), u"Title F",
                       base::Uuid::GenerateRandomV4(), 0);
    tabs3.emplace_back(GURL("https://g.com/"), u"Title G",
                       base::Uuid::GenerateRandomV4(), 0);
    tabs3.emplace_back(GURL("https://h.com/"), u"Title H",
                       base::Uuid::GenerateRandomV4(), 0);
    groups.emplace_back(u"Newest Group", tab_groups::TabGroupColorId::kBlue,
                        std::move(tabs3), 2);
    groups.back().SetUpdateTime(base::Time::Now() -
                                base::Hours(1));  // Recently used

    std::vector<tab_groups::SavedTabGroupTab> tabs4;
    tabs4.emplace_back(GURL("https://i.com/"), u"Title I",
                       base::Uuid::GenerateRandomV4(), 0);
    groups.emplace_back(u"Fourth Group", tab_groups::TabGroupColorId::kBlue,
                        std::move(tabs4), 3);
    groups.back().SetUpdateTime(base::Time::Now() -
                                base::Days(20));  // Used 2 weeks ago

    std::vector<tab_groups::SavedTabGroupTab> tabs5;
    tabs5.emplace_back(GURL("https://j.com/"), u"Title J",
                       base::Uuid::GenerateRandomV4(), 0);
    groups.emplace_back(u"Fifth Group", tab_groups::TabGroupColorId::kBlue,
                        std::move(tabs5), 4);
    groups.back().SetUpdateTime(base::Time::Now() -
                                base::Days(99));  // Used 14 weeks ago

    return groups;
  }

  tab_groups::MockTabGroupSyncService* service() { return mock_service_; }
  collaboration::MockCollaborationService* collaboration_service() {
    return mock_collaboration_service_;
  }
  TabGroupsPageHandler* handler() { return handler_.get(); }
  std::vector<const tab_groups::SavedTabGroup*> saved_tab_groups() {
    return base::ToVector(saved_tab_groups_,
                          &raw_ptr<const tab_groups::SavedTabGroup>::get);
  }
  syncer::FakeDeviceInfoTracker* fake_device_info_tracker() {
    return fake_device_info_sync_service_->GetDeviceInfoTracker();
  }
  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }
  MockBrowserWindowInterface* browser_window_interface() {
    return &mock_browser_window_interface_;
  }
  EditableTestTabStripModelDelegate* tab_strip_model_delegate() {
    return &test_tab_strip_model_delegate_;
  }

  // Returns a saved tab group with a single tab, which is open as `local_id`
  // if that is set.
  static tab_groups::SavedTabGroup MakeSavedGroup(
      const std::u16string& title,
      const base::Uuid& guid,
      std::optional<tab_groups::LocalTabGroupID> local_id = std::nullopt) {
    std::vector<tab_groups::SavedTabGroupTab> tabs;
    tabs.emplace_back(GURL("https://a.com/"), u"Title A", guid, 0);
    return tab_groups::SavedTabGroup(title, tab_groups::TabGroupColorId::kBlue,
                                     tabs, 0, guid, local_id);
  }

  // Makes the `TabGroupSyncService` return `groups` as the groups which are
  // shown to the user, and return each of them when it is looked up by GUID.
  // `groups` must outlive the calls made to the service.
  void SetSavedGroups(
      const std::vector<const tab_groups::SavedTabGroup*>& groups) {
    EXPECT_CALL(*service(), ReadAllGroups())
        .WillRepeatedly(testing::Return(groups));
    for (const tab_groups::SavedTabGroup* group : groups) {
      EXPECT_CALL(*service(), GetGroup(group->saved_guid()))
          .WillRepeatedly(testing::Return(*group));
    }
  }

  // Returns the title of the open tab group `local_id` in the tab strip.
  std::u16string GetOpenGroupTitle(
      const tab_groups::LocalTabGroupID& local_id) {
    return tab_strip_model()
        ->group_model()
        ->GetTabGroup(local_id)
        ->visual_data()
        ->title();
  }

  // Opens a collapsed red tab group titled `title` in the tab strip, followed
  // by an active ungrouped tab so that neither the group nor the tab strip is
  // affected by the active tab's group being filtered or closed.
  tab_groups::TabGroupId AddOpenTabGroup(const std::u16string& title) {
    tab_strip_model()->AppendWebContents(
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
        /*foreground=*/false);
    const tab_groups::TabGroupId group_id =
        tab_strip_model()->AddToNewGroup({0});
    tab_strip_model()->AppendWebContents(
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
        /*foreground=*/true);
    tab_strip_model()->ChangeTabGroupVisuals(
        group_id,
        tab_groups::TabGroupVisualData(title, tab_groups::TabGroupColorId::kRed,
                                       /*is_collapsed=*/true),
        /*is_customized=*/true);
    return group_id;
  }

  // Returns a callback for `DeletionDialogController` which hosts the dialogs
  // it is asked to show in `dialog_host`.
  static tab_groups::ShowDialogModelCallback CaptureDialog(
      std::unique_ptr<ui::TestDialogModelHost>* dialog_host) {
    return base::BindRepeating(
        [](std::unique_ptr<ui::TestDialogModelHost>* out_host,
           std::unique_ptr<ui::DialogModel> dialog_model) {
          *out_host = std::make_unique<ui::TestDialogModelHost>(
              std::move(dialog_model));
        },
        dialog_host);
  }

 private:
  raw_ptr<tab_groups::MockTabGroupSyncService> mock_service_;
  raw_ptr<collaboration::MockCollaborationService> mock_collaboration_service_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  EditableTestTabStripModelDelegate test_tab_strip_model_delegate_;
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_feature_init_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  mojo::PendingRemote<ntp::tab_groups::mojom::PageHandler> page_handler_remote_;
  std::unique_ptr<TabGroupsPageHandler> handler_;

  std::vector<tab_groups::SavedTabGroup> owned_groups_;
  std::vector<raw_ptr<const tab_groups::SavedTabGroup>> saved_tab_groups_;

  raw_ptr<syncer::FakeDeviceInfoSyncService> fake_device_info_sync_service_;
};

// Tests that device name and update time are retrieved when DeviceInfo is
// present.
TEST_F(TabGroupsPageHandlerTest, GetSavedTabGroups_WithDeviceInfo) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule, {});
  const std::string kCacheGuid = "test_cache_guid";
  const std::string kDeviceName = "TestDevice";
  const std::string kUpdateTime = "Recently used";

  // Create a tab group with a specific cache_guid.
  std::vector<tab_groups::SavedTabGroup> groups;
  groups.emplace_back(u"Group Title", tab_groups::TabGroupColorId::kGrey,
                      std::vector<tab_groups::SavedTabGroupTab>{});
  groups.back().SetUpdateTime(base::Time::Now());
  groups.back().SetLastUpdaterCacheGuid(kCacheGuid);
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  groups_ptr.push_back(&groups[0]);

  // Set up the fake tracker to return a specific DeviceInfo for the given guid.
  auto device_info = syncer::TestDeviceInfoBuilder()
                         .WithGuid(kCacheGuid)
                         .WithClientName(kDeviceName)
                         .Build();
  fake_device_info_tracker()->Add(std::move(device_info));
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(1u, result->size());
  EXPECT_EQ(kUpdateTime, result.value()[0]->update_time);
  EXPECT_EQ(kDeviceName, result.value()[0]->device_name);
}

// Tests that device name is nullopt when DeviceInfo is not found in tracker.
TEST_F(TabGroupsPageHandlerTest, GetSavedTabGroups_DeviceInfoNotFound) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule, {});

  // Create a group with a cache_guid that cannot be found.
  const std::string kUnknownCacheGuid = "unknown_guid";
  std::vector<tab_groups::SavedTabGroup> groups;
  groups.emplace_back(u"Group Title", tab_groups::TabGroupColorId::kGrey,
                      std::vector<tab_groups::SavedTabGroupTab>{});
  groups.back().SetUpdateTime(base::Time::Now());
  groups.back().SetLastUpdaterCacheGuid(kUnknownCacheGuid);
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  groups_ptr.push_back(&groups[0]);

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(1u, result->size());
  EXPECT_EQ("Recently used", result.value()[0]->update_time);
  EXPECT_EQ(std::nullopt, result.value()[0]->device_name);
}

// Tests that device name is nullopt when tab group has no cache guid.
TEST_F(TabGroupsPageHandlerTest, GetSavedTabGroups_NoCacheGuid) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule, {});

  // Create tab groups data.
  std::vector<tab_groups::SavedTabGroup> groups;
  groups.emplace_back(u"Group Title", tab_groups::TabGroupColorId::kGrey,
                      std::vector<tab_groups::SavedTabGroupTab>{});
  groups.back().SetUpdateTime(base::Time::Now());
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  groups_ptr.push_back(&groups[0]);

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(1u, result->size());
  EXPECT_EQ("Recently used", result.value()[0]->update_time);
  EXPECT_EQ(std::nullopt, result.value()[0]->device_name);
}

// Tests that device name is nullopt when cache guid matches local device.
TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_DoNotReturnDeviceNameForCurrentDevice) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule, {});

  // Create a tab group with a specific cache GUID.
  const std::string kLocalCacheGuid = "local_device_guid";
  std::vector<tab_groups::SavedTabGroup> groups;
  groups.emplace_back(u"Group Title", tab_groups::TabGroupColorId::kGrey,
                      std::vector<tab_groups::SavedTabGroupTab>{});
  groups.back().SetUpdateTime(base::Time::Now());
  groups.back().SetLastUpdaterCacheGuid(kLocalCacheGuid);

  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  groups_ptr.push_back(&groups[0]);

  auto local_device_info = syncer::TestDeviceInfoBuilder()
                               .WithGuid(kLocalCacheGuid)
                               .WithClientName("Local Device")
                               .Build();
  fake_device_info_tracker()->Add(std::move(local_device_info));
  fake_device_info_tracker()->SetLocalCacheGuid(kLocalCacheGuid);
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();

  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(1u, result->size());
  EXPECT_EQ(std::nullopt, result.value()[0]->device_name);
}

TEST_F(TabGroupsPageHandlerTest, GetSavedTabGroups_Empty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule, {});

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(
          testing::Return(std::vector<const tab_groups::SavedTabGroup*>{}));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  EXPECT_TRUE(result->empty());
}

TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_UseDefaultTitleForUnnamedGroups) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule, {});

  std::vector<tab_groups::SavedTabGroup> groups;

  // Create a group with no title and 1 tab.
  std::vector<tab_groups::SavedTabGroupTab> tabs1;
  tabs1.emplace_back(GURL("https://a.com/"), u"Tab 1",
                     base::Uuid::GenerateRandomV4(), 0);
  groups.emplace_back(/*title=*/u"", tab_groups::TabGroupColorId::kGrey,
                      std::move(tabs1), 0);
  groups.back().SetUpdateTime(base::Time::Now());

  // Create a group with no title and 2 tabs.
  std::vector<tab_groups::SavedTabGroupTab> tabs2;
  tabs2.emplace_back(GURL("https://example.com/1"), u"Tab 1",
                     base::Uuid::GenerateRandomV4(), 0);
  tabs2.emplace_back(GURL("https://example.com/2"), u"Tab 2",
                     base::Uuid::GenerateRandomV4(), 1);
  groups.emplace_back(/*title=*/u"", tab_groups::TabGroupColorId::kBlue,
                      std::move(tabs2), 0);
  groups.back().SetUpdateTime(base::Time::Now() - base::Hours(1));

  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  for (const auto& group : groups) {
    groups_ptr.push_back(&group);
  }

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(2u, result->size());
  // IDS_SAVED_TAB_GROUP_TABS_COUNT is translated to "Tab(s)" on MacOS, and
  // "tab(s)" elsewhere.
  EXPECT_EQ("1 tab", base::ToLowerASCII(result.value()[0]->title));
  EXPECT_EQ("2 tabs", base::ToLowerASCII(result.value()[1]->title));
}

TEST_F(TabGroupsPageHandlerTest, GetSavedTabGroups) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule,
      {{ntp_features::kNtpTabGroupsModuleMaxGroupCountParam.name, "4"}});

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(saved_tab_groups()));

  auto groups = RunGetTabGroups();
  ASSERT_TRUE(groups.has_value());

  const auto& group = groups.value();
  ASSERT_EQ(4u, group.size());

  const auto& group1 = group[0];
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue, group1->color);
  EXPECT_EQ("Newest Group", group1->title);
  EXPECT_EQ("Recently used", group1->update_time);
  EXPECT_EQ(5, group1->total_tab_count);
  ASSERT_EQ(4u, group1->favicon_urls.size());
  EXPECT_EQ(GURL("https://d.com/"), group1->favicon_urls[0]);
  EXPECT_EQ(GURL("https://e.com/"), group1->favicon_urls[1]);
  EXPECT_EQ(GURL("https://f.com/"), group1->favicon_urls[2]);
  EXPECT_EQ(GURL("https://g.com/"), group1->favicon_urls[3]);
  EXPECT_EQ(false, group1->is_shared_tab_group);

  const auto& group2 = group[1];
  EXPECT_EQ(tab_groups::TabGroupColorId::kGreen, group2->color);
  EXPECT_EQ("Second Group", group2->title);
  EXPECT_EQ("Used 1 day ago", group2->update_time);
  EXPECT_EQ(2, group2->total_tab_count);
  ASSERT_EQ(2u, group2->favicon_urls.size());
  EXPECT_EQ(GURL("https://b.com/"), group2->favicon_urls[0]);
  EXPECT_EQ(GURL("https://c.com/"), group2->favicon_urls[1]);
  EXPECT_EQ(true, group2->is_shared_tab_group);

  const auto& group3 = group[2];
  EXPECT_EQ(tab_groups::TabGroupColorId::kGrey, group3->color);
  EXPECT_EQ("Third Group", group3->title);
  EXPECT_EQ("Used 1 week ago", group3->update_time);
  EXPECT_EQ(true, group3->is_shared_tab_group);

  const auto& group4 = group[3];
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue, group4->color);
  EXPECT_EQ("Fourth Group", group4->title);
  EXPECT_EQ("Used 2 weeks ago", group4->update_time);
  EXPECT_EQ(false, group4->is_shared_tab_group);
}

TEST_F(TabGroupsPageHandlerTest, GetFakeTabGroups) {
  // Enable the feature and set the parameter to "Fake Data".
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule,
      {{ntp_features::kNtpTabGroupsModuleDataParam, "Fake Data"}});

  auto tab_groups_mojom = RunGetTabGroups();
  ASSERT_TRUE(tab_groups_mojom.has_value());

  const auto& tab_groups = tab_groups_mojom.value();
  ASSERT_FALSE(tab_groups.empty());

  const auto& group1 = tab_groups[0];
  EXPECT_EQ(tab_groups::TabGroupColorId::kBlue, group1->color);
  EXPECT_EQ("Tab Group 1 (3 tabs total)", group1->title);
  EXPECT_EQ(3, group1->total_tab_count);
  EXPECT_EQ(3u, group1->favicon_urls.size());
  EXPECT_EQ(group1->total_tab_count,
            static_cast<int>(group1->favicon_urls.size()));
  EXPECT_EQ(GURL("https://www.google.com"), group1->favicon_urls[0]);
  EXPECT_EQ(GURL("https://www.google.com"), group1->favicon_urls[1]);
  EXPECT_EQ(GURL("https://www.google.com"), group1->favicon_urls[2]);
  EXPECT_EQ("Recently used", group1->update_time);
  EXPECT_EQ("Test Device", group1->device_name);
  EXPECT_EQ(false, group1->is_shared_tab_group);

  const auto& group2 = tab_groups[1];
  EXPECT_EQ(tab_groups::TabGroupColorId::kPurple, group2->color);
  EXPECT_EQ("Tab Group 2 (4 tabs total)", group2->title);
  EXPECT_EQ(4u, group2->favicon_urls.size());
  EXPECT_EQ(4, group2->total_tab_count);
  EXPECT_EQ("Used 1 day ago", group2->update_time);
  EXPECT_EQ("Test Device", group2->device_name);
  EXPECT_EQ(true, group2->is_shared_tab_group);

  const auto& group3 = tab_groups[2];
  EXPECT_EQ(tab_groups::TabGroupColorId::kYellow, group3->color);
  EXPECT_EQ("Tab Group 3 (8 tabs total)", group3->title);
  EXPECT_EQ(4u, group3->favicon_urls.size());
  EXPECT_EQ(8, group3->total_tab_count);
  EXPECT_EQ("Used 1 week ago", group3->update_time);
  EXPECT_EQ("Test Device", group3->device_name);
  EXPECT_EQ(false, group3->is_shared_tab_group);

  const auto& group4 = tab_groups[3];
  EXPECT_EQ(tab_groups::TabGroupColorId::kGreen, group4->color);
  EXPECT_EQ("Tab Group 4 (199 tabs total)", group4->title);
  EXPECT_EQ(4u, group4->favicon_urls.size());
  EXPECT_EQ(199, group4->total_tab_count);
  EXPECT_EQ("Used 2 weeks ago", group4->update_time);
  EXPECT_EQ(std::nullopt, group4->device_name);
  EXPECT_EQ(true, group4->is_shared_tab_group);
}

TEST_F(TabGroupsPageHandlerTest, GetFakeZeroStateTabGroups) {
  // Enable the feature and set the parameter to "Fake Zero State".
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpTabGroupsModule,
      {{ntp_features::kNtpTabGroupsModuleDataParam, "Fake Zero State"}});

  // Call GetTabGroups() with the future's callback.
  base::test::TestFuture<TabGroupsOptional, bool> future;
  handler()->GetTabGroups(future.GetCallback());

  const auto& [tab_groups_mojom, should_show_zero_state] = future.Get();
  ASSERT_TRUE(tab_groups_mojom.has_value());
  EXPECT_TRUE(tab_groups_mojom->empty());
  EXPECT_TRUE(should_show_zero_state);
}

TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_WidgetPlatformOpenFirstSortingAndTabTitles) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  // Create an open tab group in the current window and keep an ungrouped tab
  // active so FilterActiveGroup() does not remove it.
  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/false);
  const tab_groups::TabGroupId current_window_group_id =
      tab_strip_model()->AddToNewGroup({0});
  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/true);

  std::vector<tab_groups::SavedTabGroup> groups;

  // Newer closed group (should still sort after open groups).
  std::vector<tab_groups::SavedTabGroupTab> closed_tabs;
  closed_tabs.emplace_back(GURL("https://a.com/"), u"",
                           base::Uuid::GenerateRandomV4(), 0);
  closed_tabs.emplace_back(GURL("https://b.com/"), u"Tab 1",
                           base::Uuid::GenerateRandomV4(), 1);
  closed_tabs.emplace_back(GURL("https://c.com/"), u"Tab 2",
                           base::Uuid::GenerateRandomV4(), 2);
  closed_tabs.emplace_back(GURL("https://d.com/"), u"Tab 3",
                           base::Uuid::GenerateRandomV4(), 3);
  closed_tabs.emplace_back(GURL("https://e.com/"), u"Tab 4",
                           base::Uuid::GenerateRandomV4(), 4);
  groups.emplace_back(u"Closed Recent", tab_groups::TabGroupColorId::kGreen,
                      std::move(closed_tabs), 0);
  groups.back().SetUpdateTime(base::Time::Now() - base::Minutes(5));

  // Open group in another window (newer than current-window group, but should
  // sort after current-window open groups and ahead of closed groups).
  std::vector<tab_groups::SavedTabGroupTab> open_other_tabs;
  open_other_tabs.emplace_back(GURL("https://f.com/"), u"Open Other Tab",
                               base::Uuid::GenerateRandomV4(), 0);
  groups.emplace_back(u"Open Other Window", tab_groups::TabGroupColorId::kBlue,
                      std::move(open_other_tabs), 1,
                      /*saved_guid=*/std::nullopt,
                      /*local_group_id=*/tab_groups::TabGroupId::GenerateNew());
  groups.back().SetUpdateTime(base::Time::Now() - base::Days(1));

  // Oldest open group, but open in the current window (should sort first).
  std::vector<tab_groups::SavedTabGroupTab> open_here_tabs;
  open_here_tabs.emplace_back(GURL("https://here.com/"), u"Current Window Tab",
                              base::Uuid::GenerateRandomV4(), 0);
  groups.emplace_back(u"Open Current Window", tab_groups::TabGroupColorId::kRed,
                      std::move(open_here_tabs), 2,
                      /*saved_guid=*/std::nullopt,
                      /*local_group_id=*/current_window_group_id);
  groups.back().SetUpdateTime(base::Time::Now() - base::Days(3));

  // Add four more closed groups to verify the widget platform fetches >4.
  for (int i = 0; i < 4; ++i) {
    std::vector<tab_groups::SavedTabGroupTab> extra_tabs;
    extra_tabs.emplace_back(GURL("https://extra.com/"), u"Extra",
                            base::Uuid::GenerateRandomV4(), 0);
    groups.emplace_back(u"Extra " + base::NumberToString16(i),
                        tab_groups::TabGroupColorId::kGrey,
                        std::move(extra_tabs), 3 + i);
    groups.back().SetUpdateTime(base::Time::Now() - base::Days(10 + i));
  }

  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  for (const auto& group : groups) {
    groups_ptr.push_back(&group);
  }
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(7u, result->size());

  // Open in current window sorts first even though its update_time is oldest.
  EXPECT_EQ("Open Current Window", result.value()[0]->title);
  EXPECT_TRUE(result.value()[0]->is_open);
  EXPECT_TRUE(result.value()[0]->is_open_in_current_window);
  EXPECT_THAT(result.value()[0]->tab_titles,
              testing::ElementsAre("Current Window Tab"));

  // Open in another window sorts second.
  EXPECT_EQ("Open Other Window", result.value()[1]->title);
  EXPECT_TRUE(result.value()[1]->is_open);
  EXPECT_FALSE(result.value()[1]->is_open_in_current_window);
  EXPECT_THAT(result.value()[1]->tab_titles,
              testing::ElementsAre("Open Other Tab"));

  // Closed group sorts next, skipping empty titles and capping at 3 titles.
  EXPECT_EQ("Closed Recent", result.value()[2]->title);
  EXPECT_FALSE(result.value()[2]->is_open);
  EXPECT_FALSE(result.value()[2]->is_open_in_current_window);
  EXPECT_THAT(result.value()[2]->tab_titles,
              testing::ElementsAre("Tab 1", "Tab 2", "Tab 3"));
}

// Tests that the widget platform caps the number of groups at 19, regardless
// of `kNtpTabGroupsModuleMaxGroupCountParam`.
TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_WidgetPlatformMaxGroupCount) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{ntp_features::kNtpTabGroupsModule,
        {{ntp_features::kNtpTabGroupsModuleMaxGroupCountParam.name, "4"}}},
       {ntp_features::kNtpWidgetPlatform, {}}},
      {});

  // Create 21 closed groups, from most to least recently updated.
  std::vector<tab_groups::SavedTabGroup> groups;
  for (int i = 0; i < 21; ++i) {
    groups.emplace_back(u"Group " + base::NumberToString16(i),
                        tab_groups::TabGroupColorId::kGrey,
                        std::vector<tab_groups::SavedTabGroupTab>{});
    groups.back().SetUpdateTime(base::Time::Now() - base::Days(i));
  }
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr;
  for (const auto& group : groups) {
    groups_ptr.push_back(&group);
  }
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(19u, result->size());
  EXPECT_EQ("Group 0", result.value().front()->title);
  EXPECT_EQ("Group 18", result.value().back()->title);
}

// Tests that groups which are otherwise equally ranked are ordered by GUID,
// independently of the order in which the service returns them.
TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_WidgetPlatformDeterministicTieBreak) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  static constexpr std::string_view kFirstGuid =
      "00000000-0000-4000-8000-000000000001";
  static constexpr std::string_view kSecondGuid =
      "00000000-0000-4000-8000-000000000002";
  const base::Time update_time = base::Time::Now() - base::Hours(1);

  std::vector<tab_groups::SavedTabGroup> groups;
  for (std::string_view guid : {kSecondGuid, kFirstGuid}) {
    groups.emplace_back(u"Group Title", tab_groups::TabGroupColorId::kGrey,
                        std::vector<tab_groups::SavedTabGroupTab>{},
                        /*position=*/std::nullopt,
                        base::Uuid::ParseLowercase(guid));
    groups.back().SetUpdateTime(update_time);
  }

  for (const auto& groups_ptr :
       {std::vector<const tab_groups::SavedTabGroup*>{&groups[0], &groups[1]},
        std::vector<const tab_groups::SavedTabGroup*>{&groups[1],
                                                      &groups[0]}}) {
    EXPECT_CALL(*service(), ReadAllGroups())
        .WillRepeatedly(testing::Return(groups_ptr));

    auto result = RunGetTabGroups();
    ASSERT_TRUE(result.has_value());
    ASSERT_EQ(2u, result->size());
    EXPECT_EQ(kFirstGuid, result.value()[0]->id);
    EXPECT_EQ(kSecondGuid, result.value()[1]->id);
    testing::Mock::VerifyAndClearExpectations(service());
  }
}

// Tests that widget-only metadata (tab titles and open-state flags) is not
// populated when the widget platform is disabled.
TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_NoWidgetMetadataWithoutWidgetPlatform) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({ntp_features::kNtpTabGroupsModule},
                                {ntp_features::kNtpWidgetPlatform});

  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/false);
  const tab_groups::TabGroupId open_group_id =
      tab_strip_model()->AddToNewGroup({0});
  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/true);

  std::vector<tab_groups::SavedTabGroupTab> tabs;
  tabs.emplace_back(GURL("https://www.google.com"), u"Google",
                    base::Uuid::GenerateRandomV4(), std::nullopt);
  tab_groups::SavedTabGroup open_group(
      u"Open Group", tab_groups::TabGroupColorId::kBlue, tabs,
      /*position=*/std::nullopt, /*saved_guid=*/std::nullopt,
      /*local_group_id=*/open_group_id);
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr = {&open_group};
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(1u, result->size());
  EXPECT_FALSE(result.value()[0]->is_open);
  EXPECT_FALSE(result.value()[0]->is_open_in_current_window);
  EXPECT_TRUE(result.value()[0]->is_owner);
  EXPECT_TRUE(result.value()[0]->tab_titles.empty());
}

// Tests that, on the widget platform, only shared groups which the user is a
// non-owner member of are reported as not being owned.
TEST_F(TabGroupsPageHandlerTest, GetSavedTabGroups_WidgetPlatformIsOwner) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform,
       data_sharing::features::kDataSharingFeature},
      {});

  // The groups are returned most recently updated first.
  std::vector<tab_groups::SavedTabGroup> groups;
  groups.push_back(MakeSavedGroup(u"Saved", base::Uuid::GenerateRandomV4()));
  groups.back().SetUpdateTime(base::Time::Now() - base::Days(1));
  groups.push_back(MakeSavedGroup(u"Owner", base::Uuid::GenerateRandomV4()));
  groups.back().SetCollaborationId(syncer::CollaborationId("owner_id"));
  groups.back().SetUpdateTime(base::Time::Now() - base::Days(2));
  groups.push_back(MakeSavedGroup(u"Member", base::Uuid::GenerateRandomV4()));
  groups.back().SetCollaborationId(syncer::CollaborationId("member_id"));
  groups.back().SetUpdateTime(base::Time::Now() - base::Days(3));
  groups.push_back(MakeSavedGroup(u"Unknown", base::Uuid::GenerateRandomV4()));
  groups.back().SetCollaborationId(syncer::CollaborationId("unknown_id"));
  groups.back().SetUpdateTime(base::Time::Now() - base::Days(4));
  SetSavedGroups({&groups[0], &groups[1], &groups[2], &groups[3]});

  EXPECT_CALL(*collaboration_service(),
              GetCurrentUserRoleForGroup(data_sharing::GroupId("owner_id")))
      .WillRepeatedly(testing::Return(data_sharing::MemberRole::kOwner));
  EXPECT_CALL(*collaboration_service(),
              GetCurrentUserRoleForGroup(data_sharing::GroupId("member_id")))
      .WillRepeatedly(testing::Return(data_sharing::MemberRole::kMember));
  EXPECT_CALL(*collaboration_service(),
              GetCurrentUserRoleForGroup(data_sharing::GroupId("unknown_id")))
      .WillRepeatedly(testing::Return(data_sharing::MemberRole::kUnknown));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(4u, result->size());
  EXPECT_EQ("Saved", result.value()[0]->title);
  EXPECT_TRUE(result.value()[0]->is_owner);
  EXPECT_EQ("Owner", result.value()[1]->title);
  EXPECT_TRUE(result.value()[1]->is_owner);
  EXPECT_EQ("Member", result.value()[2]->title);
  EXPECT_FALSE(result.value()[2]->is_owner);
  EXPECT_EQ("Unknown", result.value()[3]->title);
  EXPECT_TRUE(result.value()[3]->is_owner);
}

// Tests that the zero state is shown on the widget platform when the only
// saved group is filtered out for being the active tab's group.
TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_WidgetPlatformZeroStateWhenAllGroupsFiltered) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/true);
  const tab_groups::TabGroupId active_group_id =
      tab_strip_model()->AddToNewGroup({0});

  std::vector<tab_groups::SavedTabGroup> groups;
  groups.emplace_back(u"Active Group", tab_groups::TabGroupColorId::kGrey,
                      std::vector<tab_groups::SavedTabGroupTab>{},
                      /*position=*/std::nullopt, /*saved_guid=*/std::nullopt,
                      /*local_group_id=*/active_group_id);
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr = {&groups[0]};
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  base::test::TestFuture<TabGroupsOptional, bool> future;
  handler()->GetTabGroups(future.GetCallback());

  const auto& [tab_groups_mojom, should_show_zero_state] = future.Get();
  ASSERT_TRUE(tab_groups_mojom.has_value());
  EXPECT_TRUE(tab_groups_mojom->empty());
  EXPECT_TRUE(should_show_zero_state);
}

TEST_F(TabGroupsPageHandlerTest,
       GetSavedTabGroups_WidgetPlatformZeroStateWhenEmpty) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(
          testing::Return(std::vector<const tab_groups::SavedTabGroup*>{}));

  base::test::TestFuture<TabGroupsOptional, bool> future;
  handler()->GetTabGroups(future.GetCallback());

  const auto& [tab_groups_mojom, should_show_zero_state] = future.Get();
  ASSERT_TRUE(tab_groups_mojom.has_value());
  EXPECT_TRUE(tab_groups_mojom->empty());
  EXPECT_TRUE(should_show_zero_state);
}

// Tests that when modules visibility is managed by enterprise policy, the
// handler falls back to legacy behavior even when the widget platform is
// enabled.
TEST_F(TabGroupsPageHandlerTest,
       GetTabGroups_PolicyManagedModulesUsesLegacyBehavior) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {ntp_features::kNtpTabGroupsModuleZeroState});
  profile()->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                     base::Value(true));

  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(
          testing::Return(std::vector<const tab_groups::SavedTabGroup*>{}));
  {
    base::test::TestFuture<TabGroupsOptional, bool> future;
    handler()->GetTabGroups(future.GetCallback());
    const auto& [tab_groups_mojom, should_show_zero_state] = future.Get();
    ASSERT_TRUE(tab_groups_mojom.has_value());
    EXPECT_TRUE(tab_groups_mojom->empty());
    EXPECT_FALSE(should_show_zero_state);
  }
  testing::Mock::VerifyAndClearExpectations(service());

  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/false);
  const tab_groups::TabGroupId open_group_id =
      tab_strip_model()->AddToNewGroup({0});
  tab_strip_model()->AppendWebContents(
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr),
      /*foreground=*/true);

  std::vector<tab_groups::SavedTabGroupTab> tabs;
  tabs.emplace_back(GURL("https://www.google.com"), u"Google",
                    base::Uuid::GenerateRandomV4(), std::nullopt);
  tab_groups::SavedTabGroup open_group(
      u"Open Group", tab_groups::TabGroupColorId::kBlue, tabs,
      /*position=*/std::nullopt, /*saved_guid=*/std::nullopt,
      /*local_group_id=*/open_group_id);
  std::vector<const tab_groups::SavedTabGroup*> groups_ptr = {&open_group};
  EXPECT_CALL(*service(), ReadAllGroups())
      .WillRepeatedly(testing::Return(groups_ptr));

  auto result = RunGetTabGroups();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(1u, result->size());
  EXPECT_FALSE(result.value()[0]->is_open);
  EXPECT_FALSE(result.value()[0]->is_open_in_current_window);
  EXPECT_TRUE(result.value()[0]->tab_titles.empty());
}

// Tests that the mutating calls do nothing when the widget platform is
// disabled.
TEST_F(TabGroupsPageHandlerTest, CrudNoOpsWithoutWidgetPlatform) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({ntp_features::kNtpTabGroupsModule},
                                {ntp_features::kNtpWidgetPlatform});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid id = base::Uuid::GenerateRandomV4();

  EXPECT_CALL(*service(), ReadAllGroups()).Times(0);
  EXPECT_CALL(*service(), GetGroup(testing::An<const base::Uuid&>())).Times(0);
  EXPECT_CALL(*service(), UpdateVisualData(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(*service(),
              RemoveGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
      .Times(0);

  handler()->CloseTabGroup(id);
  handler()->RenameTabGroup(id, "Renamed");
  handler()->DeleteTabGroup(id);

  EXPECT_EQ(2, tab_strip_model()->count());
  ASSERT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
  EXPECT_EQ(u"Original", GetOpenGroupTitle(local_id));
}

// Tests that the mutating calls do nothing when modules visibility is managed
// by enterprise policy, even when the widget platform is enabled.
TEST_F(TabGroupsPageHandlerTest, CrudNoOpsWhenModulesPolicyManaged) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});
  profile()->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                     base::Value(true));

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid id = base::Uuid::GenerateRandomV4();

  EXPECT_CALL(*service(), ReadAllGroups()).Times(0);
  EXPECT_CALL(*service(), GetGroup(testing::An<const base::Uuid&>())).Times(0);
  EXPECT_CALL(*service(), UpdateVisualData(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(*service(),
              RemoveGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
      .Times(0);

  handler()->CloseTabGroup(id);
  handler()->RenameTabGroup(id, "Renamed");
  handler()->DeleteTabGroup(id);

  EXPECT_EQ(2, tab_strip_model()->count());
  ASSERT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
  EXPECT_EQ(u"Original", GetOpenGroupTitle(local_id));
}

// Tests that the mutating calls do nothing for groups which are not shown to
// the user, even though the `TabGroupSyncService` can still look them up.
TEST_F(TabGroupsPageHandlerTest, CrudNoOpsForGroupsNotShownToUser) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();

  // A group which `ReadAllGroups()` filters out.
  const tab_groups::SavedTabGroup unlisted_group =
      MakeSavedGroup(u"Original", group_uuid, local_id);
  // A hidden group which `ReadAllGroups()` returns nonetheless.
  tab_groups::SavedTabGroup hidden_group =
      MakeSavedGroup(u"Original", group_uuid, local_id);
  hidden_group.SetIsHidden(true);
  // A group without tabs.
  const tab_groups::SavedTabGroup empty_group(u"Original",
                                              tab_groups::TabGroupColorId::kRed,
                                              {}, 0, group_uuid, local_id);

  EXPECT_CALL(*service(), UpdateVisualData(testing::_, testing::_)).Times(0);
  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(*service(),
              RemoveGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
      .Times(0);

  const std::vector<const tab_groups::SavedTabGroup*> groups = {
      &unlisted_group, &hidden_group, &empty_group};
  for (const tab_groups::SavedTabGroup* group : groups) {
    std::vector<const tab_groups::SavedTabGroup*> listed_groups;
    if (group != &unlisted_group) {
      listed_groups.push_back(group);
    }
    EXPECT_CALL(*service(), ReadAllGroups())
        .WillRepeatedly(testing::Return(listed_groups));
    EXPECT_CALL(*service(), GetGroup(group_uuid))
        .WillRepeatedly(testing::Return(*group));

    handler()->CloseTabGroup(group_uuid);
    handler()->RenameTabGroup(group_uuid, "Renamed");
    handler()->DeleteTabGroup(group_uuid);

    EXPECT_EQ(2, tab_strip_model()->count());
    ASSERT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
    EXPECT_EQ(u"Original", GetOpenGroupTitle(local_id));
    EXPECT_FALSE(dialog_controller.IsShowingDialog());
    EXPECT_FALSE(dialog_host);
  }
}

// Tests that renaming an open group only changes its title.
TEST_F(TabGroupsPageHandlerTest, RenameTabGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Original", group_uuid, local_id);
  SetSavedGroups({&open_group});

  EXPECT_CALL(*service(), UpdateVisualData(testing::_, testing::_)).Times(0);

  handler()->RenameTabGroup(group_uuid, "  Renamed\t\n  Group  ");

  const tab_groups::TabGroupVisualData* visual_data =
      tab_strip_model()->group_model()->GetTabGroup(local_id)->visual_data();
  EXPECT_EQ(u"Renamed Group", visual_data->title());
  EXPECT_EQ(tab_groups::TabGroupColorId::kRed, visual_data->color());
  EXPECT_TRUE(visual_data->is_collapsed());
}

// Tests that a title of the maximum length is accepted when it is made of
// multi-byte characters and surrounded by whitespace.
TEST_F(TabGroupsPageHandlerTest, RenameTabGroup_MaxLengthMultiByteTitle) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Original", group_uuid, local_id);
  SetSavedGroups({&open_group});

  // U+20AC is 3 bytes in UTF-8 and 1 code unit in UTF-16.
  std::string title = " ";
  for (int i = 0; i < 256; ++i) {
    title += "\xE2\x82\xAC";
  }
  title += " ";
  handler()->RenameTabGroup(group_uuid, title);

  EXPECT_EQ(std::u16string(256, u'\u20AC'), GetOpenGroupTitle(local_id));
}

// Tests that unknown IDs, closed groups, and invalid titles are ignored.
TEST_F(TabGroupsPageHandlerTest, RenameTabGroup_IgnoresInvalidInput) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid open_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Original", open_uuid, local_id);
  const base::Uuid closed_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup closed_group =
      MakeSavedGroup(u"Closed Group", closed_uuid);
  SetSavedGroups({&open_group, &closed_group});

  EXPECT_CALL(*service(), UpdateVisualData(testing::_, testing::_)).Times(0);

  handler()->RenameTabGroup(base::Uuid::GenerateRandomV4(), "Valid");
  handler()->RenameTabGroup(closed_uuid, "Valid");
  handler()->RenameTabGroup(open_uuid, "");
  handler()->RenameTabGroup(open_uuid, "  \n ");
  handler()->RenameTabGroup(open_uuid, std::string(257, 'a'));
  handler()->RenameTabGroup(open_uuid, std::string(1024 * 1024, 'a'));
  // Longer than the raw size limit, even though the collapsed title is short.
  handler()->RenameTabGroup(open_uuid, "Valid" + std::string(4092, ' '));
  // Invalid UTF-8.
  handler()->RenameTabGroup(open_uuid, "\xFF\xFE");
  handler()->RenameTabGroup(open_uuid, "Work\xC3Title");
  // Control characters which are not whitespace.
  handler()->RenameTabGroup(open_uuid, "Work\x01Title");
  handler()->RenameTabGroup(open_uuid, "Work\x7FTitle");
  handler()->RenameTabGroup(open_uuid, "Work\xC2\x9BTitle");
  handler()->RenameTabGroup(open_uuid, std::string("Work\0Title", 10));

  EXPECT_EQ(u"Original", GetOpenGroupTitle(local_id));
}

// Tests that an open group is not renamed while its tab strip is not editable.
TEST_F(TabGroupsPageHandlerTest,
       RenameTabGroup_IgnoredWhenTabStripNotEditable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Original");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Original", group_uuid, local_id);
  SetSavedGroups({&open_group});

  tab_strip_model_delegate()->set_is_tab_strip_editable(false);
  handler()->RenameTabGroup(group_uuid, "Renamed");
  EXPECT_EQ(u"Original", GetOpenGroupTitle(local_id));

  tab_strip_model_delegate()->set_is_tab_strip_editable(true);
  handler()->RenameTabGroup(group_uuid, "Renamed");
  EXPECT_EQ(u"Renamed", GetOpenGroupTitle(local_id));
}

// Tests that deleting a closed group removes it once the dialog is accepted.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));

  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup closed_group =
      MakeSavedGroup(u"Saved Group", group_uuid);
  SetSavedGroups({&closed_group});

  EXPECT_CALL(*service(), RemoveGroup(group_uuid));

  handler()->DeleteTabGroup(group_uuid);
  ASSERT_TRUE(dialog_controller.IsShowingDialog());
  ASSERT_TRUE(dialog_host);
  ui::TestDialogModelHost::Accept(std::move(dialog_host));
}

// Tests that deleting an open group asks for confirmation, and leaves the
// group alone if the dialog is cancelled.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup_OpenGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Open Group");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Open Group", group_uuid, local_id);
  SetSavedGroups({&open_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(*service(),
              RemoveGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
      .Times(0);

  handler()->DeleteTabGroup(group_uuid);
  ASSERT_TRUE(dialog_controller.IsShowingDialog());
  ASSERT_TRUE(dialog_host);
  ui::TestDialogModelHost::Cancel(std::move(dialog_host));

  EXPECT_FALSE(dialog_controller.IsShowingDialog());
  EXPECT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
}

// Tests that deleting an open group is ignored while its tab strip is not
// editable (e.g. during an active tab drag).
TEST_F(TabGroupsPageHandlerTest,
       DeleteTabGroup_IgnoredWhenTabStripNotEditable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Open Group");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Open Group", group_uuid, local_id);
  SetSavedGroups({&open_group});
  tab_strip_model_delegate()->set_is_tab_strip_editable(false);

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(*service(),
              RemoveGroup(testing::An<const tab_groups::LocalTabGroupID&>()))
      .Times(0);

  handler()->DeleteTabGroup(group_uuid);
  tab_strip_model_delegate()->set_is_tab_strip_editable(true);
  EXPECT_FALSE(dialog_controller.IsShowingDialog());
  EXPECT_FALSE(dialog_host);
  EXPECT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
}

// Tests that unknown IDs are ignored, as are requests from a window which
// cannot show the confirmation dialog.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup_IgnoresUnknownIdOrNoDialog) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup closed_group =
      MakeSavedGroup(u"Saved Group", group_uuid);
  SetSavedGroups({&closed_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);

  handler()->DeleteTabGroup(base::Uuid::GenerateRandomV4());
  // There is no `DeletionDialogController` for the browser window.
  ASSERT_FALSE(
      tab_groups::DeletionDialogController::From(browser_window_interface()));
  handler()->DeleteTabGroup(group_uuid);
}

// Tests that deleting a shared group which the user owns starts the leave or
// delete flow of the `CollaborationService` rather than showing the deletion
// dialog.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup_SharedGroupOwner) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform,
       data_sharing::features::kDataSharingFeature},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));
  DataSharingBubbleController bubble_controller(browser_window_interface(),
                                                profile(), tab_strip_model());

  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup shared_group =
      MakeSavedGroup(u"Shared Group", group_uuid);
  shared_group.SetCollaborationId(syncer::CollaborationId("collaboration_id"));
  SetSavedGroups({&shared_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(
      *collaboration_service(),
      GetCurrentUserRoleForGroup(data_sharing::GroupId("collaboration_id")))
      .WillRepeatedly(testing::Return(data_sharing::MemberRole::kOwner));
  EXPECT_CALL(
      *collaboration_service(),
      StartLeaveOrDeleteFlow(testing::NotNull(),
                             testing::Eq(tab_groups::EitherGroupID(group_uuid)),
                             testing::_));

  handler()->DeleteTabGroup(group_uuid);
  EXPECT_FALSE(dialog_controller.IsShowingDialog());
  EXPECT_FALSE(dialog_host);
}

// Tests that deleting a shared group which the user is a member of, but does
// not own, starts the leave or delete flow of the `CollaborationService` rather
// than showing the deletion dialog.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup_SharedGroupMember) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform,
       data_sharing::features::kDataSharingFeature},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));
  DataSharingBubbleController bubble_controller(browser_window_interface(),
                                                profile(), tab_strip_model());

  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup shared_group =
      MakeSavedGroup(u"Shared Group", group_uuid);
  shared_group.SetCollaborationId(syncer::CollaborationId("collaboration_id"));
  SetSavedGroups({&shared_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(
      *collaboration_service(),
      GetCurrentUserRoleForGroup(data_sharing::GroupId("collaboration_id")))
      .WillRepeatedly(testing::Return(data_sharing::MemberRole::kMember));
  EXPECT_CALL(
      *collaboration_service(),
      StartLeaveOrDeleteFlow(testing::NotNull(),
                             testing::Eq(tab_groups::EitherGroupID(group_uuid)),
                             testing::_));

  handler()->DeleteTabGroup(group_uuid);
  EXPECT_FALSE(dialog_controller.IsShowingDialog());
  EXPECT_FALSE(dialog_host);
}

// Tests that deleting a shared group is ignored while the user's role in it is
// not that of an owner or a member, e.g. because it has not been loaded yet.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup_SharedGroupUnknownRoleIgnored) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform,
       data_sharing::features::kDataSharingFeature},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));
  DataSharingBubbleController bubble_controller(browser_window_interface(),
                                                profile(), tab_strip_model());

  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup shared_group =
      MakeSavedGroup(u"Shared Group", group_uuid);
  shared_group.SetCollaborationId(syncer::CollaborationId("collaboration_id"));
  SetSavedGroups({&shared_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(*collaboration_service(),
              StartLeaveOrDeleteFlow(testing::_, testing::_, testing::_))
      .Times(0);

  for (const data_sharing::MemberRole role :
       {data_sharing::MemberRole::kUnknown, data_sharing::MemberRole::kInvitee,
        data_sharing::MemberRole::kFormerMember}) {
    EXPECT_CALL(
        *collaboration_service(),
        GetCurrentUserRoleForGroup(data_sharing::GroupId("collaboration_id")))
        .WillRepeatedly(testing::Return(role));

    handler()->DeleteTabGroup(group_uuid);
    EXPECT_FALSE(dialog_controller.IsShowingDialog());
    EXPECT_FALSE(dialog_host);
  }
}

// Tests that deleting a shared group is ignored for a window which cannot show
// the data sharing UI.
TEST_F(TabGroupsPageHandlerTest, DeleteTabGroup_SharedGroupIgnoredWithoutUi) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform,
       data_sharing::features::kDataSharingFeature},
      {});

  std::unique_ptr<ui::TestDialogModelHost> dialog_host;
  tab_groups::DeletionDialogController dialog_controller(
      browser_window_interface(), profile(), tab_strip_model(),
      CaptureDialog(&dialog_host));

  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  tab_groups::SavedTabGroup shared_group =
      MakeSavedGroup(u"Shared Group", group_uuid);
  shared_group.SetCollaborationId(syncer::CollaborationId("collaboration_id"));
  SetSavedGroups({&shared_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);
  EXPECT_CALL(
      *collaboration_service(),
      GetCurrentUserRoleForGroup(data_sharing::GroupId("collaboration_id")))
      .WillRepeatedly(testing::Return(data_sharing::MemberRole::kOwner));
  EXPECT_CALL(*collaboration_service(),
              StartLeaveOrDeleteFlow(testing::_, testing::_, testing::_))
      .Times(0);

  // There is no `DataSharingBubbleController` for the browser window.
  ASSERT_FALSE(DataSharingBubbleController::From(browser_window_interface()));
  handler()->DeleteTabGroup(group_uuid);
  EXPECT_FALSE(dialog_controller.IsShowingDialog());
  EXPECT_FALSE(dialog_host);
}

// Tests that closing an open group removes it from the tab strip.
TEST_F(TabGroupsPageHandlerTest, CloseTabGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Open Group");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Open Group", group_uuid, local_id);
  SetSavedGroups({&open_group});

  EXPECT_CALL(*service(), RemoveGroup(testing::An<const base::Uuid&>()))
      .Times(0);

  handler()->CloseTabGroup(group_uuid);

  EXPECT_FALSE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
  EXPECT_EQ(1, tab_strip_model()->count());
}

TEST_F(TabGroupsPageHandlerTest, CloseTabGroup_IgnoresUnknownOrClosedGroup) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Open Group");
  const base::Uuid closed_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup closed_group =
      MakeSavedGroup(u"Closed Group", closed_uuid);
  SetSavedGroups({&closed_group});

  handler()->CloseTabGroup(base::Uuid::GenerateRandomV4());
  handler()->CloseTabGroup(closed_uuid);

  EXPECT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
  EXPECT_EQ(2, tab_strip_model()->count());
}

// Tests that an open group is not closed while its tab strip is not editable.
TEST_F(TabGroupsPageHandlerTest, CloseTabGroup_IgnoredWhenTabStripNotEditable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {ntp_features::kNtpTabGroupsModule, ntp_features::kNtpWidgetPlatform},
      {});

  const tab_groups::LocalTabGroupID local_id = AddOpenTabGroup(u"Open Group");
  const base::Uuid group_uuid = base::Uuid::GenerateRandomV4();
  const tab_groups::SavedTabGroup open_group =
      MakeSavedGroup(u"Open Group", group_uuid, local_id);
  SetSavedGroups({&open_group});

  tab_strip_model_delegate()->set_is_tab_strip_editable(false);
  handler()->CloseTabGroup(group_uuid);
  EXPECT_TRUE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
  EXPECT_EQ(2, tab_strip_model()->count());

  tab_strip_model_delegate()->set_is_tab_strip_editable(true);
  handler()->CloseTabGroup(group_uuid);
  EXPECT_FALSE(tab_strip_model()->group_model()->ContainsTabGroup(local_id));
  EXPECT_EQ(1, tab_strip_model()->count());
}
