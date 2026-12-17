// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"

#include <memory>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/test_omnibox_popup_view.h"
#include "chrome/browser/ui/webui/cr_components/composebox/composebox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/full_webui_omnibox_layout_helper.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_context.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager_factory.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_layout_css_helper.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/input_state_model.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/fake_autocomplete_controller.h"
#include "components/omnibox/browser/fake_autocomplete_provider.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/content_features.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/test_web_ui_data_source.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/loader/local_resource_loader_config.mojom.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/test/test_layout_provider.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

class MockSearchboxHandlerDelegate : public SearchboxHandler::Delegate {
 public:
  MOCK_METHOD(void,
              OnEmbeddedPermissionDialogChanged,
              (bool is_showing, const gfx::Size& prompt_size),
              (override));
  MOCK_METHOD(OmniboxController*, GetOmniboxController, (), (override));
};

// Counts the notifications that the popup's handler is ready.
class ReadyCountingPopupView : public TestOmniboxPopupView {
 public:
  // OmniboxPopupView:
  void OnPopupHandlerReady() override { ++ready_count_; }

  int ready_count() const { return ready_count_; }

 private:
  int ready_count_ = 0;
};

// Stands in for a classic or full popup page that gets its handlers from the
// browser.
class FakePopupSessionClient
    : public omnibox_popup::mojom::WindowSessionClient {
 public:
  mojo::PendingRemote<omnibox_popup::mojom::WindowSessionClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }
  void Disconnect() { receiver_.reset(); }
  void set_auto_reply(bool auto_reply) { auto_reply_ = auto_reply; }
  bool has_pending_reply() const { return !pending_reply_.is_null(); }
  void Reply() {
    ASSERT_TRUE(pending_reply_);
    std::move(pending_reply_).Run();
  }

  // omnibox_popup::mojom::WindowSessionClient:
  void BindWindowSession(
      mojo::PendingRemote<searchbox::mojom::PageHandler> searchbox_handler,
      mojo::PendingReceiver<searchbox::mojom::Page> searchbox_page,
      mojo::PendingRemote<omnibox_popup::mojom::PageHandler> popup_handler,
      mojo::PendingReceiver<omnibox_popup::mojom::Page> popup_page,
      BindWindowSessionCallback callback) override {
    ++session_count_;
    searchbox_handler_.reset();
    searchbox_handler_.Bind(std::move(searchbox_handler));
    searchbox_page_.receiver_.reset();
    searchbox_page_.receiver_.Bind(std::move(searchbox_page));
    popup_handler_.reset();
    popup_handler_.Bind(std::move(popup_handler));
    popup_page_ = std::move(popup_page);
    if (auto_reply_) {
      std::move(callback).Run();
    } else {
      pending_reply_ = std::move(callback);
    }
  }

  int session_count() const { return session_count_; }
  mojo::Remote<searchbox::mojom::PageHandler>& searchbox_handler() {
    return searchbox_handler_;
  }
  MockSearchboxPage& searchbox_page() { return searchbox_page_; }
  mojo::Remote<omnibox_popup::mojom::PageHandler>& popup_handler() {
    return popup_handler_;
  }

 private:
  int session_count_ = 0;
  bool auto_reply_ = true;
  BindWindowSessionCallback pending_reply_;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler_;
  testing::NiceMock<MockSearchboxPage> searchbox_page_;
  mojo::Remote<omnibox_popup::mojom::PageHandler> popup_handler_;
  mojo::PendingReceiver<omnibox_popup::mojom::Page> popup_page_;
  mojo::Receiver<omnibox_popup::mojom::WindowSessionClient> receiver_{this};
};

