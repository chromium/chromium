// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/constrained_window/native_web_contents_modal_dialog_manager_views.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/web_modal/single_web_contents_dialog_manager.h"
#include "components/web_modal/test_web_contents_modal_dialog_host.h"
#include "components/web_modal/test_web_contents_modal_dialog_manager_delegate.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/test_views.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"

#if defined(USE_AURA)
#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "ui/aura/window.h"
#include "ui/wm/core/transient_window_manager.h"
#include "ui/wm/core/transient_window_observer.h"
#include "ui/wm/core/window_animations.h"
#include "ui/wm/core/window_properties.h"
#include "ui/wm/core/window_util.h"
#endif

namespace constrained_window {

namespace {

class CloseWidgetOnBoundsChangedObserver : public views::WidgetObserver {
 public:
  explicit CloseWidgetOnBoundsChangedObserver(views::Widget* widget) {
    observation_.Observe(widget);
  }

  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override {
    observation_.Reset();
    widget->Close();
  }

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

class CloseWidgetOnShownObserver : public views::WidgetObserver {
 public:
  explicit CloseWidgetOnShownObserver(views::Widget* widget) {
    observation_.Observe(widget);
  }

  void OnWidgetVisibilityChanged(views::Widget* widget, bool visible) override {
    if (!visible) {
      return;
    }
    observation_.Reset();
    widget->Close();
  }

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
      this};
};

class CloseOnReparentView : public views::View {
  METADATA_HEADER(CloseOnReparentView, views::View)

 public:
  CloseOnReparentView() = default;
  ~CloseOnReparentView() override = default;

  void Arm() { armed_ = true; }

 protected:
  // views::View:
  void NativeViewHierarchyChanged() override {
    views::View::NativeViewHierarchyChanged();
    if (!armed_) {
      return;
    }
    armed_ = false;
    GetWidget()->Close();
  }

 private:
  bool armed_ = false;
};

BEGIN_METADATA(CloseOnReparentView)
END_METADATA

class CloseOnFocusView : public views::View {
  METADATA_HEADER(CloseOnFocusView, views::View)

 public:
  CloseOnFocusView() { SetFocusBehavior(FocusBehavior::ALWAYS); }
  ~CloseOnFocusView() override = default;

  void Arm() { armed_ = true; }

 protected:
  // views::View:
  void OnFocus() override {
    views::View::OnFocus();
    if (!armed_) {
      return;
    }
    armed_ = false;
    GetWidget()->Close();
  }

 private:
  bool armed_ = false;
};

BEGIN_METADATA(CloseOnFocusView)
END_METADATA

#if defined(USE_AURA)
class CloseWidgetOnTransientParentRemovedObserver final
    : public wm::TransientWindowObserver {
 public:
  // `widget` must be non-null and outlive this observer.
  CloseWidgetOnTransientParentRemovedObserver(
      views::Widget* widget,
      wm::TransientWindowManager* transient_window_manager)
      : widget_(CHECK_DEREF(widget)) {
    observation_.Observe(transient_window_manager);
  }

  void OnTransientParentChanged(aura::Window* new_parent) override {
    if (new_parent) {
      return;
    }
    observation_.Reset();
    widget_->Close();
  }

  void OnTransientChildAdded(aura::Window* /*window*/,
                             aura::Window* /*transient*/) override {}
  void OnTransientChildRemoved(aura::Window* /*window*/,
                               aura::Window* /*transient*/) override {}

 private:
  const raw_ref<views::Widget> widget_;
  base::ScopedObservation<wm::TransientWindowManager,
                          wm::TransientWindowObserver>
      observation_{this};
};
#endif

class DeletingDialogManagerDelegate
    : public web_modal::SingleWebContentsDialogManagerDelegate {
 public:
  explicit DeletingDialogManagerDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {}

  content::WebContents* GetWebContents() const override {
    return web_contents_;
  }
  void WillClose(gfx::NativeWindow dialog) override { manager.reset(); }

  std::unique_ptr<NativeWebContentsModalDialogManagerViews> manager;

 private:
  raw_ptr<content::WebContents> web_contents_;
};

class NativeWebContentsModalDialogManagerViewsTest
    : public views::ViewsTestBase {
 public:
  NativeWebContentsModalDialogManagerViewsTest()
      : views::ViewsTestBase(std::unique_ptr<base::test::TaskEnvironment>(
            std::make_unique<content::BrowserTaskEnvironment>())) {}

  void SetUp() override {
    views::ViewsTestBase::SetUp();

    host_widget_ =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    host_widget_->SetBounds(gfx::Rect(0, 0, 800, 600));
    host_widget_->Show();

    dialog_host_ = std::make_unique<web_modal::TestWebContentsModalDialogHost>(
        host_widget_->GetNativeView());
    dialog_host_->set_max_dialog_size(gfx::Size(500, 500));

    dialog_delegate_ = std::make_unique<
        web_modal::TestWebContentsModalDialogManagerDelegate>();
    dialog_delegate_->set_web_contents_modal_dialog_host(dialog_host_.get());

    browser_context_ = std::make_unique<content::TestBrowserContext>();
    web_contents_factory_ = std::make_unique<content::TestWebContentsFactory>();
    web_contents_ =
        web_contents_factory_->CreateWebContents(browser_context_.get());

    web_modal::WebContentsModalDialogManager::CreateForWebContents(
        web_contents_);
    web_modal::WebContentsModalDialogManager::FromWebContents(web_contents_)
        ->SetDelegate(dialog_delegate_.get());
  }

  void TearDown() override {
    if (web_contents_) {
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents_)
          ->SetDelegate(nullptr);
    }
    web_contents_ = nullptr;
    web_contents_factory_.reset();
    browser_context_.reset();
    dialog_delegate_.reset();
    dialog_host_.reset();
    host_widget_.reset();
    views::ViewsTestBase::TearDown();
  }

