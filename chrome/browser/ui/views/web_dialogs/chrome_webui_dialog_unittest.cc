// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/web_dialogs/chrome_webui_dialog.h"

#include <memory>
#include <optional>

#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/ui/views/chrome_constrained_window_views_client.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/constrained_window/constrained_window_views_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"

namespace webui_dialog {

namespace {

constexpr int kMinSize = 100;
constexpr int kMaxSize = 500;
constexpr int kResizeSize = 200;

class TestWebUIContentsWrapper : public WebUIContentsWrapper {
 public:
  explicit TestWebUIContentsWrapper(Profile* profile)
      : WebUIContentsWrapper(GURL(""), profile, 0, true, true, true, "Test") {}
  ~TestWebUIContentsWrapper() override = default;

  void ReloadWebContents() override {}
  base::WeakPtr<WebUIContentsWrapper> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<TestWebUIContentsWrapper> weak_ptr_factory_{this};
};

class ChromeWebUIDialogTest : public ChromeViewsTestBase {
 protected:
  ChromeWebUIDialogTest() = default;
  ~ChromeWebUIDialogTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    SetConstrainedWindowViewsClient(CreateChromeConstrainedWindowViewsClient());
    profile_ = std::make_unique<TestingProfile>();
  }

  void TearDown() override {
    constrained_window::SetConstrainedWindowViewsClient(nullptr);
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  TestingProfile* profile() { return profile_.get(); }

  // Helper to create a dialog widget with a test WebContents.
  views::ScopedWidget CreateDialogWidget(
      const WebDialogSpec& spec,
      views::ScopedWidget::OnCloseCallback on_close = {}) {
    auto contents_wrapper =
        std::make_unique<TestWebUIContentsWrapper>(profile());
    auto test_contents =
        content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
    contents_wrapper->SetWebContentsForTesting(std::move(test_contents));

    return ChromeWebUIDialog::Show(GetContext(), std::move(contents_wrapper),
                                   spec, std::move(on_close));
  }

 private:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(ChromeWebUIDialogTest, ShowDialog) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.wait_for_explicit_show = false;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(ChromeWebUIDialogTest, WaitForExplicitShow) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.wait_for_explicit_show = true;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);
  EXPECT_FALSE(widget->IsVisible());

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  delegate->ShowUI();
  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(ChromeWebUIDialogTest, ShowWithoutActivationOnImmediateShow) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.wait_for_explicit_show = false;
  spec.activate_on_show = false;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);
  // Visible without having been activated: a caller showing one dialog per
  // browser window must not raise every window in turn.
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(widget->IsActive());
}

TEST_F(ChromeWebUIDialogTest, ShowWithoutActivationOnExplicitShow) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.wait_for_explicit_show = true;
  spec.activate_on_show = false;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);
  EXPECT_FALSE(widget->IsVisible());

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  delegate->ShowUI();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(widget->IsActive());
}

TEST_F(ChromeWebUIDialogTest, ShowUIRedundantCallsAreSafe) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.wait_for_explicit_show = true;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  delegate->ShowUI();
  delegate->ShowUI();
  delegate->ShowUI();

  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(ChromeWebUIDialogTest, CloseUIClosesWidget) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  bool close_called = false;
  views::ScopedWidget widget = CreateDialogWidget(
      spec, base::BindLambdaForTesting(
                [&](views::Widget::ClosedReason) { close_called = true; }));
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  EXPECT_FALSE(close_called);

  delegate->CloseUI();

  EXPECT_TRUE(close_called);
  EXPECT_FALSE(widget);
}

TEST_F(ChromeWebUIDialogTest, AutoResizeWithinBounds) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  // Simulate auto-resize signal from WebUI.
  delegate->ResizeDueToAutoResize(nullptr, gfx::Size(kResizeSize, kResizeSize));

  EXPECT_EQ(delegate->web_view()->GetPreferredSize(),
            gfx::Size(kResizeSize, kResizeSize));
}

TEST_F(ChromeWebUIDialogTest, AutoResizeClampsToMinSize) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(200, 200);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  // Attempt to resize to 50x50, which is smaller than min_size (200x200).
  delegate->ResizeDueToAutoResize(nullptr, gfx::Size(50, 50));

  EXPECT_EQ(delegate->web_view()->GetPreferredSize(), gfx::Size(200, 200));
}

TEST_F(ChromeWebUIDialogTest, AutoResizeClampsToMaxSize) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(300, 300);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  // Attempt to resize to 800x800, which is larger than max_size (300x300).
  delegate->ResizeDueToAutoResize(nullptr, gfx::Size(800, 800));

  EXPECT_EQ(delegate->web_view()->GetPreferredSize(), gfx::Size(300, 300));
}

