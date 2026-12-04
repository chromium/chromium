// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_android.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_android_test_helpers.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace {

class TestBookmarksMessageHandlerAndroid
    : public BookmarksMessageHandlerAndroid {
 public:
  using BookmarksMessageHandlerAndroid::OpenBookmarks;
  using BookmarksMessageHandlerAndroid::ResolveBookmarkNode;
};

class BookmarksMessageHandlerAndroidTest : public ::testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
};

TEST_F(BookmarksMessageHandlerAndroidTest, ResolveBookmarkNode) {
  std::unique_ptr<bookmarks::BookmarkModel> model =
      bookmarks::TestBookmarkClient::CreateModel();
  const bookmarks::BookmarkNode* node = model->AddURL(
      model->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));

  TestBookmarksMessageHandlerAndroid handler;
  EXPECT_EQ(node, handler.ResolveBookmarkNode(
                      model.get(), node->uuid().AsLowercaseString()));
  EXPECT_EQ(node, handler.ResolveBookmarkNode(
                      model.get(), base::NumberToString(node->id())));
  EXPECT_EQ(nullptr, handler.ResolveBookmarkNode(model.get(), "0"));
  EXPECT_EQ(nullptr, handler.ResolveBookmarkNode(model.get(), "-1"));
  EXPECT_EQ(nullptr, handler.ResolveBookmarkNode(model.get(), "not-a-number"));
  EXPECT_EQ(nullptr, handler.ResolveBookmarkNode(model.get(), ""));
  EXPECT_EQ(nullptr, handler.ResolveBookmarkNode(
                         nullptr, base::NumberToString(node->id())));
}

TEST_F(BookmarksMessageHandlerAndroidTest, OpenBookmarksIgnoresInSplitContext) {
  TestingProfile profile;
  bookmarks::RecordingWebContentsDelegate delegate;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(&profile, nullptr);
  web_contents->SetDelegate(&delegate);

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents.get());
  auto handler_owner = std::make_unique<TestBookmarksMessageHandlerAndroid>();
  TestBookmarksMessageHandlerAndroid* handler = handler_owner.get();
  web_ui.AddMessageHandler(std::move(handler_owner));

  std::unique_ptr<bookmarks::BookmarkModel> model =
      bookmarks::TestBookmarkClient::CreateModel();
  const bookmarks::BookmarkNode* node = model->AddURL(
      model->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));

  handler->OpenBookmarks(
      &profile, {node}, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      BookmarksMessageHandler::OpenAllBookmarksContext::kInSplit);
  EXPECT_TRUE(delegate.opened_urls().empty());

  // Positive control: the same call with `kNone` reaches the delegate.
  handler->OpenBookmarks(
      &profile, {node}, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      BookmarksMessageHandler::OpenAllBookmarksContext::kNone);
  ASSERT_EQ(1u, delegate.opened_urls().size());
  EXPECT_EQ(GURL("https://example.com/"), delegate.opened_urls()[0].url);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            delegate.opened_urls()[0].disposition);
}

TEST_F(BookmarksMessageHandlerAndroidTest, OpenBookmarksInGroupViaWebUI) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                            BookmarkModelFactory::GetDefaultFactory());
  std::unique_ptr<TestingProfile> profile = builder.Build();
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile.get());
  bookmarks::test::WaitForBookmarkModelToLoad(model);

  const bookmarks::BookmarkNode* node = model->AddURL(
      model->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));

  bookmarks::RecordingWebContentsDelegate delegate;
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile.get(), nullptr);
  web_contents->SetDelegate(&delegate);

  bookmarks::RecordingTabModel tab_model(profile.get());
  tab_model.SetWebContentsList({web_contents.get()});
  TabModelList::AddTabModel(&tab_model);
  base::ScopedClosureRunner remove_tab_model(
      base::BindOnce(&TabModelList::RemoveTabModel, &tab_model));

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents.get());
  web_ui.AddMessageHandler(std::make_unique<BookmarksMessageHandlerAndroid>());

  base::ListValue id_list;
  id_list.Append(base::NumberToString(node->id()));
  base::ListValue args;
  args.Append(std::move(id_list));
  args.Append(
      static_cast<int>(ui::mojom::WindowOpenDisposition::kNewBackgroundTab));
  args.Append(static_cast<int>(
      BookmarksMessageHandler::OpenAllBookmarksContext::kInGroup));

  web_ui.HandleReceivedMessage("openBookmarks", args);

  EXPECT_TRUE(delegate.opened_urls().empty());
  ASSERT_EQ(1u, tab_model.opened_tabs().size());
  EXPECT_EQ(GURL("https://example.com/"), tab_model.opened_tabs()[0].url);
  EXPECT_FALSE(tab_model.opened_tabs()[0].foreground);
  EXPECT_TRUE(tab_model.created_group_id().has_value());
  EXPECT_EQ(1u, tab_model.grouped_tabs().size());
}

}  // namespace
