// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/drag_and_drop/model/table_view_url_drag_drop_handler.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/drag_and_drop/model/drag_item_util.h"
#import "ios/chrome/browser/drag_and_drop/model/fake_url_drop_session.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

// Fake `TableViewURLDropDelegate` that records drop callbacks for testing.
@interface TableViewURLDragDropHandlerTestFakeDropDelegate
    : NSObject <TableViewURLDropDelegate>
// Value returned by `canHandleURLDropInTableView:`. Defaults to `YES`.
@property(nonatomic, assign) BOOL canHandleDrop;
// Number of times `tableView:didDropURL:atIndexPath:` was called.
@property(nonatomic, assign) NSInteger didDropCount;
// Last URL passed to `tableView:didDropURL:atIndexPath:`.
@property(nonatomic, assign) GURL lastDroppedURL;
// Last index path passed to `tableView:didDropURL:atIndexPath:`.
@property(nonatomic, strong) NSIndexPath* lastIndexPath;
@end

@implementation TableViewURLDragDropHandlerTestFakeDropDelegate

- (instancetype)init {
  self = [super init];
  if (self) {
    _canHandleDrop = YES;
  }
  return self;
}

#pragma mark - TableViewURLDropDelegate

- (BOOL)canHandleURLDropInTableView:(UITableView*)tableView {
  return self.canHandleDrop;
}

- (void)tableView:(UITableView*)tableView
       didDropURL:(const GURL&)URL
      atIndexPath:(NSIndexPath*)indexPath {
  self.didDropCount++;
  self.lastDroppedURL = URL;
  self.lastIndexPath = indexPath;
}

@end

// Fake `UITableViewDropCoordinator` exposing a drop `session` and
// `destinationIndexPath` for testing table view drops.
@interface TableViewURLDragDropHandlerTestFakeDropCoordinator
    : NSObject <UITableViewDropCoordinator>
// Matches `UITableViewDropCoordinator.items` attribute (`readonly` without
// `copy`) to satisfy `-Wproperty-attribute-mismatch`.
@property(nonatomic, readonly) NSArray<id<UITableViewDropItem>>* items;
@property(nonatomic, readonly) NSIndexPath* destinationIndexPath;
@property(nonatomic, readonly) UITableViewDropProposal* proposal;
@property(nonatomic, readonly) id<UIDropSession> session;

// Initializes a fake drop coordinator with `session` and
// `destinationIndexPath`.
- (instancetype)initWithSession:(id<UIDropSession>)session
           destinationIndexPath:(NSIndexPath*)destinationIndexPath
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation TableViewURLDragDropHandlerTestFakeDropCoordinator

- (instancetype)initWithSession:(id<UIDropSession>)session
           destinationIndexPath:(NSIndexPath*)destinationIndexPath {
  self = [super init];
  if (self) {
    _items = @[];
    _session = session;
    _destinationIndexPath = destinationIndexPath;
    _proposal = [[UITableViewDropProposal alloc]
        initWithDropOperation:UIDropOperationCopy
                       intent:
                           UITableViewDropIntentInsertAtDestinationIndexPath];
  }
  return self;
}

#pragma mark - UITableViewDropCoordinator

- (id<UITableViewDropPlaceholderContext>)dropItem:(UIDragItem*)dragItem
                                    toPlaceholder:(UITableViewDropPlaceholder*)
                                                      placeholder {
  return nil;
}

- (id<UIDragAnimating>)dropItem:(UIDragItem*)dragItem
               toRowAtIndexPath:(NSIndexPath*)indexPath {
  return nil;
}

- (id<UIDragAnimating>)dropItem:(UIDragItem*)dragItem
             intoRowAtIndexPath:(NSIndexPath*)indexPath
                           rect:(CGRect)rect {
  return nil;
}

- (id<UIDragAnimating>)dropItem:(UIDragItem*)dragItem
                       toTarget:(UIDragPreviewTarget*)target {
  return nil;
}

@end

