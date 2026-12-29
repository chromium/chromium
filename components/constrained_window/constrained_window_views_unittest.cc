// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/constrained_window/constrained_window_views.h"

#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "components/constrained_window/constrained_window_views_client.h"
#include "components/web_modal/test_web_contents_modal_dialog_host.h"
#include "components/web_modal/test_web_contents_modal_dialog_manager_delegate.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_web_contents_factory.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#endif

using views::Widget;

namespace constrained_window {
namespace {

// Test client that returns a null modal dialog host and resolves the dialog
// host view from the parent window's widget when available.
class TestConstrainedWindowViewsClient
    : public constrained_window::ConstrainedWindowViewsClient {
 public:
  TestConstrainedWindowViewsClient() = default;

  TestConstrainedWindowViewsClient(const TestConstrainedWindowViewsClient&) =
      delete;
  TestConstrainedWindowViewsClient& operator=(
      const TestConstrainedWindowViewsClient&) = delete;

  // ConstrainedWindowViewsClient:
  web_modal::ModalDialogHost* GetModalDialogHost(
      gfx::NativeWindow parent) override {
    return nullptr;
  }
  gfx::NativeView GetDialogHostView(gfx::NativeWindow parent) override {
    views::Widget* widget = views::Widget::GetWidgetForNativeWindow(parent);
    return widget ? widget->GetNativeView() : gfx::NativeView();
  }
};

#if !BUILDFLAG(IS_APPLE)
class OffsetModalDialogHost : public web_modal::TestWebContentsModalDialogHost {
 public:
  OffsetModalDialogHost(gfx::NativeView host_view, gfx::Point position)
      : TestWebContentsModalDialogHost(host_view), position_(position) {}

  gfx::Point GetDialogPosition(const gfx::Size& size) override {
    return position_;
  }

 private:
  const gfx::Point position_;
};
#endif  // !BUILDFLAG(IS_APPLE)

// ViewsDelegate to provide context to dialog creation functions such as
// CreateBrowserModalDialogViews() which do not allow InitParams to be set, and
// pass a null |context| argument to DialogDelegate::CreateDialogWidget().
class TestViewsDelegateWithContext : public views::TestViewsDelegate {
 public:
  TestViewsDelegateWithContext() = default;

  TestViewsDelegateWithContext(const TestViewsDelegateWithContext&) = delete;
  TestViewsDelegateWithContext& operator=(const TestViewsDelegateWithContext&) =
      delete;

  void set_context(gfx::NativeWindow context) { context_ = context; }

  // ViewsDelegate:
  void OnBeforeWidgetInit(
      views::Widget::InitParams* params,
      views::internal::NativeWidgetDelegate* delegate) override {
    if (!params->context)
      params->context = context_;
    TestViewsDelegate::OnBeforeWidgetInit(params, delegate);
  }

 private:
  gfx::NativeWindow context_ = gfx::NativeWindow();
};

class ConstrainedWindowViewsTest : public views::ViewsTestBase {
 public:
  ConstrainedWindowViewsTest() = default;

  ConstrainedWindowViewsTest(const ConstrainedWindowViewsTest&) = delete;
  ConstrainedWindowViewsTest& operator=(const ConstrainedWindowViewsTest&) =
      delete;

  ~ConstrainedWindowViewsTest() override = default;

  // views::ViewsTestBase:
  std::unique_ptr<views::TestViewsDelegate> CreateTestViewsDelegate() override {
    return std::make_unique<TestViewsDelegateWithContext>();
  }

  void SetUp() override {
    views::ViewsTestBase::SetUp();
    // `GetContext()` is only valid after `ViewsTestBase::SetUp()`.
    static_cast<TestViewsDelegateWithContext*>(test_views_delegate())
        ->set_context(GetContext());

    delegate_ = std::make_unique<views::DialogDelegate>();
    auto contents = std::make_unique<views::StaticSizedView>();
    contents_ = delegate_->SetContentsView(std::move(contents));

    dialog_ = views::DialogDelegate::CreateDialogWidget(
        delegate_.get(), GetContext(), gfx::NativeView());

    // Create a dialog host sufficiently large enough to accommodate dialog
    // size changes during testing.
    dialog_host_widget_ =
        CreateTestWidget(views::Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET);
    dialog_host_widget_->SetBounds(GetPrimaryDisplayWorkArea());
    dialog_host_ = std::make_unique<web_modal::TestWebContentsModalDialogHost>(
        dialog_host_widget_->GetNativeView());
    dialog_host_->set_max_dialog_size(gfx::Size(5000, 5000));

    // Make sure the dialog size is dominated by the preferred size of the
    // contents.
    gfx::Size preferred_size = dialog()->GetRootView()->GetPreferredSize({});
    preferred_size.Enlarge(300, 300);
    contents_->SetPreferredSize(preferred_size);
  }