TEST_F(ChromeWebUIDialogTest, AutoResizeCapsRendererMaxToWorkArea) {
  const gfx::Rect primary_work_area =
      display::Screen::Get()->GetPrimaryDisplay().work_area();
  ASSERT_FALSE(primary_work_area.IsEmpty());

  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  // Taller than the display.
  spec.max_size = gfx::Size(615, primary_work_area.height() + 400);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  // The cap follows the work area of the display the widget is on.
  const gfx::Rect work_area = widget->GetWorkAreaBoundsInScreen();
  ASSERT_FALSE(work_area.IsEmpty());
  ASSERT_LT(work_area.height(), spec.max_size.height());

  // Content that overflows the display as well, so only the capped bounds can
  // satisfy the reported size.
  delegate->ResizeDueToAutoResize(nullptr,
                                  gfx::Size(615, work_area.height() + 200));

  const gfx::Size renderer_max = delegate->web_view()->AutoResizeMaxSize();
  EXPECT_LT(renderer_max.height(), spec.max_size.height());
  EXPECT_LE(renderer_max.height(), work_area.height());
  // The renderer is never allowed to lay out taller than what the widget can
  // show, so nothing is clipped without a scrollbar.
  EXPECT_EQ(delegate->web_view()->GetPreferredSize(), renderer_max);
}

TEST_F(ChromeWebUIDialogTest, AutoResizeKeepsSpecMaxWhenItFitsTheDisplay) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(300, 300);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  delegate->ResizeDueToAutoResize(nullptr, gfx::Size(200, 200));

  EXPECT_EQ(gfx::Size(300, 300), delegate->web_view()->AutoResizeMaxSize());
}

TEST_F(ChromeWebUIDialogTest, AutoResizeWithUnboundedMaxSizeIsContentDriven) {
  // Sizes stay well inside the 800x600 test display so the work-area clamp is
  // not what this measures.
  WebDialogSpec spec;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  delegate->ResizeDueToAutoResize(nullptr, gfx::Size(300, 250));

  EXPECT_EQ(delegate->web_view()->GetPreferredSize(), gfx::Size(300, 250));
}

TEST_F(ChromeWebUIDialogTest, AutoResizeLocksWidthWithUnboundedHeight) {
  // Width is pinned by min == max; height is left unconstrained.
  WebDialogSpec spec;
  spec.min_size = gfx::Size(300, 0);
  spec.max_size = gfx::Size(300, 0);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  delegate->ResizeDueToAutoResize(nullptr, gfx::Size(700, 250));

  EXPECT_EQ(delegate->web_view()->GetPreferredSize(), gfx::Size(300, 250));
}

TEST_F(ChromeWebUIDialogTest, CornerRadiusClipping) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.corner_radius = 12;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  auto* web_view = delegate->web_view();

  // The holder is created and manages the NativeView.
  EXPECT_TRUE(web_view->holder());
}

TEST_F(ChromeWebUIDialogTest, ModalityBrowserModal) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.modal_type = ui::mojom::ModalType::kWindow;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  EXPECT_EQ(widget->widget_delegate()->GetModalType(),
            ui::mojom::ModalType::kWindow);
}

TEST_F(ChromeWebUIDialogTest, ModalityModeless) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.modal_type = ui::mojom::ModalType::kNone;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  EXPECT_EQ(widget->widget_delegate()->GetModalType(),
            ui::mojom::ModalType::kNone);
}

TEST_F(ChromeWebUIDialogTest, DialogButtons) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  // Specify OK and Cancel buttons.
  spec.buttons = static_cast<int>(ui::mojom::DialogButton::kOk) |
                 static_cast<int>(ui::mojom::DialogButton::kCancel);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  EXPECT_EQ(widget->widget_delegate()->AsDialogDelegate()->buttons(),
            spec.buttons);
}

TEST_F(ChromeWebUIDialogTest, NoWindowSizeControlsByDefault) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);
  // A modal WebUI dialog offers no minimize, maximize or user resize; sizing
  // is driven by the content.
  views::WidgetDelegate* delegate = widget->widget_delegate();
  EXPECT_FALSE(delegate->CanMinimize());
  EXPECT_FALSE(delegate->CanMaximize());
  EXPECT_FALSE(delegate->CanResize());
}

TEST_F(ChromeWebUIDialogTest, WindowSizeControlsWhenRequested) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.has_window_size_controls = true;
  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);
  views::WidgetDelegate* delegate = widget->widget_delegate();
  EXPECT_TRUE(delegate->CanMinimize());
  EXPECT_TRUE(delegate->CanMaximize());
  EXPECT_TRUE(delegate->CanResize());
}

