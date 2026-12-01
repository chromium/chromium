// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_metrics.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_switches.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_desktop.h"
#endif

namespace {

using ::testing::ElementsAre;

class TestBookmarksMessageHandler : public BookmarksMessageHandler {
 public:
  struct OpenCall {
    raw_ptr<Profile> profile = nullptr;
    std::vector<raw_ptr<const bookmarks::BookmarkNode>> nodes;
    ui::mojom::WindowOpenDisposition disposition =
        ui::mojom::WindowOpenDisposition::kUnknown;
    OpenAllBookmarksContext context = OpenAllBookmarksContext::kNone;
  };

  TestBookmarksMessageHandler() = default;
  ~TestBookmarksMessageHandler() override = default;

  const std::vector<OpenCall>& open_calls() const { return open_calls_; }
  void ClearOpenCalls() { open_calls_.clear(); }
  int update_can_edit_count() const { return update_can_edit_count_; }
  int resolve_call_count() const { return resolve_call_count_; }

  const bookmarks::BookmarkNode* ResolveBookmarkNodeForTesting(
      bookmarks::BookmarkModel* model,
      std::string_view id_str) const {
    return ResolveBookmarkNode(model, id_str);
  }

 protected:
  void UpdateCanEditBookmarks() override {
    ++update_can_edit_count_;
    BookmarksMessageHandler::UpdateCanEditBookmarks();
  }

  const bookmarks::BookmarkNode* ResolveBookmarkNode(
      bookmarks::BookmarkModel* model,
      std::string_view id_str) const override {
    ++resolve_call_count_;
    return BookmarksMessageHandler::ResolveBookmarkNode(model, id_str);
  }

  void OpenBookmarks(
      Profile* profile,
      const std::vector<raw_ptr<const bookmarks::BookmarkNode>>& nodes,
      ui::mojom::WindowOpenDisposition disposition,
      OpenAllBookmarksContext context) override {
    OpenCall call;
    call.profile = profile;
    for (const bookmarks::BookmarkNode* node : nodes) {
      call.nodes.push_back(node);
    }
    call.disposition = disposition;
    call.context = context;
    open_calls_.push_back(std::move(call));
  }

 private:
  int update_can_edit_count_ = 0;
  mutable int resolve_call_count_ = 0;
  std::vector<OpenCall> open_calls_;
};

class BookmarksMessageHandlerUnitTest : public testing::Test {
 public:
  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                              BookmarkModelFactory::GetDefaultFactory());
    profile_ = builder.Build();
    model_ = BookmarkModelFactory::GetForBrowserContext(profile_.get());
    bookmarks::test::WaitForBookmarkModelToLoad(model_);

    AttachHandlerToProfile(profile_.get());
  }

  void TearDown() override {
    handler_ = nullptr;
    web_ui_.reset();
    web_contents_.reset();
    model_ = nullptr;
    profile_.reset();
  }

 protected:
  void AttachHandlerToProfile(Profile* profile) {
    handler_ = nullptr;
    web_ui_.reset();
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile, nullptr);
    web_ui_ = std::make_unique<content::TestWebUI>();
    web_ui_->set_web_contents(web_contents_.get());

    auto handler = std::make_unique<TestBookmarksMessageHandler>();
    handler_ = handler.get();
    web_ui_->AddMessageHandler(std::move(handler));
  }

  base::ListValue MakeOpenBookmarksArgs(
      base::ListValue ids,
      ui::mojom::WindowOpenDisposition disposition,
      BookmarksMessageHandler::OpenAllBookmarksContext context) {
    base::ListValue args;
    args.Append(std::move(ids));
    args.Append(static_cast<int>(disposition));
    args.Append(static_cast<int>(context));
    return args;
  }

  base::test::ScopedFeatureList scoped_feature_list_{
      switches::kSyncEnableBookmarksInTransportMode};
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<bookmarks::BookmarkModel> model_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<content::TestWebUI> web_ui_;
  raw_ptr<TestBookmarksMessageHandler> handler_ = nullptr;
};