  void TearDown() override {
    SetConstrainedWindowViewsClient(nullptr);
    contents_ = nullptr;
    dialog_host_widget_->CloseNow();
    dialog_host_widget_.reset();
    dialog_host_.reset();
    dialog_.ExtractAsDangling()->CloseNow();
    ViewsTestBase::TearDown();
  }

  gfx::Size GetDialogSize() {
    return dialog()->GetRootView()->GetBoundsInScreen().size();
  }

  gfx::Rect GetPrimaryDisplayWorkArea() const {
    return display::Screen::Get()->GetPrimaryDisplay().work_area();
  }

  views::DialogDelegate* delegate() { return delegate_.get(); }
  views::View* contents() { return contents_; }
  web_modal::TestWebContentsModalDialogHost* dialog_host() {
    return dialog_host_.get();
  }
  Widget* dialog_host_widget() { return dialog_host_widget_.get(); }
  Widget* dialog() { return dialog_; }

 protected:
  explicit ConstrainedWindowViewsTest(
      std::unique_ptr<base::test::TaskEnvironment> task_environment)
      : views::ViewsTestBase(std::move(task_environment)) {}

 private:
  std::unique_ptr<views::DialogDelegate> delegate_;
  raw_ptr<views::View> contents_ = nullptr;
  std::unique_ptr<web_modal::TestWebContentsModalDialogHost> dialog_host_;
  std::unique_ptr<views::Widget> dialog_host_widget_;
  raw_ptr<Widget> dialog_ = nullptr;
};

class ConstrainedWindowViewsWebModalTest : public ConstrainedWindowViewsTest {
 public:
  ConstrainedWindowViewsWebModalTest()
      : ConstrainedWindowViewsTest(std::unique_ptr<base::test::TaskEnvironment>(
            std::make_unique<content::BrowserTaskEnvironment>())) {}

  ConstrainedWindowViewsWebModalTest(
      const ConstrainedWindowViewsWebModalTest&) = delete;
  ConstrainedWindowViewsWebModalTest& operator=(
      const ConstrainedWindowViewsWebModalTest&) = delete;

  ~ConstrainedWindowViewsWebModalTest() override = default;

  void SetUp() override {
    ConstrainedWindowViewsTest::SetUp();

    dialog_host_widget()->Show();

    dialog_delegate_ = std::make_unique<
        web_modal::TestWebContentsModalDialogManagerDelegate>();
    dialog_delegate_->set_web_contents_modal_dialog_host(dialog_host());

    browser_context_ = std::make_unique<content::TestBrowserContext>();
    web_contents_factory_ = std::make_unique<content::TestWebContentsFactory>();
    web_contents_ =
        web_contents_factory_->CreateWebContents(browser_context_.get());
#if defined(USE_AURA)
    dialog_host_widget()->GetNativeView()->AddChild(
        web_contents_->GetNativeView());
#endif

    web_modal::WebContentsModalDialogManager::CreateForWebContents(
        web_contents_);
    web_modal::WebContentsModalDialogManager::FromWebContents(web_contents_)
        ->SetDelegate(dialog_delegate_.get());
  }

  void TearDown() override {
    web_modal::WebContentsModalDialogManager::FromWebContents(web_contents_)
        ->SetDelegate(nullptr);
    web_contents_ = nullptr;
    web_contents_factory_.reset();
    browser_context_.reset();
    dialog_delegate_.reset();
    ConstrainedWindowViewsTest::TearDown();
  }

 protected:
  content::WebContents* web_contents() { return web_contents_; }

