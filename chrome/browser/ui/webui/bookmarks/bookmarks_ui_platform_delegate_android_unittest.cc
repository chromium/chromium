// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_platform_delegate.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_android_test_helpers.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/test_web_ui_data_source.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace {

// Tracks message callback registrations so tests can verify callbacks like
// `observeManagedUI` are explicitly registered rather than silently unhandled.
class ObservingTestWebUI : public content::TestWebUI {
 public:
  void RegisterMessageCallback(std::string_view message,
                               MessageCallback callback) override {
    registered_messages_.emplace(message);
    content::TestWebUI::RegisterMessageCallback(message, std::move(callback));
  }

  bool HasRegisteredMessageCallback(std::string_view message) const {
    return registered_messages_.contains(message);
  }

 private:
  base::flat_set<std::string> registered_messages_;
};

class BookmarksUIPlatformDelegateAndroidWebUITest : public ::testing::Test {
 protected:
  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(BookmarkModelFactory::GetInstance(),
                              BookmarkModelFactory::GetDefaultFactory());
    builder.AddTestingFactory(
        ManagedBookmarkServiceFactory::GetInstance(),
        ManagedBookmarkServiceFactory::GetDefaultFactory());
    profile_ = builder.Build();
    bookmarks::BookmarkModel* model =
        BookmarkModelFactory::GetForBrowserContext(profile_.get());
    bookmarks::test::WaitForBookmarkModelToLoad(model);
    bookmark_ = model->AddURL(model->bookmark_bar_node(), 0, u"Example",
                              GURL("https://example.com/"));
  }

  void TearDown() override {
    bookmark_ = nullptr;
    profile_.reset();
  }

  // Verifies the full Android `BookmarksUIConfig` / `BookmarksUI` lifecycle
  // (`CreateWebUIController()`, `InitializeHandlers()`, and `BindInterface()`)
  // for `target_profile`.
  void VerifyBookmarksUILifecycle(Profile* target_profile) {
    BookmarksUIConfig config;
    ASSERT_TRUE(config.IsWebUIEnabled(target_profile));

    bookmarks::RecordingWebContentsDelegate delegate;
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(target_profile,
                                                          nullptr);
    web_contents->SetDelegate(&delegate);

    ObservingTestWebUI web_ui;
    web_ui.set_web_contents(web_contents.get());

    std::unique_ptr<content::WebUIController> controller =
        config.CreateWebUIController(&web_ui,
                                     GURL(chrome::kChromeUIBookmarksURL));
    ASSERT_NE(controller, nullptr);
    auto* bookmarks_ui = controller->GetAs<BookmarksUI>();
    ASSERT_NE(bookmarks_ui, nullptr);

    // `InitializeHandlers()` registers a no-op `observeManagedUI` handler.
    EXPECT_TRUE(web_ui.HasRegisteredMessageCallback("observeManagedUI"));
    web_ui.HandleReceivedMessage("observeManagedUI", base::ListValue());
    EXPECT_TRUE(web_ui.call_data().empty());

    // `InitializeHandlers()` installs `BookmarksMessageHandlerAndroid`, which
    // resolves stringified legacy numeric IDs on `openBookmarks`.
    base::ListValue id_list;
    id_list.Append(base::NumberToString(bookmark_->id()));
    base::ListValue open_args;
    open_args.Append(std::move(id_list));
    open_args.Append(
        static_cast<int>(ui::mojom::WindowOpenDisposition::kNewForegroundTab));
    open_args.Append(static_cast<int>(
        BookmarksMessageHandler::OpenAllBookmarksContext::kNone));
    web_ui.HandleReceivedMessage("openBookmarks", open_args);
    ASSERT_EQ(1u, delegate.opened_urls().size());
    EXPECT_EQ(GURL("https://example.com/"), delegate.opened_urls()[0].url);
    EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
              delegate.opened_urls()[0].disposition);

    // `BindInterface()` binds `BookmarksService` via `BookmarksServiceHost`.
    mojo::Remote<bookmarks_api::mojom::BookmarksService> remote;
    bookmarks_ui->BindInterface(remote.BindNewPipeAndPassReceiver());
    base::test::TestFuture<
        bookmarks_api::mojom::BookmarksService::GetBookmarksResult>
        future;
    remote->GetBookmarks(future.GetCallback());
    EXPECT_TRUE(future.Get().has_value());

    controller.reset();
    web_ui.set_web_contents(nullptr);
  }

  base::test::ScopedFeatureList feature_list_{
      chrome::android::kUseWebUiBookmarksAndroid};
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<const bookmarks::BookmarkNode> bookmark_ = nullptr;
};

TEST(BookmarksUIPlatformDelegateAndroidTest,
     IsWebUIEnabled_DisabledByFeatureFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      chrome::android::kUseWebUiBookmarksAndroid);

  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  EXPECT_FALSE(BookmarksUIPlatformDelegate::IsWebUIEnabled(profile.get()));
  EXPECT_FALSE(BookmarksUIPlatformDelegate::IsWebUIEnabled(otr_profile));
}

TEST(BookmarksUIPlatformDelegateAndroidTest,
     IsWebUIEnabled_EnabledByFeatureFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(chrome::android::kUseWebUiBookmarksAndroid);

  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();

  EXPECT_TRUE(BookmarksUIPlatformDelegate::IsWebUIEnabled(profile.get()));
  EXPECT_TRUE(BookmarksUIPlatformDelegate::IsWebUIEnabled(otr_profile));
  EXPECT_FALSE(
      BookmarksUIPlatformDelegate::IsWebUIEnabled(guest_profile.get()));
  EXPECT_FALSE(BookmarksUIPlatformDelegate::IsWebUIEnabled(nullptr));
}

TEST_F(BookmarksUIPlatformDelegateAndroidWebUITest, PopulateDataSource) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents.get());

  auto delegate = BookmarksUIPlatformDelegate::Create(&web_ui);
  auto source =
      content::TestWebUIDataSource::Create(chrome::kChromeUIBookmarksHost);
  delegate->PopulateDataSource(source->GetWebUIDataSource());

  const base::DictValue& strings = source->GetLocalizedStrings();
  EXPECT_EQ(strings.FindStr("managedByIcon"), "");
  EXPECT_EQ(strings.FindBool("isManaged"), false);
  EXPECT_EQ(strings.FindStr("uploadBookmarkButtonTitle"), "");
  EXPECT_EQ(strings.FindBool("canUseClipboard"), false);
  EXPECT_EQ(strings.FindBool("canOpenInSplitView"), false);
  EXPECT_EQ(strings.FindBool("canSortBookmarks"), false);
  EXPECT_EQ(strings.FindBool("canImportExportBookmarks"), false);
}

TEST_F(BookmarksUIPlatformDelegateAndroidWebUITest, RegularProfileLifecycle) {
  VerifyBookmarksUILifecycle(profile_.get());
}

TEST_F(BookmarksUIPlatformDelegateAndroidWebUITest,
       OffTheRecordProfileLifecycle) {
  VerifyBookmarksUILifecycle(
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true));
}

}  // namespace
