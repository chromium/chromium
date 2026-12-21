// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <utility>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/memory/scoped_refptr.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/reading_list/core/reading_list_entry.h"
#import "components/sync/test/test_sync_service.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_test_utils.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_accessibility_delegate.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_list_item_custom_action_factory.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_table_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

constexpr char kTestArticleURL[] = "https://example.test/article";

}  // namespace

// Tests for `ReadingListCoordinator` item factory delegate wiring.
class ReadingListCoordinatorTest : public PlatformTest {
 protected:
  // PlatformTest:
  void SetUp() override {
    PlatformTest::SetUp();

    std::vector<scoped_refptr<ReadingListEntry>> entries;
    entries.push_back(base::MakeRefCounted<ReadingListEntry>(
        GURL(kTestArticleURL), "Example Article", base::Time::Now()));

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ReadingListModelFactory::GetInstance(),
        ReadingListModelTestingFactoryWithFakeStorage(std::move(entries)));
    builder.AddTestingFactory(
        SyncServiceFactory::GetInstance(),
        base::BindOnce(
            [](ProfileIOS& profile) -> std::unique_ptr<KeyedService> {
              return std::make_unique<syncer::TestSyncService>();
            }));
    builder.AddTestingFactory(
        IOSChromeFaviconLoaderFactory::GetInstance(),
        IOSChromeFaviconLoaderFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        AuthenticationServiceFactory::GetInstance(),
        AuthenticationServiceFactory::GetDefaultFactory());
    builder.AddTestingFactory(PasteboardServiceFactory::GetInstance(),
                              fake_pasteboard_.GetTestingFactory());
    profile_ = std::move(builder).Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());

    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mock_scene_handler_
                     forProtocol:@protocol(SceneCommands)];

    base_view_controller_ = [[UIViewController alloc] init];
    [scoped_key_window_.Get() setRootViewController:base_view_controller_];
    coordinator_ = [[ReadingListCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:browser_.get()];
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    mock_scene_handler_ = nil;
    PlatformTest::TearDown();
  }

  // Returns the first `ReadingListListItem` currently loaded in the presented
  // `ReadingListTableViewController`.
  id<ReadingListListItem> FirstLoadedReadingListItem() const {
    UINavigationController* navigation_controller =
        base::apple::ObjCCastStrict<UINavigationController>(
            base_view_controller_.presentedViewController);
    ReadingListTableViewController* table_view_controller =
        base::apple::ObjCCastStrict<ReadingListTableViewController>(
            navigation_controller.topViewController);
    TableViewModel* model = table_view_controller.tableViewModel;
    for (NSInteger section = 0; section < model.numberOfSections; ++section) {
      NSInteger section_id = [model sectionIdentifierForSectionIndex:section];
      for (TableViewItem* item in
           [model itemsInSectionWithIdentifier:section_id]) {
        if ([item conformsToProtocol:@protocol(ReadingListListItem)]) {
          return static_cast<id<ReadingListListItem>>(item);
        }
      }
    }
    return nil;
  }

  // Returns the names of custom accessibility actions exposed for `item`.
  NSSet<NSString*>* CustomActionNamesForItem(
      id<ReadingListListItem> item) const {
    NSMutableSet<NSString*>* names = [NSMutableSet set];
    for (UIAccessibilityCustomAction* action in
         [item.customActionFactory customActionsForItem:item]) {
      [names addObject:action.name];
    }
    return names;
  }

  // Configures the managed incognito availability policy pref.
  void SetIncognitoPolicy(IncognitoModePrefs mode) {
    profile_->GetTestingPrefService()->SetManagedPref(
        policy::policy_prefs::kIncognitoModeAvailability,
        base::Value(static_cast<int>(mode)));
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  ScopedKeyWindow scoped_key_window_;
  // Declared before `profile_` so it outlives `PasteboardService`.
  FakePasteboard fake_pasteboard_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  id mock_scene_handler_ = nil;
  UIViewController* base_view_controller_ = nil;
  ReadingListCoordinator* coordinator_ = nil;
};