 private:
  std::unique_ptr<web_modal::TestWebContentsModalDialogManagerDelegate>
      dialog_delegate_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
};

}  // namespace

// Make sure a dialog that increases its preferred size grows on the next
// position update.
TEST_F(ConstrainedWindowViewsTest, GrowModalDialogSize) {
  UpdateWidgetModalDialogPosition(dialog(), dialog_host());
  gfx::Size expected_size = GetDialogSize();
  gfx::Size preferred_size = contents()->GetPreferredSize({});
  expected_size.Enlarge(50, 50);
  preferred_size.Enlarge(50, 50);
  contents()->SetPreferredSize(preferred_size);
  UpdateWidgetModalDialogPosition(dialog(), dialog_host());
  EXPECT_EQ(expected_size.ToString(), GetDialogSize().ToString());
}

// Make sure a dialog that reduces its preferred size shrinks on the next
// position update.
TEST_F(ConstrainedWindowViewsTest, ShrinkModalDialogSize) {
  UpdateWidgetModalDialogPosition(dialog(), dialog_host());
  gfx::Size expected_size = GetDialogSize();
  gfx::Size preferred_size = contents()->GetPreferredSize({});
  expected_size.Enlarge(-50, -50);
  preferred_size.Enlarge(-50, -50);
  contents()->SetPreferredSize(preferred_size);
  UpdateWidgetModalDialogPosition(dialog(), dialog_host());
  EXPECT_EQ(expected_size.ToString(), GetDialogSize().ToString());
}

// Make sure browser modal dialogs are not affected by restrictions on web
// content modal dialog maximum sizes.
TEST_F(ConstrainedWindowViewsTest, MaximumBrowserDialogSize) {
  UpdateWidgetModalDialogPosition(dialog(), dialog_host());
  gfx::Size dialog_size = GetDialogSize();
  gfx::Size max_dialog_size = dialog_size;
  max_dialog_size.Enlarge(-50, -50);
  dialog_host()->set_max_dialog_size(max_dialog_size);
  UpdateWidgetModalDialogPosition(dialog(), dialog_host());
  EXPECT_EQ(dialog_size.ToString(), GetDialogSize().ToString());
}

// Web content modal dialogs should not get a size larger than what the dialog
// host gives as the maximum size.
TEST_F(ConstrainedWindowViewsTest, MaximumWebContentsDialogSize) {
  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());
  gfx::Size full_dialog_size = GetDialogSize();
  gfx::Size max_dialog_size = full_dialog_size;
  max_dialog_size.Enlarge(-50, -50);
  dialog_host()->set_max_dialog_size(max_dialog_size);
  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());
  // The top border of the dialog is intentionally drawn outside the area
  // specified by the dialog host, so add it to the size the dialog is expected
  // to occupy.
  gfx::Size expected_size = max_dialog_size;
  expected_size.Enlarge(
      0, dialog()->non_client_view()->frame_view()->GetInsets().top());
  EXPECT_EQ(expected_size.ToString(), GetDialogSize().ToString());

  // Increasing the maximum dialog size should bring the dialog back to its
  // original size.
  max_dialog_size.Enlarge(100, 100);
  dialog_host()->set_max_dialog_size(max_dialog_size);
  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());
  EXPECT_EQ(full_dialog_size.ToString(), GetDialogSize().ToString());
}

// Ensure CreateBrowserModalDialogViews() works correctly with a null parent.
// Flaky on Win10. https://crbug.com/1009182
#if BUILDFLAG(IS_WIN)
#define MAYBE_NullModalParent DISABLED_NullModalParent
#else
#define MAYBE_NullModalParent NullModalParent
#endif
TEST_F(ConstrainedWindowViewsTest, MAYBE_NullModalParent) {
  // Use desktop widgets (except on ChromeOS) for extra coverage.
  test_views_delegate()->set_use_desktop_native_widgets(true);

  SetConstrainedWindowViewsClient(
      std::make_unique<TestConstrainedWindowViewsClient>());
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetModalType(ui::mojom::ModalType::kWindow);
  views::Widget* widget =
      CreateBrowserModalDialogViews(delegate.get(), gfx::NativeWindow());
  widget->Show();
  EXPECT_TRUE(widget->IsVisible());
  widget->CloseNow();
}

