// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/coordinator/tab_group_confirmation_mediator.h"

#import <memory>
#import <optional>

#import "base/memory/raw_ptr.h"
#import "base/uuid.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#import "components/saved_tab_groups/test_support/saved_tab_group_test_utils.h"
#import "components/sync/base/collaboration_id.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

using tab_groups::FakeTabGroupSyncService;
using tab_groups::TabGroupId;

class TabGroupConfirmationMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_.emplace(profile_.get());
    other_browser_.emplace(profile_.get());
    browser_list_ = BrowserListFactory::GetForProfile(profile_.get());
    browser_list_->AddBrowser(&*browser_);
    browser_list_->AddBrowser(&*other_browser_);
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    browser_list_->RemoveBrowser(&*other_browser_);
    browser_list_->RemoveBrowser(&*browser_);
    otr_browser_.reset();
    other_browser_.reset();
    browser_.reset();
    PlatformTest::TearDown();
  }

  // Creates `mediator_` for `browser`, defaulting to `browser_`.
  void CreateMediator(Browser* browser = nullptr,
                      tab_groups::TabGroupSyncService* sync_service = nullptr,
                      bool incognito = false) {
    Browser* target_browser = browser ? browser : &*browser_;
    mediator_ = [[TabGroupConfirmationMediator alloc]
        initWithWebStateList:target_browser->GetWebStateList()
                 browserList:browser_list_
         tabGroupSyncService:sync_service
                   incognito:incognito];
  }

  // Adds a tab and creates a 1-tab group titled `title` in `browser`.
  const TabGroup* AddGroupToBrowser(Browser* browser,
                                    const std::u16string& title = u"Group") {
    WebStateList* web_state_list = browser->GetWebStateList();
    int index = web_state_list->InsertWebState(
        std::make_unique<web::FakeWebState>(),
        WebStateList::InsertionParams::Automatic().Activate());
    tab_groups::TabGroupVisualData visual_data(
        title, tab_groups::TabGroupColorId::kBlue);
    return web_state_list->CreateGroup({index}, visual_data,
                                       TabGroupId::GenerateNew());
  }

  // Adds a shared saved group to `sync_service_` for the local `group`.
  void MakeGroupShared(const TabGroup* group) {
    tab_groups::SavedTabGroup saved_group =
        tab_groups::test::CreateTestSavedTabGroup();
    saved_group.SetLocalGroupId(group->tab_group_id());
    saved_group.SetCollaborationId(syncer::CollaborationId("collab_id"));
    sync_service_.AddGroup(saved_group);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  std::optional<TestBrowser> other_browser_;
  // Incognito browser, reset in `TearDown` after `mediator_` is disconnected.
  std::optional<TestBrowser> otr_browser_;
  raw_ptr<BrowserList> browser_list_;
  FakeTabGroupSyncService sync_service_;
  TabGroupConfirmationMediator* mediator_;
};

// Tests that a local group of the mediator's browser is found with its title.
TEST_F(TabGroupConfirmationMediatorTest, FindsLocalGroupInOwnBrowser) {
  const TabGroup* group = AddGroupToBrowser(&*browser_, u"Own");
  CreateMediator();

  EXPECT_TRUE([mediator_ hasGroupWithID:group->tab_group_id()]);
  EXPECT_NSEQ(@"Own", [mediator_ titleForGroupWithID:group->tab_group_id()]);
}

// Tests that a local group of another browser window is found with its title.
TEST_F(TabGroupConfirmationMediatorTest, FindsLocalGroupInAnotherBrowser) {
  const TabGroup* group = AddGroupToBrowser(&*other_browser_, u"Other");
  CreateMediator();

  EXPECT_TRUE([mediator_ hasGroupWithID:group->tab_group_id()]);
  EXPECT_NSEQ(@"Other", [mediator_ titleForGroupWithID:group->tab_group_id()]);
}

