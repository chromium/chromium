// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_popup_view_full_webui.h"

#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/test_omnibox_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_content_delegate.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/test/views_test_base.h"

#if BUILDFLAG(IS_LINUX)
#include "ui/views/widget/widget.h"
#endif  // BUILDFLAG(IS_LINUX)

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// An OmniboxPopupHost that is not a presenter and records the calls the
// popup view makes on it.
// TODO(crbug.com/585199305): Replace with a gmock mock.
class RecordingPopupHost : public OmniboxPopupHost {
 public:
  explicit RecordingPopupHost(std::vector<std::string>* calls)
      : calls_(calls) {}

  // OmniboxPopupHost:
  void Show() override {
    calls_->push_back("Show");
    shown_ = true;
  }
  void Hide() override {
    calls_->push_back("Hide");
    shown_ = false;
  }
  void RequestFocus() override { calls_->push_back("RequestFocus"); }
  bool IsShown() const override { return shown_; }
  bool IsBrowserOrPopupActive() override { return active_; }
  OmniboxPopupWebUIBaseContent* GetWebUIContent() override { return nullptr; }
  void OnOmniboxFocused() override {}
  void SetPermissionPromptShowing(bool showing) override {}
  bool IsClosePrevented() const override { return false; }
  std::unique_ptr<OmniboxPopupDeactivationBlocker> CreateDeactivationBlocker()
      override {
    return nullptr;
  }
  bool CompletedFirstVisuallyNonEmptyPaint() override { return false; }
  void ResetContentHeightForTabSwitch() override {
    calls_->push_back("ResetContentHeightForTabSwitch");
  }
  void DeactivateAndKillFocus() override {
    calls_->push_back("DeactivateAndKillFocus");
  }
  bool DeferReshowPopup() override {
    calls_->push_back("DeferReshowPopup");
    return defer_reshow_;
  }

  void set_shown(bool shown) { shown_ = shown; }
  void set_defer_reshow(bool defer_reshow) { defer_reshow_ = defer_reshow; }
  void set_active(bool active) { active_ = active; }

 private:
  raw_ptr<std::vector<std::string>> calls_;
  bool shown_ = false;
  bool defer_reshow_ = false;
  bool active_ = true;
};

// Reports a connected WebUI page handler, which `ReshowPopup()` requires.
class ReadyPopupViewFullWebUI : public OmniboxPopupViewFullWebUI {
 public:
  using OmniboxPopupViewFullWebUI::OmniboxPopupViewFullWebUI;

  bool IsPopupHandlerReady() const override { return true; }
};

class OmniboxPopupViewFullWebUITest : public views::ViewsTestBase {
 public:
  void SetUp() override {
    views::ViewsTestBase::SetUp();
    controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
  }

  void TearDown() override {
    popup_host_ = nullptr;
    popup_view_.reset();
    controller_.reset();
    views::ViewsTestBase::TearDown();
  }

 protected:
  void CreatePopupView() {
    auto popup_host = std::make_unique<RecordingPopupHost>(&calls_);
    popup_host_ = popup_host.get();
    popup_view_ = std::make_unique<OmniboxPopupViewFullWebUI>(
        /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
        std::move(popup_host));
  }

  // Creates a popup view that `ReshowPopup()` can reopen, with a draft.
  void CreateReadyPopupViewWithDraft() {
    auto popup_host = std::make_unique<RecordingPopupHost>(&calls_);
    popup_host_ = popup_host.get();
    popup_view_ = std::make_unique<ReadyPopupViewFullWebUI>(
        /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
        std::move(popup_host));
    controller_->edit_model()->SetUserText(u"draft");
    ASSERT_TRUE(controller_->edit_model()->HasDraft());
  }

  OmniboxPopupState popup_state() const {
    return controller_->popup_state_manager()->popup_state();
  }

  std::unique_ptr<OmniboxController> controller_;
  std::vector<std::string> calls_;
  raw_ptr<RecordingPopupHost> popup_host_ = nullptr;
  std::unique_ptr<OmniboxPopupViewFullWebUI> popup_view_;
};

TEST_F(OmniboxPopupViewFullWebUITest, OnFocusShowsThenRequestsFocus) {
  CreatePopupView();

  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);

  EXPECT_THAT(calls_, ElementsAre("Show", "RequestFocus"));
}

TEST_F(OmniboxPopupViewFullWebUITest, UpdatePopupAppearanceDoesNotCallHost) {
  CreatePopupView();

  popup_view_->UpdatePopupAppearance();

  EXPECT_THAT(calls_, IsEmpty());
}