// Make sure dialogs hosted by windows partially off-screen are positioned to
// maximize overlap with the screen's working area while respecting the host
// window's viewport.
TEST_F(ConstrainedWindowViewsTest, ClampDialogHostWindowToNearestDisplay) {
  views::Widget* host_widget = dialog_host_widget();
  const gfx::Rect original_host_bounds = host_widget->GetWindowBoundsInScreen();

  // Make sure the dialog will fit fully within the bounds of the window.
  constexpr gfx::Size kPreferredDialogSize = gfx::Size(200, 100);
  contents()->SetPreferredSize(gfx::Size(200, 100));
  EXPECT_LE(kPreferredDialogSize.width(), original_host_bounds.width());
  EXPECT_LE(kPreferredDialogSize.height(), original_host_bounds.height());

  // First, make sure the host and dialog are sized and positioned.
  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());

  const display::Screen* screen = display::Screen::Get();
  const display::Display display = screen->GetPrimaryDisplay();
  // Within the tests there is only 1 display. Error if that ever changes.
  EXPECT_EQ(screen->GetNumDisplays(), 1);
  const gfx::Rect extents = display.work_area();

  // Move the host partially off-screen.
  gfx::Rect host_bounds = host_widget->GetWindowBoundsInScreen();
  host_bounds.set_origin(
      gfx::Point(extents.right() - 50, extents.bottom() - 50));
  host_widget->SetBounds(host_bounds);

  // The host window should be positioned partially off-screen.
  EXPECT_TRUE(extents.Intersects(host_widget->GetWindowBoundsInScreen()));
  EXPECT_FALSE(extents.Contains(host_widget->GetWindowBoundsInScreen()));

  // Update the dialog's position.
  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());
  const gfx::Rect dialog_bounds = dialog()->GetRootView()->GetBoundsInScreen();

  if (SupportsGlobalScreenCoordinates()) {
    if (PlatformClipsChildrenToViewport()) {
      // The dialog should be repositioned to maximize overlap with the display
      // whilst remaining within the host window's bounds.
      EXPECT_TRUE(extents.Intersects(dialog_bounds));
      EXPECT_TRUE(host_bounds.Intersects(dialog_bounds));
      EXPECT_EQ(dialog_bounds.origin(), host_bounds.origin());
    } else {
      // The dialog should be repositioned completely onto the display.
      EXPECT_TRUE(extents.Contains(dialog_bounds));
    }
  } else {
    // The dialog with bounds set using relative positioning should fit within
    // the bounds of the host.
    EXPECT_TRUE(host_bounds.Contains(dialog_bounds));
  }
}

// A top-level dialog whose minimum size is wider than its host (e.g. a narrow
// Document Picture-in-Picture window docked at the right edge of the screen)
// should be positioned at its minimum size and stay fully on the display.
// Otherwise platforms that grow a window to its minimum size without moving
// it (e.g. Windows) can push the dialog buttons off-screen.
TEST_F(ConstrainedWindowViewsTest, TopLevelDialogFloorsToMinimumSize) {
  if (!SupportsGlobalScreenCoordinates()) {
    GTEST_SKIP() << "Dialog bounds are relative to the host on this platform.";
  }
  ASSERT_TRUE(dialog()->is_top_level());

  constexpr gfx::Size kMinimumContentsSize(600, 200);
  auto* static_contents = static_cast<views::StaticSizedView*>(contents());
  static_contents->set_minimum_size(kMinimumContentsSize);
  static_contents->SetPreferredSize(kMinimumContentsSize);
  const gfx::Size minimum_size = dialog()->GetMinimumSize();
  ASSERT_GE(minimum_size.width(), kMinimumContentsSize.width());

  // Dock a host narrower than the dialog's minimum width at the right edge of
  // the work area, and cap the dialog size to the host's width.
  const gfx::Rect work_area = GetPrimaryDisplayWorkArea();
  constexpr int kHostWidth = 300;
  ASSERT_GT(work_area.width(), minimum_size.width());
  dialog_host_widget()->SetBounds(gfx::Rect(work_area.right() - kHostWidth,
                                            work_area.y() + 50, kHostWidth,
                                            minimum_size.height() + 200));
  dialog_host()->set_max_dialog_size(
      gfx::Size(kHostWidth, minimum_size.height() + 200));

  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());

  const gfx::Rect dialog_bounds = dialog()->GetWindowBoundsInScreen();
  EXPECT_GE(dialog_bounds.width(), minimum_size.width());
  EXPECT_GE(dialog_bounds.height(), minimum_size.height());
  EXPECT_TRUE(work_area.Contains(dialog_bounds))
      << dialog_bounds.ToString() << " not in " << work_area.ToString();
}

