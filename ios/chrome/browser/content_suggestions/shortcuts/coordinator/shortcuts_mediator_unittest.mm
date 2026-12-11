// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/shortcuts/coordinator/shortcuts_mediator.h"

#import "base/time/default_clock.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/test/mock_tracker.h"
#import "components/reading_list/core/fake_reading_list_model_storage.h"
#import "components/reading_list/core/reading_list_model_impl.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "ios/chrome/browser/content_suggestions/public/content_suggestions_constants.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/coordinator/shortcuts_mediator_delegate.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_action_item.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_config.h"
#import "ios/chrome/browser/content_suggestions/shortcuts/ui/shortcuts_tile_view.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/ntp/ui_bundled/new_tab_page_actions_delegate.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_test_utils.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@protocol
    ShortcutsMediatorDispatcher <BrowserCoordinatorCommands, WhatsNewCommands>
@end

// Testing Suite for ShortcutsMediator
class ShortcutsMediatorTest : public PlatformTest {
 public:
  ShortcutsMediatorTest() {
    profile_ = TestProfileIOS::Builder().Build();

    auto storage = std::make_unique<FakeReadingListModelStorage>();
    base::WeakPtr<FakeReadingListModelStorage> storage_ptr =
        storage->AsWeakPtr();
    reading_list_model_ = std::make_unique<ReadingListModelImpl>(
        std::move(storage), syncer::StorageType::kUnspecified,
        syncer::WipeModelUponSyncDisabledBehavior::kNever,
        base::DefaultClock::GetInstance());
    storage_ptr->TriggerLoadCompletion();

    dispatcher_ = OCMProtocolMock(@protocol(ShortcutsMediatorDispatcher));
    mock_delegate_ = OCMProtocolMock(@protocol(ShortcutsMediatorDelegate));
    mock_ntp_actions_delegate_ =
        OCMProtocolMock(@protocol(NewTabPageActionsDelegate));
  }

  ~ShortcutsMediatorTest() override { [mediator_ disconnect]; }

 protected:
  void CreateMediator() {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile_.get());
    mediator_ = [[ShortcutsMediator alloc]
        initWithReadingListModel:reading_list_model_.get()
        featureEngagementTracker:&tracker_
                 identityManager:identity_manager];

    mediator_.dispatcher = dispatcher_;
    mediator_.delegate = mock_delegate_;
    mediator_.NTPActionsDelegate = mock_ntp_actions_delegate_;
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  ShortcutsMediator* mediator_;
  feature_engagement::test::MockTracker tracker_;
  std::unique_ptr<ReadingListModel> reading_list_model_;
  id dispatcher_;
  id mock_delegate_;
  id mock_ntp_actions_delegate_;
};

