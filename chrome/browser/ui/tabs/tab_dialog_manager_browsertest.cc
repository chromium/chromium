// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"

#include <memory>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/interaction/polling_state_observer.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/background.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/label.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/url_constants.h"

namespace tabs {

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kWidgetContentsViewElementId);
DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<gfx::Rect>,
                                    kWidgetBoundsState);

std::unique_ptr<views::Widget> CreateWidgetWithNoNonClientView(
    gfx::NativeView parent = gfx::NativeView()) {
  auto content_view = std::make_unique<views::View>();
  content_view->SetPreferredSize(gfx::Size(500, 500));
  content_view->SetBackground(views::CreateSolidBackground(SK_ColorBLUE));

  views::Widget::InitParams widget_params(
      views::Widget::InitParams::Ownership::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::Type::TYPE_WINDOW_FRAMELESS);
  widget_params.bounds = gfx::Rect({0, 0}, content_view->GetPreferredSize());
  widget_params.parent = parent;

  auto widget = std::make_unique<views::Widget>();
  widget->Init(std::move(widget_params));
  CHECK_EQ(widget->non_client_view(), nullptr);

  content_view->SetProperty(views::kElementIdentifierKey,
                            kWidgetContentsViewElementId);
  widget->SetContentsView(std::move(content_view));
  return widget;
}

std::unique_ptr<views::Widget> CreateAutoresizeWidget(gfx::NativeView parent) {
  auto content_view = std::make_unique<views::View>();
  content_view->SetPreferredSize(gfx::Size(500, 500));
  content_view->SetBackground(views::CreateSolidBackground(SK_ColorBLUE));

  views::Widget::InitParams widget_params(
      views::Widget::InitParams::Ownership::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::Type::TYPE_WINDOW_FRAMELESS);
  widget_params.bounds = gfx::Rect({0, 0}, content_view->GetPreferredSize());
  widget_params.autosize = true;
  widget_params.parent = parent;

  auto widget = std::make_unique<views::Widget>();
  widget->Init(std::move(widget_params));
  CHECK_EQ(widget->non_client_view(), nullptr);

  content_view->SetProperty(views::kElementIdentifierKey,
                            kWidgetContentsViewElementId);
  widget->SetContentsView(std::move(content_view));
  return widget;
}

std::unique_ptr<views::Widget> CreateWidgetWithDialogModel() {
  ui::DialogModel::Builder dialog_builder;
  dialog_builder.SetTitle(u"Test Dialog Model")
      .AddParagraph(ui::DialogModelLabel(u"This is a test dialog."), u"",
                    kWidgetContentsViewElementId)
      .AddOkButton(base::DoNothing(),
                   ui::DialogModel::Button::Params().SetLabel(u"OK"));
  auto dialog_model = dialog_builder.Build();

  auto bubble_delegate = std::make_unique<views::BubbleDialogModelHost>(
      std::move(dialog_model), /*anchor_view=*/nullptr,
      views::BubbleBorder::NONE);

  views::Widget::InitParams widget_params(
      views::Widget::InitParams::Ownership::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::Type::TYPE_BUBBLE);

  auto widget = std::make_unique<views::Widget>();
  // BubbleDialogModelHost is owned by the widget.
  widget_params.delegate = bubble_delegate.release();
  // Views-drawn shadows needs a translucent widget background.
  widget_params.opacity =
      views::Widget::InitParams::WindowOpacity::kTranslucent;
  widget->Init(std::move(widget_params));

  return widget;
}

// Observes TabStripModel rather than TabInterface::RegisterBlockedStateChanged
// so closing the tab does not destroy TabModel mid-notification.
class CloseTabOnUnblockObserver : public TabStripModelObserver {
 public:
  CloseTabOnUnblockObserver(TabStripModel* model, TabHandle target_tab)
      : model_(model), target_tab_(target_tab) {
    model_->AddObserver(this);
  }