TEST_F(ChromeWebUIDialogTest, ShowCloseButton) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.show_close_button = true;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  EXPECT_TRUE(widget->widget_delegate()->ShouldShowCloseButton());
}

TEST_F(ChromeWebUIDialogTest, AddNewContentsInvokesCallback) {
  const GURL kTargetUrl("https://example.test/policy");

  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  GURL observed_url;
  ui::mojom::WindowOpenDisposition observed_disposition =
      ui::mojom::WindowOpenDisposition::kUnknown;
  spec.add_new_contents_callback = base::BindLambdaForTesting(
      [&](content::WebContents* source,
          std::unique_ptr<content::WebContents> new_contents,
          const GURL& target_url, ui::mojom::WindowOpenDisposition disposition,
          const blink::mojom::WindowFeatures& window_features,
          bool user_gesture) -> content::WebContents* {
        observed_url = target_url;
        observed_disposition = disposition;
        return nullptr;
      });

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  blink::mojom::WindowFeatures window_features;
  delegate->AddNewContents(/*source=*/nullptr, /*new_contents=*/nullptr,
                           kTargetUrl,
                           ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                           window_features, /*user_gesture=*/true,
                           /*was_blocked=*/nullptr);

  EXPECT_EQ(observed_url, kTargetUrl);
  EXPECT_EQ(observed_disposition,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

TEST_F(ChromeWebUIDialogTest, AddNewContentsWithoutCallbackDropsRequest) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  blink::mojom::WindowFeatures window_features;
  EXPECT_EQ(
      delegate->AddNewContents(
          /*source=*/nullptr, /*new_contents=*/nullptr,
          GURL("https://example.test/"),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab, window_features,
          /*user_gesture=*/true, /*was_blocked=*/nullptr),
      nullptr);
}

TEST_F(ChromeWebUIDialogTest, EscShouldCancelDialogOverride) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.esc_should_cancel_dialog_override = false;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  // Without the override a buttonless dialog would report a cancel.
  EXPECT_FALSE(
      widget->widget_delegate()->AsDialogDelegate()->EscShouldCancelDialog());
}

TEST_F(ChromeWebUIDialogTest, EscShouldCancelDialogDefaultsToDialogDelegate) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  EXPECT_TRUE(
      widget->widget_delegate()->AsDialogDelegate()->EscShouldCancelDialog());
}

TEST_F(ChromeWebUIDialogTest, ElementIdentifierSet) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestElementId);

  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.element_identifier = kTestElementId;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  views::WebView* web_view = delegate->web_view();

  EXPECT_EQ(web_view->GetProperty(views::kElementIdentifierKey),
            spec.element_identifier);
}

TEST_F(ChromeWebUIDialogTest, DialogElementIdentifierIsDistinctFromWebView) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestDialogId);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestWebViewId);

  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);
  spec.element_identifier = kTestWebViewId;
  spec.dialog_element_identifier = kTestDialogId;

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  views::View* contents_view = widget->widget_delegate()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Both must be observable at once, so they cannot share a View.
  EXPECT_NE(contents_view, delegate->web_view());
  EXPECT_EQ(contents_view->GetProperty(views::kElementIdentifierKey),
            kTestDialogId);
  EXPECT_EQ(delegate->web_view()->GetProperty(views::kElementIdentifierKey),
            kTestWebViewId);
}

TEST_F(ChromeWebUIDialogTest, InitiallyFocusedViewIsWebView) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());

  EXPECT_EQ(widget->widget_delegate()->GetInitiallyFocusedView(),
            delegate->web_view());
}

TEST_F(ChromeWebUIDialogTest, CloseUIReapsWidgetAndDefersDelegateDestruction) {
  WebDialogSpec spec;
  spec.min_size = gfx::Size(kMinSize, kMinSize);
  spec.max_size = gfx::Size(kMaxSize, kMaxSize);

  views::ScopedWidget widget = CreateDialogWidget(spec);
  ASSERT_TRUE(widget);

  auto* delegate = static_cast<ChromeWebUIDialog*>(widget->widget_delegate());
  base::WeakPtr<content::WebContents> web_contents =
      delegate->web_view()->GetWebContents()->GetWeakPtr();
  ASSERT_TRUE(web_contents);

  delegate->CloseUI();

  // ScopedWidget reaps the Widget synchronously without a custom close
  // callback and defers ChromeWebUIDialog and WebContents teardown by one
  // task via DeleteSoon.
  EXPECT_FALSE(widget);
  EXPECT_TRUE(web_contents);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !web_contents; }));
}

}  // namespace
}  // namespace webui_dialog