// Stands in for an AIM popup page that gets its handlers from the browser.
class FakeAimSessionClient
    : public omnibox_popup_aim::mojom::WindowSessionClient {
 public:
  mojo::PendingRemote<omnibox_popup_aim::mojom::WindowSessionClient>
  BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // omnibox_popup_aim::mojom::WindowSessionClient:
  void BindWindowSession(
      mojo::PendingRemote<omnibox_popup_aim::mojom::PageHandler> aim_handler,
      mojo::PendingReceiver<omnibox_popup_aim::mojom::Page> aim_page,
      mojo::PendingRemote<composebox::mojom::PageHandler> composebox_handler,
      mojo::PendingRemote<searchbox::mojom::PageHandler> searchbox_handler,
      mojo::PendingReceiver<searchbox::mojom::Page> searchbox_page) override {
    ++session_count_;
    aim_handler_.reset();
    aim_handler_.Bind(std::move(aim_handler));
    aim_page_ = std::move(aim_page);
    composebox_handler_.reset();
    composebox_handler_.Bind(std::move(composebox_handler));
    searchbox_handler_.reset();
    searchbox_handler_.Bind(std::move(searchbox_handler));
    searchbox_page_ = std::move(searchbox_page);
  }

  int session_count() const { return session_count_; }
  mojo::Remote<omnibox_popup_aim::mojom::PageHandler>& aim_handler() {
    return aim_handler_;
  }
  mojo::Remote<composebox::mojom::PageHandler>& composebox_handler() {
    return composebox_handler_;
  }
  mojo::Remote<searchbox::mojom::PageHandler>& searchbox_handler() {
    return searchbox_handler_;
  }

 private:
  int session_count_ = 0;
  mojo::Remote<omnibox_popup_aim::mojom::PageHandler> aim_handler_;
  mojo::PendingReceiver<omnibox_popup_aim::mojom::Page> aim_page_;
  mojo::Remote<composebox::mojom::PageHandler> composebox_handler_;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler_;
  mojo::PendingReceiver<searchbox::mojom::Page> searchbox_page_;
  mojo::Receiver<omnibox_popup_aim::mojom::WindowSessionClient> receiver_{this};
};

}  // namespace

class OmniboxPopupUITest : public ChromeRenderViewHostTestHarness {
 public:
  OmniboxPopupUITest() = default;
  ~OmniboxPopupUITest() override = default;

  void SetUp() override { ChromeRenderViewHostTestHarness::SetUp(); }

 private:
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
};

TEST_F(OmniboxPopupUITest, SafeWithNullContextualSearchService) {
  // Force ContextualSearchService to be null.
  ContextualSearchServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating(
                     [](content::BrowserContext* context)
                         -> std::unique_ptr<KeyedService> { return nullptr; }));

  EXPECT_EQ(ContextualSearchServiceFactory::GetForProfile(profile()), nullptr);

  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_omnibox_controller(omnibox_controller.get());

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents());

  auto omnibox_popup_ui = std::make_unique<OmniboxPopupUI>(&web_ui);
  EXPECT_EQ(OmniboxPopupUI::GetProfileLoadTimeData(profile()).FindBool(
                "composeboxContextDragAndDropEnabled"),
            false);

  mojo::PendingReceiver<composebox::mojom::PageHandler> pending_page_handler;
  mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page;
  mojo::PendingReceiver<searchbox::mojom::PageHandler>
      pending_searchbox_handler;

  {
    auto pipe_handler = mojo::MessagePipe();
    pending_page_handler =
        mojo::PendingReceiver<composebox::mojom::PageHandler>(
            std::move(pipe_handler.handle0));
  }

  {
    auto pipe_sb_page = mojo::MessagePipe();
    pending_searchbox_page = mojo::PendingRemote<searchbox::mojom::Page>(
        std::move(pipe_sb_page.handle0), 0);
  }

  {
    auto pipe_sb_handler = mojo::MessagePipe();
    pending_searchbox_handler =
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(
            std::move(pipe_sb_handler.handle0));
  }

  omnibox_popup_ui->CreatePageHandler(std::move(pending_page_handler),
                                      std::move(pending_searchbox_page),
                                      std::move(pending_searchbox_handler));

  mojo::PendingRemote<omnibox_popup::mojom::Page> pending_popup_page;
  mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>
      pending_popup_handler;

  {
    auto pipe_popup_page = mojo::MessagePipe();
    pending_popup_page = mojo::PendingRemote<omnibox_popup::mojom::Page>(
        std::move(pipe_popup_page.handle0), 0);
  }

  {
    auto pipe_popup_handler = mojo::MessagePipe();
    pending_popup_handler =
        mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(
            std::move(pipe_popup_handler.handle0));
  }

  omnibox_popup_ui->CreatePageHandler(std::move(pending_popup_page),
                                      std::move(pending_popup_handler));

  EXPECT_NE(omnibox_popup_ui->popup_handler(), nullptr);

  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_omnibox_controller(nullptr);
}

