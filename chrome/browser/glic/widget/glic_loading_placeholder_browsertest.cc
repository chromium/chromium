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
#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"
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
#include "content/public/browser/render_widget_host_view.h"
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

GlicWebContentsManagerImpl* GetContentsManager(GlicInstanceImpl* instance) {
  if (!instance) {
    return nullptr;
  }
  return static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
}

GlicView* GetGlicViewForInstance(GlicInstanceImpl* instance) {
  if (!instance || !instance->GetActiveEmbedder()) {
    return nullptr;
  }
  return static_cast<GlicView*>(instance->GetActiveEmbedder()->GetView().get());
}

class GlicNativeLoadingPlaceholderDesktopBrowserTest : public GlicBrowserTest {
 public:
  GlicNativeLoadingPlaceholderDesktopBrowserTest() {
    SetGlicPagePath("/glic/test_data/page.html");
    // These tests check the placeholder while the guest is loading. kGlicSsr
    // ends loading at guest onload, so disable it.
    feature_list_.InitWithFeatures({features::kGlicNativeLoadingPlaceholder},
                                   {features::kGlicSsr});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       SidePanelShowsPlaceholderAndSwitchesToOverlayOnError) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kError);
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());

  manager->ClearErrorState();
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());
  ASSERT_OK(RunUntilNull([&]() { return manager->overlay_contents(); }));
}

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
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

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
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

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       DetachedFloatingPanelShowsFloatingNativePlaceholder) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * detached_instance,
                       OpenGlicForActiveTabAndDetach());
  EXPECT_TRUE(detached_instance->host().IsShowingNativeLoading());
  auto* detached_manager = GetContentsManager(detached_instance);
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
    GlicNativeLoadingPlaceholderDesktopBrowserTest,
    DelayedColdLoadPreservesFocusWithoutCloseRingAndTransfersToGuest) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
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
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->host().IsShowingNativeLoading(); }, false,
      "Timed out waiting for native loading placeholder to hide"));
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  ASSERT_OK(RunUntilEqual([&]() { return instance->HasFocus(); }, true));
  EXPECT_EQ(true, content::EvalJs(instance->host().web_client_contents(),
                                  "document.hasFocus()"));
}

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       EscapeHotkeyClosesSidePanelWhileNativeLoading) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_TRUE(instance->host().IsShowingNativeLoading());
  ASSERT_OK(FocusGlic(instance));

  TriggerHotkey(LocalHotkeyManager::Command::kClose);
  ASSERT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicNativeLoadingPlaceholderDesktopBrowserTest,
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

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       GuestMatchesPanelSizeWhileNativePlaceholderIsShowing) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  ASSERT_EQ(glic_view->web_contents(), nullptr);

  const gfx::Size initial_panel_size = glic_view->size();
  ASSERT_FALSE(initial_panel_size.IsEmpty());
  auto* rwhv = manager->guest_contents()->GetRenderWidgetHostView();
  ASSERT_NE(rwhv, nullptr);
  EXPECT_EQ(rwhv->GetViewBounds().size(), initial_panel_size);

  // Resizing the panel while the native placeholder is still covering it must
  // forward the new size to the unattached guest immediately.
  const gfx::Size resized_panel_size(initial_panel_size.width() + 40,
                                     initial_panel_size.height() + 75);
  glic_view->SetSize(resized_panel_size);
  EXPECT_EQ(rwhv->GetViewBounds().size(), resized_panel_size);
}