  void OnTabBlockedStateChanged(TabHandle changed_tab) override {
    if (changed_tab != target_tab_ || tab_closed_) {
      return;
    }
    const int index = model_->GetIndexOfTab(changed_tab.Get());
    if (index != TabStripModel::kNoTab && !model_->IsTabBlocked(index)) {
      tab_closed_ = true;
      model_->CloseWebContentsAt(index, TabCloseTypes::CLOSE_NONE);
    }
  }

  bool tab_closed() const { return tab_closed_; }

 private:
  raw_ptr<TabStripModel> model_;
  TabHandle target_tab_;
  bool tab_closed_ = false;
};

}  // namespace

class TabDialogManagerBrowserTest : public InteractiveBrowserTest {
 public:
  TabDialogManagerBrowserTest() = default;
  ~TabDialogManagerBrowserTest() override = default;

  TabDialogManagerBrowserTest(const TabDialogManagerBrowserTest&) = delete;
  TabDialogManagerBrowserTest& operator=(const TabDialogManagerBrowserTest&) =
      delete;

 protected:
  TabDialogManager* GetTabDialogManager() {
    TabInterface* tab_interface = browser()->GetActiveTabInterface();
    CHECK(tab_interface);
    return TabDialogManager::From(tab_interface);
  }

  gfx::NativeView GetHostNativeView() {
    views::Widget* host = GetTabDialogManager()->GetHostWidget();
    CHECK(host);
    return host->GetNativeView();
  }
};

class TabDialogManagerNavigationBrowserTest
    : public TabDialogManagerBrowserTest {
 public:
  TabDialogManagerNavigationBrowserTest() = default;
  ~TabDialogManagerNavigationBrowserTest() override = default;

  TabDialogManagerNavigationBrowserTest(
      const TabDialogManagerNavigationBrowserTest&) = delete;
  TabDialogManagerNavigationBrowserTest& operator=(
      const TabDialogManagerNavigationBrowserTest&) = delete;

 protected:
  void SetUpOnMainThread() override {
    TabDialogManagerBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->InitializeAndListen());
    embedded_test_server()->StartAcceptingConnections();
  }
};

// Tests that a widget that does not have a non-client view can be shown without
// crashing.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ShowWidgetThatHasNoNonClientView) {
  std::unique_ptr<views::Widget> widget;

  RunTestSequence(
      Do([&]() { widget = CreateWidgetWithNoNonClientView(); }),
      Do([&, this]() {
        TabDialogManager* manager = GetTabDialogManager();
        manager->ShowDialog(widget.get(),
                            std::make_unique<tabs::TabDialogManager::Params>());
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget && widget->IsVisible(); }, true,
                  "Verify widget is visible"));
}

IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest, ShowDialogModel) {
  std::unique_ptr<views::Widget> widget;

  RunTestSequence(
      Do([&]() { widget = CreateWidgetWithDialogModel(); }), Do([&, this]() {
        TabDialogManager* manager = GetTabDialogManager();
        manager->ShowDialog(widget.get(),
                            std::make_unique<tabs::TabDialogManager::Params>());
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget->IsVisible(); }, true,
                  "Verify widget is visible"));
}

// Tests that the widget is closed on cross-site navigation if
// TabDialogManager::Params::close_on_navigate is true.
IN_PROC_BROWSER_TEST_F(TabDialogManagerNavigationBrowserTest,
                       Params_close_on_navigate_true_CrossSiteNavigation) {
  std::unique_ptr<views::Widget> widget_ptr;
  const GURL kInitialUrl =
      embedded_test_server()->GetURL("foo.com", "/title1.html");
  const GURL kDifferentSiteUrl =
      embedded_test_server()->GetURL("bar.com", "/title2.html");

  RunTestSequence(
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kInitialUrl));
      }),
      Do([&]() { widget_ptr = CreateWidgetWithNoNonClientView(); }),
      Do([&, this]() {
        TabDialogManager* manager = GetTabDialogManager();
        auto params = std::make_unique<tabs::TabDialogManager::Params>();
        params->close_on_navigate = true;
        manager->ShowDialog(widget_ptr.get(), std::move(params));
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget_ptr && widget_ptr->IsVisible(); }, true,
                  "Verify widget is initially visible"),
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kDifferentSiteUrl));
      }),
      InAnyContext(WaitForHide(kWidgetContentsViewElementId)));
}

