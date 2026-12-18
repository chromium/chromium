// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/v2/tab_groups/tab_groups_page_handler.h"

#include <memory>
#include <string_view>

#include "base/containers/to_vector.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/new_tab_page/modules/v2/tab_groups/tab_groups.mojom.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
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
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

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

    webui::SetBrowserWindowInterface(web_contents(),
                                     &mock_browser_window_interface_);
    test_tab_strip_model_delegate_.SetBrowserWindowInterface(
        &mock_browser_window_interface_);
    tab_strip_model_ = std::make_unique<TabStripModel>(
        &test_tab_strip_model_delegate_, profile());
    ON_CALL(mock_browser_window_interface_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));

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
    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    mock_service_ = nullptr;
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
  TabGroupsPageHandler* handler() { return handler_.get(); }
  std::vector<const tab_groups::SavedTabGroup*> saved_tab_groups() {
    return base::ToVector(saved_tab_groups_,
                          &raw_ptr<const tab_groups::SavedTabGroup>::get);
  }
  syncer::FakeDeviceInfoTracker* fake_device_info_tracker() {
    return fake_device_info_sync_service_->GetDeviceInfoTracker();
  }
  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }

 private:
  raw_ptr<tab_groups::MockTabGroupSyncService> mock_service_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  TestTabStripModelDelegate test_tab_strip_model_delegate_;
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
  EXPECT_TRUE(result.value()[0]->tab_titles.empty());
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