// The page creates the composebox handler after the popup was attached to a
// window, so the handler reads that window's delegate when it is created.
TEST_F(OmniboxPopupUITest, ComposeboxHandlerUsesWindowSearchboxDelegate) {
  auto omnibox_controller = std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>());
  testing::StrictMock<MockSearchboxHandlerDelegate> delegate;
  OmniboxPopupUI::AttachToWindow(
      web_contents(), {.omnibox_controller = omnibox_controller.get(),
                       .searchbox_delegate = &delegate});
  auto* helper = OmniboxPopupWebContentsHelper::FromWebContents(web_contents());
  ASSERT_TRUE(helper);
  EXPECT_EQ(helper->get_omnibox_controller(), omnibox_controller.get());

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents());
  auto omnibox_popup_ui = std::make_unique<OmniboxPopupUI>(&web_ui);
  mojo::PendingRemote<composebox::mojom::PageHandler> composebox_handler;
  mojo::PendingReceiver<searchbox::mojom::Page> searchbox_page;
  mojo::PendingRemote<searchbox::mojom::PageHandler> searchbox_handler;
  omnibox_popup_ui->CreatePageHandler(
      composebox_handler.InitWithNewPipeAndPassReceiver(),
      searchbox_page.InitWithNewPipeAndPassRemote(),
      searchbox_handler.InitWithNewPipeAndPassReceiver());
  ASSERT_TRUE(omnibox_popup_ui->composebox_handler());

  EXPECT_CALL(delegate, OnEmbeddedPermissionDialogChanged(true, gfx::Size()));
  omnibox_popup_ui->composebox_handler()->OnPermissionPromptChanged(
      true, gfx::Size());

  omnibox_popup_ui.reset();
  OmniboxPopupUI::DetachFromWindow(web_contents());
  EXPECT_FALSE(helper->get_omnibox_controller());
  EXPECT_FALSE(helper->searchbox_delegate());
}

// Tests a popup page that gets its handlers through a `WindowSessionClient`.
class OmniboxPopupUIWindowSessionTest : public OmniboxPopupUITest {
 public:
  OmniboxPopupUIWindowSessionTest() {
    feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxPopup,
         omnibox::internal::kWebUIOmniboxAimPopup,
         omnibox::kOmniboxWebUIPopupShareAcrossWindows},
        {});
  }

  void SetUp() override {
    OmniboxPopupUITest::SetUp();
    omnibox_controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
    omnibox_controller_->edit_model()->set_popup_view(&popup_view_);
    other_omnibox_controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
    other_omnibox_controller_->edit_model()->set_popup_view(&other_popup_view_);
    // Creates the `OmniboxPopupUI` that `AttachToWindow()` looks up.
    NavigateAndCommit(GURL(chrome::kChromeUIOmniboxPopupURL));
  }

 protected:
  // ChromeRenderViewHostTestHarness:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    // The handlers read both to send autocomplete results to the page.
    return {
        TestingProfile::TestingFactory{
            BookmarkModelFactory::GetInstance(),
            BookmarkModelFactory::GetDefaultFactory()},
        TestingProfile::TestingFactory{
            TemplateURLServiceFactory::GetInstance(),
            base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor)}};
  }

  OmniboxPopupUI* popup_ui() {
    return web_contents()->GetWebUI()->GetController()->GetAs<OmniboxPopupUI>();
  }

  void AttachToWindow(OmniboxController* omnibox_controller) {
    OmniboxPopupUI::AttachToWindow(web_contents(),
                                   {.omnibox_controller = omnibox_controller});
  }

  // Gives `omnibox_controller_` one autocomplete match.
  void SetAutocompleteResult() {
    auto autocomplete_controller =
        std::make_unique<FakeAutocompleteController>(nullptr);
    AutocompleteMatch match;
    match.provider = &autocomplete_controller->GetFakeProvider();
    match.destination_url = GURL("https://www.example.com/");
    autocomplete_controller->published_result_.AppendMatches({match});
    omnibox_controller_->SetAutocompleteControllerForTesting(
        std::move(autocomplete_controller));
  }

  // Stand in for the popup views and omniboxes of two browser windows. They
  // outlive the handlers, which go away with the `WebContents` in
  // `TearDown()`.
  ReadyCountingPopupView popup_view_;
  ReadyCountingPopupView other_popup_view_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<OmniboxController> other_omnibox_controller_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// A client gets the handlers for the window that embeds the popup when it
// connects.
TEST_F(OmniboxPopupUIWindowSessionTest, ConnectedClientGetsHandlers) {
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;

  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  EXPECT_TRUE(popup_ui()->omnibox_handler());
  EXPECT_TRUE(popup_ui()->popup_handler());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  EXPECT_TRUE(client.searchbox_handler().is_connected());
  EXPECT_TRUE(client.popup_handler().is_connected());
}

// A client that connects while no window embeds the popup gets its handlers
// once a window does.
TEST_F(OmniboxPopupUIWindowSessionTest, DetachedClientGetsHandlersOnAttach) {
  FakePopupSessionClient client;
  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  EXPECT_FALSE(popup_ui()->omnibox_handler());
  EXPECT_FALSE(popup_ui()->popup_handler());

  AttachToWindow(omnibox_controller_.get());

  EXPECT_TRUE(popup_ui()->omnibox_handler());
  EXPECT_TRUE(popup_ui()->popup_handler());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  EXPECT_TRUE(client.searchbox_handler().is_connected());
}