TEST_F(BookmarksMessageHandlerUnitTest, UndoAndRedoMutation) {
  const bookmarks::BookmarkNode* node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));
  ASSERT_EQ(1U, model_->bookmark_bar_node()->children().size());

  model_->Remove(node, bookmarks::metrics::BookmarkEditSource::kUser,
                 FROM_HERE);
  ASSERT_TRUE(model_->bookmark_bar_node()->children().empty());

  web_ui_->HandleReceivedMessage("undo", base::ListValue());
  ASSERT_EQ(1U, model_->bookmark_bar_node()->children().size());
  EXPECT_EQ(u"Example", model_->bookmark_bar_node()->children()[0]->GetTitle());

  web_ui_->HandleReceivedMessage("redo", base::ListValue());
  EXPECT_TRUE(model_->bookmark_bar_node()->children().empty());
}

TEST_F(BookmarksMessageHandlerUnitTest, UndoAndRedoNoOpWhenEditDisabled) {
  const bookmarks::BookmarkNode* node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));
  model_->Remove(node, bookmarks::metrics::BookmarkEditSource::kUser,
                 FROM_HERE);
  ASSERT_TRUE(model_->bookmark_bar_node()->children().empty());

  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   false);
  web_ui_->HandleReceivedMessage("undo", base::ListValue());
  EXPECT_TRUE(model_->bookmark_bar_node()->children().empty());

  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   true);
  web_ui_->HandleReceivedMessage("undo", base::ListValue());
  ASSERT_EQ(1U, model_->bookmark_bar_node()->children().size());

  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   false);
  web_ui_->HandleReceivedMessage("redo", base::ListValue());
  EXPECT_EQ(1U, model_->bookmark_bar_node()->children().size());
}

TEST_F(BookmarksMessageHandlerUnitTest, UndoAndRedoIgnoreNonEmptyArgs) {
  const bookmarks::BookmarkNode* node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));
  model_->Remove(node, bookmarks::metrics::BookmarkEditSource::kUser,
                 FROM_HERE);
  ASSERT_TRUE(model_->bookmark_bar_node()->children().empty());

  base::ListValue non_empty_args;
  non_empty_args.Append("unexpected");
  web_ui_->HandleReceivedMessage("undo", non_empty_args);
  EXPECT_TRUE(model_->bookmark_bar_node()->children().empty());

  web_ui_->HandleReceivedMessage("undo", base::ListValue());
  ASSERT_EQ(1U, model_->bookmark_bar_node()->children().size());

  web_ui_->HandleReceivedMessage("redo", non_empty_args);
  EXPECT_EQ(1U, model_->bookmark_bar_node()->children().size());
}

TEST_F(BookmarksMessageHandlerUnitTest, UndoAndRedoNoOpOnEmptyStack) {
  EXPECT_TRUE(model_->bookmark_bar_node()->children().empty());
  web_ui_->HandleReceivedMessage("undo", base::ListValue());
  web_ui_->HandleReceivedMessage("redo", base::ListValue());
  EXPECT_TRUE(model_->bookmark_bar_node()->children().empty());
}

TEST_F(BookmarksMessageHandlerUnitTest, UndoAndRedoRedirectsOffTheRecord) {
  const bookmarks::BookmarkNode* node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Example", GURL("https://example.com/"));
  model_->Remove(node, bookmarks::metrics::BookmarkEditSource::kUser,
                 FROM_HERE);
  ASSERT_TRUE(model_->bookmark_bar_node()->children().empty());

  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  AttachHandlerToProfile(otr_profile);

  web_ui_->HandleReceivedMessage("undo", base::ListValue());
  ASSERT_EQ(1U, model_->bookmark_bar_node()->children().size());
  EXPECT_EQ(u"Example", model_->bookmark_bar_node()->children()[0]->GetTitle());

  web_ui_->HandleReceivedMessage("redo", base::ListValue());
  EXPECT_TRUE(model_->bookmark_bar_node()->children().empty());
}

