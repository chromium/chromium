// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/bookmarks/browser/bookmark_node_children_view.h"

#include <stdint.h>

#include <algorithm>
#include <concepts>
#include <iterator>
#include <memory>
#include <ranges>
#include <type_traits>
#include <vector>

#include "base/test/gtest_util.h"
#include "base/uuid.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace bookmarks {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

static_assert(std::is_trivially_copyable_v<BookmarkNodeChildrenView>);
static_assert(std::random_access_iterator<BookmarkNodeChildrenView::iterator>);
static_assert(std::ranges::random_access_range<BookmarkNodeChildrenView>);
static_assert(std::ranges::sized_range<BookmarkNodeChildrenView>);
static_assert(std::ranges::view<BookmarkNodeChildrenView>);
static_assert(std::ranges::borrowed_range<BookmarkNodeChildrenView>);
static_assert(std::same_as<std::ranges::range_value_t<BookmarkNodeChildrenView>,
                           const BookmarkNode*>);
static_assert(
    std::same_as<std::ranges::range_reference_t<BookmarkNodeChildrenView>,
                 const BookmarkNode*>);

std::unique_ptr<BookmarkNode> CreateFolder(int64_t id) {
  return std::make_unique<BookmarkNode>(id, base::Uuid::GenerateRandomV4(),
                                        GURL());
}

std::unique_ptr<BookmarkNode> CreateUrlNode(
    int64_t id,
    const GURL& url = GURL("https://example.com")) {
  return std::make_unique<BookmarkNode>(id, base::Uuid::GenerateRandomV4(),
                                        url);
}

TEST(BookmarkNodeChildrenViewTest, DefaultConstructed) {
  BookmarkNodeChildrenView view;
  EXPECT_TRUE(view.empty());
  EXPECT_EQ(0u, view.size());
  EXPECT_EQ(view.begin(), view.end());
  EXPECT_EQ(view.cbegin(), view.cend());
  EXPECT_EQ(view.rbegin(), view.rend());
  EXPECT_EQ(view.crbegin(), view.crend());
  EXPECT_THAT(view, IsEmpty());

  BookmarkNodeChildrenView::Iterator default_it1;
  BookmarkNodeChildrenView::Iterator default_it2;
  EXPECT_EQ(default_it1, default_it2);
  EXPECT_EQ(0, default_it1 - default_it2);
}

TEST(BookmarkNodeChildrenViewTest, EmptyNode) {
  std::unique_ptr<BookmarkNode> folder = CreateFolder(0);
  const BookmarkNode* const_folder = folder.get();

  BookmarkNodeChildrenView view = const_folder->children_view();
  EXPECT_TRUE(view.empty());
  EXPECT_EQ(0u, view.size());
  EXPECT_EQ(view.begin(), view.end());
  EXPECT_THAT(view, IsEmpty());
}

TEST(BookmarkNodeChildrenViewTest, ElementAccessAndConstness) {
  std::unique_ptr<BookmarkNode> folder = CreateFolder(0);
  const BookmarkNode* n1 = folder->Add(CreateUrlNode(1));
  const BookmarkNode* n2 = folder->Add(CreateFolder(2));
  const BookmarkNode* n3 = folder->Add(CreateUrlNode(3));

  BookmarkNodeChildrenView view = folder->children_view();
  static_assert(std::is_same_v<decltype(view[0]), const BookmarkNode*>);
  static_assert(std::is_same_v<decltype(view.at(0)), const BookmarkNode*>);
  static_assert(std::is_same_v<decltype(view.front()), const BookmarkNode*>);
  static_assert(std::is_same_v<decltype(view.back()), const BookmarkNode*>);
  static_assert(std::is_same_v<decltype(*view.begin()), const BookmarkNode*>);

  EXPECT_FALSE(view.empty());
  ASSERT_EQ(3u, view.size());
  EXPECT_EQ(n1, view.front());
  EXPECT_EQ(n3, view.back());
  EXPECT_EQ(n1, view[0]);
  EXPECT_EQ(n2, view[1]);
  EXPECT_EQ(n3, view[2]);
  EXPECT_EQ(n1, view.at(0));
  EXPECT_EQ(n2, view.at(1));
  EXPECT_EQ(n3, view.at(2));
}