 protected:
  content::WebContents* web_contents() { return web_contents_; }
  views::Widget* host_widget() { return host_widget_.get(); }
  web_modal::TestWebContentsModalDialogHost* dialog_host() {
    return dialog_host_.get();
  }
  web_modal::TestWebContentsModalDialogManagerDelegate* dialog_delegate() {
    return dialog_delegate_.get();
  }

 private:
  std::unique_ptr<views::Widget> host_widget_;
  std::unique_ptr<web_modal::TestWebContentsModalDialogHost> dialog_host_;
  std::unique_ptr<web_modal::TestWebContentsModalDialogManagerDelegate>
      dialog_delegate_;
  std::unique_ptr<content::TestBrowserContext> browser_context_;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
};

// Regression test for https://crbug.com/590071831: synchronously closing a
// dialog during a host position update must cleanly close it.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       CloseDialogReentrantlyOnPositionRequiresUpdate) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);
  auto contents = std::make_unique<views::StaticSizedView>(gfx::Size(400, 400));
  contents->set_minimum_size(gfx::Size());
  delegate->SetContentsView(std::move(contents));

  std::unique_ptr<views::Widget> widget = ShowWebModalDialogViewsOwned(
      delegate.get(), web_contents(),
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);

  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents());
  ASSERT_TRUE(manager);
  ASSERT_TRUE(manager->IsDialogActive());
  ASSERT_FALSE(widget->IsClosed());

  CloseWidgetOnBoundsChangedObserver close_observer(widget.get());
  dialog_host()->set_max_dialog_size(gfx::Size(300, 300));
  dialog_host()->NotifyPositionRequiresUpdate();

  EXPECT_TRUE(widget->IsClosed());
  EXPECT_FALSE(manager->IsDialogActive());
}

// Synchronously closing a dialog when switching to a new host must cleanly
// close it.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       CloseDialogReentrantlyOnHostChanged) {
  dialog_host()->set_max_dialog_size(gfx::Size(400, 400));

  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);
  auto* close_view =
      delegate->SetContentsView(std::make_unique<CloseOnReparentView>());

  std::unique_ptr<views::Widget> widget = base::WrapUnique(
      CreateWebModalDialogViews(delegate.get(), web_contents()));

  DeletingDialogManagerDelegate deleting_delegate(web_contents());
  deleting_delegate.manager =
      std::make_unique<NativeWebContentsModalDialogManagerViews>(
          widget->GetNativeWindow(), &deleting_delegate);
  deleting_delegate.manager->HostChanged(dialog_host());
  ASSERT_NE(deleting_delegate.manager, nullptr);
  ASSERT_FALSE(widget->IsClosed());

  std::unique_ptr<views::Widget> second_host_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  second_host_widget->SetBounds(gfx::Rect(0, 0, 800, 600));
  second_host_widget->Show();
  web_modal::TestWebContentsModalDialogHost second_host(
      second_host_widget->GetNativeView());
  second_host.set_max_dialog_size(gfx::Size(400, 400));

  close_view->Arm();
  deleting_delegate.manager->HostChanged(&second_host);

  EXPECT_EQ(deleting_delegate.manager, nullptr);
  EXPECT_TRUE(widget->IsClosed());
}