// Tests that the widget is not closed on same-site navigation if
// TabDialogManager::Params::close_on_navigate is true.
IN_PROC_BROWSER_TEST_F(TabDialogManagerNavigationBrowserTest,
                       Params_close_on_navigate_true_SameSiteNavigation) {
  std::unique_ptr<views::Widget> widget_ptr;
  const GURL kInitialUrl =
      embedded_test_server()->GetURL("foo.com", "/title1.html");
  const GURL kSameSiteUrl =
      embedded_test_server()->GetURL("foo.com", "/title2.html");

  RunTestSequence(
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kInitialUrl));
      }),
      Do([&]() { widget_ptr = CreateWidgetWithNoNonClientView(); }),
      Do([&, this]() {
        TabDialogManager* manager = GetTabDialogManager();
        auto params = std::make_unique<tabs::TabDialogManager::Params>();
        params->close_on_navigate = true;
        manager->ShowDialog(widget_ptr.get(), std::move(params));
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget_ptr && widget_ptr->IsVisible(); }, true,
                  "Verify widget is initially visible"),
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kSameSiteUrl));
      }),
      InAnyContext(EnsurePresent(kWidgetContentsViewElementId)));
}

// Tests that the widget is not closed on cross-site navigation if
// TabDialogManager::Params::close_on_navigate is false.
IN_PROC_BROWSER_TEST_F(TabDialogManagerNavigationBrowserTest,
                       Params_close_on_navigate_false_CrossSiteNavigation) {
  std::unique_ptr<views::Widget> widget_ptr;
  const GURL kInitialUrl =
      embedded_test_server()->GetURL("foo.com", "/title1.html");
  const GURL kDifferentSiteUrl =
      embedded_test_server()->GetURL("bar.com", "/title2.html");

  RunTestSequence(
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kInitialUrl));
      }),
      Do([&]() { widget_ptr = CreateWidgetWithNoNonClientView(); }),
      Do([&, this]() {
        TabDialogManager* manager = GetTabDialogManager();
        auto params = std::make_unique<tabs::TabDialogManager::Params>();
        params->close_on_navigate = false;
        manager->ShowDialog(widget_ptr.get(), std::move(params));
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget_ptr && widget_ptr->IsVisible(); }, true,
                  "Verify widget is initially visible"),
      Do([&]() {
        ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), kDifferentSiteUrl));
      }),
      InAnyContext(EnsurePresent(kWidgetContentsViewElementId)));
}

// Tests that the widget is repositioned after its preferred size is changed.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ChangePreferredSizeAfterShow) {
  std::unique_ptr<views::Widget> widget;
  // `kInitialSize` is the same as the size defined in CreateAutoresizeWidget().
  const gfx::Size kInitialSize(500, 500);
  const gfx::Size kNewSize(200, 200);
  gfx::Point initial_origin;

  RunTestSequence(
      Do([&, this]() {
        widget = CreateAutoresizeWidget(GetHostNativeView());
        GetTabDialogManager()->ShowDialog(
            widget.get(), std::make_unique<tabs::TabDialogManager::Params>());
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget && widget->IsVisible(); }, true,
                  "Verify widget is visible"),
      CheckResult(
          [&]() { return widget->GetClientAreaBoundsInScreen().size(); },
          kInitialSize, "Verify initial size"),
      Do([&]() {
        initial_origin = widget->GetClientAreaBoundsInScreen().origin();
        widget->GetContentsView()->SetPreferredSize(kNewSize);
      }),
      CheckResult(
          [&]() { return widget->GetClientAreaBoundsInScreen().size(); },
          kNewSize, "Verify new size"),
      Check(
          [&]() {
            return widget->GetClientAreaBoundsInScreen().origin() !=
                   initial_origin;
          },
          "Verify origin is updated"));
}