// Tests that an incognito mediator finds groups of its own incognito browser
// without a sync service, but not groups of regular browsers.
TEST_F(TabGroupConfirmationMediatorTest, IncognitoLookup) {
  otr_browser_.emplace(profile_->GetOffTheRecordProfile());
  const TabGroup* otr_group = AddGroupToBrowser(&*otr_browser_, u"Incognito");
  const TabGroup* regular_group = AddGroupToBrowser(&*other_browser_);
  CreateMediator(&*otr_browser_, /*sync_service=*/nullptr, /*incognito=*/true);

  EXPECT_TRUE([mediator_ hasGroupWithID:otr_group->tab_group_id()]);
  EXPECT_NSEQ(@"Incognito",
              [mediator_ titleForGroupWithID:otr_group->tab_group_id()]);
  EXPECT_FALSE([mediator_ hasGroupWithID:regular_group->tab_group_id()]);
}

// Tests that a synced group is found with its title through the sync service.
TEST_F(TabGroupConfirmationMediatorTest, FindsSyncedGroup) {
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  saved_group.SetTitle(u"Synced");
  sync_service_.AddGroup(saved_group);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ hasGroupWithID:saved_group.saved_guid()]);
  EXPECT_NSEQ(@"Synced",
              [mediator_ titleForGroupWithID:saved_group.saved_guid()]);
}

// Tests that missing groups are not found, including synced groups when there
// is no sync service.
TEST_F(TabGroupConfirmationMediatorTest, MissingGroups) {
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  sync_service_.AddGroup(saved_group);
  CreateMediator();

  EXPECT_FALSE([mediator_ hasGroupWithID:TabGroupId::GenerateNew()]);
  EXPECT_EQ(nil, [mediator_ titleForGroupWithID:TabGroupId::GenerateNew()]);
  EXPECT_FALSE([mediator_ hasGroupWithID:saved_group.saved_guid()]);
  EXPECT_EQ(nil, [mediator_ titleForGroupWithID:saved_group.saved_guid()]);

  CreateMediator(/*browser=*/nullptr, &sync_service_);
  EXPECT_FALSE([mediator_ hasGroupWithID:base::Uuid::GenerateRandomV4()]);
}

// Tests that a disconnected mediator no longer finds groups.
TEST_F(TabGroupConfirmationMediatorTest, DisconnectedMediatorFindsNothing) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  sync_service_.AddGroup(saved_group);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  [mediator_ disconnect];

  EXPECT_FALSE([mediator_ hasGroupWithID:group->tab_group_id()]);
  EXPECT_FALSE([mediator_ hasGroupWithID:saved_group.saved_guid()]);
}

// Tests that ungrouping a local group deletes the group while keeping its tabs.
TEST_F(TabGroupConfirmationMediatorTest, UngroupLocalGroup) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ ungroupGroupWithID:group->tab_group_id()]);

  EXPECT_EQ(0u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}

// Tests that ungrouping finds and ungroups a group in another browser window
// (e.g., cross-window Tab Grid search).
TEST_F(TabGroupConfirmationMediatorTest, UngroupGroupFromAnotherBrowser) {
  const TabGroup* group = AddGroupToBrowser(&*other_browser_);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ ungroupGroupWithID:group->tab_group_id()]);

  EXPECT_EQ(0u, other_browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, other_browser_->GetWebStateList()->count());
}

// Tests that ungrouping works in incognito without a sync service.
TEST_F(TabGroupConfirmationMediatorTest, UngroupGroupInIncognito) {
  otr_browser_.emplace(profile_->GetOffTheRecordProfile());
  const TabGroup* group = AddGroupToBrowser(&*otr_browser_);
  CreateMediator(&*otr_browser_, /*sync_service=*/nullptr, /*incognito=*/true);

  EXPECT_TRUE([mediator_ ungroupGroupWithID:group->tab_group_id()]);

  EXPECT_EQ(0u, otr_browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, otr_browser_->GetWebStateList()->count());
}