TEST_F(BookmarksMessageHandlerUnitTest,
       OpenBookmarksResolvesUuidsAndForwardsDispositionAndContext) {
  model_->CreateAccountPermanentFolders();
  const bookmarks::BookmarkNode* account_node =
      model_->AddURL(model_->account_bookmark_bar_node(), 0, u"Account",
                     GURL("https://account.example.com/"));
  const bookmarks::BookmarkNode* local_node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Local", GURL("https://example.com/"));

  base::ListValue ids;
  ids.Append(account_node->uuid().AsLowercaseString());
  ids.Append(local_node->uuid().AsLowercaseString());
  ids.Append("not-a-uuid");
  ids.Append(base::Uuid::GenerateRandomV4().AsLowercaseString());
  ids.Append(42);  // Non-string list entry should be skipped.

  web_ui_->HandleReceivedMessage(
      "openBookmarks",
      MakeOpenBookmarksArgs(
          std::move(ids), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          BookmarksMessageHandler::OpenAllBookmarksContext::kInGroup));

  EXPECT_EQ(4, handler_->resolve_call_count());
  ASSERT_EQ(1U, handler_->open_calls().size());
  EXPECT_EQ(profile_.get(), handler_->open_calls()[0].profile);
  EXPECT_THAT(handler_->open_calls()[0].nodes,
              ElementsAre(account_node, local_node));
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            handler_->open_calls()[0].disposition);
  EXPECT_EQ(BookmarksMessageHandler::OpenAllBookmarksContext::kInGroup,
            handler_->open_calls()[0].context);

  handler_->ClearOpenCalls();
  base::ListValue single_id;
  single_id.Append(local_node->uuid().AsLowercaseString());
  web_ui_->HandleReceivedMessage(
      "openBookmarks",
      MakeOpenBookmarksArgs(
          std::move(single_id), ui::mojom::WindowOpenDisposition::kNewSplitView,
          BookmarksMessageHandler::OpenAllBookmarksContext::kInSplit));
  EXPECT_EQ(5, handler_->resolve_call_count());
  ASSERT_EQ(1U, handler_->open_calls().size());
  EXPECT_EQ(BookmarksMessageHandler::OpenAllBookmarksContext::kInSplit,
            handler_->open_calls()[0].context);
}

TEST_F(BookmarksMessageHandlerUnitTest, ResolveBookmarkNodeNullAndInvalid) {
  const bookmarks::BookmarkNode* local_node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Local", GURL("https://example.com/"));
  EXPECT_EQ(nullptr, handler_->ResolveBookmarkNodeForTesting(
                         nullptr, local_node->uuid().AsLowercaseString()));
  EXPECT_EQ(nullptr,
            handler_->ResolveBookmarkNodeForTesting(model_, "invalid-uuid"));
  EXPECT_EQ(local_node, handler_->ResolveBookmarkNodeForTesting(
                            model_, local_node->uuid().AsLowercaseString()));
}

TEST_F(BookmarksMessageHandlerUnitTest, OpenBookmarksRejectsInvalidArguments) {
  const bookmarks::BookmarkNode* local_node = model_->AddURL(
      model_->bookmark_bar_node(), 0, u"Local", GURL("https://example.com/"));
  const std::string valid_uuid = local_node->uuid().AsLowercaseString();

  // Too few arguments.
  {
    base::ListValue args;
    base::ListValue ids;
    ids.Append(valid_uuid);
    args.Append(std::move(ids));
    args.Append(
        static_cast<int>(ui::mojom::WindowOpenDisposition::kCurrentTab));
    web_ui_->HandleReceivedMessage("openBookmarks", args);
    EXPECT_TRUE(handler_->open_calls().empty());
  }

  // Wrong argument types (non-list ids, non-int disposition, non-int context).
  {
    base::ListValue args;
    args.Append(valid_uuid);
    args.Append(
        static_cast<int>(ui::mojom::WindowOpenDisposition::kCurrentTab));
    args.Append(0);
    web_ui_->HandleReceivedMessage("openBookmarks", args);
    EXPECT_TRUE(handler_->open_calls().empty());
  }
  {
    base::ListValue args;
    base::ListValue ids;
    ids.Append(valid_uuid);
    args.Append(std::move(ids));
    args.Append("not-an-int");
    args.Append(0);
    web_ui_->HandleReceivedMessage("openBookmarks", args);
    EXPECT_TRUE(handler_->open_calls().empty());
  }
  {
    base::ListValue args;
    base::ListValue ids;
    ids.Append(valid_uuid);
    args.Append(std::move(ids));
    args.Append(
        static_cast<int>(ui::mojom::WindowOpenDisposition::kCurrentTab));
    args.Append("not-an-int");
    web_ui_->HandleReceivedMessage("openBookmarks", args);
    EXPECT_TRUE(handler_->open_calls().empty());
  }

  // Unknown or out-of-range disposition value.
  for (int bad_disposition :
       {-1, static_cast<int>(ui::mojom::WindowOpenDisposition::kUnknown),
        9999}) {
    base::ListValue args;
    base::ListValue ids;
    ids.Append(valid_uuid);
    args.Append(std::move(ids));
    args.Append(bad_disposition);
    args.Append(0);
    web_ui_->HandleReceivedMessage("openBookmarks", args);
    EXPECT_TRUE(handler_->open_calls().empty());
  }

  // Out-of-range context value.
  for (int bad_context :
       {-1, static_cast<int>(
                BookmarksMessageHandler::OpenAllBookmarksContext::kMaxValue) +
                1}) {
    base::ListValue args;
    base::ListValue ids;
    ids.Append(valid_uuid);
    args.Append(std::move(ids));
    args.Append(
        static_cast<int>(ui::mojom::WindowOpenDisposition::kCurrentTab));
    args.Append(bad_context);
    web_ui_->HandleReceivedMessage("openBookmarks", args);
    EXPECT_TRUE(handler_->open_calls().empty());
  }

  // Empty resolved node list.
  {
    base::ListValue ids;
    ids.Append("not-a-uuid");
    web_ui_->HandleReceivedMessage(
        "openBookmarks",
        MakeOpenBookmarksArgs(
            std::move(ids), ui::mojom::WindowOpenDisposition::kCurrentTab,
            BookmarksMessageHandler::OpenAllBookmarksContext::kNone));
    EXPECT_TRUE(handler_->open_calls().empty());
  }
}

