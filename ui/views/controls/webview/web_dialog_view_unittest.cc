// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/webview/web_dialog_view.h"

#include <memory>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/test_future.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_renderer_host.h"
#include "content/test/test_web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/webview/web_contents_delegate_views.h"
#include "ui/views/test/view_metadata_test_utils.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/web_dialogs/test/test_web_contents_handler.h"
#include "ui/web_dialogs/test/test_web_dialog_delegate.h"
#include "ui/web_dialogs/web_dialog_web_contents_delegate.h"
#include "url/gurl.h"

namespace views {

// Testing delegate configured for use in this test.
class TestWebDialogViewWebDialogDelegate
    : public ui::test::TestWebDialogDelegate {
 public:
  TestWebDialogViewWebDialogDelegate()
      : ui::test::TestWebDialogDelegate(GURL()) {}
  void set_close_on_escape(bool close_on_escape) {
    close_on_escape_ = close_on_escape;
  }

  // ui::WebDialogDelegate
  bool OnDialogCloseRequested() override { return true; }
  bool ShouldCloseDialogOnEscape() const override { return close_on_escape_; }
  ui::mojom::ModalType GetDialogModalType() const override {
    return ui::mojom::ModalType::kWindow;
  }
  void OnDialogClosed(const std::string& json_retval) override {
    closed_json_retval_ = json_retval;
    ui::test::TestWebDialogDelegate::OnDialogClosed(json_retval);
  }
  void OnWebContentsFinishedLoad() override {
    ++web_contents_finished_load_count_;
  }

  const std::optional<std::string>& closed_json_retval() const {
    return closed_json_retval_;
  }
  int web_contents_finished_load_count() const {
    return web_contents_finished_load_count_;
  }

 private:
  bool close_on_escape_ = true;
  std::optional<std::string> closed_json_retval_;
  int web_contents_finished_load_count_ = 0;
};

// Provides functionality to test a WebDialogView.
class WebDialogViewUnitTest : public views::test::WidgetTest {
 public:
  WebDialogViewUnitTest()
      : views::test::WidgetTest(std::unique_ptr<base::test::TaskEnvironment>(
            std::make_unique<content::BrowserTaskEnvironment>())) {}

  WebDialogViewUnitTest(const WebDialogViewUnitTest&) = delete;
  WebDialogViewUnitTest& operator=(const WebDialogViewUnitTest&) = delete;

  ~WebDialogViewUnitTest() override = default;

  // testing::Test
  void SetUp() override {
    views::test::WidgetTest::SetUp();

    // Set the test content browser client to avoid pulling in needless
    // dependencies from content.
    SetBrowserClientForTesting(&test_browser_client_);

    browser_context_ = std::make_unique<content::TestBrowserContext>();

    web_dialog_delegate_ =
        std::make_unique<TestWebDialogViewWebDialogDelegate>();
    web_contents_ = CreateWebContents();
    web_dialog_view_ =
        new WebDialogView(browser_context(), web_dialog_delegate_.get(),
                          std::make_unique<ui::test::TestWebContentsHandler>());

    // This prevents the initialization of the dialog from navigating
    // to the URL in the WebUI.  This is needed because the WebUI
    // loading code that would otherwise attempt to use our TestBrowserContext,
    // but will fail because TestBrowserContext not an instance of
    // Profile (i.e. TestingProfile).  We cannot, however, create an instance of
    // TestingProfile in this test due to dependency restrictions between the
    // views code and the location of TestingProfile.
    web_dialog_view_->disable_url_load_for_test_ = true;

    widget_ = views::DialogDelegate::CreateDialogWidget(
        web_dialog_view_, GetContext(), gfx::NativeView());
    widget_->Show();
    EXPECT_FALSE(widget_is_closed());
  }

  void TearDown() override {
    web_dialog_view_ = nullptr;
    if (widget_) {
      widget_.ExtractAsDangling()->CloseNow();
    }
    views::test::WidgetTest::TearDown();
  }

  bool widget_is_closed() { return widget_->IsClosed(); }

  void WaitForWidgetDestroyed() {
    web_dialog_view_ = nullptr;
    views::test::WidgetDestroyedWaiter waiter(widget_.ExtractAsDangling());
    waiter.Wait();
  }

  WebDialogView* web_dialog_view() { return web_dialog_view_; }

  views::WebView* web_view() { return GetWebViewFor(web_dialog_view_); }

  views::WebView* GetWebViewFor(WebDialogView* view) {
    return view ? view->web_view_.get() : nullptr;
  }

  ui::WebDialogDelegate* web_view_delegate() {
    return web_dialog_view_ ? web_dialog_view_->delegate_.get() : nullptr;
  }

  TestWebDialogViewWebDialogDelegate* web_dialog_delegate() {
    return web_dialog_delegate_.get();
  }