TEST_F(OmniboxPopupViewFullWebUITest,
       SelectionIsPopupControlledWhileHostShown) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kWebUIOmniboxPopupSelectionControl);
  CreatePopupView();
  popup_host_->set_shown(true);

  EXPECT_TRUE(popup_view_->IsSelectionPopupControlled());
}

TEST_F(OmniboxPopupViewFullWebUITest, BlurDeactivatesHostAndKillsFocus) {
  CreatePopupView();

  popup_view_->Blur();

  EXPECT_THAT(calls_, ElementsAre("DeactivateAndKillFocus"));
}

TEST_F(OmniboxPopupViewFullWebUITest, BlurOmniboxBlursInOrderAndCloses) {
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  OmniboxEditModel* edit_model = controller_->edit_model();
  edit_model->SetUserText(u"");
  ASSERT_TRUE(edit_model->user_input_in_progress());
  ASSERT_TRUE(edit_model->has_focus());
  ASSERT_TRUE(popup_view_->is_focused());
  ASSERT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kFull);

  bool moved_focus = false;
  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/true,
      /*should_keep_popup_open=*/false, [&] {
        // Unedited text is reverted and the WebUI is told before the host
        // moves focus, and the edit model is blurred after.
        EXPECT_FALSE(edit_model->user_input_in_progress());
        EXPECT_FALSE(popup_view_->is_focused());
        EXPECT_TRUE(edit_model->has_focus());
        moved_focus = true;
      });

  EXPECT_TRUE(moved_focus);
  EXPECT_FALSE(edit_model->has_focus());
  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);
}

TEST_F(OmniboxPopupViewFullWebUITest, BlurOmniboxKeepsPopupOpenForDraft) {
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  controller_->edit_model()->SetUserText(u"draft");

  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/true,
      /*should_keep_popup_open=*/false, [] {});

  EXPECT_FALSE(controller_->edit_model()->has_focus());
  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kFull);
}

// A host can keep the popup open, unfocused, without a draft. Without that,
// the same blur closes it: see `BlurOmniboxBlursInOrderAndCloses`.
TEST_F(OmniboxPopupViewFullWebUITest, BlurOmniboxKeepsPopupOpenWhenAsked) {
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  OmniboxEditModel* edit_model = controller_->edit_model();
  ASSERT_TRUE(edit_model->has_focus());
  ASSERT_FALSE(edit_model->HasDraft());
  ASSERT_EQ(popup_state(), OmniboxPopupState::kFull);

  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/false,
      /*should_keep_popup_open=*/true, [] {});

  EXPECT_FALSE(edit_model->has_focus());
  EXPECT_FALSE(popup_view_->is_focused());
  EXPECT_EQ(popup_state(), OmniboxPopupState::kFull);
}

TEST_F(OmniboxPopupViewFullWebUITest,
       BlurOmniboxAcceptsTemporaryTextWhenInputInProgress) {
  TestOmniboxView view(controller_.get());
  controller_->edit_model()->set_view(&view);
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  OmniboxEditModel* edit_model = controller_->edit_model();
  edit_model->SetInputInProgress(true);
  edit_model->OnPopupDataChanged(u"temporary match",
                                 /*is_temporary_text=*/true, std::u16string(),
                                 std::u16string(), std::u16string(),
                                 KeywordState::kNone, std::u16string(), {});
  ASSERT_TRUE(edit_model->has_temporary_text());

  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/true,
      /*should_keep_popup_open=*/false, [] {});

  EXPECT_FALSE(edit_model->has_temporary_text());
  EXPECT_TRUE(edit_model->user_input_in_progress());
  EXPECT_EQ(edit_model->user_text(), u"temporary match");
  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kFull);
  edit_model->set_view(nullptr);
}

TEST_F(OmniboxPopupViewFullWebUITest,
       BlurOmniboxAcceptsInlineAutocompletionWhenInputInProgress) {
  TestOmniboxView view(controller_.get());
  controller_->edit_model()->set_view(&view);
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  OmniboxEditModel* edit_model = controller_->edit_model();
  edit_model->SetUserText(u"exa");
  edit_model->OnPopupDataChanged(std::u16string(), /*is_temporary_text=*/false,
                                 u"mple.com", std::u16string(),
                                 std::u16string(), KeywordState::kNone,
                                 std::u16string(), {});
  ASSERT_EQ(edit_model->user_text(), u"exa");

  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/true,
      /*should_keep_popup_open=*/false, [] {});

  EXPECT_TRUE(edit_model->user_input_in_progress());
  EXPECT_EQ(edit_model->user_text(), u"example.com");
  EXPECT_EQ(view.GetText(), u"example.com");
  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kFull);
  edit_model->set_view(nullptr);
}