// Leaving a window destroys the handlers and the contextual session, which
// closes the page's pipes. The next window gets new handlers.
TEST_F(OmniboxPopupUIWindowSessionTest, MoveReplacesHandlers) {
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  ASSERT_TRUE(popup_ui()->GetOrCreateContextualSessionHandle());

  OmniboxPopupUI::DetachFromWindow(web_contents());

  EXPECT_FALSE(popup_ui()->omnibox_handler());
  EXPECT_FALSE(popup_ui()->popup_handler());
  EXPECT_FALSE(popup_ui()->HasContextualSessionHandleForTesting());
  client.searchbox_handler().FlushForTesting();
  client.popup_handler().FlushForTesting();
  EXPECT_FALSE(client.searchbox_handler().is_connected());
  EXPECT_FALSE(client.popup_handler().is_connected());

  AttachToWindow(other_omnibox_controller_.get());

  EXPECT_TRUE(popup_ui()->omnibox_handler());
  EXPECT_TRUE(popup_ui()->popup_handler());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 2; }));
  EXPECT_TRUE(client.searchbox_handler().is_connected());
  EXPECT_TRUE(client.popup_handler().is_connected());
}

// A page in a tab that moves to another window attaches to it without
// detaching first. The handlers and the contextual session of the previous
// window still go away.
TEST_F(OmniboxPopupUIWindowSessionTest, AttachWithoutDetachReplacesHandlers) {
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  const base::UnguessableToken session_id =
      popup_ui()->GetOrCreateContextualSessionHandle()->session_id();
  mojo::Remote<searchbox::mojom::PageHandler> old_searchbox_handler =
      std::move(client.searchbox_handler());

  AttachToWindow(other_omnibox_controller_.get());

  EXPECT_NE(popup_ui()->GetOrCreateContextualSessionHandle()->session_id(),
            session_id);
  old_searchbox_handler.FlushForTesting();
  EXPECT_FALSE(old_searchbox_handler.is_connected());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 2; }));
  EXPECT_TRUE(client.searchbox_handler().is_connected());
}

// The popup view learns that the handler is ready only once the page replies
// to `BindWindowSession()`, both on initial connect and after a move.
TEST_F(OmniboxPopupUIWindowSessionTest, NotifiesPopupViewOnSessionReply) {
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  client.set_auto_reply(false);

  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(popup_ui()->popup_handler());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.has_pending_reply(); }));
  EXPECT_FALSE(popup_ui()->is_popup_handler_ready());
  EXPECT_EQ(popup_view_.ready_count(), 0);

  client.Reply();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_ui()->is_popup_handler_ready(); }));
  EXPECT_EQ(popup_view_.ready_count(), 1);

  OmniboxPopupUI::DetachFromWindow(web_contents());
  EXPECT_FALSE(popup_ui()->is_popup_handler_ready());
  AttachToWindow(other_omnibox_controller_.get());
  ASSERT_TRUE(popup_ui()->popup_handler());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.has_pending_reply(); }));
  EXPECT_FALSE(popup_ui()->is_popup_handler_ready());
  EXPECT_EQ(other_popup_view_.ready_count(), 0);

  client.Reply();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_ui()->is_popup_handler_ready(); }));
  EXPECT_EQ(popup_view_.ready_count(), 1);
  EXPECT_EQ(other_popup_view_.ready_count(), 1);
}

// A stale `BindWindowSession()` reply from before a detach does not mark the
// popup ready or notify the old window's popup view.
TEST_F(OmniboxPopupUIWindowSessionTest,
       DetachBeforeReplyDropsReadyNotification) {
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  client.set_auto_reply(false);

  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.has_pending_reply(); }));

  OmniboxPopupUI::DetachFromWindow(web_contents());
  client.Reply();
  AttachToWindow(other_omnibox_controller_.get());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.has_pending_reply(); }));
  EXPECT_EQ(popup_view_.ready_count(), 0);
  EXPECT_FALSE(popup_ui()->is_popup_handler_ready());

  client.Reply();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return popup_ui()->is_popup_handler_ready(); }));
  EXPECT_EQ(popup_view_.ready_count(), 0);
  EXPECT_EQ(other_popup_view_.ready_count(), 1);
}

// The page gets the results of a window whose popup is opening once.
TEST_F(OmniboxPopupUIWindowSessionTest, SendsResultsToNewPageOnce) {
  SetAutocompleteResult();
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  EXPECT_CALL(client.searchbox_page(), AutocompleteResultChanged(testing::_))
      .Times(1);

  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  client.searchbox_page().FlushForTesting();
}