namespace {

constexpr NSInteger kDestinationRow = 2;
constexpr NSInteger kDestinationSection = 0;

class TableViewURLDragDropHandlerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    delegate_ = [[TableViewURLDragDropHandlerTestFakeDropDelegate alloc] init];
    handler_ = [[TableViewURLDragDropHandler alloc] init];
    handler_.dropDelegate = delegate_;
    table_view_ = [[UITableView alloc] init];
  }

  // Drops a single `UIDragItem` initialized with `url_string` and
  // `local_object` onto `table_view_` (`local_object` may be `nil` to simulate
  // an external drop).
  void PerformDropWithURLString(NSString* url_string, id local_object) {
    NSURL* ns_url = [NSURL URLWithString:url_string];
    ASSERT_TRUE(ns_url);
    UIDragItem* drag_item = [[UIDragItem alloc]
        initWithItemProvider:[[NSItemProvider alloc] initWithObject:ns_url]];
    drag_item.localObject = local_object;
    FakeURLDropSession* session =
        [[FakeURLDropSession alloc] initWithItems:@[ drag_item ]
                                        loadedURL:ns_url];
    NSIndexPath* index_path = [NSIndexPath indexPathForRow:kDestinationRow
                                                 inSection:kDestinationSection];
    TableViewURLDragDropHandlerTestFakeDropCoordinator* coordinator =
        [[TableViewURLDragDropHandlerTestFakeDropCoordinator alloc]
                 initWithSession:session
            destinationIndexPath:index_path];
    [handler_ tableView:table_view_ performDropWithCoordinator:coordinator];
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  TableViewURLDragDropHandlerTestFakeDropDelegate* delegate_;
  TableViewURLDragDropHandler* handler_;
  UITableView* table_view_;
};

// Tests that external HTTP and HTTPS URL drops are forwarded to the delegate.
TEST_F(TableViewURLDragDropHandlerTest, AllowsExternalHTTPAndHTTPSDrops) {
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"https://example.com/bookmark", nil));
  EXPECT_EQ(1, delegate_.didDropCount);
  EXPECT_EQ(GURL("https://example.com/bookmark"), delegate_.lastDroppedURL);
  EXPECT_NSEQ([NSIndexPath indexPathForRow:kDestinationRow
                                 inSection:kDestinationSection],
              delegate_.lastIndexPath);

  ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(@"http://example.com", nil));
  EXPECT_EQ(2, delegate_.didDropCount);
  EXPECT_EQ(GURL("http://example.com"), delegate_.lastDroppedURL);
}

// Tests that external non-HTTP/HTTPS URL drops are rejected.
TEST_F(TableViewURLDragDropHandlerTest, RejectsExternalDisallowedSchemeDrops) {
  NSArray<NSString*>* disallowed_urls = @[
    @"javascript:alert(1)",
    @"chrome://settings",
    @"file:///etc/passwd",
    @"data:text/html,<h1>test</h1>",
  ];

  for (NSString* url_string in disallowed_urls) {
    ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(url_string, nil));
    EXPECT_EQ(0, delegate_.didDropCount) << base::SysNSStringToUTF8(url_string);
  }
}

// Tests that non-Chrome `localObject` items still enforce HTTP/HTTPS checks.
TEST_F(TableViewURLDragDropHandlerTest,
       RejectsUnknownLocalObjectDisallowedSchemeDrops) {
  ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(
      @"chrome://settings", [NSURL URLWithString:@"chrome://settings"]));
  EXPECT_EQ(0, delegate_.didDropCount);

  ASSERT_NO_FATAL_FAILURE(PerformDropWithURLString(@"javascript:alert(1)",
                                                   [[NSObject alloc] init]));
  EXPECT_EQ(0, delegate_.didDropCount);
}

// Tests that Chrome-originated `URLInfo` and `TabInfo` drag items are allowed.
TEST_F(TableViewURLDragDropHandlerTest, AllowsChromeDragItems) {
  URLInfo* bookmarklet_info =
      [[URLInfo alloc] initWithURL:GURL("javascript:alert(1)")
                             title:@"Bookmarklet"];
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"javascript:alert(1)", bookmarklet_info));
  EXPECT_EQ(1, delegate_.didDropCount);
  EXPECT_EQ(GURL("javascript:alert(1)"), delegate_.lastDroppedURL);

  URLInfo* chrome_url_info =
      [[URLInfo alloc] initWithURL:GURL("chrome://settings") title:@"Settings"];
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"chrome://settings", chrome_url_info));
  EXPECT_EQ(2, delegate_.didDropCount);
  EXPECT_EQ(GURL("chrome://settings"), delegate_.lastDroppedURL);

  TabInfo* tab_info =
      [[TabInfo alloc] initWithTabID:web::WebStateID::NewUnique()
                             profile:profile_.get()];
  ASSERT_NO_FATAL_FAILURE(
      PerformDropWithURLString(@"chrome://version", tab_info));
  EXPECT_EQ(3, delegate_.didDropCount);
  EXPECT_EQ(GURL("chrome://version"), delegate_.lastDroppedURL);
}