// Like `OmniboxViewViews::OnBlur()`, deactivating the window doesn't revert
// unedited text, so that switching to another window and back doesn't change
// the omnibox.
TEST_F(OmniboxPopupViewFullWebUITest,
       BlurOmniboxDoesNotRevertUneditedTextWhenWindowInactive) {
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  OmniboxEditModel* edit_model = controller_->edit_model();
  // The edited text equals the permanent text, which a blur within the window
  // reverts (see `BlurOmniboxBlursInOrderAndCloses`).
  edit_model->SetUserText(u"");
  ASSERT_TRUE(edit_model->user_input_in_progress());

  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/false,
      /*should_keep_popup_open=*/false, [] {});

  EXPECT_TRUE(edit_model->user_input_in_progress());
  EXPECT_FALSE(edit_model->has_focus());
}

TEST_F(OmniboxPopupViewFullWebUITest,
       BlurOmniboxWithoutPopupViewStillBlursAndCloses) {
  CreatePopupView();
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  popup_host_ = nullptr;
  popup_view_.reset();

  OmniboxPopupViewFullWebUI::BlurOmnibox(
      *controller_, /*is_window_active=*/true,
      /*should_keep_popup_open=*/false, [] {});

  EXPECT_FALSE(controller_->edit_model()->has_focus());
  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);
}

TEST_F(OmniboxPopupViewFullWebUITest, ReshowPopupReopensForDraft) {
  CreateReadyPopupViewWithDraft();

  popup_view_->ReshowPopup();

  EXPECT_EQ(popup_state(), OmniboxPopupState::kFull);
}

TEST_F(OmniboxPopupViewFullWebUITest, ReshowPopupStaysClosedWhileHostDefers) {
  CreateReadyPopupViewWithDraft();
  popup_host_->set_defer_reshow(true);

  popup_view_->ReshowPopup();

  EXPECT_EQ(popup_state(), OmniboxPopupState::kNone);
  EXPECT_TRUE(controller_->edit_model()->HasDraft());

  // The host calls `ReshowPopup()` again once it can show the popup.
  popup_host_->set_defer_reshow(false);
  popup_view_->ReshowPopup();

  EXPECT_EQ(popup_state(), OmniboxPopupState::kFull);
}

// A host that defers reshows the popup later, so it's only asked when there is
// a draft to reopen.
TEST_F(OmniboxPopupViewFullWebUITest, ReshowPopupWithoutDraftDoesNotAskHost) {
  CreateReadyPopupViewWithDraft();
  controller_->edit_model()->SetUserText(u"");
  ASSERT_FALSE(controller_->edit_model()->HasDraft());

  popup_view_->ReshowPopup();

  EXPECT_EQ(popup_state(), OmniboxPopupState::kNone);
  EXPECT_THAT(calls_, IsEmpty());
}

#if BUILDFLAG(IS_LINUX)
TEST_F(OmniboxPopupViewFullWebUITest,
       ShouldDeferBlurForBrowserPaintAsActiveChecksStateAndTreeActivation) {
  CreatePopupView();
  std::unique_ptr<views::Widget> browser_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  browser_widget->ShowInactive();
  auto paint_as_active_lock = browser_widget->LockPaintAsActive();
  ASSERT_TRUE(browser_widget->ShouldPaintAsActive());
  ASSERT_FALSE(browser_widget->IsTreeActive());
  const auto should_defer = [&](const views::Widget* widget) {
    return OmniboxPopupViewFullWebUI::ShouldDeferBlurForBrowserPaintAsActive(
        *controller_, widget);
  };

  // Requires the omnibox to be focused with the full popup open.
  EXPECT_FALSE(should_defer(browser_widget.get()));
  popup_view_->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                       /*show_full_url=*/false);
  EXPECT_TRUE(should_defer(browser_widget.get()));
  EXPECT_FALSE(should_defer(/*widget=*/nullptr));

  // Requires the browser window to paint as active.
  paint_as_active_lock.reset();
  EXPECT_FALSE(should_defer(browser_widget.get()));
  paint_as_active_lock = browser_widget->LockPaintAsActive();
  EXPECT_TRUE(should_defer(browser_widget.get()));

  // Requires no widget in the browser window's tree to be active, such as a
  // bubble...
  views::Widget::InitParams owned_params =
      CreateParams(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                   views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  owned_params.parent = browser_widget->GetNativeView();
  std::unique_ptr<views::Widget> owned_widget =
      CreateTestWidget(std::move(owned_params));
  owned_widget->Show();
  owned_widget->Activate();
  ASSERT_TRUE(owned_widget->IsActive());
  ASSERT_FALSE(browser_widget->IsActive());
  EXPECT_FALSE(should_defer(browser_widget.get()));

  // ...or the browser window itself.
  owned_widget.reset();
  browser_widget->Activate();
  ASSERT_TRUE(browser_widget->IsActive());
  EXPECT_FALSE(should_defer(browser_widget.get()));
}
#endif  // BUILDFLAG(IS_LINUX)

