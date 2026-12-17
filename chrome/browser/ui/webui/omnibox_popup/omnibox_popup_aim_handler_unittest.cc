// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_aim_handler.h"

#include <memory>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller_test_support.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/test_support/fake_message_dispatch_context.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/models/menu_model.h"
#include "ui/gfx/geometry/point.h"

namespace {

class MockOmniboxPopupAimPage : public omnibox_popup_aim::mojom::Page {
 public:
  MockOmniboxPopupAimPage() = default;
  ~MockOmniboxPopupAimPage() override = default;

  mojo::PendingRemote<omnibox_popup_aim::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  MOCK_METHOD(void,
              OnPopupShown,
              (searchbox::mojom::SearchContextPtr context),
              (override));
  MOCK_METHOD(void,
              AddContext,
              (searchbox::mojom::SearchContextPtr context),
              (override));
  MOCK_METHOD(void, FocusInput, (), (override));
  MOCK_METHOD(void, ClearPopup, (ClearPopupCallback callback), (override));
  MOCK_METHOD(void,
              SetPreserveContextOnClose,
              (bool preserve_context_on_close),
              (override));
  MOCK_METHOD(void, OnContextMenuClosed, (), (override));

  void FlushForTesting() { receiver_.FlushForTesting(); }

 private:
  mojo::Receiver<omnibox_popup_aim::mojom::Page> receiver_{this};
};

class TestOmniboxPopupAimHandler : public OmniboxPopupAimHandler {
 public:
  using OmniboxPopupAimHandler::OmniboxPopupAimHandler;

 protected:
  OmniboxAimPopupWebUIContent* GetAimPopupContent() override { return nullptr; }
};

}  // namespace

class OmniboxPopupAimHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  OmniboxPopupAimHandlerTest() = default;
  ~OmniboxPopupAimHandlerTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    web_ui_.set_web_contents(web_contents());
    omnibox_popup_ui_ = std::make_unique<OmniboxPopupUI>(&web_ui_);
    handler_ = std::make_unique<TestOmniboxPopupAimHandler>(
        mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandler>(),
        page_.BindAndGetRemote(), web_contents());
    embedder_ = std::make_unique<TestEmbedder>();
    handler_->set_embedder(embedder_->GetWeakPtr());
  }

  void TearDown() override {
    handler_.reset();
    omnibox_popup_ui_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  content::TestWebUI web_ui_;
  std::unique_ptr<OmniboxPopupUI> omnibox_popup_ui_;
  testing::NiceMock<MockOmniboxPopupAimPage> page_;
  std::unique_ptr<TestEmbedder> embedder_;
  std::unique_ptr<OmniboxPopupAimHandler> handler_;
};

TEST_F(OmniboxPopupAimHandlerTest, ShowContextMenu) {
  gfx::Point point(10, 20);
  handler_->ShowContextMenu(point);
  EXPECT_TRUE(embedder_->context_menu_shown());
  EXPECT_EQ(point, *embedder_->last_context_menu_point());
}

TEST_F(OmniboxPopupAimHandlerTest, RequestClose) {
  EXPECT_FALSE(embedder_->ui_closed());
  EXPECT_EQ("", handler_->cached_draft_text());
  handler_->RequestClose("live search query");
  EXPECT_TRUE(embedder_->ui_closed());
  EXPECT_EQ("live search query", handler_->cached_draft_text());
}

TEST_F(OmniboxPopupAimHandlerTest, OnPopupShown) {
  auto context = std::make_unique<SearchboxContextData::Context>();
  context->text = "test query";
  context->mode = omnibox::TOOL_MODE_UNSPECIFIED;

  EXPECT_CALL(page_, OnPopupShown(testing::_))
      .WillOnce([&](searchbox::mojom::SearchContextPtr context_ptr) {
        EXPECT_EQ("test query", context_ptr->input);
        EXPECT_EQ(omnibox::TOOL_MODE_UNSPECIFIED, context_ptr->tool_mode);
      });

  handler_->OnPopupShown(std::move(context));
}

// The tool and model of the context reach the page, which applies them.
TEST_F(OmniboxPopupAimHandlerTest, OnPopupShownSendsToolAndModel) {
  auto context = std::make_unique<SearchboxContextData::Context>();
  context->mode = omnibox::TOOL_MODE_DEEP_SEARCH;
  context->model = omnibox::MODEL_MODE_GEMINI_PRO;

  EXPECT_CALL(page_, OnPopupShown(testing::_))
      .WillOnce([&](searchbox::mojom::SearchContextPtr context_ptr) {
        EXPECT_EQ(omnibox::TOOL_MODE_DEEP_SEARCH, context_ptr->tool_mode);
        EXPECT_EQ(omnibox::MODEL_MODE_GEMINI_PRO, context_ptr->model_mode);
      });

  handler_->OnPopupShown(std::move(context));
}