// Tests that an empty loaded URL list is safely ignored without crashing.
TEST_F(TableViewURLDragDropHandlerTest, RejectsEmptyLoadedURLs) {
  UIDragItem* drag_item =
      [[UIDragItem alloc] initWithItemProvider:[[NSItemProvider alloc] init]];
  FakeURLDropSession* session =
      [[FakeURLDropSession alloc] initWithItems:@[ drag_item ] loadedURL:nil];
  NSIndexPath* index_path = [NSIndexPath indexPathForRow:kDestinationRow
                                               inSection:kDestinationSection];
  TableViewURLDragDropHandlerTestFakeDropCoordinator* coordinator =
      [[TableViewURLDragDropHandlerTestFakeDropCoordinator alloc]
               initWithSession:session
          destinationIndexPath:index_path];
  [handler_ tableView:table_view_ performDropWithCoordinator:coordinator];
  EXPECT_EQ(0, delegate_.didDropCount);
}

// Tests that multi-item drop sessions are not treated as single Chrome items
// and reject non-HTTP/HTTPS URLs.
TEST_F(TableViewURLDragDropHandlerTest, RejectsMultiItemDisallowedSchemeDrops) {
  NSURL* disallowed_url = [NSURL URLWithString:@"chrome://settings"];
  UIDragItem* chrome_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc]
                               initWithObject:disallowed_url]];
  chrome_item.localObject =
      [[URLInfo alloc] initWithURL:GURL("chrome://settings") title:@"Settings"];

  UIDragItem* external_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc]
                               initWithObject:disallowed_url]];

  FakeURLDropSession* session =
      [[FakeURLDropSession alloc] initWithItems:@[ chrome_item, external_item ]
                                      loadedURL:disallowed_url];
  NSIndexPath* index_path = [NSIndexPath indexPathForRow:kDestinationRow
                                               inSection:kDestinationSection];
  TableViewURLDragDropHandlerTestFakeDropCoordinator* coordinator =
      [[TableViewURLDragDropHandlerTestFakeDropCoordinator alloc]
               initWithSession:session
          destinationIndexPath:index_path];
  [handler_ tableView:table_view_ performDropWithCoordinator:coordinator];
  EXPECT_EQ(0, delegate_.didDropCount);
}

// Tests that a drop is ignored without calling the delegate if the target
// `UITableView` is deallocated before the asynchronous URL load completes.
TEST_F(TableViewURLDragDropHandlerTest, IgnoresDropWhenTableViewIsDeallocated) {
  NSURL* ns_url = [NSURL URLWithString:@"https://example.com/bookmark"];
  UIDragItem* drag_item = [[UIDragItem alloc]
      initWithItemProvider:[[NSItemProvider alloc] initWithObject:ns_url]];
  FakeURLDropSession* session =
      [[FakeURLDropSession alloc] initWithItems:@[ drag_item ]
                                      loadedURL:ns_url];
  session.shouldDeferCompletion = YES;

  __weak UITableView* weak_table_view = nil;
  @autoreleasepool {
    UITableView* transient_table_view = [[UITableView alloc] init];
    NSIndexPath* index_path = [NSIndexPath indexPathForRow:kDestinationRow
                                                 inSection:kDestinationSection];
    TableViewURLDragDropHandlerTestFakeDropCoordinator* coordinator =
        [[TableViewURLDragDropHandlerTestFakeDropCoordinator alloc]
                 initWithSession:session
            destinationIndexPath:index_path];
    weak_table_view = transient_table_view;

    [handler_ tableView:transient_table_view
        performDropWithCoordinator:coordinator];
  }

  ASSERT_FALSE(weak_table_view);
  [session completeDeferredLoad];
  EXPECT_EQ(0, delegate_.didDropCount);
}

}  // namespace