// Tests that the command is sent to the dispatcher when opening the Reading
// List.
TEST_F(ShortcutsMediatorTest, TestOpenReadingList) {
  CreateMediator();
  OCMExpect([dispatcher_ showReadingList]);
  OCMExpect([mock_ntp_actions_delegate_ shortcutTileOpened]);
  OCMExpect([mock_delegate_
      logMagicStackEngagementForType:ContentSuggestionsModuleType::kShortcuts]);

  // Action.
  ShortcutsActionItem* readingList = [[ShortcutsActionItem alloc]
      initWithCollectionShortcutType:NTPCollectionShortcutTypeReadingList];
  ContentSuggestionsShortcutTileView* shortcutView =
      [[ContentSuggestionsShortcutTileView alloc]
          initWithConfiguration:readingList];
  UIGestureRecognizer* recognizer = [[UIGestureRecognizer alloc] init];
  [shortcutView addGestureRecognizer:recognizer];
  [mediator_ shortcutsTapped:recognizer];

  // Test.
  EXPECT_OCMOCK_VERIFY(dispatcher_);
  EXPECT_OCMOCK_VERIFY(mock_ntp_actions_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that the command is sent to the dispatcher when opening the What's new.
TEST_F(ShortcutsMediatorTest, TestOpenWhatsNew) {
  CreateMediator();
  OCMExpect([dispatcher_ showWhatsNew]);
  OCMExpect([mock_ntp_actions_delegate_ shortcutTileOpened]);
  OCMExpect([mock_delegate_
      logMagicStackEngagementForType:ContentSuggestionsModuleType::kShortcuts]);

  // Action.
  ShortcutsActionItem* whatsNew = [[ShortcutsActionItem alloc]
      initWithCollectionShortcutType:NTPCollectionShortcutTypeWhatsNew];
  ContentSuggestionsShortcutTileView* shortcutView =
      [[ContentSuggestionsShortcutTileView alloc]
          initWithConfiguration:whatsNew];
  UIGestureRecognizer* recognizer = [[UIGestureRecognizer alloc] init];
  [shortcutView addGestureRecognizer:recognizer];
  [mediator_ shortcutsTapped:recognizer];
  // Test.
  EXPECT_OCMOCK_VERIFY(dispatcher_);
  EXPECT_OCMOCK_VERIFY(mock_ntp_actions_delegate_);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that the first shortcut is What's New when the tracker is already
// initialized and eligible for a signed-out user.
TEST_F(ShortcutsMediatorTest, TestWhatsNewShownWhenTrackerInitialized) {
  EXPECT_CALL(tracker_, IsInitialized()).WillOnce(testing::Return(true));
  EXPECT_CALL(tracker_, AddOnInitializedCallback(testing::_)).Times(0);
  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillOnce(testing::Return(true));

  CreateMediator();

  ASSERT_GT(mediator_.shortcutsConfig.shortcutItems.count, 0u);
  EXPECT_EQ(mediator_.shortcutsConfig.shortcutItems.firstObject
                .collectionShortcutType,
            NTPCollectionShortcutTypeWhatsNew);
}

// Tests that the first shortcut updates from Bookmarks to What's New and
// reconfigures once the tracker finishes initializing on cold start.
TEST_F(ShortcutsMediatorTest, TestWhatsNewShownAfterTrackerInitializes) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(tracker_, IsInitialized()).WillOnce(testing::Return(false));
  EXPECT_CALL(tracker_, AddOnInitializedCallback(testing::_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });
  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillOnce(testing::Return(false));

  CreateMediator();

  ASSERT_TRUE(init_callback);
  ASSERT_GT(mediator_.shortcutsConfig.shortcutItems.count, 0u);
  EXPECT_EQ(mediator_.shortcutsConfig.shortcutItems.firstObject
                .collectionShortcutType,
            NTPCollectionShortcutTypeBookmark);
  testing::Mock::VerifyAndClearExpectations(&tracker_);

  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .Times(2)
      .WillRepeatedly(testing::Return(true));
  OCMExpect([mock_delegate_ shortcutsMediatorDidReconfigureItem]);

  std::move(init_callback).Run(true);

  ASSERT_GT(mediator_.shortcutsConfig.shortcutItems.count, 0u);
  EXPECT_EQ(mediator_.shortcutsConfig.shortcutItems.firstObject
                .collectionShortcutType,
            NTPCollectionShortcutTypeWhatsNew);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that finishing tracker initialization does not reconfigure shortcuts
// when What's New remains ineligible.
TEST_F(ShortcutsMediatorTest, TestTrackerInitializedIneligibleIsNoOp) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(tracker_, IsInitialized()).WillOnce(testing::Return(false));
  EXPECT_CALL(tracker_, AddOnInitializedCallback(testing::_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });
  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillOnce(testing::Return(false));

  CreateMediator();
  ASSERT_TRUE(init_callback);
  testing::Mock::VerifyAndClearExpectations(&tracker_);

  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillOnce(testing::Return(false));
  OCMReject([mock_delegate_ shortcutsMediatorDidReconfigureItem]);

  std::move(init_callback).Run(true);

  ASSERT_GT(mediator_.shortcutsConfig.shortcutItems.count, 0u);
  EXPECT_EQ(mediator_.shortcutsConfig.shortcutItems.firstObject
                .collectionShortcutType,
            NTPCollectionShortcutTypeBookmark);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that firing the tracker initialization callback after `disconnect` is a
// no-op.
TEST_F(ShortcutsMediatorTest, TestTrackerInitializedAfterDisconnectIsNoOp) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(tracker_, IsInitialized()).WillOnce(testing::Return(false));
  EXPECT_CALL(tracker_, AddOnInitializedCallback(testing::_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });
  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillOnce(testing::Return(false));

  CreateMediator();
  ASSERT_TRUE(init_callback);
  testing::Mock::VerifyAndClearExpectations(&tracker_);

  [mediator_ disconnect];
  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::_)).Times(0);
  OCMReject([mock_delegate_ shortcutsMediatorDidReconfigureItem]);

  std::move(init_callback).Run(true);

  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}

// Tests that firing the tracker initialization callback with failure is a
// no-op.
TEST_F(ShortcutsMediatorTest, TestTrackerInitializationFailureIsNoOp) {
  feature_engagement::Tracker::OnInitializedCallback init_callback;
  EXPECT_CALL(tracker_, IsInitialized()).WillOnce(testing::Return(false));
  EXPECT_CALL(tracker_, AddOnInitializedCallback(testing::_))
      .WillOnce([&](feature_engagement::Tracker::OnInitializedCallback cb) {
        init_callback = std::move(cb);
      });
  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::Ref(
                            feature_engagement::kIPHWhatsNewUpdatedFeature)))
      .WillOnce(testing::Return(false));

  CreateMediator();
  ASSERT_TRUE(init_callback);
  testing::Mock::VerifyAndClearExpectations(&tracker_);

  EXPECT_CALL(tracker_, WouldTriggerHelpUI(testing::_)).Times(0);
  OCMReject([mock_delegate_ shortcutsMediatorDidReconfigureItem]);

  std::move(init_callback).Run(false);

  ASSERT_GT(mediator_.shortcutsConfig.shortcutItems.count, 0u);
  EXPECT_EQ(mediator_.shortcutsConfig.shortcutItems.firstObject
                .collectionShortcutType,
            NTPCollectionShortcutTypeBookmark);
  EXPECT_OCMOCK_VERIFY(mock_delegate_);
}