// A client that disconnects loses its handlers and gets no more.
TEST_F(OmniboxPopupUIWindowSessionTest, DisconnectedClientLosesHandlers) {
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  ASSERT_TRUE(popup_ui()->omnibox_handler());

  client.Disconnect();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !popup_ui()->HasWindowSessionClientForTesting(); }));

  EXPECT_FALSE(popup_ui()->omnibox_handler());
  EXPECT_FALSE(popup_ui()->popup_handler());

  OmniboxPopupUI::DetachFromWindow(web_contents());
  AttachToWindow(other_omnibox_controller_.get());

  EXPECT_FALSE(popup_ui()->omnibox_handler());
  EXPECT_FALSE(popup_ui()->popup_handler());
}

// A page connects one client.
TEST_F(OmniboxPopupUIWindowSessionTest, RejectsSecondClient) {
  mojo::Remote<omnibox_popup::mojom::PageHandlerFactory> factory;
  popup_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  FakePopupSessionClient client;
  FakePopupSessionClient second_client;
  mojo::test::BadMessageObserver bad_message_observer;

  factory->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  factory->ConnectWindowSessionClient(second_client.BindNewPipeAndPassRemote());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "The page already has handlers");
}

// A page either creates its handlers or connects a client.
TEST_F(OmniboxPopupUIWindowSessionTest, RejectsClientOfPageWithHandlers) {
  AttachToWindow(omnibox_controller_.get());
  mojo::Remote<omnibox_popup::mojom::PageHandlerFactory> factory;
  popup_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  mojo::PendingRemote<omnibox_popup::mojom::Page> page;
  mojo::Remote<omnibox_popup::mojom::PageHandler> handler;
  std::ignore = page.InitWithNewPipeAndPassReceiver();
  FakePopupSessionClient client;
  mojo::test::BadMessageObserver bad_message_observer;

  factory->CreatePageHandler(std::move(page),
                             handler.BindNewPipeAndPassReceiver());
  factory->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "The page already has handlers");
}

TEST_F(OmniboxPopupUIWindowSessionTest, RejectsCreatePageHandlerWithClient) {
  AttachToWindow(omnibox_controller_.get());
  mojo::Remote<omnibox_popup::mojom::PageHandlerFactory> factory;
  popup_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  mojo::PendingRemote<omnibox_popup::mojom::Page> page;
  mojo::Remote<omnibox_popup::mojom::PageHandler> handler;
  std::ignore = page.InitWithNewPipeAndPassReceiver();
  FakePopupSessionClient client;
  mojo::test::BadMessageObserver bad_message_observer;

  factory->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  factory->CreatePageHandler(std::move(page),
                             handler.BindNewPipeAndPassReceiver());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "The page has a WindowSessionClient");
}

// The AIM popup's handlers are only for the AIM popup's page.
TEST_F(OmniboxPopupUIWindowSessionTest, RejectsAimClientOfPopupPage) {
  mojo::Remote<omnibox_popup_aim::mojom::PageHandlerFactory> factory;
  popup_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  FakeAimSessionClient client;
  mojo::test::BadMessageObserver bad_message_observer;

  factory->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "WindowSessionClient of another popup page");
}

// The AIM popup page gets its own handlers the same way.
TEST_F(OmniboxPopupUIWindowSessionTest, MoveReplacesAimHandlers) {
  NavigateAndCommit(GURL(chrome::kChromeUIOmniboxPopupAimURL));
  AttachToWindow(omnibox_controller_.get());
  FakeAimSessionClient client;
  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  EXPECT_TRUE(popup_ui()->popup_aim_handler());
  EXPECT_TRUE(popup_ui()->composebox_handler());
  EXPECT_TRUE(client.searchbox_handler().is_connected());
  ASSERT_TRUE(popup_ui()->GetOrCreateContextualSessionHandle());

  OmniboxPopupUI::DetachFromWindow(web_contents());

  EXPECT_FALSE(popup_ui()->popup_aim_handler());
  EXPECT_FALSE(popup_ui()->composebox_handler());
  EXPECT_FALSE(popup_ui()->HasContextualSessionHandleForTesting());
  client.aim_handler().FlushForTesting();
  client.composebox_handler().FlushForTesting();
  client.searchbox_handler().FlushForTesting();
  EXPECT_FALSE(client.aim_handler().is_connected());
  EXPECT_FALSE(client.composebox_handler().is_connected());
  EXPECT_FALSE(client.searchbox_handler().is_connected());

  AttachToWindow(other_omnibox_controller_.get());

  EXPECT_TRUE(popup_ui()->popup_aim_handler());
  EXPECT_TRUE(popup_ui()->composebox_handler());
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 2; }));
  EXPECT_TRUE(client.aim_handler().is_connected());
  EXPECT_TRUE(client.composebox_handler().is_connected());
  EXPECT_TRUE(client.searchbox_handler().is_connected());
}