  void ResetWebDialogDelegate() { web_dialog_delegate_.reset(); }

  void DisableUrlLoadForTest(WebDialogView* view) {
    view->disable_url_load_for_test_ = true;
  }

  content::BrowserContext* browser_context() { return browser_context_.get(); }

 protected:
  std::unique_ptr<content::TestWebContents> CreateWebContents() const {
    return base::WrapUnique<content::TestWebContents>(
        content::TestWebContents::Create(
            content::WebContents::CreateParams(browser_context_.get())));
  }

  void SimulateKeyEvent(const ui::KeyEvent& event) {
    ASSERT_TRUE(web_dialog_view_->GetFocusManager() != nullptr);
    ASSERT_TRUE(widget_ != nullptr);
    ui::KeyEvent event_copy = event;
    if (web_dialog_view_->GetFocusManager()->OnKeyEvent(event_copy)) {
      widget_->OnKeyEvent(&event_copy);
    }
  }

 private:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  content::TestContentBrowserClient test_browser_client_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  // These are raw pointers (vs unique pointers) because the views
  // system does its own internal memory management.
  raw_ptr<views::Widget> widget_ = nullptr;
  raw_ptr<WebDialogView> web_dialog_view_ = nullptr;
  base::RepeatingClosure quit_closure_;

  std::unique_ptr<TestWebDialogViewWebDialogDelegate> web_dialog_delegate_;
  std::unique_ptr<content::TestWebContents> web_contents_;
};

TEST_F(WebDialogViewUnitTest, WebDialogViewClosedOnEscape) {
  web_dialog_delegate()->set_close_on_escape(true);
  const ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                                  ui::EF_NONE);
  SimulateKeyEvent(escape_event);

  // The Dialog Widget should be closed when escape is pressed.
  EXPECT_TRUE(widget_is_closed());
}

TEST_F(WebDialogViewUnitTest, WebDialogViewNotClosedOnEscape) {
  web_dialog_delegate()->set_close_on_escape(false);
  const ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                                  ui::EF_NONE);
  SimulateKeyEvent(escape_event);

  // The Dialog Widget should not be closed when escape is pressed.
  EXPECT_FALSE(widget_is_closed());
}

TEST_F(WebDialogViewUnitTest, ObservableWebViewOnWebDialogViewClosed) {
  // Close the widget by pressing ESC key.
  web_dialog_delegate()->set_close_on_escape(true);
  const ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                                  ui::EF_NONE);
  SimulateKeyEvent(escape_event);

  // The Dialog Widget should be closed .
  ASSERT_TRUE(widget_is_closed());
  // The delegate should be nullified so no further communication with it.
  EXPECT_FALSE(web_view_delegate());

  ResetWebDialogDelegate();
}

TEST_F(WebDialogViewUnitTest, WebContentsFinishedLoad) {
  auto* observer = static_cast<content::WebContentsObserver*>(web_view());
  content::RenderFrameHost* main_frame =
      web_dialog_view()->web_contents()->GetPrimaryMainFrame();
  ASSERT_NE(nullptr, main_frame);

  observer->DidFinishLoad(main_frame, GURL());
  EXPECT_EQ(1, web_dialog_delegate()->web_contents_finished_load_count());

  web_dialog_view()->CloseContents(web_dialog_view()->web_contents());
  EXPECT_FALSE(web_view_delegate());

  observer->DidFinishLoad(main_frame, GURL());
  EXPECT_EQ(1, web_dialog_delegate()->web_contents_finished_load_count());
}

TEST_F(WebDialogViewUnitTest, RootViewAccessibleName) {
  ui::AXNodeData root_view_data;
  web_dialog_view()
      ->GetWidget()
      ->GetRootView()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&root_view_data);
  EXPECT_EQ(
      root_view_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      web_dialog_view()->GetAccessibleWindowTitle());

  root_view_data = ui::AXNodeData();
  web_dialog_view()
      ->GetWidget()
      ->GetRootView()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&root_view_data);
  EXPECT_EQ(u"Test", web_dialog_view()->GetAccessibleWindowTitle());
  EXPECT_EQ(
      root_view_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      web_dialog_view()->GetAccessibleWindowTitle());

  web_dialog_delegate()->set_accessible_dialog_title(u"Acessible Dialog Title");
  root_view_data = ui::AXNodeData();
  web_dialog_view()
      ->GetWidget()
      ->GetRootView()
      ->GetViewAccessibility()
      .GetAccessibleNodeData(&root_view_data);
  EXPECT_EQ(u"Acessible Dialog Title",
            web_dialog_view()->GetAccessibleWindowTitle());
  EXPECT_EQ(
      root_view_data.GetString16Attribute(ax::mojom::StringAttribute::kName),
      web_dialog_view()->GetAccessibleWindowTitle());
}