// Tests that the widget is repositioned after a split is created.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ChangePreferredSizeAfterSplitViewCreated) {
  std::unique_ptr<views::Widget> widget;
  // `kInitialSize` is the same as the size defined in CreateAutoresizeWidget().
  const gfx::Size kInitialSize(500, 500);
  gfx::Rect initial_bounds;

  RunTestSequence(
      Do([&, this]() {
        widget = CreateAutoresizeWidget(GetHostNativeView());
        GetTabDialogManager()->ShowDialog(
            widget.get(), std::make_unique<tabs::TabDialogManager::Params>());
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget && widget->IsVisible(); }, true,
                  "Verify widget is visible"),
      CheckResult(
          [&]() { return widget->GetClientAreaBoundsInScreen().size(); },
          kInitialSize, "Verify initial size"),
      Do([=, this]() {
        browser()->GetProfile()->GetPrefs()->SetBoolean(
            prefs::kPinSplitTabButton, true);
      }),
      WaitForShow(kToolbarSplitTabsToolbarButtonElementId),
      Do([&]() { initial_bounds = widget->GetClientAreaBoundsInScreen(); }),
      PollState(kWidgetBoundsState,
                [&widget]() { return widget->GetClientAreaBoundsInScreen(); }),
      PressButton(kToolbarSplitTabsToolbarButtonElementId),
      WaitForState(kWidgetBoundsState,
                   testing::Property(&gfx::Rect::origin,
                                     testing::Ne(initial_bounds.origin()))));
}

// Tests that the widget is repositioned after its preferred size is changed
// when `Params::animated` is true.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest, AnimatedBoundsChange) {
  std::unique_ptr<views::Widget> widget;
  // `kInitialSize` is the same as the size defined in
  // CreateWidgetWithNoNonClientView().
  const gfx::Size kInitialSize(500, 500);
  const gfx::Size kNewSize(200, 200);
  gfx::Rect initial_bounds;

  RunTestSequence(
      Do([&, this]() {
        widget = CreateWidgetWithNoNonClientView(GetHostNativeView());
        TabDialogManager* manager = GetTabDialogManager();
        auto params = std::make_unique<tabs::TabDialogManager::Params>();
        params->animated = true;
        manager->ShowDialog(widget.get(), std::move(params));
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      CheckResult([&]() { return widget && widget->IsVisible(); }, true,
                  "Verify widget is visible"),
      CheckResult(
          [&]() { return widget->GetClientAreaBoundsInScreen().size(); },
          kInitialSize, "Verify initial size"),
      Do([&]() { initial_bounds = widget->GetClientAreaBoundsInScreen(); }),
      PollState(kWidgetBoundsState,
                [&widget]() { return widget->GetClientAreaBoundsInScreen(); }),
      Do([&]() {
        widget->GetContentsView()->SetPreferredSize(kNewSize);
        // With animated=true and autosize=false, we must manually update
        // bounds.
        GetTabDialogManager()->UpdateModalDialogBounds();
      }),
      WaitForState(kWidgetBoundsState,
                   testing::AllOf(testing::Property(&gfx::Rect::size, kNewSize),
                                  testing::Property(
                                      &gfx::Rect::origin,
                                      testing::Ne(initial_bounds.origin())))));
}

// Regression test for unmaximizing the window to a small size while dialog is
// visible (crbug.com/487436402).
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       WindowBoundsChangeWhileShowingBubble) {
  std::unique_ptr<views::Widget> widget;
  views::Widget* browser_widget = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  RunTestSequence(
      // Set the browser window to a wide initial size.
      Do([&]() { browser_widget->SetBounds(gfx::Rect(0, 0, 1600, 800)); }),
      // Show a top-level bubble dialog managed by TabDialogManager.
      Do([&]() {
        widget = CreateWidgetWithDialogModel();
        GetTabDialogManager()->ShowDialog(
            widget.get(), std::make_unique<tabs::TabDialogManager::Params>());
      }),
      InAnyContext(WaitForShow(kWidgetContentsViewElementId)),
      // Move and shrink the browser window simultaneously to simulate
      // unmaximize.
      Do([&]() { browser_widget->SetBounds(gfx::Rect(50, 50, 400, 400)); }),
      // Verify no crash and widget remains valid.
      CheckResult([&]() { return widget && widget->IsVisible(); }, true));
}