// Tests that ungrouping is ignored and returns NO for a missing group.
TEST_F(TabGroupConfirmationMediatorTest, UngroupMissingGroup) {
  AddGroupToBrowser(&*browser_);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_FALSE([mediator_ ungroupGroupWithID:TabGroupId::GenerateNew()]);

  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
}

// Tests that ungrouping is ignored and returns NO for a shared group.
TEST_F(TabGroupConfirmationMediatorTest, UngroupSharedGroupIgnored) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  MakeGroupShared(group);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_FALSE([mediator_ ungroupGroupWithID:group->tab_group_id()]);

  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
}

// Tests that deleting a local group closes its tabs and deletes the group.
TEST_F(TabGroupConfirmationMediatorTest, DeleteLocalGroup) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ deleteGroupWithID:group->tab_group_id()]);

  EXPECT_EQ(0u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(0, browser_->GetWebStateList()->count());
}

// Tests that deleting a local group in another browser window closes its tabs.
TEST_F(TabGroupConfirmationMediatorTest, DeleteLocalGroupFromAnotherBrowser) {
  const TabGroup* group = AddGroupToBrowser(&*other_browser_);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ deleteGroupWithID:group->tab_group_id()]);

  EXPECT_EQ(0u, other_browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(0, other_browser_->GetWebStateList()->count());
}

// Tests that deleting by sync ID closes the local tabs when the group is open
// locally.
TEST_F(TabGroupConfirmationMediatorTest, DeleteSyncedGroupOpenLocally) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  saved_group.SetLocalGroupId(group->tab_group_id());
  sync_service_.AddGroup(saved_group);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ deleteGroupWithID:saved_group.saved_guid()]);

  EXPECT_EQ(0u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(0, browser_->GetWebStateList()->count());
}

// Tests that deleting by sync ID removes the group from the sync service when
// it does not exist locally.
TEST_F(TabGroupConfirmationMediatorTest, DeleteSyncedGroupRemoteOnly) {
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  const base::Uuid sync_id = saved_group.saved_guid();
  sync_service_.AddGroup(saved_group);
  CreateMediator(/*browser=*/nullptr, &sync_service_);

  EXPECT_TRUE([mediator_ deleteGroupWithID:sync_id]);

  EXPECT_FALSE(sync_service_.GetGroup(sync_id).has_value());
}

// Tests that deleting is ignored and returns NO for missing groups, including
// synced groups without a sync service.
TEST_F(TabGroupConfirmationMediatorTest, DeleteMissingGroup) {
  AddGroupToBrowser(&*browser_);
  tab_groups::SavedTabGroup saved_group =
      tab_groups::test::CreateTestSavedTabGroup();
  sync_service_.AddGroup(saved_group);
  CreateMediator();

  EXPECT_FALSE([mediator_ deleteGroupWithID:TabGroupId::GenerateNew()]);
  EXPECT_FALSE([mediator_ deleteGroupWithID:saved_group.saved_guid()]);

  EXPECT_EQ(1, browser_->GetWebStateList()->count());
  EXPECT_TRUE(sync_service_.GetGroup(saved_group.saved_guid()).has_value());
}

// Tests that deleting is ignored and returns NO for shared groups, by local or
// sync ID.
TEST_F(TabGroupConfirmationMediatorTest, DeleteSharedGroupIgnored) {
  const TabGroup* group = AddGroupToBrowser(&*browser_);
  MakeGroupShared(group);
  CreateMediator(/*browser=*/nullptr, &sync_service_);
  std::optional<tab_groups::SavedTabGroup> saved_group =
      sync_service_.GetGroup(group->tab_group_id());
  ASSERT_TRUE(saved_group.has_value());

  EXPECT_FALSE([mediator_ deleteGroupWithID:group->tab_group_id()]);
  EXPECT_FALSE([mediator_ deleteGroupWithID:saved_group->saved_guid()]);

  EXPECT_EQ(1u, browser_->GetWebStateList()->GetGroups().size());
  EXPECT_EQ(1, browser_->GetWebStateList()->count());
}