// Tests the AIM popup's `WindowSessionClient` without the AIM popup.
class OmniboxPopupUIWindowSessionWithoutAimTest
    : public OmniboxPopupUIWindowSessionTest {
 public:
  OmniboxPopupUIWindowSessionWithoutAimTest() {
    aim_feature_list_.InitAndDisableFeature(
        omnibox::internal::kWebUIOmniboxAimPopup);
  }

 private:
  base::test::ScopedFeatureList aim_feature_list_;
};

// The composebox handler is only for the AIM popup, so a client for it gets
// no handlers.
TEST_F(OmniboxPopupUIWindowSessionWithoutAimTest, AimClientGetsNoHandlers) {
  NavigateAndCommit(GURL(chrome::kChromeUIOmniboxPopupAimURL));
  AttachToWindow(omnibox_controller_.get());
  FakeAimSessionClient client;

  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  EXPECT_FALSE(popup_ui()->popup_aim_handler());
  EXPECT_FALSE(popup_ui()->composebox_handler());
}

// Tests a `WindowSessionClient` when the handler doesn't send the results at
// startup.
class OmniboxPopupUIWindowSessionWithoutStartupShowTest
    : public OmniboxPopupUIWindowSessionTest {
 public:
  OmniboxPopupUIWindowSessionWithoutStartupShowTest() {
    startup_show_feature_list_.InitAndDisableFeature(
        omnibox::kOmniboxWebUIPopupStabilizeStartupShow);
  }

 private:
  base::test::ScopedFeatureList startup_show_feature_list_;
};

TEST_F(OmniboxPopupUIWindowSessionWithoutStartupShowTest,
       SendsResultsToNewPageOnce) {
  SetAutocompleteResult();
  AttachToWindow(omnibox_controller_.get());
  FakePopupSessionClient client;
  EXPECT_CALL(client.searchbox_page(), AutocompleteResultChanged(testing::_))
      .Times(1);

  popup_ui()->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return client.session_count() == 1; }));
  client.searchbox_page().FlushForTesting();
}

// Tests a `WindowSessionClient` when windows don't share popups.
class OmniboxPopupUIWindowSessionWithoutSharingTest
    : public OmniboxPopupUIWindowSessionTest {
 public:
  OmniboxPopupUIWindowSessionWithoutSharingTest() {
    sharing_feature_list_.InitAndDisableFeature(
        omnibox::kOmniboxWebUIPopupShareAcrossWindows);
  }

 private:
  base::test::ScopedFeatureList sharing_feature_list_;
};

// Only pages of shared popups connect a client.
TEST_F(OmniboxPopupUIWindowSessionWithoutSharingTest, RejectsClient) {
  mojo::Remote<omnibox_popup::mojom::PageHandlerFactory> factory;
  popup_ui()->BindInterface(factory.BindNewPipeAndPassReceiver());
  FakePopupSessionClient client;
  mojo::test::BadMessageObserver bad_message_observer;

  factory->ConnectWindowSessionClient(client.BindNewPipeAndPassRemote());

  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "The popup is not shared across windows");
}

// Detaching a page without a `WindowSessionClient` resets its handlers and
// contextual session instead of rebinding them in place on reattach.
TEST_F(OmniboxPopupUIWindowSessionWithoutSharingTest,
       DetachResetsHandlersWithoutClient) {
  AttachToWindow(omnibox_controller_.get());
  mojo::PendingRemote<searchbox::mojom::Page> searchbox_page;
  mojo::Remote<searchbox::mojom::PageHandler> searchbox_handler;
  std::ignore = searchbox_page.InitWithNewPipeAndPassReceiver();
  popup_ui()->CreatePageHandler(std::move(searchbox_page),
                                searchbox_handler.BindNewPipeAndPassReceiver());
  mojo::PendingRemote<omnibox_popup::mojom::Page> popup_page;
  mojo::Remote<omnibox_popup::mojom::PageHandler> popup_handler;
  std::ignore = popup_page.InitWithNewPipeAndPassReceiver();
  popup_ui()->CreatePageHandler(std::move(popup_page),
                                popup_handler.BindNewPipeAndPassReceiver());
  ASSERT_TRUE(popup_ui()->omnibox_handler());
  ASSERT_TRUE(popup_ui()->popup_handler());
  ASSERT_TRUE(popup_ui()->GetOrCreateContextualSessionHandle());
  ASSERT_TRUE(popup_ui()->HasContextualSessionHandleForTesting());

  OmniboxPopupUI::DetachFromWindow(web_contents());

  EXPECT_FALSE(popup_ui()->omnibox_handler());
  EXPECT_FALSE(popup_ui()->popup_handler());
  EXPECT_FALSE(popup_ui()->HasContextualSessionHandleForTesting());

  AttachToWindow(other_omnibox_controller_.get());

  EXPECT_FALSE(popup_ui()->omnibox_handler());
  EXPECT_FALSE(popup_ui()->popup_handler());
}

