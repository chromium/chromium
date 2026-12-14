// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/bookmarks/folder_chooser/ui/bookmarks_folder_chooser_sub_data_source_impl.h"

#import <Foundation/Foundation.h>
#import <OCMock/OCMock.h>

#import "base/memory/raw_ptr.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "components/bookmarks/browser/bookmark_model.h"
#import "components/bookmarks/browser/bookmark_node.h"
#import "components/bookmarks/common/bookmark_features.h"
#import "ios/chrome/browser/bookmarks/folder_chooser/ui/bookmarks_folder_chooser_consumer.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_ios_unit_test_support.h"
#import "ios/chrome/browser/bookmarks/model/bookmark_storage_type.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/gtest_support.h"

using bookmarks::BookmarkNode;

@interface FakeBookmarksFolderChooserParentDataSource
    : NSObject <BookmarksFolderChooserParentDataSource>

// The argument provided when `bookmarkNodeDeleted:` was called.
@property(nonatomic, assign) const BookmarkNode* bookmarkNodeDeletedArg;

- (instancetype)initWithNodes:
    (const std::set<raw_ptr<const BookmarkNode>>&)nodes;

@end

@implementation FakeBookmarksFolderChooserParentDataSource {
  std::set<raw_ptr<const BookmarkNode>> _movedNodes;
  raw_ptr<const BookmarkNode> _bookmarkNodeDeletedArg;
}

- (const BookmarkNode*)bookmarkNodeDeletedArg {
  return _bookmarkNodeDeletedArg.get();
}

- (void)setBookmarkNodeDeletedArg:(const BookmarkNode*)bookmarkNodeDeletedArg {
  _bookmarkNodeDeletedArg = bookmarkNodeDeletedArg;
}

- (instancetype)initWithNodes:
    (const std::set<raw_ptr<const BookmarkNode>>&)nodes {
  if ((self = [super init])) {
    _movedNodes = nodes;
  }
  return self;
}

- (void)bookmarkNodeDeleted:(const BookmarkNode*)bookmarkNode {
  if (_movedNodes.contains(bookmarkNode)) {
    _movedNodes.erase(bookmarkNode);
  }
  _bookmarkNodeDeletedArg = bookmarkNode;
}

- (void)bookmarkModelWillRemoveAllNodes {
  _movedNodes.clear();
}

- (std::set<raw_ptr<const BookmarkNode>>)movedNodes {
  return _movedNodes;
}

@end