// Verifies that replacing a dialog handles synchronous widget destruction
// triggered while unblocking the WebContents.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ShowDialogReplacesDialogDestroyedDuringUnblock) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  // Declare before `subscription` so the observer unregisters before `widget2`
  // is destroyed and unblocks the tab at scope exit.
  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  bool destroyed_on_unblock = false;
  base::CallbackListSubscription subscription =
      tab->RegisterBlockedStateChanged(
          base::BindLambdaForTesting([&](TabInterface*, bool blocked) {
            if (!blocked && widget1) {
              destroyed_on_unblock = true;
              widget1.reset();
            }
          }));

  auto params2 = std::make_unique<TabDialogManager::Params>();
  params2->disable_input = true;
  manager->ShowDialog(widget2.get(), std::move(params2));

  EXPECT_TRUE(destroyed_on_unblock);
  EXPECT_EQ(widget1, nullptr);
  EXPECT_TRUE(manager->IsDialogManaged(widget2.get()));
  EXPECT_TRUE(widget2->IsVisible());
  EXPECT_TRUE(tab->IsBlocked());
}

// Verifies that replacing a surviving dialog closes the previous widget.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ShowDialogReplacesSurvivingDialogClosesPreviousWidget) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  bool widget1_closed = false;
  bool widget1_unmanaged_before_close = false;
  bool tab_unblocked_before_close = false;
  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  widget1->MakeCloseSynchronous(
      base::BindLambdaForTesting([&](views::Widget::ClosedReason) {
        widget1_unmanaged_before_close =
            !manager->IsDialogManaged(widget1.get());
        tab_unblocked_before_close = !tab->IsBlocked();
        widget1_closed = true;
        widget1.reset();
      }));
  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params2 = std::make_unique<TabDialogManager::Params>();
  params2->disable_input = true;
  manager->ShowDialog(widget2.get(), std::move(params2));

  EXPECT_TRUE(widget1_closed);
  EXPECT_TRUE(widget1_unmanaged_before_close);
  EXPECT_TRUE(tab_unblocked_before_close);
  EXPECT_EQ(widget1, nullptr);
  EXPECT_TRUE(manager->IsDialogManaged(widget2.get()));
  EXPECT_TRUE(widget2->IsVisible());
  EXPECT_TRUE(tab->IsBlocked());
}

// Verifies that CloseDialog() handles synchronous widget destruction during
// ScopedTabModalUI release notifications.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       CloseDialogWhenWidgetDestroyedDuringModalUIRelease) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params = std::make_unique<TabDialogManager::Params>();
  params->block_new_modal = true;
  params->disable_input = false;
  manager->ShowDialog(widget.get(), std::move(params));
  ASSERT_TRUE(manager->IsDialogManaged(widget.get()));
  ASSERT_FALSE(tab->CanShowModalUI());
  ASSERT_FALSE(tab->IsBlocked());

  bool destroyed_on_modal_ui_release = false;
  bool unmanaged_on_modal_ui_release = false;
  base::CallbackListSubscription subscription = tab->RegisterModalUIChanged(
      base::BindLambdaForTesting([&](TabInterface* updated_tab) {
        if (updated_tab->CanShowModalUI() && widget) {
          unmanaged_on_modal_ui_release =
              !manager->IsDialogManaged(widget.get());
          destroyed_on_modal_ui_release = true;
          widget.reset();
        }
      }));

  manager->CloseDialog();

  EXPECT_TRUE(destroyed_on_modal_ui_release);
  EXPECT_TRUE(unmanaged_on_modal_ui_release);
  EXPECT_EQ(widget, nullptr);
  EXPECT_FALSE(manager->MaybeActivateDialog());
  EXPECT_FALSE(tab->IsBlocked());
  EXPECT_TRUE(tab->CanShowModalUI());
}

