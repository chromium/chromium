// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/history/chrome_history_client.h"

#include <memory>

#include "base/time/time.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/history/core/browser/history_backend_client.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

TEST(ChromeHistoryClientTest, UnregistersObserverOnDestruction) {
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model =
      bookmarks::TestBookmarkClient::CreateModel();
  auto client = std::make_unique<ChromeHistoryClient>(bookmark_model.get());

  // Destroying ChromeHistoryClient must unregister it from BookmarkModel before
  // BookmarkModel is destroyed.
  client.reset();
  bookmark_model.reset();
}

TEST(ChromeHistoryClientTest, UnregistersObserverOnBookmarkModelDeletion) {
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model =
      bookmarks::TestBookmarkClient::CreateModel();
  const bookmarks::BookmarkNode* node =
      bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"Example",
                             GURL("https://example.com"));
  ASSERT_NE(nullptr, node);
  const int64_t node_id = node->id();

  auto client = std::make_unique<ChromeHistoryClient>(bookmark_model.get());
  const base::Time last_used = base::Time::FromSecondsSinceUnixEpoch(1000);
  client->UpdateBookmarkLastUsedTime(node_id, last_used);
  EXPECT_EQ(last_used, node->date_last_used());

  // Destroying BookmarkModel first notifies BookmarkModelBeingDeleted() and
  // must reset the observation so subsequent calls and destruction do not
  // dereference a dangling BookmarkModel pointer.
  bookmark_model.reset();
  client->UpdateBookmarkLastUsedTime(node_id, base::Time::Now());
  EXPECT_NE(nullptr, client->CreateBackendClient());
  client.reset();
}

TEST(ChromeHistoryClientTest, UnregistersObserverOnShutdown) {
  std::unique_ptr<bookmarks::BookmarkModel> bookmark_model =
      bookmarks::TestBookmarkClient::CreateModel();
  const bookmarks::BookmarkNode* node =
      bookmark_model->AddURL(bookmark_model->bookmark_bar_node(), 0, u"Example",
                             GURL("https://example.com"));
  ASSERT_NE(nullptr, node);
  ASSERT_EQ(base::Time(), node->date_last_used());

  auto client = std::make_unique<ChromeHistoryClient>(bookmark_model.get());
  client->Shutdown();
  client->UpdateBookmarkLastUsedTime(
      node->id(), base::Time::FromSecondsSinceUnixEpoch(1000));
  EXPECT_EQ(base::Time(), node->date_last_used());

  bookmark_model.reset();
  client.reset();
}

TEST(ChromeHistoryClientTest, HandlesNullBookmarkModel) {
  ChromeHistoryClient client(nullptr);
  EXPECT_NE(nullptr, client.CreateBackendClient());
  client.UpdateBookmarkLastUsedTime(/*bookmark_node_id=*/1, base::Time::Now());
  client.Shutdown();
}

}  // namespace