// Uses a test WebContents for `OnTabChanged()` and `OmniboxPopupHandler`.
class OmniboxPopupViewFullWebUITabTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    controller_ = std::make_unique<OmniboxController>(
        std::make_unique<TestOmniboxClient>());
  }

  void TearDown() override {
    popup_view_.reset();
    handler_.reset();
    controller_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  class FakeOmniboxPopupPage : public omnibox_popup::mojom::Page {
   public:
    mojo::PendingRemote<omnibox_popup::mojom::Page> BindAndGetRemote() {
      return receiver_.BindNewPipeAndPassRemote();
    }
    void FlushForTesting() { receiver_.FlushForTesting(); }

    // omnibox_popup::mojom::Page:
    void OnShow() override {}
    void SetScreenOrigin(const gfx::Point& origin) override {}
    void OnContextMenuClosed() override {}
    void SetInputState(
        omnibox_popup::mojom::OmniboxInputStatePtr state) override {
      input_states_.push_back(std::move(state));
    }
    void SetPrefersUrlInput(bool prefers_url_input) override {}
    void SetFocus(bool is_focused,
                  bool query_zps,
                  bool select_all,
                  bool show_full_url) override {
      ++set_focus_count_;
    }
    void ClearAutocompleteMatches() override {}
    void ClearPopup(ClearPopupCallback callback) override {
      std::move(callback).Run();
    }
    void SetDefaultSearchProvider(
        const std::string& default_icon_path,
        omnibox_popup::mojom::PlaceholderType placeholder_type,
        const std::string& search_engine_name) override {}
    void FocusSearchWithDefaultSearchEngineKeywordMode() override {}

    const std::vector<omnibox_popup::mojom::OmniboxInputStatePtr>&
    input_states() const {
      return input_states_;
    }
    int set_focus_count() const { return set_focus_count_; }

   private:
    mojo::Receiver<omnibox_popup::mojom::Page> receiver_{this};
    std::vector<omnibox_popup::mojom::OmniboxInputStatePtr> input_states_;
    int set_focus_count_ = 0;
  };

  class TestHandlerPopupViewFullWebUI : public OmniboxPopupViewFullWebUI {
   public:
    using OmniboxPopupViewFullWebUI::OmniboxPopupViewFullWebUI;

    void set_handler(OmniboxPopupHandler* handler) { handler_ = handler; }

   protected:
    OmniboxPopupHandler* GetPopupHandler() override { return handler_; }

   private:
    raw_ptr<OmniboxPopupHandler> handler_ = nullptr;
  };

  TestHandlerPopupViewFullWebUI* CreatePopupViewWithControllableHandler() {
    auto popup_view = std::make_unique<TestHandlerPopupViewFullWebUI>(
        /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
        std::make_unique<RecordingPopupHost>(&calls_));
    auto* raw_view = popup_view.get();
    popup_view_ = std::move(popup_view);
    return raw_view;
  }

  OmniboxPopupHandler* ConnectHandler(TestHandlerPopupViewFullWebUI* view) {
    handler_ = std::make_unique<OmniboxPopupHandler>(
        mojo::PendingReceiver<omnibox_popup::mojom::PageHandler>(),
        page_.BindAndGetRemote(), web_contents(), controller_.get());
    view->set_handler(handler_.get());
    return handler_.get();
  }

  std::unique_ptr<OmniboxController> controller_;
  std::vector<std::string> calls_;
  FakeOmniboxPopupPage page_;
  std::unique_ptr<OmniboxPopupHandler> handler_;
  std::unique_ptr<OmniboxPopupViewFullWebUI> popup_view_;
};