TEST_F(BookmarksMessageHandlerUnitTest, OpenBookmarksNoOpWhenModelNull) {
  // Default `TestingProfile` has no `BookmarkModel` factory installed.
  std::unique_ptr<TestingProfile> no_model_profile =
      TestingProfile::Builder().Build();
  ASSERT_EQ(nullptr,
            BookmarkModelFactory::GetForBrowserContext(no_model_profile.get()));

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(no_model_profile.get(),
                                                        nullptr);
  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents.get());
  auto handler_owner = std::make_unique<TestBookmarksMessageHandler>();
  TestBookmarksMessageHandler* handler = handler_owner.get();
  web_ui.AddMessageHandler(std::move(handler_owner));

  base::ListValue ids;
  ids.Append(base::Uuid::GenerateRandomV4().AsLowercaseString());
  web_ui.HandleReceivedMessage(
      "openBookmarks",
      MakeOpenBookmarksArgs(
          std::move(ids), ui::mojom::WindowOpenDisposition::kCurrentTab,
          BookmarksMessageHandler::OpenAllBookmarksContext::kNone));
  EXPECT_EQ(0, handler->resolve_call_count());
  EXPECT_TRUE(handler->open_calls().empty());
}

TEST_F(BookmarksMessageHandlerUnitTest, OpenBookmarksNoOpWhenModelUnloaded) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      BookmarkModelFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            // Construct without calling `Load()`, leaving `model->loaded()`
            // false.
            return std::make_unique<bookmarks::BookmarkModel>(
                std::make_unique<bookmarks::TestBookmarkClient>());
          }));
  std::unique_ptr<TestingProfile> unloaded_profile = builder.Build();
  bookmarks::BookmarkModel* unloaded_model =
      BookmarkModelFactory::GetForBrowserContext(unloaded_profile.get());
  ASSERT_TRUE(unloaded_model);
  ASSERT_FALSE(unloaded_model->loaded());

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(unloaded_profile.get(),
                                                        nullptr);
  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents.get());
  auto handler_owner = std::make_unique<TestBookmarksMessageHandler>();
  TestBookmarksMessageHandler* handler = handler_owner.get();
  web_ui.AddMessageHandler(std::move(handler_owner));

  base::ListValue ids;
  ids.Append(base::Uuid::GenerateRandomV4().AsLowercaseString());
  web_ui.HandleReceivedMessage(
      "openBookmarks",
      MakeOpenBookmarksArgs(
          std::move(ids), ui::mojom::WindowOpenDisposition::kCurrentTab,
          BookmarksMessageHandler::OpenAllBookmarksContext::kNone));
  EXPECT_EQ(0, handler->resolve_call_count());
  EXPECT_TRUE(handler->open_calls().empty());
}

