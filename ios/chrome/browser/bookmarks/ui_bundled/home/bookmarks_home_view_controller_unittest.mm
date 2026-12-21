// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_home_view_controller.h"

#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/user_action_tester.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/common/bookmark_features.h"
#import "ios/chrome/browser/bookmarks/folder_chooser/coordinator/bookmarks_folder_chooser_coordinator.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_ios_unit_test_support.h"
#import "ios/chrome/browser/bookmarks/ui_bundled/bookmark_mutator.h"
#import "ios/chrome/browser/bookmarks/ui_bundled/home/bookmarks_home_mediator.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/alert/alert_coordinator.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util_mac.h"

@interface BookmarksHomeViewController ()
@property(nonatomic, strong) BookmarksHomeMediator* mediator;
@property(nonatomic, strong)
    BookmarksFolderChooserCoordinator* folderChooserCoordinator;
@property(nonatomic, strong) AlertCoordinator* actionSheetCoordinator;

- (void)bookmarksFolderChooserCoordinatorDidConfirm:
            (BookmarksFolderChooserCoordinator*)coordinator
                                 withSelectedFolder:
                                     (const bookmarks::BookmarkNode*)folder;
- (void)configureCoordinator:(AlertCoordinator*)coordinator
        forSingleBookmarkURL:(const bookmarks::BookmarkNode*)node;
@end

// Fake mutator recording bookmark URL copy requests.
@interface FakeBookmarkMutator : NSObject <BookmarkMutator>
@property(nonatomic, copy) NSString* lastCopiedURLString;
@end

@implementation FakeBookmarkMutator
- (void)copyURLString:(NSString*)URLString {
  self.lastCopiedURLString = URLString;
}
@end

// ActionSheetCoordinator subclass recording added item action blocks by title.
@interface RecordingActionSheetCoordinator : ActionSheetCoordinator
@property(nonatomic, strong, readonly)
    NSMutableDictionary<NSString*, ProceduralBlock>* actionsByTitle;
@end

@implementation RecordingActionSheetCoordinator

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                     title:(NSString*)title
                                   message:(NSString*)message
                                      rect:(CGRect)rect
                                      view:(UIView*)view {
  if ((self = [super initWithBaseViewController:viewController
                                        browser:browser
                                          title:title
                                        message:message
                                           rect:rect
                                           view:view])) {
    _actionsByTitle = [[NSMutableDictionary alloc] init];
  }
  return self;
}

- (void)addItemWithTitle:(NSString*)title
                  action:(ProceduralBlock)actionBlock
                   style:(UIAlertActionStyle)style
               preferred:(BOOL)preferred
                 enabled:(BOOL)enabled {
  if (title && actionBlock) {
    self.actionsByTitle[title] = [actionBlock copy];
  }
  [super addItemWithTitle:title
                   action:actionBlock
                    style:style
                preferred:preferred
                  enabled:enabled];
}

@end

namespace {

using BookmarksHomeViewControllerTest = BookmarkIOSUnitTestSupport;

TEST_F(BookmarksHomeViewControllerTest,
       TableViewPopulatedAfterBookmarkModelLoaded) {
  @autoreleasepool {
    id mockSnackbarCommandHandler =
        OCMProtocolMock(@protocol(SnackbarCommands));

    // Set up SceneCommands mock. Because SceneCommands conforms to
    // SettingsCommands, that needs to be mocked and dispatched as well.
    id mockSceneHandler = OCMProtocolMock(@protocol(SceneCommands));
    id mockSettingsCommandHandler =
        OCMProtocolMock(@protocol(SettingsCommands));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mockSnackbarCommandHandler
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher startDispatchingToTarget:mockSceneHandler
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mockSettingsCommandHandler
                             forProtocol:@protocol(SettingsCommands)];

    BookmarksHomeViewController* controller =
        [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
    controller.sceneHandler = mockSceneHandler;
    controller.snackbarCommandsHandler = mockSnackbarCommandHandler;

    const bookmarks::BookmarkNode* mobileNode = bookmark_model_->mobile_node();
    AddBookmark(mobileNode, u"foo");
    controller.displayedFolderNode = mobileNode;
    // sections: Bookmarks, root profile, root account, message, batch upload.
    EXPECT_EQ(5, [controller numberOfSectionsInTableView:controller.tableView]);
    EXPECT_EQ(1, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierBookmarks]]);
    EXPECT_EQ(
        0, [controller tableView:controller.tableView
               numberOfRowsInSection:
                   [controller.tableViewModel
                       sectionForSectionIdentifier:
                           BookmarksHomeSectionIdentifierRootLocalOrSyncable]]);
    EXPECT_EQ(0, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierRootAccount]]);
    EXPECT_EQ(0, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierMessages]]);
    EXPECT_EQ(0, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksBatchUploadSectionIdentifier]]);
    [controller shutdown];
  }
}