// The reset hook runs only on a tab switch that shows the popup; see
// `OmniboxPopupPresenterBaseTest` for the presenter's implementation.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnTabChangedDoesNotResetContentHeightWhenNotShowing) {
  popup_view_ = std::make_unique<OmniboxPopupViewFullWebUI>(
      /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
      std::make_unique<RecordingPopupHost>(&calls_));

  popup_view_->OnTabChanged(web_contents());

  // The tab has no saved state and does not focus the location bar by default,
  // so the popup hides.
  EXPECT_THAT(calls_, ElementsAre("Hide"));
}

// Without an `on_ready_callback` (e.g. `WebUILocationBar`, which has no
// editable native omnibox fallback), switching back to a tab with a focused
// omnibox must open the popup even before the WebUI page handler connects.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnTabChangedOpensPopupBeforeHandlerReadyWithoutReadyCallback) {
  popup_view_ = std::make_unique<OmniboxPopupViewFullWebUI>(
      /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
      std::make_unique<RecordingPopupHost>(&calls_));
  ASSERT_FALSE(popup_view_->IsPopupHandlerReady());

  controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  popup_view_->SaveStateToTab(web_contents());
  controller_->edit_model()->OnKillFocus();
  calls_.clear();

  popup_view_->OnTabChanged(web_contents());

  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kFull);
  EXPECT_TRUE(controller_->edit_model()->has_focus());
  EXPECT_THAT(calls_, ElementsAre("ResetContentHeightForTabSwitch", "Show",
                                  "RequestFocus"));
}

// With an `on_ready_callback` (e.g. `LocationBarView`), switching to a tab
// before the WebUI page handler connects keeps the popup closed until the
// callback hands off from the native omnibox.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnTabChangedDefersPopupBeforeHandlerReadyWithReadyCallback) {
  popup_view_ = std::make_unique<OmniboxPopupViewFullWebUI>(
      /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
      std::make_unique<RecordingPopupHost>(&calls_), base::DoNothing());
  ASSERT_FALSE(popup_view_->IsPopupHandlerReady());

  controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  popup_view_->SaveStateToTab(web_contents());
  controller_->edit_model()->OnKillFocus();
  calls_.clear();

  popup_view_->OnTabChanged(web_contents());

  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);
  EXPECT_TRUE(controller_->edit_model()->has_focus());
  EXPECT_THAT(calls_, ElementsAre("Hide"));
}

// Without an `on_ready_callback`, a tab change in an inactive window (e.g. one
// not shown yet at startup, or minimized) keeps the popup closed until the
// handler connects.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnTabChangedDefersPopupBeforeHandlerReadyInInactiveWindow) {
  auto popup_host = std::make_unique<RecordingPopupHost>(&calls_);
  popup_host->set_active(false);
  popup_view_ = std::make_unique<OmniboxPopupViewFullWebUI>(
      /*omnibox_view=*/nullptr, controller_.get(), /*location_bar=*/nullptr,
      std::move(popup_host));

  controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  popup_view_->SaveStateToTab(web_contents());
  controller_->edit_model()->OnKillFocus();
  calls_.clear();

  popup_view_->OnTabChanged(web_contents());

  EXPECT_EQ(controller_->popup_state_manager()->popup_state(),
            OmniboxPopupState::kNone);
  EXPECT_THAT(calls_, ElementsAre("Hide"));
}

// If `OnFocus(/*query_zps=*/true)` runs before the WebUI popup handler
// connects, the zero-prefix query request must still be sent once the handler
// connects (and a subsequent `RequestInputState()` must not send a redundant
// `kDefault` state that clears matches).
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnFocusBeforeHandlerReadyQueriesZpsWhenHandlerConnects) {
  auto* view = CreatePopupViewWithControllableHandler();

  view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                /*show_full_url=*/false);

  OmniboxPopupHandler* handler = ConnectHandler(view);
  view->OnPopupHandlerReady();
  handler->RequestInputState();
  page_.FlushForTesting();

  ASSERT_EQ(page_.input_states().size(), 1u);
  EXPECT_TRUE(page_.input_states()[0]->is_focused);
  EXPECT_EQ(page_.input_states()[0]->matches_update,
            omnibox_popup::mojom::MatchesUpdate::kQueryZps);
}