// Synchronously closing a dialog as it becomes visible must cleanly close it.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       CloseDialogReentrantlyOnShow) {
  dialog_host()->set_max_dialog_size(gfx::Size(400, 400));

  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents());
  ASSERT_TRUE(manager);
  web_modal::WebContentsModalDialogManager::TestApi test_api(manager);

  dialog_delegate()->set_web_contents_visible(false);
  test_api.WebContentsVisibilityChanged(content::Visibility::HIDDEN);

  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);

  std::unique_ptr<views::Widget> widget = ShowWebModalDialogViewsOwned(
      delegate.get(), web_contents(),
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ASSERT_TRUE(manager->IsDialogActive());
  ASSERT_FALSE(widget->IsVisible());

  CloseWidgetOnShownObserver close_observer(widget.get());
  dialog_delegate()->set_web_contents_visible(true);
  test_api.WebContentsVisibilityChanged(content::Visibility::VISIBLE);

  EXPECT_TRUE(widget->IsClosed());
  EXPECT_FALSE(manager->IsDialogActive());
}

// Synchronously closing a dialog while focusing its initially focused view must
// cleanly close it.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       CloseDialogReentrantlyOnFocus) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);
  auto* close_view =
      delegate->SetContentsView(std::make_unique<CloseOnFocusView>());
  delegate->SetInitiallyFocusedView(close_view);

  std::unique_ptr<views::Widget> widget = ShowWebModalDialogViewsOwned(
      delegate.get(), web_contents(),
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);

  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents());
  ASSERT_TRUE(manager);
  ASSERT_TRUE(manager->IsDialogActive());
  ASSERT_FALSE(widget->IsClosed());

  widget->GetFocusManager()->SetFocusedView(nullptr);
  close_view->Arm();
  manager->FocusTopmostDialog();

  EXPECT_TRUE(widget->IsClosed());
  EXPECT_FALSE(manager->IsDialogActive());
}

// Detaching the host after it begins destroying must keep Show() from
// displaying the dialog until a new live host is attached.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       HostChangedToNullPreservesHostDestroying) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);

  std::unique_ptr<views::Widget> widget = base::WrapUnique(
      CreateWebModalDialogViews(delegate.get(), web_contents()));

  DeletingDialogManagerDelegate deleting_delegate(web_contents());
  deleting_delegate.manager =
      std::make_unique<NativeWebContentsModalDialogManagerViews>(
          widget->GetNativeWindow(), &deleting_delegate);

  std::unique_ptr<views::Widget> transient_host_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  transient_host_widget->SetBounds(gfx::Rect(0, 0, 800, 600));
  transient_host_widget->Show();
  std::optional<web_modal::TestWebContentsModalDialogHost> transient_host(
      transient_host_widget->GetNativeView());
  transient_host->set_max_dialog_size(gfx::Size(400, 400));

  deleting_delegate.manager->HostChanged(&*transient_host);
  transient_host.reset();
  deleting_delegate.manager->HostChanged(nullptr);

  // Dialog must remain hidden while no live host is attached.
  deleting_delegate.manager->Show();
  EXPECT_FALSE(widget->IsVisible());

  // Attaching a new live host allows the dialog to be shown again.
  deleting_delegate.manager->HostChanged(dialog_host());
  deleting_delegate.manager->Show();
  EXPECT_TRUE(widget->IsVisible());
}

#if defined(USE_AURA)
// Initial Show() keeps show animations enabled, then disables show animations
// for subsequent Show() calls (e.g., tab switches) while preserving hide
// animations for Close().
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       ShowDisablesShowAnimationAfterFirstShow) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);

  std::unique_ptr<views::Widget> widget = base::WrapUnique(
      CreateWebModalDialogViews(delegate.get(), web_contents()));

  DeletingDialogManagerDelegate deleting_delegate(web_contents());
  deleting_delegate.manager =
      std::make_unique<NativeWebContentsModalDialogManagerViews>(
          widget->GetNativeWindow(), &deleting_delegate);
  deleting_delegate.manager->HostChanged(dialog_host());

  EXPECT_TRUE(wm::HasWindowVisibilityAnimationTransition(
      widget->GetNativeWindow(), wm::ANIMATE_SHOW));
  EXPECT_TRUE(wm::HasWindowVisibilityAnimationTransition(
      widget->GetNativeWindow(), wm::ANIMATE_HIDE));

  deleting_delegate.manager->Show();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(wm::HasWindowVisibilityAnimationTransition(
      widget->GetNativeWindow(), wm::ANIMATE_SHOW));
  EXPECT_TRUE(wm::HasWindowVisibilityAnimationTransition(
      widget->GetNativeWindow(), wm::ANIMATE_HIDE));

  deleting_delegate.manager->Hide();
  EXPECT_FALSE(widget->IsVisible());

  deleting_delegate.manager->Show();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(wm::HasWindowVisibilityAnimationTransition(
      widget->GetNativeWindow(), wm::ANIMATE_SHOW));
  EXPECT_TRUE(wm::HasWindowVisibilityAnimationTransition(
      widget->GetNativeWindow(), wm::ANIMATE_HIDE));
}