TEST_F(OmniboxPopupAimHandlerTest, AddContext) {
  auto context = std::make_unique<SearchboxContextData::Context>();
  context->text = "added context";

  EXPECT_CALL(page_, AddContext(testing::_))
      .WillOnce([&](searchbox::mojom::SearchContextPtr context_ptr) {
        EXPECT_EQ("added context", context_ptr->input);
      });

  handler_->AddContext(std::move(context));
}

TEST_F(OmniboxPopupAimHandlerTest, ClearPopup) {
  EXPECT_CALL(page_, ClearPopup(testing::_))
      .WillOnce(
          [](omnibox_popup_aim::mojom::Page::ClearPopupCallback callback) {
            std::move(callback).Run("final input", /*query_submitted=*/true);
          });

  base::test::TestFuture<const std::string&, bool> future;
  handler_->ClearPopup(future.GetCallback());
  EXPECT_EQ("final input", future.Get<0>());
  EXPECT_TRUE(future.Get<1>());
}

TEST_F(OmniboxPopupAimHandlerTest, OnContextMenuClosed) {
  EXPECT_CALL(page_, OnContextMenuClosed());
  handler_->OnContextMenuClosed();
  page_.FlushForTesting();
}

// The handler mirrors the page, which keeps its context on close until the
// popup is shown again or context is added.
TEST_F(OmniboxPopupAimHandlerTest, PreserveContextOnClose) {
  EXPECT_FALSE(handler_->preserve_context_on_close());

  handler_->SetPreserveContextOnClose(true);
  EXPECT_TRUE(handler_->preserve_context_on_close());
  handler_->OnPopupShown(std::make_unique<SearchboxContextData::Context>());
  EXPECT_FALSE(handler_->preserve_context_on_close());

  handler_->SetPreserveContextOnClose(true);
  auto context = std::make_unique<SearchboxContextData::Context>();
  context->text = "added context";
  handler_->AddContext(std::move(context));
  EXPECT_FALSE(handler_->preserve_context_on_close());
}

// Tests `ExecuteContextMenuInputAction()` under
// `kWebUIOmniboxPopupWebUIContextMenu`.
TEST_F(OmniboxPopupAimHandlerTest,
       ExecuteContextMenuInputActionForwardsToHelper) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  std::vector<omnibox_popup::mojom::ContextMenuActionPtr> actions;
  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_context_menu_action_callback(base::BindLambdaForTesting(
          [&](omnibox_popup::mojom::ContextMenuActionPtr action) {
            actions.push_back(std::move(action));
          }));

  handler_->ExecuteContextMenuInputAction(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  handler_->ExecuteContextMenuInputAction(omnibox::InputType::INPUT_TYPE_DRIVE);

  ASSERT_EQ(actions.size(), 2u);
  ASSERT_TRUE(actions[0]->is_input_type());
  EXPECT_EQ(actions[0]->get_input_type(),
            omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  ASSERT_TRUE(actions[1]->is_input_type());
  EXPECT_EQ(actions[1]->get_input_type(), omnibox::InputType::INPUT_TYPE_DRIVE);
}

TEST_F(OmniboxPopupAimHandlerTest,
       ExecuteContextMenuInputActionWithoutCallback) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  // Must not crash.
  handler_->ExecuteContextMenuInputAction(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);
}

TEST_F(OmniboxPopupAimHandlerTest,
       ExecuteContextMenuInputActionRejectedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      omnibox::kWebUIOmniboxPopupWebUIContextMenu);
  OmniboxPopupWebContentsHelper::CreateForWebContents(web_contents());
  bool called = false;
  OmniboxPopupWebContentsHelper::FromWebContents(web_contents())
      ->set_context_menu_action_callback(base::BindLambdaForTesting(
          [&](omnibox_popup::mojom::ContextMenuActionPtr) { called = true; }));

  mojo::FakeMessageDispatchContext fake_dispatch_context;
  mojo::test::BadMessageObserver bad_message_observer;
  handler_->ExecuteContextMenuInputAction(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);

  EXPECT_FALSE(called);
  EXPECT_TRUE(bad_message_observer.got_bad_message());
}