TEST_F(BookmarksHomeViewControllerTest,
       TableViewPopulatedAfterBookmarkModelLoadedAtRootLevel) {
  @autoreleasepool {
    id mockSnackbarCommandHandler =
        OCMProtocolMock(@protocol(SnackbarCommands));

    // Set up SceneCommands mock. Because SceneCommands conforms to
    // SettingsCommands, that needs to be mocked and dispatched as well.
    id mockSceneHandler = OCMProtocolMock(@protocol(SceneCommands));
    id mockSettingsCommandHandler =
        OCMProtocolMock(@protocol(SettingsCommands));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mockSnackbarCommandHandler
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher startDispatchingToTarget:mockSceneHandler
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mockSettingsCommandHandler
                             forProtocol:@protocol(SettingsCommands)];

    BookmarksHomeViewController* controller =
        [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
    controller.sceneHandler = mockSceneHandler;
    controller.snackbarCommandsHandler = mockSnackbarCommandHandler;

    const bookmarks::BookmarkNode* rootNode = bookmark_model_->root_node();
    const bookmarks::BookmarkNode* mobileNode = bookmark_model_->mobile_node();
    AddBookmark(mobileNode, u"foo");  // Ensure there are bookmarks
    controller.displayedFolderNode = rootNode;
    // sections: Promo, Bookmarks, root profile, root account, message, batch
    // upload.
    EXPECT_EQ(6, [controller numberOfSectionsInTableView:controller.tableView]);
    EXPECT_EQ(1, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierPromo]]);
    EXPECT_EQ(0, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierBookmarks]]);
    EXPECT_EQ(
        1, [controller tableView:controller.tableView
               numberOfRowsInSection:
                   [controller.tableViewModel
                       sectionForSectionIdentifier:
                           BookmarksHomeSectionIdentifierRootLocalOrSyncable]]);
    EXPECT_EQ(1, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierRootAccount]]);
    EXPECT_EQ(0, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksHomeSectionIdentifierMessages]]);
    EXPECT_EQ(0, [controller tableView:controller.tableView
                     numberOfRowsInSection:
                         [controller.tableViewModel
                             sectionForSectionIdentifier:
                                 BookmarksBatchUploadSectionIdentifier]]);
    [controller shutdown];
  }
}

// Checks that metrics are correctly reported.
TEST_F(BookmarksHomeViewControllerTest, Metrics) {
  @autoreleasepool {
    id mockSnackbarCommandHandler =
        OCMProtocolMock(@protocol(SnackbarCommands));

    // Set up SceneCommands mock. Because SceneCommands conforms to
    // SettingsCommands, that needs to be mocked and dispatched as well.
    id mockSceneHandler = OCMProtocolMock(@protocol(SceneCommands));
    id mockSettingsCommandHandler =
        OCMProtocolMock(@protocol(SettingsCommands));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mockSnackbarCommandHandler
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher startDispatchingToTarget:mockSceneHandler
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mockSettingsCommandHandler
                             forProtocol:@protocol(SettingsCommands)];

    BookmarksHomeViewController* controller =
        [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
    controller.sceneHandler = mockSceneHandler;
    controller.snackbarCommandsHandler = mockSnackbarCommandHandler;

    controller.displayedFolderNode = bookmark_model_->mobile_node();
    base::UserActionTester user_action_tester;
    ASSERT_EQ(user_action_tester.GetActionCount(kMobileKeyCommandClose), 0);

    [controller keyCommand_close];

    EXPECT_EQ(user_action_tester.GetActionCount(kMobileKeyCommandClose), 1);
    [controller shutdown];
  }
}