// Sibling top-level Aura dialogs must re-show when their transient parent
// restores while WebContents remained visible (e.g. during window capture),
// and stay hidden if the tab was hidden while the host was hidden.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       SiblingDialogReshowsWhenTransientParentRestores) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);
  delegate->set_force_top_level_for_child_modal(true);

  std::unique_ptr<views::Widget> widget = ShowWebModalDialogViewsOwned(
      delegate.get(), web_contents(),
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ASSERT_TRUE(widget->is_top_level());
  ASSERT_FALSE(widget->GetIsDesktopWidget());
  EXPECT_TRUE(widget->IsVisible());

  // Hiding the transient parent hides the sibling dialog even if WebContents
  // visibility does not change; restoring the parent re-shows it.
  host_widget()->Hide();
  EXPECT_FALSE(widget->IsVisible());
  host_widget()->Show();
  EXPECT_TRUE(widget->IsVisible());

  // Switching to another tab while the host is hidden must keep the dialog
  // hidden when the host restores until the tab becomes visible again.
  auto* manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents());
  ASSERT_TRUE(manager);
  web_modal::WebContentsModalDialogManager::TestApi test_api(manager);

  host_widget()->Hide();
  EXPECT_FALSE(widget->IsVisible());
  dialog_delegate()->set_web_contents_visible(false);
  test_api.WebContentsVisibilityChanged(content::Visibility::HIDDEN);

  host_widget()->Show();
  EXPECT_FALSE(widget->IsVisible());

  dialog_delegate()->set_web_contents_visible(true);
  test_api.WebContentsVisibilityChanged(content::Visibility::VISIBLE);
  EXPECT_TRUE(widget->IsVisible());
}

// Synchronously closing a sibling dialog when removing its old transient
// parent during HostChanged must cleanly close it without use-after-free.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       CloseSiblingDialogReentrantlyOnTransientParentRemoval) {
  dialog_host()->set_max_dialog_size(gfx::Size(400, 400));

  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);
  delegate->set_force_top_level_for_child_modal(true);

  std::unique_ptr<views::Widget> widget = base::WrapUnique(
      CreateWebModalDialogViews(delegate.get(), web_contents()));
  ASSERT_TRUE(widget->is_top_level());
  ASSERT_FALSE(widget->GetIsDesktopWidget());

  DeletingDialogManagerDelegate deleting_delegate(web_contents());
  deleting_delegate.manager =
      std::make_unique<NativeWebContentsModalDialogManagerViews>(
          widget->GetNativeWindow(), &deleting_delegate);
  deleting_delegate.manager->HostChanged(dialog_host());
  ASSERT_NE(deleting_delegate.manager, nullptr);
  ASSERT_EQ(wm::GetTransientParent(widget->GetNativeWindow()),
            host_widget()->GetNativeView());

  std::unique_ptr<views::Widget> second_host_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  second_host_widget->SetBounds(gfx::Rect(0, 0, 800, 600));
  second_host_widget->Show();
  web_modal::TestWebContentsModalDialogHost second_host(
      second_host_widget->GetNativeView());
  second_host.set_max_dialog_size(gfx::Size(400, 400));

  CloseWidgetOnTransientParentRemovedObserver close_observer(
      widget.get(),
      wm::TransientWindowManager::GetOrCreate(widget->GetNativeWindow()));
  deleting_delegate.manager->HostChanged(&second_host);

  EXPECT_EQ(deleting_delegate.manager, nullptr);
  EXPECT_TRUE(widget->IsClosed());
}