TEST_F(WebDialogViewUnitTest, MetadataTest) {
  test::TestViewMetadata(web_dialog_view());
}

TEST_F(WebDialogViewUnitTest, CanDownload) {
  content::WebContentsDelegate* delegate = web_dialog_view();

  // Downloads are allowed by default.
  base::test::TestFuture<bool> allowed_by_default;
  delegate->CanDownload(GURL(), "GET", allowed_by_default.GetCallback());
  EXPECT_TRUE(allowed_by_default.Get());

  // Dialogs that show untrusted content can disallow downloads.
  web_dialog_delegate()->set_can_download(false);
  base::test::TestFuture<bool> allowed_when_disabled;
  delegate->CanDownload(GURL(), "GET", allowed_when_disabled.GetCallback());
  EXPECT_FALSE(allowed_when_disabled.Get());

  // If the delegate is destroyed/missing (e.g. after the dialog is closed),
  // CanDownload should fall back to true to match the WebContentsDelegate
  // default.
  web_dialog_view()->CloseContents(nullptr);
  content::WebContentsDelegate* null_delegate = web_dialog_view();
  base::test::TestFuture<bool> allowed_null_delegate;
  null_delegate->CanDownload(GURL(), "GET",
                             allowed_null_delegate.GetCallback());
  EXPECT_TRUE(allowed_null_delegate.Get());
}

TEST_F(WebDialogViewUnitTest, PreHandleAcceleratorsByDefault) {
  // By default, allow_accelerators should be true.
  auto delegate = std::make_unique<TestWebDialogViewWebDialogDelegate>();
  auto* const web_dialog_view =
      new WebDialogView(browser_context(), delegate.get(),
                        std::make_unique<ui::test::TestWebContentsHandler>());

  web_dialog_view->disable_url_load_for_test_ = true;
  auto* const widget = views::DialogDelegate::CreateDialogWidget(
      web_dialog_view, GetContext(), gfx::NativeView());
  widget->Show();

  auto* const contents = web_dialog_view->web_contents();
  CHECK(contents);
  EXPECT_EQ(WebContentsAcceleratorHandling::kProcessBeforeRenderer,
            WebDialogView::GetAcceleratorHandlingFor(*contents));

  widget->CloseNow();
}

TEST_F(WebDialogViewUnitTest, DisablePreHandleAccelerators) {
  // Test with allow_accelerators set to false.
  auto delegate = std::make_unique<TestWebDialogViewWebDialogDelegate>();
  delegate->set_allow_accelerators_deprecated(false);
  auto* const web_dialog_view =
      new WebDialogView(browser_context(), delegate.get(),
                        std::make_unique<ui::test::TestWebContentsHandler>());

  web_dialog_view->disable_url_load_for_test_ = true;
  auto* const widget = views::DialogDelegate::CreateDialogWidget(
      web_dialog_view, GetContext(), gfx::NativeView());
  widget->Show();

  auto* const contents = web_dialog_view->web_contents();
  CHECK(contents);
  EXPECT_EQ(WebContentsAcceleratorHandling::kEnabled,
            WebDialogView::GetAcceleratorHandlingFor(*contents));

  widget->CloseNow();
}

TEST_F(WebDialogViewUnitTest, WebDialogViewClosedFromWebUI) {
  web_dialog_delegate()->OnDialogCloseFromWebUI("{\"closed\":true}");
  WaitForWidgetDestroyed();

  EXPECT_EQ("{\"closed\":true}", web_dialog_delegate()->closed_json_retval());
}

TEST_F(WebDialogViewUnitTest, AddingDescendantViewDoesNotReinitDialog) {
  ASSERT_EQ(web_dialog_view(),
            web_dialog_view()->web_contents()->GetDelegate());
  web_dialog_view()->web_contents()->SetDelegate(nullptr);

  // Adding a descendant view after the dialog is attached to a widget must not
  // re-run dialog initialization.
  web_dialog_view()->AddChildView(std::make_unique<View>());
  EXPECT_EQ(nullptr, web_dialog_view()->web_contents()->GetDelegate());
}

TEST_F(WebDialogViewUnitTest, AddingToParentViewBeforeWidget) {
  TestWebDialogViewWebDialogDelegate delegate;
  auto parent = std::make_unique<View>();
  auto* dialog = parent->AddChildView(std::make_unique<WebDialogView>(
      browser_context(), &delegate,
      std::make_unique<ui::test::TestWebContentsHandler>()));
  DisableUrlLoadForTest(dialog);
  EXPECT_EQ(nullptr, dialog->web_contents());

  std::unique_ptr<Widget> widget =
      CreateTestWidget(Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetContentsView(std::move(parent));
  ASSERT_NE(nullptr, dialog->web_contents());
  EXPECT_EQ(dialog, dialog->web_contents()->GetDelegate());
}

}  // namespace views