TEST_F(BookmarksMessageHandlerUnitTest,
       PrefFlipDispatchesVirtuallyAndAllowDisallowAllowReentry) {
  auto send_get_can_edit = [&](const std::string& callback_id) {
    base::ListValue args;
    args.Append(callback_id);
    web_ui_->HandleReceivedMessage("getCanEditBookmarks", args);
  };

  send_get_can_edit("cb-1");
  web_ui_->ClearTrackedCalls();
  EXPECT_EQ(0, handler_->update_can_edit_count());

  // Flipping `kEditBookmarksEnabled` dispatches virtually to the subclass
  // override and fires `"can-edit-bookmarks-changed"` exactly once.
  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   false);
  EXPECT_EQ(1, handler_->update_can_edit_count());
  ASSERT_EQ(1U, web_ui_->call_data().size());
  EXPECT_EQ("cr.webUIListenerCallback",
            web_ui_->call_data()[0]->function_name());
  EXPECT_EQ("can-edit-bookmarks-changed",
            web_ui_->call_data()[0]->arg1()->GetString());
  EXPECT_FALSE(web_ui_->call_data()[0]->arg2()->GetBool());

  // Disallowing JavaScript removes pref observers.
  handler_->DisallowJavascript();
  web_ui_->ClearTrackedCalls();
  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   true);
  EXPECT_EQ(1, handler_->update_can_edit_count());
  EXPECT_TRUE(web_ui_->call_data().empty());

  // Re-allowing JavaScript re-initializes the registrar without duplicating
  // notifications.
  send_get_can_edit("cb-2");
  web_ui_->ClearTrackedCalls();
  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   false);
  EXPECT_EQ(2, handler_->update_can_edit_count());
  ASSERT_EQ(1U, web_ui_->call_data().size());
  EXPECT_EQ("can-edit-bookmarks-changed",
            web_ui_->call_data()[0]->arg1()->GetString());
  EXPECT_FALSE(web_ui_->call_data()[0]->arg2()->GetBool());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(BookmarksMessageHandlerUnitTest,
       DesktopPrefFlipDispatchesVirtuallyAndAllowDisallowAllowReentry) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents.get());
  auto handler_owner = std::make_unique<BookmarksMessageHandlerDesktop>();
  BookmarksMessageHandlerDesktop* desktop_handler = handler_owner.get();
  web_ui.AddMessageHandler(std::move(handler_owner));

  auto count_listener_calls = [&](std::string_view event_name) {
    int count = 0;
    for (const auto& call : web_ui.call_data()) {
      if (call->function_name() == "cr.webUIListenerCallback" && call->arg1() &&
          call->arg1()->is_string() &&
          call->arg1()->GetString() == event_name) {
        ++count;
      }
    }
    return count;
  };

  auto send_get_can_edit = [&](const std::string& callback_id) {
    base::ListValue args;
    args.Append(callback_id);
    web_ui.HandleReceivedMessage("getCanEditBookmarks", args);
  };

  // Initial allow registers both base and desktop pref registrars.
  send_get_can_edit("cb-1");
  web_ui.ClearTrackedCalls();

  // Flipping `kEditBookmarksEnabled` dispatches virtually from the base
  // registrar to `BookmarksMessageHandlerDesktop::UpdateCanEditBookmarks()`,
  // emitting both `"can-edit-bookmarks-changed"` and `"promo-data-updated"`
  // exactly once.
  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   false);
  EXPECT_EQ(1, count_listener_calls("can-edit-bookmarks-changed"));
  EXPECT_EQ(1, count_listener_calls("promo-data-updated"));

  // Disallow removes both registrars and observations.
  desktop_handler->DisallowJavascript();
  web_ui.ClearTrackedCalls();
  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   true);
  EXPECT_TRUE(web_ui.call_data().empty());

  // Re-allow cleanly re-initializes both registrars without duplicate firing.
  send_get_can_edit("cb-2");
  web_ui.ClearTrackedCalls();
  profile_->GetPrefs()->SetBoolean(bookmarks::prefs::kEditBookmarksEnabled,
                                   false);
  EXPECT_EQ(1, count_listener_calls("can-edit-bookmarks-changed"));
  EXPECT_EQ(1, count_listener_calls("promo-data-updated"));
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