// A child-modal dialog forced to be a top-level widget shrinks to keep its
// bottom on screen, but not below its minimum size. Near the bottom of the
// screen it moves up instead, so that its buttons stay on screen.
TEST_F(ConstrainedWindowViewsTest, UnclippedChildModalKeepsMinimumHeight) {
  if (!SupportsGlobalScreenCoordinates()) {
    GTEST_SKIP() << "Dialog bounds are relative to the host on this platform.";
  }
  ASSERT_TRUE(dialog()->is_top_level());
  delegate()->set_force_top_level_for_child_modal(true);

  auto* static_contents = static_cast<views::StaticSizedView*>(contents());
  static_contents->set_minimum_size(gfx::Size(300, 200));
  static_contents->SetPreferredSize(gfx::Size(300, 400));
  const gfx::Size minimum_size = dialog()->GetMinimumSize();

  // Leave less room below the top of the host than the minimum height.
  const gfx::Rect work_area = GetPrimaryDisplayWorkArea();
  constexpr int kVisibleHostHeight = 100;
  ASSERT_GT(minimum_size.height(), kVisibleHostHeight);
  ASSERT_GT(work_area.height(), minimum_size.height());
  dialog_host_widget()->SetBounds(gfx::Rect(
      work_area.x() + 100, work_area.bottom() - kVisibleHostHeight, 400, 200));

  UpdateWebContentsModalDialogPosition(dialog(), dialog_host());

  const gfx::Rect dialog_bounds = dialog()->GetWindowBoundsInScreen();
  EXPECT_EQ(dialog_bounds.height(), minimum_size.height());
  EXPECT_TRUE(work_area.Contains(dialog_bounds))
      << dialog_bounds.ToString() << " not in " << work_area.ToString();
}

#if !BUILDFLAG(IS_APPLE)
// Top-level embedded modal dialogs must include the host widget's screen origin
// even when global screen coordinates are unavailable (e.g. Wayland), because
// DesktopScreenPositionClient::SetBounds() subtracts the host root origin.
// Window-modal dialogs on Apple platforms are Cocoa sheets positioned by the
// parent window rather than UpdateWidgetModalDialogPosition().
TEST_F(ConstrainedWindowViewsTest, TopLevelModalDialogMatchesHostOrigin) {
  test_views_delegate()->set_use_desktop_native_widgets(true);
  auto host_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  const gfx::Rect work_area = GetPrimaryDisplayWorkArea();
  host_widget->SetBounds(
      gfx::Rect(work_area.x() + 100, work_area.y() + 80, 500, 400));
  host_widget->Show();

  test_views_delegate()->set_use_desktop_native_widgets(false);
  auto dialog_delegate = std::make_unique<views::DialogDelegate>();
  dialog_delegate->SetModalType(ui::mojom::ModalType::kWindow);
  auto* dialog_contents = dialog_delegate->SetContentsView(
      std::make_unique<views::StaticSizedView>());
  dialog_contents->SetPreferredSize(gfx::Size(200, 100));
  Widget* dialog_widget = views::DialogDelegate::CreateDialogWidget(
      dialog_delegate.get(), gfx::NativeWindow(), host_widget->GetNativeView());
  ASSERT_TRUE(dialog_widget->is_top_level());

  constexpr gfx::Point kDialogPos(60, 40);
  OffsetModalDialogHost host(host_widget->GetNativeView(), kDialogPos);
  UpdateWidgetModalDialogPosition(dialog_widget, &host);

  const int top_inset =
      dialog_widget->non_client_view()->frame_view()->GetInsets().top();
  const gfx::Point expected_origin =
      host_widget->GetClientAreaBoundsInScreen().origin() +
      gfx::Vector2d(kDialogPos.x(), kDialogPos.y() - top_inset);
  EXPECT_EQ(dialog_widget->GetWindowBoundsInScreen().origin(), expected_origin);

  dialog_widget->CloseNow();
  host_widget->CloseNow();
}
#endif  // !BUILDFLAG(IS_APPLE)

// Test that DialogDelegate::SetOwnershipOfNewWidget() controls the ownership of
// the views::Widget created by ShowWebModalDialogViewsOwned().
TEST_F(ConstrainedWindowViewsWebModalTest, ShowWebModalDialogViewsOwned) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);

  std::unique_ptr<views::Widget> widget = ShowWebModalDialogViewsOwned(
      delegate.get(), web_contents(),
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  EXPECT_EQ(widget->ownership(), views::Widget::InitParams::CLIENT_OWNS_WIDGET);
}

// ShowWebModal() falls back to a browser-modal dialog when the WebContents has
// no modal dialog delegate.
TEST_F(ConstrainedWindowViewsWebModalTest, ShowWebModalNoManager) {
  SetConstrainedWindowViewsClient(
      std::make_unique<TestConstrainedWindowViewsClient>());

  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents());
  ASSERT_TRUE(manager);
  manager->SetDelegate(nullptr);

  auto dialog_model =
      ui::DialogModel::Builder(std::make_unique<ui::DialogModelDelegate>())
          .SetTitle(u"Test Title")
          .Build();

  views::Widget* widget = ShowWebModal(std::move(dialog_model), web_contents());
  EXPECT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
  widget->CloseNow();
}

}  // namespace constrained_window