class GlicNativeLoadingPlaceholderLongTimeoutDesktopBrowserTest
    : public GlicBrowserTest {
 public:
  GlicNativeLoadingPlaceholderLongTimeoutDesktopBrowserTest() {
    SetGlicPagePath("/glic/test_data/page.html");
    // Use a 60s hold cap so these tests prove the visual-state frame callback
    // (not the default 500ms timeout cap) ends the placeholder hold.
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicNativeLoadingPlaceholder, {}},
         {features::kGlicSyncGuestSizeBeforeReveal, {{"timeout", "60s"}}}},
        {features::kGlicSsr});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicNativeLoadingPlaceholderLongTimeoutDesktopBrowserTest,
    PlaceholderHoldWaitsForResizeFrameAndEndsOnCompletion) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());

  // Shrink the browser window while loading (shrinking stays within small
  // display work areas such as Ash virtual displays) so the real side panel
  // layout resizes and queues a visual state callback, then reveal.
  views::Widget* widget = glic_view->GetWidget();
  ASSERT_NE(widget, nullptr);
  const gfx::Rect initial_window_bounds = widget->GetWindowBoundsInScreen();
  const gfx::Size initial_panel_size = glic_view->GetContentsBounds().size();
  widget->SetBounds(gfx::Rect(initial_window_bounds.origin(),
                              gfx::Size(initial_window_bounds.width(),
                                        initial_window_bounds.height() - 80)));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return glic_view->GetContentsBounds().height() <
               initial_panel_size.height();
      },
      true, "Timed out waiting for side panel height to shrink"));
  const gfx::Size resized_size = glic_view->GetContentsBounds().size();

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  EXPECT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());

  // Once the renderer commits the resized frame, the hold ends well before the
  // 60s cap and the guest is revealed at the resized dimensions.
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest,
                    "Timed out waiting for resized guest frame"));
  EXPECT_FALSE(manager->reveal_hold_timer_for_testing().IsRunning());
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
  EXPECT_EQ(resized_size.width(),
            content::EvalJs(manager->guest_contents(), "window.innerWidth"));
  EXPECT_EQ(resized_size.height(),
            content::EvalJs(manager->guest_contents(), "window.innerHeight"));
}

IN_PROC_BROWSER_TEST_F(
    GlicNativeLoadingPlaceholderLongTimeoutDesktopBrowserTest,
    MultipleResizesWhileLoadingWaitForFinalFrameSize) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());

  // Apply two browser window resizes while loading within the initial window's
  // bounds (shrink, then partially regrow) so neither resize is clamped by
  // small display work areas such as Ash virtual displays.
  views::Widget* widget = glic_view->GetWidget();
  ASSERT_NE(widget, nullptr);
  const gfx::Rect initial_window_bounds = widget->GetWindowBoundsInScreen();
  const gfx::Size initial_panel_size = glic_view->GetContentsBounds().size();
  widget->SetBounds(gfx::Rect(initial_window_bounds.origin(),
                              gfx::Size(initial_window_bounds.width(),
                                        initial_window_bounds.height() - 100)));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return glic_view->GetContentsBounds().height() <
               initial_panel_size.height();
      },
      true, "Timed out waiting for first side panel resize"));
  const gfx::Size first_size = glic_view->GetContentsBounds().size();

  widget->SetBounds(gfx::Rect(initial_window_bounds.origin(),
                              gfx::Size(initial_window_bounds.width(),
                                        initial_window_bounds.height() - 40)));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return glic_view->GetContentsBounds().height() > first_size.height();
      },
      true, "Timed out waiting for second side panel resize"));
  const gfx::Size final_size = glic_view->GetContentsBounds().size();

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());

  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest,
                    "Timed out waiting for final resized guest frame"));
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
  EXPECT_EQ(final_size.width(),
            content::EvalJs(manager->guest_contents(), "window.innerWidth"));
  EXPECT_EQ(final_size.height(),
            content::EvalJs(manager->guest_contents(), "window.innerHeight"));
}

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       PlaceholderHoldEndsOnTimeoutCap) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());

  const gfx::Size resized_size(glic_view->width() + 25,
                               glic_view->height() + 45);
  glic_view->SetSize(resized_size);

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  ASSERT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_FALSE(glic_view->holder()->GetVisible());

  // Simulate the timeout cap firing before the renderer produces a frame.
  manager->reveal_hold_timer_for_testing().FireNow();
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       PlaceholderHoldEndsOnError) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());

  const gfx::Size resized_size(glic_view->width() + 20,
                               glic_view->height() + 40);
  glic_view->SetSize(resized_size);

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  ASSERT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());

  // An error during the hold cancels it immediately and shows the error
  // overlay.
  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kError);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_FALSE(manager->reveal_hold_timer_for_testing().IsRunning());
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
}