// The in-process theme colors depend on kWebUIInProcessResourceLoadingV2,
// which some bots disable on the command line, so pin it either way.
class OmniboxPopupUIInProcessColorsTest
    : public OmniboxPopupUITest,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxPopupUIInProcessColorsTest() {
    feature_list_.InitWithFeatureState(
        features::kWebUIInProcessResourceLoadingV2, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupUIInProcessColorsTest,
                         testing::Bool());

TEST_P(OmniboxPopupUIInProcessColorsTest, PopulateLocalResourceLoaderConfig) {
  ui::ColorProvider color_provider;
  auto* theme_colors_manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile());
  ASSERT_EQ(theme_colors_manager != nullptr, GetParam());
  if (theme_colors_manager) {
    theme_colors_manager->SetColorProviderForTesting(&color_provider);
  }

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents());
  auto omnibox_popup_ui = std::make_unique<OmniboxPopupUI>(&web_ui);

  blink::mojom::LocalResourceLoaderConfig config;
  omnibox_popup_ui->PopulateLocalResourceLoaderConfig(
      &config, url::Origin::Create(GURL("chrome://omnibox-popup.top-chrome/")));

  auto source_it =
      config.sources.find(url::Origin::Create(GURL("chrome://theme/")));
  if (!GetParam()) {
    // Without the feature the stylesheet is fetched over the network.
    EXPECT_EQ(source_it, config.sources.end());
    return;
  }
  ASSERT_NE(source_it, config.sources.end());
  auto resource_it =
      source_it->second->path_to_resource_map.find("colors.css?sets=ui,chrome");
  ASSERT_NE(resource_it, source_it->second->path_to_resource_map.end());
  EXPECT_TRUE(resource_it->second->is_response_body());

  theme_colors_manager->SetColorProviderForTesting(nullptr);
}

class OmniboxPopupUIInProcessLayoutCssTest
    : public OmniboxPopupUITest,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxPopupUIInProcessLayoutCssTest() {
    feature_list_.InitWithFeatureState(
        omnibox::internal::kWebUIOmniboxFullPopup, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  views::test::TestLayoutProvider layout_provider_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupUIInProcessLayoutCssTest,
                         testing::Bool());

TEST_P(OmniboxPopupUIInProcessLayoutCssTest,
       PopulateLocalResourceLoaderConfig) {
  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents());
  auto omnibox_popup_ui = std::make_unique<OmniboxPopupUI>(&web_ui);

  const url::Origin popup_origin =
      url::Origin::Create(GURL("chrome://omnibox-popup.top-chrome/"));
  blink::mojom::LocalResourceLoaderConfig config;
  omnibox_popup_ui->PopulateLocalResourceLoaderConfig(&config, popup_origin);

  auto popup_source_it = config.sources.find(popup_origin);
  if (!GetParam()) {
    EXPECT_EQ(popup_source_it, config.sources.end());
    return;
  }
  ASSERT_NE(popup_source_it, config.sources.end());
  auto layout_css_it = popup_source_it->second->path_to_resource_map.find(
      "layout_constants_v0.css");
  ASSERT_NE(layout_css_it, popup_source_it->second->path_to_resource_map.end());
  ASSERT_TRUE(layout_css_it->second->is_response_body());
  EXPECT_EQ(layout_css_it->second->get_response_body(),
            WebUIToolbarLayoutCssHelper::GenerateLayoutConstantsCss());
}

// Every window builds popups, so the session is created on first use rather
// than with the popup.
TEST_F(OmniboxPopupUITest, CreatesContextualSessionLazily) {
  ASSERT_TRUE(ContextualSearchServiceFactory::GetForProfile(profile()));

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents());
  auto omnibox_popup_ui = std::make_unique<OmniboxPopupUI>(&web_ui);
  EXPECT_FALSE(omnibox_popup_ui->HasContextualSessionHandleForTesting());

  EXPECT_TRUE(omnibox_popup_ui->GetOrCreateContextualSessionHandle());
  EXPECT_TRUE(omnibox_popup_ui->HasContextualSessionHandleForTesting());
}