// Verifies that CloseDialog() safely handles synchronous tab destruction
// (destroying TabDialogManager) triggered while unblocking the WebContents.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       CloseDialogWhenTabClosedDuringUnblock) {
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  ASSERT_EQ(1, browser()->tab_strip_model()->active_index());

  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  bool widget_closed = false;
  widget->MakeCloseSynchronous(
      base::BindLambdaForTesting([&](views::Widget::ClosedReason) {
        widget_closed = true;
        widget.reset();
      }));

  auto params = std::make_unique<TabDialogManager::Params>();
  params->block_new_modal = true;
  params->disable_input = true;
  manager->ShowDialog(widget.get(), std::move(params));
  ASSERT_TRUE(manager->IsDialogManaged(widget.get()));
  ASSERT_TRUE(tab->IsBlocked());
  ASSERT_FALSE(tab->CanShowModalUI());

  const TabHandle tab_handle = tab->GetHandle();
  CloseTabOnUnblockObserver observer(browser()->tab_strip_model(), tab_handle);
  manager->CloseDialog();

  EXPECT_TRUE(observer.tab_closed());
  EXPECT_EQ(nullptr, tab_handle.Get());
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  EXPECT_TRUE(widget_closed);
  EXPECT_EQ(widget, nullptr);
}

// Verifies that WidgetDestroyed() safely handles synchronous tab destruction
// when triggered by external widget destruction rather than CloseDialog().
IN_PROC_BROWSER_TEST_F(
    TabDialogManagerBrowserTest,
    WidgetDestroyedViaExternalResetWhenTabClosedDuringUnblock) {
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  ASSERT_EQ(1, browser()->tab_strip_model()->active_index());

  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params = std::make_unique<TabDialogManager::Params>();
  params->block_new_modal = true;
  params->disable_input = true;
  manager->ShowDialog(widget.get(), std::move(params));
  ASSERT_TRUE(manager->IsDialogManaged(widget.get()));
  ASSERT_TRUE(tab->IsBlocked());
  ASSERT_FALSE(tab->CanShowModalUI());

  const TabHandle tab_handle = tab->GetHandle();
  CloseTabOnUnblockObserver observer(browser()->tab_strip_model(), tab_handle);
  widget.reset();

  EXPECT_TRUE(observer.tab_closed());
  EXPECT_EQ(nullptr, tab_handle.Get());
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
}

// Verifies that WidgetDestroyed() destroys `params_` after unblocking
// WebContents, so a params destructor that opens a new dialog observes the tab
// unblocked and does not have the new dialog's blocked state cleared.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       WidgetDestroyedGuardsParamsDestructorReentrancy) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  bool params_destroyed = false;
  bool unblocked_before_params_destroyed = false;
  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());

  auto on_params_destroyed = std::make_unique<base::ScopedClosureRunner>(
      base::BindLambdaForTesting([&]() {
        params_destroyed = true;
        unblocked_before_params_destroyed = !tab->IsBlocked();
        auto params2 = std::make_unique<TabDialogManager::Params>();
        params2->block_new_modal = false;
        params2->disable_input = true;
        manager->ShowDialog(widget2.get(), std::move(params2));
      }));

  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  params1->should_show_callback =
      base::BindRepeating([](base::ScopedClosureRunner*, bool&) {},
                          base::Owned(std::move(on_params_destroyed)));
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  manager->CloseDialog();

  EXPECT_TRUE(params_destroyed);
  EXPECT_TRUE(unblocked_before_params_destroyed);
  EXPECT_TRUE(manager->IsDialogManaged(widget2.get()));
  EXPECT_TRUE(widget2->IsVisible());
  EXPECT_TRUE(tab->IsBlocked());
}