IN_PROC_BROWSER_TEST_F(
    GlicNativeLoadingPlaceholderLongTimeoutDesktopBrowserTest,
    FloatingUiMidLoadDetachAndResizeSyncGuestSize) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(tab, nullptr);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading);

  // Detach Side Panel -> Floating UI mid-load. Because embedder deactivation is
  // debounced, `manager` stays in `kShowingNativeLoading` across the swap and
  // must sync the guest to the new Floating UI size.
  instance->Detach(*tab);
  ASSERT_OK(RunUntilEqual([&]() { return instance->IsDetached(); }, true,
                          "Timed out waiting for detach"));
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading);

  GlicView* floating_view = GetGlicViewForInstance(instance);
  ASSERT_NE(floating_view, nullptr);
  const gfx::Size floating_size = floating_view->GetContentsBounds().size();
  ASSERT_FALSE(floating_size.IsEmpty());
  auto* rwhv = manager->guest_contents()->GetRenderWidgetHostView();
  ASSERT_NE(rwhv, nullptr);
  EXPECT_EQ(rwhv->GetViewBounds().size(), floating_size);

  // Resize the floating widget while still loading (shrinking stays within
  // small virtual displays such as Ash).
  views::Widget* floating_widget = floating_view->GetWidget();
  ASSERT_NE(floating_widget, nullptr);
  const gfx::Rect initial_widget_bounds =
      floating_widget->GetWindowBoundsInScreen();
  floating_widget->SetBounds(
      gfx::Rect(initial_widget_bounds.origin(),
                gfx::Size(initial_widget_bounds.width(),
                          initial_widget_bounds.height() - 60)));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return floating_view->GetContentsBounds().height() <
               floating_size.height();
      },
      true, "Timed out waiting for floating view height to shrink"));
  const gfx::Size resized_floating_size =
      floating_view->GetContentsBounds().size();
  EXPECT_EQ(rwhv->GetViewBounds().size(), resized_floating_size);

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest,
                    "Timed out waiting for floating guest frame"));
  EXPECT_FALSE(floating_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(floating_view->holder()->GetVisible());
  EXPECT_EQ(resized_floating_size.width(),
            content::EvalJs(manager->guest_contents(), "window.innerWidth"));
  EXPECT_EQ(resized_floating_size.height(),
            content::EvalJs(manager->guest_contents(), "window.innerHeight"));
}

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       MetricsDeferredDuringRevealingGuestAndRecordedOnShow) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 0);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);

  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest,
                    "Timed out waiting for reveal to finish"));
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);
}

IN_PROC_BROWSER_TEST_F(GlicNativeLoadingPlaceholderDesktopBrowserTest,
                       HideDuringRevealingGuestCancelsHoldAndRecordsLoading) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  ASSERT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());

  // Hiding synchronously during `kRevealingGuest` cancels the hold timer and
  // records incomplete loading duration without racing the reveal callback.
  manager->SetVisibility(content::Visibility::HIDDEN);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kAttachedHidden);
  EXPECT_FALSE(manager->reveal_hold_timer_for_testing().IsRunning());
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 0);
}

IN_PROC_BROWSER_TEST_F(
    GlicNativeLoadingPlaceholderDesktopBrowserTest,
    ReloadDuringRevealingGuestKeepsPlaceholderUpWithoutPrematureMetric) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_TRUE(glic_view->IsShowingLoadingPlaceholder());

  std::vector<bool> native_loading_events;
  auto subscription = manager->RegisterNativeLoadingChangedCallback(
      base::BindRepeating([](std::vector<bool>* events,
                             bool showing) { events->push_back(showing); },
                          base::Unretained(&native_loading_events)));

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  ASSERT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());

  // Reloading while in `kRevealingGuest` cancels the hold timer and transitions
  // back to `kShowingNativeLoading` without hiding/re-showing the placeholder
  // or emitting a premature loading duration sample.
  manager->guest_contents_manager().Load();
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading);
  EXPECT_FALSE(manager->reveal_hold_timer_for_testing().IsRunning());
  EXPECT_TRUE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(native_loading_events.empty());
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 0);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 0);
}

