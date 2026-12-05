// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstddef>

#include "base/scoped_observation.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic_no_webview_contents_manager.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/widget/glic_loading_placeholder_view.h"
#include "chrome/browser/glic/widget/glic_view.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/controls/native/native_view_host.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace glic {
namespace {

GlicNoWebviewContentsManager* GetNoWebviewContentsManager(
    GlicInstanceImpl* instance) {
  if (!instance) {
    return nullptr;
  }
  return static_cast<GlicNoWebviewContentsManager*>(
      instance->host().contents_manager());
}

GlicView* GetGlicViewForInstance(GlicInstanceImpl* instance) {
  if (!instance || !instance->GetActiveEmbedder()) {
    return nullptr;
  }
  return static_cast<GlicView*>(instance->GetActiveEmbedder()->GetView().get());
}

class GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest
    : public GlicBrowserTest {
 public:
  GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest() {
    SetGlicPagePath("/glic/test_data/page.html");
    // These tests check the placeholder while the guest is loading. kGlicSsr
    // ends loading at guest onload, so disable it.
    feature_list_.InitWithFeatures({features::kGlicNativeLoadingPlaceholder},
                                   {features::kGlicSsr});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
                       SidePanelShowsPlaceholderAndSwitchesToOverlayOnError) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetNoWebviewContentsManager(instance);
  ASSERT_NE(manager, nullptr);

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());

  manager->OnWebClientStateChanged(mojom::WebClientState::kError);
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());

  manager->ClearErrorState();
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());
  ASSERT_OK(RunUntilNull([&]() { return manager->overlay_contents(); }));
}

IN_PROC_BROWSER_TEST_F(GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
                       NativePlaceholderCloseButtonClosesPanel) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  auto* placeholder = glic_view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  EXPECT_EQ(placeholder->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kSidePanel);
  EXPECT_EQ(placeholder->block_count_for_testing(), 4u);
  ASSERT_NE(placeholder->close_button_for_testing(), nullptr);

  views::test::ButtonTestApi(placeholder->close_button_for_testing())
      .NotifyDefaultMouseClick();
  ASSERT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_F(GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
                       NativePlaceholderSurfaceClickNotifiesHostObservers) {
  class PanelInteractionObserver : public Host::Observer {
   public:
    explicit PanelInteractionObserver(Host* host) {
      observation_.Observe(host);
    }

    void PanelUserInteraction() override { ++interaction_count_; }
    int interaction_count() const { return interaction_count_; }

   private:
    int interaction_count_ = 0;
    base::ScopedObservation<Host, Host::Observer> observation_{this};
  };

  auto click_placeholder_block = [](GlicInstanceImpl* instance) {
    GlicView* glic_view = GetGlicViewForInstance(instance);
    ASSERT_NE(glic_view, nullptr);
    ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());
    auto* placeholder = glic_view->loading_placeholder_view_for_testing();
    ASSERT_NE(placeholder, nullptr);
    views::Widget* widget = placeholder->GetWidget();
    ASSERT_NE(widget, nullptr);
    widget->LayoutRootViewIfNecessary();
    ASSERT_GT(placeholder->block_count_for_testing(), 0u);
    views::View* block = placeholder->block_for_testing(
        placeholder->block_count_for_testing() - 1);
    ASSERT_NE(block, nullptr);
    ASSERT_FALSE(block->bounds().IsEmpty());
    gfx::Point pt = block->GetLocalBounds().CenterPoint();
    views::View::ConvertPointToWidget(block, &pt);
    ui::MouseEvent press(ui::EventType::kMousePressed, gfx::PointF(pt),
                         gfx::PointF(pt), base::TimeTicks::Now(),
                         ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    widget->OnMouseEvent(&press);
  };

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(tab, nullptr);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  PanelInteractionObserver observer(&instance->host());

  click_placeholder_block(instance);
  EXPECT_EQ(observer.interaction_count(), 1);

  instance->Detach(*tab);
  ASSERT_OK(RunUntilEqual([&]() { return instance->IsDetached(); }, true,
                          "Timed out waiting for detach"));
  click_placeholder_block(instance);
  EXPECT_EQ(observer.interaction_count(), 2);
}

IN_PROC_BROWSER_TEST_F(GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
                       DetachedFloatingPanelShowsFloatingNativePlaceholder) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * detached_instance,
                       OpenGlicForActiveTabAndDetach());
  EXPECT_TRUE(detached_instance->host().IsShowingNativeLoading());
  auto* detached_manager = GetNoWebviewContentsManager(detached_instance);
  ASSERT_NE(detached_manager, nullptr);
  EXPECT_EQ(detached_manager->overlay_contents(), nullptr);

  GlicView* glic_view = GetGlicViewForInstance(detached_instance);
  ASSERT_NE(glic_view, nullptr);
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());
  auto* placeholder = glic_view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  EXPECT_EQ(placeholder->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kFloating);
  EXPECT_EQ(placeholder->block_count_for_testing(), 3u);
}