// Verifies that WidgetDestroyed() destroys `params_` before releasing
// `ScopedTabModalUI`, so modal-UI observers run after callback-owned state in
// `params_` has been torn down.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       WidgetDestroyedDestroysParamsBeforeModalUIRelease) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  bool params_destroyed = false;
  bool params_destroyed_before_modal_ui_release = false;
  std::unique_ptr<views::Widget> widget =
      CreateWidgetWithNoNonClientView(GetHostNativeView());

  auto on_params_destroyed = std::make_unique<base::ScopedClosureRunner>(
      base::BindLambdaForTesting([&]() { params_destroyed = true; }));

  auto params = std::make_unique<TabDialogManager::Params>();
  params->block_new_modal = true;
  params->disable_input = true;
  params->should_show_callback =
      base::BindRepeating([](base::ScopedClosureRunner*, bool&) {},
                          base::Owned(std::move(on_params_destroyed)));
  manager->ShowDialog(widget.get(), std::move(params));
  ASSERT_TRUE(manager->IsDialogManaged(widget.get()));
  ASSERT_FALSE(tab->CanShowModalUI());

  base::CallbackListSubscription subscription = tab->RegisterModalUIChanged(
      base::BindLambdaForTesting([&](TabInterface* updated_tab) {
        if (updated_tab->CanShowModalUI()) {
          params_destroyed_before_modal_ui_release = params_destroyed;
        }
      }));

  manager->CloseDialog();

  EXPECT_TRUE(params_destroyed);
  EXPECT_TRUE(params_destroyed_before_modal_ui_release);
  EXPECT_FALSE(tab->IsBlocked());
  EXPECT_TRUE(tab->CanShowModalUI());
}

// Verifies that ShowDialog() ignores a CLIENT_OWNS_WIDGET dialog whose native
// widget was closed synchronously while dismissing the previous dialog.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ShowDialogSkipsIncomingWidgetClosedDuringCloseDialog) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  bool closed_incoming_widget = false;
  base::CallbackListSubscription subscription =
      tab->RegisterBlockedStateChanged(
          base::BindLambdaForTesting([&](TabInterface*, bool blocked) {
            if (!blocked && !closed_incoming_widget) {
              closed_incoming_widget = true;
              widget2->CloseNow();
            }
          }));

  auto params2 = std::make_unique<TabDialogManager::Params>();
  params2->block_new_modal = true;
  params2->disable_input = true;
  manager->ShowDialog(widget2.get(), std::move(params2));

  EXPECT_TRUE(closed_incoming_widget);
  EXPECT_TRUE(widget2->IsClosed());
  EXPECT_FALSE(manager->IsDialogManaged(widget2.get()));
  EXPECT_FALSE(tab->IsBlocked());
  EXPECT_TRUE(tab->CanShowModalUI());
}

// Verifies that ShowDialog() aborts cleanly when the incoming widget is
// synchronously destroyed while dismissing the previous dialog.
IN_PROC_BROWSER_TEST_F(
    TabDialogManagerBrowserTest,
    ShowDialogSkipsIncomingWidgetDestroyedDuringCloseDialog) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  bool destroyed_incoming_widget = false;
  base::CallbackListSubscription subscription =
      tab->RegisterBlockedStateChanged(
          base::BindLambdaForTesting([&](TabInterface*, bool blocked) {
            if (!blocked && widget2) {
              destroyed_incoming_widget = true;
              widget2.reset();
            }
          }));

  auto params2 = std::make_unique<TabDialogManager::Params>();
  params2->block_new_modal = true;
  params2->disable_input = true;
  manager->ShowDialog(widget2.get(), std::move(params2));

  EXPECT_TRUE(destroyed_incoming_widget);
  EXPECT_EQ(widget2, nullptr);
  EXPECT_FALSE(tab->IsBlocked());
  EXPECT_TRUE(tab->CanShowModalUI());
}