TEST_F(BookmarksHomeViewControllerTest, CachedViewControllerStack) {
  @autoreleasepool {
    id mockSnackbarCommandHandler =
        OCMProtocolMock(@protocol(SnackbarCommands));

    // Set up SceneCommands mock. Because SceneCommands conforms to
    // SettingsCommands, that needs to be mocked and dispatched as well.
    id mockSceneHandler = OCMProtocolMock(@protocol(SceneCommands));
    id mockSettingsCommandHandler =
        OCMProtocolMock(@protocol(SettingsCommands));

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    [dispatcher startDispatchingToTarget:mockSnackbarCommandHandler
                             forProtocol:@protocol(SnackbarCommands)];
    [dispatcher startDispatchingToTarget:mockSceneHandler
                             forProtocol:@protocol(SceneCommands)];
    [dispatcher startDispatchingToTarget:mockSettingsCommandHandler
                             forProtocol:@protocol(SettingsCommands)];

    const bookmarks::BookmarkNode* mobileNode = bookmark_model_->mobile_node();
    const bookmarks::BookmarkNode* folder = AddFolder(mobileNode, u"foo");
    AddBookmark(folder, u"bar");

    BookmarksHomeViewController* controller =
        [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
    FakeBookmarkMutator* mutator = [[FakeBookmarkMutator alloc] init];
    controller.mutator = mutator;
    controller.sceneHandler = mockSceneHandler;
    controller.snackbarCommandsHandler = mockSnackbarCommandHandler;
    controller.displayedFolderNode = folder;

    // Closing should populate the cache.
    [controller keyCommand_close];

    controller.displayedFolderNode = bookmark_model_->root_node();

    NSArray<BookmarksHomeViewController*>* stack =
        [controller cachedViewControllerStack];
    ASSERT_EQ(3u, stack.count);
    EXPECT_EQ(folder, stack[2].displayedFolderNode);
    EXPECT_EQ(mobileNode, stack[1].displayedFolderNode);
    EXPECT_EQ(bookmark_model_->root_node(), stack[0].displayedFolderNode);
    EXPECT_EQ(mutator, stack[0].mutator);
    EXPECT_EQ(mutator, stack[1].mutator);
    EXPECT_EQ(mutator, stack[2].mutator);

    [stack[0] shutdown];
    [stack[1] shutdown];
    [stack[2] shutdown];
  }
}

// Tests that `showSnackbarMessage:` is not called when
// `MoveBookmarksWithUndoSnackbar` returns nil.
TEST_F(BookmarksHomeViewControllerTest,
       MoveBookmarksWithUndoSnackbarDoesNotShowSnackbarWhenNil) {
  id mockSnackbarHandler = OCMProtocolMock(@protocol(SnackbarCommands));
  [[mockSnackbarHandler reject] showSnackbarMessage:[OCMArg any]];

  CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
  [dispatcher startDispatchingToTarget:mockSnackbarHandler
                           forProtocol:@protocol(SnackbarCommands)];

  BookmarksHomeViewController* controller =
      [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
  controller.snackbarCommandsHandler = mockSnackbarHandler;

  const bookmarks::BookmarkNode* mobileNode = bookmark_model_->mobile_node();
  const bookmarks::BookmarkNode* bookmark = AddBookmark(mobileNode, u"foo");
  controller.displayedFolderNode = mobileNode;
  [controller loadView];
  [controller viewDidLoad];

  // Select the bookmark to move.
  controller.mediator.selectedNodesForEditMode.insert(bookmark);
  std::set<raw_ptr<const bookmarks::BookmarkNode>> selectedNodes;
  selectedNodes.insert(bookmark);

  BookmarksFolderChooserCoordinator* folderChooserCoordinator =
      [[BookmarksFolderChooserCoordinator alloc]
          initWithBaseViewController:nil
                             browser:browser_.get()
                          movedNodes:selectedNodes];
  [folderChooserCoordinator start];
  [controller setFolderChooserCoordinator:folderChooserCoordinator];

  // Call the delegate method with the same parent folder.
  // This should result in MoveBookmarksWithUndoSnackbar returning nil,
  // and showSnackbarMessage: NOT being called.
  [controller
      bookmarksFolderChooserCoordinatorDidConfirm:folderChooserCoordinator
                               withSelectedFolder:mobileNode];

  EXPECT_OCMOCK_VERIFY(mockSnackbarHandler);

  [controller shutdown];
}

// Tests that accessing view lifecycle methods after shutdown does not crash.
TEST_F(BookmarksHomeViewControllerTest,
       ViewLifecycleAfterShutdownDoesNotCrash) {
  BookmarksHomeViewController* controller =
      [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
  [controller shutdown];
  // Force view loading and appearing after shutdown.
  [controller loadViewIfNeeded];
  [controller viewWillAppear:NO];
}

// Tests that deallocating the view controller without calling shutdown does not crash.
TEST_F(BookmarksHomeViewControllerTest, DeallocWithoutShutdownDoesNotCrash) {
  @autoreleasepool {
    BookmarksHomeViewController* controller =
        [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
    [controller loadViewIfNeeded];
  }
}

// Test that the single-bookmark action sheet includes Open in New Window only
// when `multipleScenesAvailable` is YES, and dismisses when availability
// changes.
TEST_F(BookmarksHomeViewControllerTest,
       SingleBookmarkActionSheetMultipleScenesAvailability) {
  SceneState* scene_state = [[SceneState alloc] init];
  TestBrowser browser(profile_, scene_state);
  BookmarksHomeViewController* controller =
      [[BookmarksHomeViewController alloc] initWithBrowser:&browser];
  [controller loadViewIfNeeded];

  const bookmarks::BookmarkNode* bookmark =
      AddBookmark(bookmark_model_->mobile_node(), u"foo");

  ActionSheetCoordinator* action_sheet_single_window =
      [[ActionSheetCoordinator alloc]
          initWithBaseViewController:controller
                             browser:&browser
                               title:nil
                             message:nil
                                rect:CGRectZero
                                view:controller.view];
  [controller configureCoordinator:action_sheet_single_window
              forSingleBookmarkURL:bookmark];
  EXPECT_EQ(4u, action_sheet_single_window.alertController.actions.count);

  scene_state.multipleScenesAvailable = YES;
  ActionSheetCoordinator* action_sheet_multi_window =
      [[ActionSheetCoordinator alloc]
          initWithBaseViewController:controller
                             browser:&browser
                               title:nil
                             message:nil
                                rect:CGRectZero
                                view:controller.view];
  [controller configureCoordinator:action_sheet_multi_window
              forSingleBookmarkURL:bookmark];
  EXPECT_EQ(5u, action_sheet_multi_window.alertController.actions.count);

  controller.actionSheetCoordinator = action_sheet_multi_window;
  scene_state.multipleScenesAvailable = NO;
  EXPECT_EQ(nil, controller.actionSheetCoordinator);

  [controller shutdown];
}

// Tests that the single-bookmark action sheet Copy item forwards the URL string
// to `mutator`.
TEST_F(BookmarksHomeViewControllerTest,
       SingleBookmarkActionSheetCopyForwardsURLToMutator) {
  BookmarksHomeViewController* controller =
      [[BookmarksHomeViewController alloc] initWithBrowser:browser_.get()];
  FakeBookmarkMutator* mutator = [[FakeBookmarkMutator alloc] init];
  controller.mutator = mutator;
  [controller loadViewIfNeeded];

  const bookmarks::BookmarkNode* bookmark =
      AddBookmark(bookmark_model_->mobile_node(), u"foo");
  RecordingActionSheetCoordinator* action_sheet =
      [[RecordingActionSheetCoordinator alloc]
          initWithBaseViewController:controller
                             browser:browser_.get()
                               title:nil
                             message:nil
                                rect:CGRectZero
                                view:controller.view];
  [controller configureCoordinator:action_sheet forSingleBookmarkURL:bookmark];

  ProceduralBlock copy_action =
      action_sheet
          .actionsByTitle[l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_COPY)];
  ASSERT_TRUE(copy_action);
  copy_action();

  EXPECT_NSEQ(base::SysUTF8ToNSString(bookmark->url().spec()),
              mutator.lastCopiedURLString);

  [controller shutdown];
}

}  // namespace