class BookmarksFolderChooserSubDataSourceImplTest
    : public BookmarkIOSUnitTestSupport,
      public testing::WithParamInterface<BookmarkStorageType> {
 protected:
  BookmarksFolderChooserSubDataSourceImplTest() {
    mock_consumer_ =
        OCMStrictProtocolMock(@protocol(BookmarksFolderChooserConsumer));
  }

  ~BookmarksFolderChooserSubDataSourceImplTest() override {
    [sub_data_source_ disconnect];
    sub_data_source_.consumer = nil;
    sub_data_source_ = nil;
    mock_consumer_ = nil;
    fake_parent_data_source_ = nil;
  }

  void SetUp() override {
    BookmarkIOSUnitTestSupport::SetUp();
    moved_nodes_.insert(AddURL(mobile_node(), @"Test URL"));
  }

  const bookmarks::BookmarkNode* mobile_node() {
    switch (GetParam()) {
      case BookmarkStorageType::kLocalOrSyncable:
        return bookmark_model_->mobile_node();
      case BookmarkStorageType::kAccount:
        return bookmark_model_->account_mobile_node();
    }
    NOTREACHED();
  }

  void CreateSubDataSource() {
    fake_parent_data_source_ =
        [[FakeBookmarksFolderChooserParentDataSource alloc]
            initWithNodes:moved_nodes_];
    sub_data_source_ = [[BookmarksFolderChooserSubDataSourceImpl alloc]
        initWithBookmarkModel:bookmark_model_
                         type:GetParam()
             parentDataSource:fake_parent_data_source_];
    sub_data_source_.consumer = mock_consumer_;
  }

  const BookmarkNode* AddURL(const BookmarkNode* parent, NSString* title) {
    std::u16string c_title = base::SysNSStringToUTF16(title);
    GURL url(base::SysNSStringToUTF16(@"http://example.com/bookmark") +
             c_title);
    return bookmark_model_->AddURL(parent, parent->children().size(), c_title,
                                   url);
  }

  const BookmarkNode* AddFolder(const BookmarkNode* parent, NSString* title) {
    std::u16string c_title = base::SysNSStringToUTF16(title);
    return bookmark_model_->AddFolder(parent, parent->children().size(),
                                      c_title);
  }

  void ChangeTitle(const BookmarkNode* node, NSString* title) {
    std::u16string c_title = base::SysNSStringToUTF16(title);
    bookmark_model_->SetTitle(node, c_title,
                              bookmarks::metrics::BookmarkEditSource::kUser);
  }

  void RemoveNode(const BookmarkNode* node) {
    bookmark_model_->Remove(node, bookmarks::metrics::BookmarkEditSource::kUser,
                            FROM_HERE);
  }

  void RemoveAllNodes() { bookmark_model_->RemoveAllUserBookmarks(FROM_HERE); }

  void MoveNode(const BookmarkNode* node, const BookmarkNode* new_parent) {
    bookmark_model_->Move(node, new_parent, new_parent->children().size());
  }

  const BookmarkNode* GetNodeByID(int64_t nodeId) {
    const BookmarkNode* node = bookmark_model_->GetNodeById(nodeId);
    EXPECT_NE(node, nullptr);
    return node;
  }

  BookmarksFolderChooserSubDataSourceImpl* sub_data_source_;
  id mock_consumer_;
  FakeBookmarksFolderChooserParentDataSource* fake_parent_data_source_;
  NSString* test_folder_title_1 = @"Test Folder 1";
  NSString* test_folder_title_2 = @"Test Folder 2";
  std::set<raw_ptr<const BookmarkNode>> moved_nodes_;
};

// Tests that the sub data source correctly fetches visible folders.
TEST_P(BookmarksFolderChooserSubDataSourceImplTest, TestvisibleFolderNodeIds) {
  const BookmarkNode* test_folder_node_1 =
      AddFolder(mobile_node(), test_folder_title_1);
  const BookmarkNode* test_folder_node_2 =
      AddFolder(test_folder_node_1, test_folder_title_2);
  moved_nodes_.insert(test_folder_node_2);
  CreateSubDataSource();

  auto visible_folder_node_ids = [sub_data_source_ visibleFolderNodeIds];
  ASSERT_EQ(2u, visible_folder_node_ids.size());
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[0])->GetTitle()),
              @"Mobile bookmarks");
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[1])->GetTitle()),
              test_folder_title_1);
}

// Tests that changing title of bookmarked folder node updates the UI.
TEST_P(BookmarksFolderChooserSubDataSourceImplTest, TestFolderTitleChange) {
  const BookmarkNode* test_folder_node =
      AddFolder(mobile_node(), test_folder_title_1);
  CreateSubDataSource();

  [[mock_consumer_ expect] notifyModelUpdated];
  ChangeTitle(test_folder_node, test_folder_title_2);

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  auto visible_folder_node_ids = [sub_data_source_ visibleFolderNodeIds];
  ASSERT_EQ(2u, visible_folder_node_ids.size());
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[0])->GetTitle()),
              @"Mobile bookmarks");
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[1])->GetTitle()),
              test_folder_title_2);
}