class OmniboxPopupUIDynamicAimFulfillmentTest
    : public OmniboxPopupUITest,
      public testing::WithParamInterface<bool> {
 public:
  OmniboxPopupUIDynamicAimFulfillmentTest() {
    if (GetParam()) {
      feature_list_.InitWithFeatures({omnibox::kDynamicAimFulfillment,
                                      omnibox::kDynamicAimFulfillmentOmnibox},
                                     {});
    } else {
      feature_list_.InitWithFeatures({},
                                     {omnibox::kDynamicAimFulfillment,
                                      omnibox::kDynamicAimFulfillmentOmnibox});
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         OmniboxPopupUIDynamicAimFulfillmentTest,
                         testing::Bool());

// Callers that read `GetComposeboxInputStateModel()` before
// `composebox_handler()` binds should see the same dynamic AIM fulfillment
// state that the handler sets once it binds.
TEST_P(OmniboxPopupUIDynamicAimFulfillmentTest,
       GetComposeboxInputStateModelBeforeHandlerBinds) {
  ASSERT_TRUE(ContextualSearchServiceFactory::GetForProfile(profile()));

  content::TestWebUI web_ui;
  web_ui.set_web_contents(web_contents());
  auto omnibox_popup_ui = std::make_unique<OmniboxPopupUI>(&web_ui);
  ASSERT_EQ(omnibox_popup_ui->composebox_handler(), nullptr);

  auto* model = omnibox_popup_ui->GetComposeboxInputStateModel();
  ASSERT_NE(model, nullptr);
  EXPECT_EQ(model->dynamic_aim_fulfillment_enabled(), GetParam());
}

TEST_F(OmniboxPopupUITest, FullWebUIOmniboxLayoutHelperStandardMode) {
  ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(false);
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(FullWebUIOmniboxLayoutHelper::GetLocationBarAlignmentInsets(),
            gfx::Insets::TLBR(5, 5, 4, 5));
#else
  EXPECT_EQ(FullWebUIOmniboxLayoutHelper::GetLocationBarAlignmentInsets(),
            gfx::Insets::TLBR(5, 6, 5, 6));
#endif
}

TEST_F(OmniboxPopupUITest, FullWebUIOmniboxLayoutHelperTouchUiMode) {
  ui::TouchUiController::TouchUiScoperForTesting touch_ui_scoper(true);
  EXPECT_EQ(FullWebUIOmniboxLayoutHelper::GetLocationBarAlignmentInsets(),
            gfx::Insets::TLBR(6, 1, 5, 1));
}

TEST_F(OmniboxPopupUITest, FullWebUIOmniboxLayoutHelperPopulateLoadTimeData) {
  auto test_source =
      content::TestWebUIDataSource::Create("test-omnibox-source");
  FullWebUIOmniboxLayoutHelper::PopulateLoadTimeData(
      test_source->GetWebUIDataSource());

  const base::DictValue& dict = test_source->GetLocalizedStrings();
  EXPECT_EQ(
      dict.FindInt("alignmentInsetTop"),
      FullWebUIOmniboxLayoutHelper::GetLocationBarAlignmentInsets().top());
  EXPECT_EQ(
      dict.FindInt("alignmentInsetHorizontal"),
      FullWebUIOmniboxLayoutHelper::GetLocationBarAlignmentInsets().left());
  EXPECT_EQ(
      dict.FindInt("alignmentInsetBottom"),
      FullWebUIOmniboxLayoutHelper::GetLocationBarAlignmentInsets().bottom());
  EXPECT_FALSE(dict.contains("locationBarHeight"));
  EXPECT_FALSE(dict.contains("locationBarPageInfoIconVerticalPadding"));
  EXPECT_FALSE(dict.contains("locationBarIconSize"));
  EXPECT_FALSE(dict.contains("locationBarFontSize"));
}

TEST_F(OmniboxPopupUITest, GetProfileLoadTimeData) {
  base::DictValue dict = OmniboxPopupUI::GetProfileLoadTimeData(profile());

  // The searchbox values that depend on the profile.
  for (const auto item :
       SearchboxHandler::GetProfileDependentWebUIDataSourceDict(profile(),
                                                                {})) {
    EXPECT_TRUE(dict.contains(item.first)) << item.first;
  }
  // The popup's own values that depend on the profile.
  for (std::string_view key :
       {"searchboxComposeButtonIcon", "searchboxDefaultIcon",
        "composeboxShowChip", "composeboxShowCurrentTabChip"}) {
    EXPECT_TRUE(dict.contains(key)) << key;
  }
}