TEST(BookmarkNodeChildrenViewTest, ForwardAndReverseIteration) {
  std::unique_ptr<BookmarkNode> folder = CreateFolder(0);
  const BookmarkNode* n1 = folder->Add(CreateUrlNode(1));
  const BookmarkNode* n2 = folder->Add(CreateUrlNode(2));
  const BookmarkNode* n3 = folder->Add(CreateUrlNode(3));

  std::vector<const BookmarkNode*> forward;
  for (const BookmarkNode* child : folder->children_view()) {
    forward.push_back(child);
  }
  EXPECT_THAT(forward, ElementsAre(n1, n2, n3));

  BookmarkNodeChildrenView view = folder->children_view();
  EXPECT_EQ(view.begin(), view.cbegin());
  EXPECT_EQ(view.end(), view.cend());
  EXPECT_EQ(view.rbegin(), view.crbegin());
  EXPECT_EQ(view.rend(), view.crend());

  std::vector<const BookmarkNode*> reversed(view.rbegin(), view.rend());
  EXPECT_THAT(reversed, ElementsAre(n3, n2, n1));
}

TEST(BookmarkNodeChildrenViewTest, RandomAccessIteratorOperations) {
  std::unique_ptr<BookmarkNode> folder = CreateFolder(0);
  const BookmarkNode* n1 = folder->Add(CreateUrlNode(1));
  const BookmarkNode* n2 = folder->Add(CreateUrlNode(2));
  const BookmarkNode* n3 = folder->Add(CreateUrlNode(3));

  BookmarkNodeChildrenView view = folder->children_view();
  BookmarkNodeChildrenView copy_view = view;
  BookmarkNodeChildrenView assigned_view;
  assigned_view = view;
  EXPECT_EQ(copy_view.begin(), assigned_view.begin());
  EXPECT_EQ(copy_view.end(), assigned_view.end());

  auto it = view.begin();
  EXPECT_EQ(n1, *it);
  EXPECT_EQ(n1, it[0]);
  EXPECT_EQ(n2, it[1]);
  EXPECT_EQ(n3, it[2]);

  // Pre- and post-increment / decrement.
  auto prev = it++;
  EXPECT_EQ(n1, *prev);
  EXPECT_EQ(n2, *it);
  EXPECT_EQ(n3, *(++it));
  auto after = it--;
  EXPECT_EQ(n3, *after);
  EXPECT_EQ(n2, *it);
  EXPECT_EQ(n1, *(--it));

  // Arithmetic and relational operators.
  EXPECT_EQ(n3, *(it + 2));
  EXPECT_EQ(n3, *(2 + it));
  it += 2;
  EXPECT_EQ(n3, *it);
  EXPECT_EQ(n2, *(it - 1));
  it -= 1;
  EXPECT_EQ(n2, *it);

  EXPECT_EQ(3, view.end() - view.begin());
  EXPECT_EQ(-3, view.begin() - view.end());
  EXPECT_LT(view.begin(), it);
  EXPECT_LE(view.begin(), view.begin());
  EXPECT_GT(view.end(), it);
  EXPECT_GE(view.end(), view.end());
  EXPECT_NE(view.begin(), view.end());
}

TEST(BookmarkNodeChildrenViewTest, RangesAndBorrowedRange) {
  std::unique_ptr<BookmarkNode> folder = CreateFolder(0);
  const BookmarkNode* n1 = folder->Add(CreateUrlNode(1));
  const BookmarkNode* n2 = folder->Add(CreateUrlNode(2));
  const BookmarkNode* n3 = folder->Add(CreateUrlNode(3));

  // Because `BookmarkNodeChildrenView` models `std::ranges::borrowed_range`,
  // range algorithms invoked on a temporary `children_view()` return a valid
  // iterator rather than `std::ranges::dangling`.
  auto found = std::ranges::find(folder->children_view(), n2);
  static_assert(
      std::is_same_v<decltype(found), BookmarkNodeChildrenView::iterator>);
  ASSERT_NE(found, folder->children_view().end());
  EXPECT_EQ(n2, *found);
  EXPECT_EQ(1, found - folder->children_view().begin());

  std::vector<const BookmarkNode*> via_reverse_view;
  for (const BookmarkNode* child :
       std::views::reverse(folder->children_view())) {
    via_reverse_view.push_back(child);
  }
  EXPECT_THAT(via_reverse_view, ElementsAre(n3, n2, n1));
}

TEST(BookmarkNodeChildrenViewTest, OutOfBoundsCheckDeath) {
  BookmarkNodeChildrenView empty_view;
  EXPECT_CHECK_DEATH(empty_view.front());
  EXPECT_CHECK_DEATH(empty_view.back());
  EXPECT_CHECK_DEATH(empty_view[0]);
  EXPECT_CHECK_DEATH(empty_view.at(0));

  std::unique_ptr<BookmarkNode> folder = CreateFolder(0);
  folder->Add(CreateUrlNode(1));
  BookmarkNodeChildrenView view = folder->children_view();
  EXPECT_CHECK_DEATH(view[1]);
  EXPECT_CHECK_DEATH(view.at(1));
}

}  // namespace
}  // namespace bookmarks