// Tests that adding a folder node in the bookmark model updates the UI.
TEST_P(BookmarksFolderChooserSubDataSourceImplTest, TestFolderAdded) {
  const BookmarkNode* test_folder_node_1 =
      AddFolder(mobile_node(), test_folder_title_1);
  CreateSubDataSource();

  [[mock_consumer_ expect] notifyModelUpdated];
  AddFolder(test_folder_node_1, test_folder_title_2);

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  auto visible_folder_node_ids = [sub_data_source_ visibleFolderNodeIds];
  ASSERT_EQ(3u, visible_folder_node_ids.size());
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[0])->GetTitle()),
              @"Mobile bookmarks");
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[1])->GetTitle()),
              test_folder_title_1);
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[2])->GetTitle()),
              test_folder_title_2);
}

// Tests that removing a folder node from the bookmark model updates the UI.
TEST_P(BookmarksFolderChooserSubDataSourceImplTest, TestFolderRemoved) {
  const BookmarkNode* test_folder_node_1 =
      AddFolder(mobile_node(), test_folder_title_1);
  const BookmarkNode* test_folder_node_2 =
      AddFolder(test_folder_node_1, test_folder_title_2);
  CreateSubDataSource();

  // `mock_consumer_` gets notified twice in `bookmarkNodeChildrenChanged:` and
  // `bookmarkNodeDeleted:fromFolder:` method calls from `BookmarkModel`
  // observer.
  [[mock_consumer_ expect] notifyModelUpdated];
  [[mock_consumer_ expect] notifyModelUpdated];
  RemoveNode(test_folder_node_2);

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  ASSERT_EQ(test_folder_node_2,
            fake_parent_data_source_.bookmarkNodeDeletedArg);
  auto visible_folder_node_ids = [sub_data_source_ visibleFolderNodeIds];
  ASSERT_EQ(2u, visible_folder_node_ids.size());
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[0])->GetTitle()),
              @"Mobile bookmarks");
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[1])->GetTitle()),
              test_folder_title_1);
}

// Tests that removing all nodes in the bookmark model updates the UI.
TEST_P(BookmarksFolderChooserSubDataSourceImplTest, TestAllFoldersRemoved) {
  const BookmarkNode* test_folder_node_1 =
      AddFolder(mobile_node(), test_folder_title_1);
  AddFolder(test_folder_node_1, test_folder_title_2);
  CreateSubDataSource();

  [[mock_consumer_ expect] notifyModelUpdated];

  RemoveAllNodes();

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  auto visible_folder_node_ids = [sub_data_source_ visibleFolderNodeIds];
  ASSERT_EQ(1u, visible_folder_node_ids.size());
  // "Mobile Bookmarks" is a permanent node and thus always exists.
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[0])->GetTitle()),
              @"Mobile bookmarks");
}

// Tests that moving a node in the bookmark model updates the UI.
TEST_P(BookmarksFolderChooserSubDataSourceImplTest, TestFolderMoved) {
  const BookmarkNode* test_folder_node_1 =
      AddFolder(mobile_node(), test_folder_title_1);
  const BookmarkNode* test_folder_node_2 =
      AddFolder(test_folder_node_1, test_folder_title_2);
  CreateSubDataSource();

  [[mock_consumer_ expect] notifyModelUpdated];
  MoveNode(test_folder_node_2, mobile_node());

  EXPECT_OCMOCK_VERIFY(mock_consumer_);
  auto visible_folder_node_ids = [sub_data_source_ visibleFolderNodeIds];
  ASSERT_EQ(3u, visible_folder_node_ids.size());
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[0])->GetTitle()),
              @"Mobile bookmarks");
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[1])->GetTitle()),
              test_folder_title_1);
  EXPECT_NSEQ(base::SysUTF16ToNSString(
                  GetNodeByID(visible_folder_node_ids[2])->GetTitle()),
              test_folder_title_2);
}

INSTANTIATE_TEST_SUITE_P(
    /* No InstantionName*/,
    BookmarksFolderChooserSubDataSourceImplTest,
    testing::Values(BookmarkStorageType::kAccount,
                    BookmarkStorageType::kLocalOrSyncable));