IN_PROC_BROWSER_TEST_F(
    GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
    DelayedColdLoadPreservesFocusWithoutCloseRingAndTransfersToGuest) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetNoWebviewContentsManager(instance);
  ASSERT_NE(manager, nullptr);

  ASSERT_OK(FocusGlic(instance));
  EXPECT_TRUE(instance->host().IsShowingNativeLoading());
  EXPECT_TRUE(instance->HasFocus());

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  auto* placeholder = glic_view->loading_placeholder_view_for_testing();
  ASSERT_NE(placeholder, nullptr);
  ASSERT_NE(placeholder->close_button_for_testing(), nullptr);
  EXPECT_FALSE(placeholder->close_button_for_testing()->HasFocus());
  EXPECT_FALSE(views::FocusRing::Get(placeholder->close_button_for_testing())
                   ->ShouldPaintForTesting());

  // Complete the guest load to a real client without calling Focus() again;
  // focus must automatically transfer from the placeholder to the guest.
  const GURL test_client_url =
      embedded_https_test_server().GetURL("/glic/test_client/index.html");
  manager->guest_contents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(test_client_url));

  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  ASSERT_OK(RunUntilEqual([&]() { return instance->HasFocus(); }, true));
  EXPECT_EQ(true, content::EvalJs(instance->host().web_client_contents(),
                                  "document.hasFocus()"));
}

IN_PROC_BROWSER_TEST_F(GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
                       EscapeHotkeyClosesSidePanelWhileNativeLoading) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_TRUE(instance->host().IsShowingNativeLoading());
  ASSERT_OK(FocusGlic(instance));

  TriggerHotkey(LocalHotkeyManager::Command::kClose);
  ASSERT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicNoWebviewNativeLoadingPlaceholderDesktopBrowserTest,
    MidLoadDetachAndReattachSwitchesModeWithoutPrematureMetricOrFocusRing) {
  base::HistogramTester histogram_tester;

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(tab, nullptr);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_TRUE(instance->host().IsShowingNativeLoading());

  GlicView* side_panel_view = GetGlicViewForInstance(instance);
  ASSERT_NE(side_panel_view, nullptr);
  ASSERT_NE(side_panel_view->loading_placeholder_view_for_testing(), nullptr);
  EXPECT_EQ(side_panel_view->loading_placeholder_view_for_testing()
                ->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kSidePanel);

  // Detach to Floating UI mid-load.
  instance->Detach(*tab);
  ASSERT_OK(RunUntilEqual([&]() { return instance->IsDetached(); }, true,
                          "Timed out waiting for detach"));
  EXPECT_TRUE(instance->host().IsShowingNativeLoading());
  ASSERT_OK(FocusGlic(instance));

  GlicView* floating_view = GetGlicViewForInstance(instance);
  ASSERT_NE(floating_view, nullptr);
  auto* floating_placeholder =
      floating_view->loading_placeholder_view_for_testing();
  ASSERT_NE(floating_placeholder, nullptr);
  EXPECT_EQ(floating_placeholder->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kFloating);
  EXPECT_FALSE(
      views::FocusRing::Get(floating_placeholder->close_button_for_testing())
          ->ShouldPaintForTesting());
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);

  // Re-attach to Side Panel mid-load.
  instance->Attach(tab->GetHandle());
  ASSERT_OK(RunUntilEqual([&]() { return instance->IsDetached(); }, false,
                          "Timed out waiting for re-attach"));
  EXPECT_TRUE(instance->host().IsShowingNativeLoading());
  GlicView* reattached_view = GetGlicViewForInstance(instance);
  ASSERT_NE(reattached_view, nullptr);
  ASSERT_NE(reattached_view->loading_placeholder_view_for_testing(), nullptr);
  EXPECT_EQ(reattached_view->loading_placeholder_view_for_testing()
                ->mode_for_testing(),
            GlicLoadingPlaceholderView::Mode::kSidePanel);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);

  // Closing the loading panel emits exactly one loading duration sample once
  // the 30ms embedder deactivation debounce settles.
  ASSERT_OK(CloseGlicForTabAndWait(tab));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester
            .GetAllSamples("Glic.Overlay.DisplayDuration.Loading")
            .size();
      },
      size_t{1}));
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 0);
}

class GlicNoWebviewReadyNativeLoadingPlaceholderDesktopBrowserTest
    : public GlicBrowserTest {
 public:
  GlicNoWebviewReadyNativeLoadingPlaceholderDesktopBrowserTest() {
    feature_list_.InitWithFeatures({features::kGlicNativeLoadingPlaceholder},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicNoWebviewReadyNativeLoadingPlaceholderDesktopBrowserTest,
    TransitionsFromNativeLoadingToGuestHidesPlaceholder) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
}

class GlicNoWebviewNoWebUiLoaderDesktopBrowserTest : public GlicBrowserTest {
 public:
  GlicNoWebviewNoWebUiLoaderDesktopBrowserTest() {
    SetGlicPagePath("/glic/test_data/page.html");
    // kGlicSsr would also hide the placeholder at guest onload, which could
    // make these checks pass without kGlicNoWebUiLoader.
    feature_list_.InitWithFeatures(
        {features::kGlicNativeLoadingPlaceholder, features::kGlicNoWebUiLoader},
        {features::kGlicSsr});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNoWebviewNoWebUiLoaderDesktopBrowserTest,
                       NoWebUiLoaderSuppressesNativePlaceholderOnView) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
}

}  // namespace
}  // namespace glic