// Verifies that ShowDialog() does not clobber a competing dialog opened
// re-entrantly while dismissing the previous dialog.
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ShowDialogAbortsWhenCloseDialogOpensCompetingDialog) {
  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  std::unique_ptr<views::Widget> competing_widget =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  bool showed_competing_dialog = false;
  base::CallbackListSubscription subscription =
      tab->RegisterBlockedStateChanged(
          base::BindLambdaForTesting([&](TabInterface*, bool blocked) {
            if (!blocked && !showed_competing_dialog) {
              showed_competing_dialog = true;
              auto competing_params =
                  std::make_unique<TabDialogManager::Params>();
              competing_params->disable_input = false;
              manager->ShowDialog(competing_widget.get(),
                                  std::move(competing_params));
            }
          }));

  auto params2 = std::make_unique<TabDialogManager::Params>();
  params2->block_new_modal = true;
  params2->disable_input = true;
  manager->ShowDialog(widget2.get(), std::move(params2));

  EXPECT_TRUE(showed_competing_dialog);
  EXPECT_TRUE(manager->IsDialogManaged(competing_widget.get()));
  EXPECT_TRUE(competing_widget->IsVisible());
  EXPECT_FALSE(manager->IsDialogManaged(widget2.get()));
  EXPECT_FALSE(widget2->IsVisible());
  EXPECT_FALSE(tab->IsBlocked());
  EXPECT_FALSE(tab->CanShowModalUI());
}

// Verifies that ShowDialog() aborts cleanly when closing the previous dialog
// synchronously closes the tab (destroying TabDialogManager).
IN_PROC_BROWSER_TEST_F(TabDialogManagerBrowserTest,
                       ShowDialogAbortsWhenTabClosedDuringReplace) {
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  ASSERT_EQ(2, browser()->tab_strip_model()->count());
  ASSERT_EQ(1, browser()->tab_strip_model()->active_index());

  TabInterface* const tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  TabDialogManager* const manager = GetTabDialogManager();
  ASSERT_TRUE(manager);

  std::unique_ptr<views::Widget> widget1 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  auto params1 = std::make_unique<TabDialogManager::Params>();
  params1->block_new_modal = false;
  params1->disable_input = true;
  manager->ShowDialog(widget1.get(), std::move(params1));
  ASSERT_TRUE(manager->IsDialogManaged(widget1.get()));
  ASSERT_TRUE(tab->IsBlocked());

  std::unique_ptr<views::Widget> widget2 =
      CreateWidgetWithNoNonClientView(GetHostNativeView());
  const TabHandle tab_handle = tab->GetHandle();
  CloseTabOnUnblockObserver observer(browser()->tab_strip_model(), tab_handle);
  auto params2 = std::make_unique<TabDialogManager::Params>();
  params2->block_new_modal = true;
  params2->disable_input = true;
  manager->ShowDialog(widget2.get(), std::move(params2));

  EXPECT_TRUE(observer.tab_closed());
  EXPECT_EQ(nullptr, tab_handle.Get());
  EXPECT_EQ(1, browser()->tab_strip_model()->count());
  EXPECT_TRUE(widget1->IsClosed());
  EXPECT_FALSE(widget2->IsVisible());
}

class TabDialogManagerPixelTest : public DialogBrowserTest {
 public:
  TabDialogManagerPixelTest() = default;
  ~TabDialogManagerPixelTest() override = default;

  TabDialogManagerPixelTest(const TabDialogManagerPixelTest&) = delete;
  TabDialogManagerPixelTest& operator=(const TabDialogManagerPixelTest&) =
      delete;

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    TabInterface* tab_interface = browser()->GetActiveTabInterface();
    CHECK(tab_interface);
    TabDialogManager* manager = TabDialogManager::From(tab_interface);

    widget_ = CreateWidgetWithDialogModel();
    manager->ShowDialog(widget_.get(),
                        std::make_unique<tabs::TabDialogManager::Params>());
  }
  void TearDownOnMainThread() override {
    widget_.reset();
    DialogBrowserTest::TearDownOnMainThread();
  }

 private:
  std::unique_ptr<views::Widget> widget_;
};

IN_PROC_BROWSER_TEST_F(TabDialogManagerPixelTest, InvokeUi_default) {
  ShowAndVerifyUi();
}

}  // namespace tabs