// Tests that `ReadingListCoordinator` wires the item factory delegate so
// default cells expose both regular and incognito VoiceOver actions and clears
// both delegates on `-stop`.
TEST_F(ReadingListCoordinatorTest,
       WiresItemFactoryDelegateAndClearsDelegatesOnStop) {
  [coordinator_ start];

  id<ReadingListListItem> item = FirstLoadedReadingListItem();
  ASSERT_TRUE(item);
  ReadingListListItemCustomActionFactory* action_factory =
      item.customActionFactory;
  ASSERT_TRUE(action_factory);
  EXPECT_EQ(static_cast<id>(action_factory.incognitoDelegate), coordinator_);
  id<ReadingListListItemAccessibilityDelegate> accessibility_delegate =
      action_factory.accessibilityDelegate;
  ASSERT_TRUE(accessibility_delegate);

  NSSet<NSString*>* actions = CustomActionNamesForItem(item);
  EXPECT_TRUE(
      [actions containsObject:l10n_util::GetNSString(
                                  IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB)]);
  EXPECT_TRUE([actions
      containsObject:l10n_util::GetNSString(
                         IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWINCOGNITOTAB)]);

  [coordinator_ stop];
  EXPECT_EQ(action_factory.incognitoDelegate, nil);
  EXPECT_EQ(action_factory.accessibilityDelegate, nil);
  EXPECT_TRUE(accessibility_delegate);
}

// Tests that VoiceOver custom actions omit "Open in New Incognito Tab" when
// incognito is disabled by enterprise policy.
TEST_F(ReadingListCoordinatorTest,
       AccessibilityCustomActionsRespectDisabledIncognitoPolicy) {
  SetIncognitoPolicy(IncognitoModePrefs::kDisabled);
  [coordinator_ start];

  id<ReadingListListItem> item = FirstLoadedReadingListItem();
  ASSERT_TRUE(item);
  NSSet<NSString*>* actions = CustomActionNamesForItem(item);
  EXPECT_TRUE(
      [actions containsObject:l10n_util::GetNSString(
                                  IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB)]);
  EXPECT_FALSE([actions
      containsObject:l10n_util::GetNSString(
                         IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWINCOGNITOTAB)]);
}

// Tests that VoiceOver custom actions omit "Open in New Tab" when incognito is
// forced by enterprise policy.
TEST_F(ReadingListCoordinatorTest,
       AccessibilityCustomActionsRespectForcedIncognitoPolicy) {
  SetIncognitoPolicy(IncognitoModePrefs::kForced);
  [coordinator_ start];

  id<ReadingListListItem> item = FirstLoadedReadingListItem();
  ASSERT_TRUE(item);
  NSSet<NSString*>* actions = CustomActionNamesForItem(item);
  EXPECT_FALSE(
      [actions containsObject:l10n_util::GetNSString(
                                  IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWTAB)]);
  EXPECT_TRUE([actions
      containsObject:l10n_util::GetNSString(
                         IDS_IOS_CONTENT_CONTEXT_OPENLINKNEWINCOGNITOTAB)]);
}

// Tests that the copy accessibility action routes through the regular
// `PasteboardService` when initialized with a regular browser.
TEST_F(ReadingListCoordinatorTest, CopyItemURLUsesRegularPasteboardService) {
  [coordinator_ start];

  id<ReadingListListItem> item = FirstLoadedReadingListItem();
  ASSERT_TRUE(item);
  [item.customActionFactory.accessibilityDelegate copyItemURL:item];

  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_FALSE(*fake_pasteboard_.last_is_off_the_record());
  EXPECT_EQ(GURL(kTestArticleURL), fake_pasteboard_.StoredURL());
}

// Tests that the copy accessibility action routes through the off-the-record
// `PasteboardService` when initialized with an incognito browser.
TEST_F(ReadingListCoordinatorTest, CopyItemURLUsesIncognitoPasteboardService) {
  TestProfileIOS* otr_profile =
      profile_->CreateOffTheRecordProfileWithTestingFactories(
          {TestProfileIOS::TestingFactory{
              PasteboardServiceFactory::GetInstance(),
              fake_pasteboard_.GetTestingFactory()}});
  TestBrowser otr_browser(otr_profile);
  [otr_browser.GetCommandDispatcher()
      startDispatchingToTarget:mock_scene_handler_
                   forProtocol:@protocol(SceneCommands)];
  ReadingListCoordinator* otr_coordinator = [[ReadingListCoordinator alloc]
      initWithBaseViewController:base_view_controller_
                         browser:&otr_browser];
  [otr_coordinator start];

  id<ReadingListListItem> item = FirstLoadedReadingListItem();
  [item.customActionFactory.accessibilityDelegate copyItemURL:item];
  // Stop `otr_coordinator` (reversing `-start`) before asserting so `-dealloc`
  // CHECKs do not crash the test if `item` is nil.
  [otr_coordinator stop];
  ASSERT_TRUE(item);

  ASSERT_TRUE(fake_pasteboard_.last_is_off_the_record().has_value());
  EXPECT_TRUE(*fake_pasteboard_.last_is_off_the_record());
  EXPECT_EQ(GURL(kTestArticleURL), fake_pasteboard_.StoredURL());
}