// Sibling top-level Aura dialogs must reparent into a new host's container,
// update their transient parent, and stay hidden while the host is hidden.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       SiblingDialogReparentsAndSyncsVisibilityOnHostChanged) {
  dialog_host()->set_max_dialog_size(gfx::Size(400, 400));

  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);
  delegate->set_force_top_level_for_child_modal(true);

  std::unique_ptr<views::Widget> widget = base::WrapUnique(
      CreateWebModalDialogViews(delegate.get(), web_contents()));
  ASSERT_TRUE(widget->is_top_level());
  ASSERT_FALSE(widget->GetIsDesktopWidget());

  DeletingDialogManagerDelegate deleting_delegate(web_contents());
  deleting_delegate.manager =
      std::make_unique<NativeWebContentsModalDialogManagerViews>(
          widget->GetNativeWindow(), &deleting_delegate);

  // Calling Show() while the transient parent is hidden must keep the sibling
  // dialog hidden until the parent is shown.
  host_widget()->Hide();
  deleting_delegate.manager->HostChanged(dialog_host());
  deleting_delegate.manager->Show();
  EXPECT_FALSE(widget->IsVisible());

  host_widget()->Show();
  EXPECT_TRUE(widget->IsVisible());

  // Visibility changes on unrelated child windows of the transient parent must
  // be ignored by TransientParentVisibilityObserver.
  views::Widget::InitParams child_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_CONTROL);
  child_params.child = true;
  child_params.parent = host_widget()->GetNativeView();
  auto child_widget = std::make_unique<views::Widget>();
  child_widget->Init(std::move(child_params));
  child_widget->Show();
  child_widget->Hide();
  EXPECT_TRUE(widget->IsVisible());
  child_widget.reset();

  // Create a second host inside a distinct container window and keep it hidden
  // so HostChanged() reparents the sibling and syncs visibility.
  std::unique_ptr<views::Widget> second_container_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  second_container_widget->SetBounds(gfx::Rect(0, 0, 800, 600));
  second_container_widget->Show();

  views::Widget::InitParams second_host_params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_CONTROL);
  second_host_params.child = true;
  second_host_params.parent = second_container_widget->GetNativeView();
  second_host_params.bounds = gfx::Rect(0, 0, 800, 600);
  auto second_host_widget = std::make_unique<views::Widget>();
  second_host_widget->Init(std::move(second_host_params));
  second_host_widget->Hide();
  ASSERT_FALSE(second_host_widget->IsVisible());

  web_modal::TestWebContentsModalDialogHost second_host(
      second_host_widget->GetNativeView());
  second_host.set_max_dialog_size(gfx::Size(400, 400));

  deleting_delegate.manager->HostChanged(&second_host);
  EXPECT_EQ(widget->GetNativeView()->parent(),
            second_container_widget->GetNativeView());
  EXPECT_EQ(wm::GetTransientParent(widget->GetNativeWindow()),
            second_host_widget->GetNativeView());
  EXPECT_FALSE(widget->IsVisible());

  // Switching back to the visible original host reparents and re-shows the
  // sibling dialog.
  deleting_delegate.manager->HostChanged(dialog_host());
  EXPECT_EQ(widget->GetNativeView()->parent(),
            host_widget()->GetNativeView()->parent());
  EXPECT_EQ(wm::GetTransientParent(widget->GetNativeWindow()),
            host_widget()->GetNativeView());
  EXPECT_TRUE(widget->IsVisible());

  // Detaching and re-attaching the same host must resume observing its
  // visibility changes.
  deleting_delegate.manager->HostChanged(nullptr);
  deleting_delegate.manager->HostChanged(dialog_host());
  host_widget()->Hide();
  EXPECT_FALSE(widget->IsVisible());
  host_widget()->Show();
  EXPECT_TRUE(widget->IsVisible());

  widget.reset();
  second_host_widget.reset();
  second_container_widget.reset();
}

// Top-level Aura widgets that do not opt in via
// `force_top_level_for_child_modal()` (e.g., Chrome popup browser windows on
// ChromeOS) must not be treated as sibling dialogs or given transient parents.
TEST_F(NativeWebContentsModalDialogManagerViewsTest,
       TopLevelWidgetWithoutForceFlagNotTreatedAsSibling) {
  auto delegate = std::make_unique<views::DialogDelegate>();
  delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  delegate->SetModalType(ui::mojom::ModalType::kChild);

  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.delegate = delegate.get();
  params.context = GetContext();
  params.bounds = gfx::Rect(0, 0, 300, 200);
  auto widget = std::make_unique<views::Widget>();
  widget->Init(std::move(params));
  ASSERT_TRUE(widget->is_top_level());
  ASSERT_FALSE(widget->GetIsDesktopWidget());

  DeletingDialogManagerDelegate deleting_delegate(web_contents());
  deleting_delegate.manager =
      std::make_unique<NativeWebContentsModalDialogManagerViews>(
          widget->GetNativeWindow(), &deleting_delegate);
  deleting_delegate.manager->HostChanged(dialog_host());

  EXPECT_EQ(wm::GetTransientParent(widget->GetNativeWindow()), nullptr);
  EXPECT_EQ(widget->GetNativeView()->parent(), host_widget()->GetNativeView());

  widget.reset();
}
#endif  // defined(USE_AURA)

}  // namespace

}  // namespace constrained_window