// A passive refocus (e.g. window reactivation) arriving before the handler
// connects must not drop a pending zero-prefix query or unelide request.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnFocusBeforeHandlerReadyPreservesQueryZpsAcrossPassiveRefocus) {
  auto* client = static_cast<TestOmniboxClient*>(controller_->client());
  client->location_bar_model()->set_formatted_full_url(
      u"https://example.com/path");
  auto* view = CreatePopupViewWithControllableHandler();

  view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                /*show_full_url=*/true);
  view->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                /*show_full_url=*/false);

  ConnectHandler(view);
  view->OnPopupHandlerReady();
  page_.FlushForTesting();

  ASSERT_EQ(page_.input_states().size(), 1u);
  EXPECT_EQ(page_.input_states()[0]->matches_update,
            omnibox_popup::mojom::MatchesUpdate::kQueryZps);
  EXPECT_TRUE(page_.input_states()[0]->show_full_url);
}

// A user-initiated `OnFocus(/*query_zps=*/true)` while the popup state is
// already `kFull` (e.g. opened passively before the handler connected) must
// still deliver `kQueryZps` once the handler connects.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnFocusQueryZpsWhileAlreadyOpenBeforeHandlerReadyQueriesZps) {
  auto* view = CreatePopupViewWithControllableHandler();

  view->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                /*show_full_url=*/false);
  view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                /*show_full_url=*/false);

  ConnectHandler(view);
  view->OnPopupHandlerReady();
  page_.FlushForTesting();

  ASSERT_EQ(page_.input_states().size(), 1u);
  EXPECT_EQ(page_.input_states()[0]->matches_update,
            omnibox_popup::mojom::MatchesUpdate::kQueryZps);
}

// If a passive `OnFocus()` opened the popup before the handler connected and a
// user-initiated `OnFocus(/*query_zps=*/true)` arrives after the handler binds
// but before `RequestInputState()`, `OnFocus()` must sync full input state
// rather than calling `SetFocus()`, so the subsequent `RequestInputState()`
// does not send a `kDefault` state that clears matches.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnFocusQueryZpsAfterHandlerConnectsBeforeRequestInputStateSyncsState) {
  auto* view = CreatePopupViewWithControllableHandler();

  view->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                /*show_full_url=*/false);

  OmniboxPopupHandler* handler = ConnectHandler(view);
  view->OnPopupHandlerReady();
  view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                /*show_full_url=*/false);
  handler->RequestInputState();
  page_.FlushForTesting();

  EXPECT_EQ(page_.set_focus_count(), 0);
  ASSERT_EQ(page_.input_states().size(), 1u);
  EXPECT_TRUE(page_.input_states()[0]->is_focused);
  EXPECT_EQ(page_.input_states()[0]->matches_update,
            omnibox_popup::mojom::MatchesUpdate::kQueryZps);
}

// Blurring before the handler connects discards any pending zero-prefix query.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnBlurBeforeHandlerReadyClearsPendingQueryZps) {
  auto* view = CreatePopupViewWithControllableHandler();

  view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                /*show_full_url=*/false);
  view->OnBlur();
  controller_->edit_model()->OnKillFocus();
  view->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                /*show_full_url=*/false);

  OmniboxPopupHandler* handler = ConnectHandler(view);
  view->OnPopupHandlerReady();
  handler->RequestInputState();
  page_.FlushForTesting();

  ASSERT_EQ(page_.input_states().size(), 1u);
  EXPECT_TRUE(page_.input_states()[0]->is_focused);
  EXPECT_EQ(page_.input_states()[0]->matches_update,
            omnibox_popup::mojom::MatchesUpdate::kDefault);
}

// Switching tabs before the handler connects discards any pending zero-prefix
// query from the previous tab.
TEST_F(OmniboxPopupViewFullWebUITabTest,
       OnTabChangedBeforeHandlerReadyClearsPendingQueryZps) {
  auto* view = CreatePopupViewWithControllableHandler();

  view->OnFocus(/*query_zps=*/true, /*select_all=*/false,
                /*show_full_url=*/false);
  view->OnTabChanged(web_contents());
  view->OnFocus(/*query_zps=*/false, /*select_all=*/false,
                /*show_full_url=*/false);

  OmniboxPopupHandler* handler = ConnectHandler(view);
  view->OnPopupHandlerReady();
  handler->RequestInputState();
  page_.FlushForTesting();

  ASSERT_EQ(page_.input_states().size(), 1u);
  EXPECT_TRUE(page_.input_states()[0]->is_focused);
  EXPECT_EQ(page_.input_states()[0]->matches_update,
            omnibox_popup::mojom::MatchesUpdate::kDefault);
}

}  // namespace