IN_PROC_BROWSER_TEST_F(
    GlicNativeLoadingPlaceholderLongTimeoutDesktopBrowserTest,
    ResizeDuringRevealingGuestPreservesTimerAndUsesNewSize) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  views::Widget* widget = glic_view->GetWidget();
  ASSERT_NE(widget, nullptr);
  const gfx::Rect initial_window_bounds = widget->GetWindowBoundsInScreen();
  const gfx::Size initial_panel_size = glic_view->GetContentsBounds().size();

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  ASSERT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());
  const base::TimeTicks initial_deadline =
      manager->reveal_hold_timer_for_testing().desired_run_time();

  // Shrink the browser window synchronously while in `kRevealingGuest` so
  // `OnPanelSizeChanged()` runs before the posted reveal callback can fire.
  widget->SetBounds(gfx::Rect(initial_window_bounds.origin(),
                              gfx::Size(initial_window_bounds.width(),
                                        initial_window_bounds.height() - 80)));
  widget->LayoutRootViewIfNecessary();
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kRevealingGuest);
  EXPECT_TRUE(manager->reveal_hold_timer_for_testing().IsRunning());
  EXPECT_EQ(manager->reveal_hold_timer_for_testing().desired_run_time(),
            initial_deadline);

  ASSERT_OK(RunUntilEqual(
      [&]() {
        return glic_view->GetContentsBounds().height() <
               initial_panel_size.height();
      },
      true, "Timed out waiting for side panel height to shrink"));
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest,
                    "Timed out waiting for resized guest frame during reveal"));
  const gfx::Size final_size = glic_view->GetContentsBounds().size();
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
  EXPECT_EQ(final_size.width(),
            content::EvalJs(manager->guest_contents(), "window.innerWidth"));
  EXPECT_EQ(final_size.height(),
            content::EvalJs(manager->guest_contents(), "window.innerHeight"));
}

class GlicReadyNativeLoadingPlaceholderDesktopBrowserTest
    : public GlicBrowserTest {
 public:
  GlicReadyNativeLoadingPlaceholderDesktopBrowserTest() {
    feature_list_.InitWithFeatures({features::kGlicNativeLoadingPlaceholder},
                                   {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicReadyNativeLoadingPlaceholderDesktopBrowserTest,
                       TransitionsFromNativeLoadingToGuestHidesPlaceholder) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_OK(RunUntilEqual(
      [&]() { return glic_view->IsShowingLoadingPlaceholder(); }, false,
      "Timed out waiting for native loading placeholder to hide"));
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
}

class GlicSsrNativeLoadingPlaceholderDesktopBrowserTest
    : public GlicBrowserTest {
 public:
  GlicSsrNativeLoadingPlaceholderDesktopBrowserTest() {
    SetGlicPagePath("/glic/test_data/page.html");
    feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicNativeLoadingPlaceholder, {}},
         {features::kGlicSsr,
          {{"show_loader_until_main_page_onload", "true"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicSsrNativeLoadingPlaceholderDesktopBrowserTest,
                       SsrRevealMatchesPanelViewportSizeWhenPlaceholderHides) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  ASSERT_OK(RunUntilEqual(
      [&]() { return glic_view->IsShowingLoadingPlaceholder(); }, false,
      "Timed out waiting for native loading placeholder to hide under SSR"));
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);
  EXPECT_TRUE(glic_view->holder()->GetVisible());

  const gfx::Size expected_size = glic_view->GetContentsBounds().size();
  ASSERT_FALSE(expected_size.IsEmpty());
  EXPECT_EQ(expected_size.width(),
            content::EvalJs(manager->guest_contents(), "window.innerWidth"));
  EXPECT_EQ(expected_size.height(),
            content::EvalJs(manager->guest_contents(), "window.innerHeight"));
}

class GlicNoWebUiLoaderDesktopBrowserTest : public GlicBrowserTest {
 public:
  GlicNoWebUiLoaderDesktopBrowserTest() {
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

IN_PROC_BROWSER_TEST_F(GlicNoWebUiLoaderDesktopBrowserTest,
                       NoWebUiLoaderSuppressesNativePlaceholderOnView) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  GlicView* glic_view = GetGlicViewForInstance(instance);
  ASSERT_NE(glic_view, nullptr);
  EXPECT_FALSE(glic_view->IsShowingLoadingPlaceholder());
  EXPECT_TRUE(glic_view->holder()->GetVisible());
}

}  // namespace
}  // namespace glic
