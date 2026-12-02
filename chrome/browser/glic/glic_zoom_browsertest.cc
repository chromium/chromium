// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/base/accelerators/accelerator.h"

namespace glic {

const double kZoomEpsilon = 0.001;

class GlicZoomBrowserTest : public GlicBrowserTest {
 public:
  [[nodiscard]] TestResult<> WaitForZoomFactor(
      GlicInstanceImpl* instance,
      double base_zoom,
      double relative_factor,
      std::string_view message = std::string_view()) {
    return RunUntilNear<double>([&]() { return GetZoomLevel(instance); },
                                base_zoom * relative_factor, kZoomEpsilon,
                                message);
  }
};

IN_PROC_BROWSER_TEST_F(GlicZoomBrowserTest, ZoomHotkeys) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(FocusGlic(instance));

  const double base_zoom = GetZoomLevel(instance);
  EXPECT_NEAR(base_zoom, 1.0, kZoomEpsilon);

  // Trigger accelerator for zoom-in.
  base::span<const ui::Accelerator> zoom_in_accels =
      LocalHotkeyManager::GetStaticAccelerators(
          LocalHotkeyManager::Command::kZoomIn);
  ASSERT_FALSE(zoom_in_accels.empty());
  TriggerHotkey(zoom_in_accels[0]);

  // Verify zoom level increased.
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1,
                              "Zoom level did not increase to 1.1"));

  // Trigger accelerator for zoom-out.
  base::span<const ui::Accelerator> zoom_out_accels =
      LocalHotkeyManager::GetStaticAccelerators(
          LocalHotkeyManager::Command::kZoomOut);
  ASSERT_FALSE(zoom_out_accels.empty());
  TriggerHotkey(zoom_out_accels[0]);
  // Verify zoom level decreased.
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.0,
                              "Zoom level did not decrease to 1.0"));

  // Trigger accelerator for zoom-reset.
  TriggerHotkey(zoom_in_accels[0]);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1,
                              "Zoom level did not increase to 1.1"));

  base::span<const ui::Accelerator> zoom_reset_accels =
      LocalHotkeyManager::GetStaticAccelerators(
          LocalHotkeyManager::Command::kZoomReset);
  ASSERT_FALSE(zoom_reset_accels.empty());
  TriggerHotkey(zoom_reset_accels[0]);

  // Verify zoom level reset to 1.0.
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.0,
                              "Zoom level did not reset to 1.0"));

  // Repeat with Shift variations of hotkeys.
  // Ensure that Shift variations exist in the accelerator arrays.
  ASSERT_GT(zoom_in_accels.size(), 1u);
  ASSERT_TRUE(zoom_in_accels[1].modifiers() & ui::EF_SHIFT_DOWN);
  ASSERT_GT(zoom_out_accels.size(), 1u);
  ASSERT_TRUE(zoom_out_accels[1].modifiers() & ui::EF_SHIFT_DOWN);
  ASSERT_GT(zoom_reset_accels.size(), 1u);
  ASSERT_TRUE(zoom_reset_accels[1].modifiers() & ui::EF_SHIFT_DOWN);

  // Trigger accelerator for zoom-in with Shift.
  TriggerHotkey(zoom_in_accels[1]);
  ASSERT_OK(WaitForZoomFactor(
      instance, base_zoom, 1.1,
      "Zoom level did not increase to 1.1 with Shift modifier"));

  // Trigger accelerator for zoom-out with Shift.
  TriggerHotkey(zoom_out_accels[1]);
  ASSERT_OK(WaitForZoomFactor(
      instance, base_zoom, 1.0,
      "Zoom level did not decrease to 1.0 with Shift modifier"));

  // Trigger accelerator for zoom-reset with Shift.
  // (First zoom in again so we can prove that reset scales it back.)
  TriggerHotkey(zoom_in_accels[1]);
  ASSERT_OK(WaitForZoomFactor(
      instance, base_zoom, 1.1,
      "Zoom level did not increase to 1.1 with Shift modifier"));

  TriggerHotkey(zoom_reset_accels[1]);
  ASSERT_OK(
      WaitForZoomFactor(instance, base_zoom, 1.0,
                        "Zoom level did not reset to 1.0 with Shift modifier"));
}

// Wheel-based page zoom is not supported on macOS (see
// WebContentsImpl::HandleWheelEvent).
#if BUILDFLAG(IS_MAC)
#define MAYBE_ZoomScroll DISABLED_ZoomScroll
#else
#define MAYBE_ZoomScroll ZoomScroll
#endif
IN_PROC_BROWSER_TEST_F(GlicZoomBrowserTest, MAYBE_ZoomScroll) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(FocusGlic(instance));

  const double base_zoom = GetZoomLevel(instance);
  EXPECT_NEAR(base_zoom, 1.0, kZoomEpsilon);

  // Simulate Ctrl+Wheel up (zoom in) and verify zoom level increased.
  TriggerCtrlWheel(instance, /*zoom_in=*/true);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1,
                              "Zoom level did not increase to 1.1"));

  // Simulate another scroll and verify zoom level increased.
  TriggerCtrlWheel(instance, /*zoom_in=*/true);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.25,
                              "Zoom level did not increase to 1.25"));

  // Simulate Ctrl+Wheel down (zoom out) and verify zoom level decreased.
  TriggerCtrlWheel(instance, /*zoom_in=*/false);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1,
                              "Zoom level did not decrease to 1.1"));
}

IN_PROC_BROWSER_TEST_F(GlicZoomBrowserTest, ZoomHotkeysPersisted) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));

  ASSERT_OK(FocusGlic(instance));

  const double base_zoom = GetZoomLevel(instance);
  EXPECT_NEAR(base_zoom, 1.0, kZoomEpsilon);

  // Trigger accelerator for zoom-in.
  TriggerHotkey(LocalHotkeyManager::Command::kZoomIn);

  // Verify zoom level increased to 1.1.
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1,
                              "Zoom level did not increase to 1.1"));

  // Force a reload of Glic to trigger re-initialization from the
  // persisted zoom.
  content::WebContents* webui_contents = instance->host().webui_contents();
  webui_contents->GetController().Reload(content::ReloadType::NORMAL,
                                         /*check_for_repost=*/true);
  ASSERT_TRUE(content::WaitForLoadStop(webui_contents));
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(FocusGlic(instance));

  // Verify restored zoom is 1.1.
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1,
                              "Zoom level did not restore to 1.1"));

  // Trigger zoom-in again.
  TriggerHotkey(LocalHotkeyManager::Command::kZoomIn);

  // Verify zoom level increased to 1.25. If the bug exists, this will fail
  // because the zoom level will remain stuck at 1.1.
  ASSERT_OK(
      WaitForZoomFactor(instance, base_zoom, 1.25,
                        "Zoom level did not increase to 1.25 after restore"));
}

IN_PROC_BROWSER_TEST_F(GlicZoomBrowserTest, ZoomChangeCountMetric) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(FocusGlic(instance));

  const double base_zoom = GetZoomLevel(instance);
  EXPECT_NEAR(base_zoom, 1.0, kZoomEpsilon);

  // 1. Zoom in: 1.0 -> 1.1 (count = 1).
  TriggerHotkey(LocalHotkeyManager::Command::kZoomIn);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.1));
  EXPECT_EQ(GetProfile()->GetPrefs()->GetInteger(prefs::kGlicZoomLevel), 110);

  // 2. Zoom in: 1.1 -> 1.25 (count = 2).
  TriggerHotkey(LocalHotkeyManager::Command::kZoomIn);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.25));
  EXPECT_EQ(GetProfile()->GetPrefs()->GetInteger(prefs::kGlicZoomLevel), 125);

  // 3. Zoom reset: 1.25 -> 1.0 (count = 3).
  TriggerHotkey(LocalHotkeyManager::Command::kZoomReset);
  ASSERT_OK(WaitForZoomFactor(instance, base_zoom, 1.0));
  EXPECT_EQ(GetProfile()->GetPrefs()->GetInteger(prefs::kGlicZoomLevel), 100);

  // Redundant reset when already at 1.0 should NOT increment count.
  TriggerHotkey(LocalHotkeyManager::Command::kZoomReset);

  // Destroy the instance to trigger metric emission on close/destruction.
  coordinator().RemoveInstance(instance->id(),
                               InstanceRemovalReason::kArchived);

  histogram_tester.ExpectUniqueSample("Glic.Instance.ZoomChangeCount", 3, 1);
}

// Tests that when Glic starts up with an initial custom zoom level (e.g. 150%)
// while the guest web contents is unattached, the zoom factor is correctly
// sent to the renderer on initial load.
IN_PROC_BROWSER_TEST_F(GlicZoomBrowserTest, InitialZoomAppliedOnLoad) {
  GetProfile()->GetPrefs()->SetInteger(prefs::kGlicZoomLevel, 150);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(FocusGlic(instance));

  content::RenderFrameHost* guest_frame = instance->host().GetGuestMainFrame();
  ASSERT_TRUE(guest_frame);
  content::RenderWidgetHostView* guest_view = guest_frame->GetView();
  ASSERT_TRUE(guest_view);

  // In the browser process, HostZoomMap should reflect 150% (factor 1.5).
  EXPECT_NEAR(GetZoomLevel(instance), 1.5, kZoomEpsilon);

  // In the renderer process, window.devicePixelRatio is
  // device_scale_factor * zoom_factor.
  double dpr =
      content::EvalJs(guest_frame, "window.devicePixelRatio").ExtractDouble();
  EXPECT_NEAR(dpr, 1.5 * guest_view->GetDeviceScaleFactor(), kZoomEpsilon);

  // Navigating a regular browser tab to the same host and changing its host
  // zoom must stay isolated from Glic in both directions.
  const GURL guest_url = guest_frame->GetLastCommittedURL();
  content::WebContents* tab_contents =
      GetTabListInterface()->GetActiveTab()->GetContents();
  ASSERT_TRUE(content::NavigateToURL(tab_contents, guest_url));

  content::HostZoomMap* zoom_map =
      content::HostZoomMap::GetForWebContents(tab_contents);
  EXPECT_DOUBLE_EQ(zoom_map->GetZoomLevelForHostAndScheme(guest_url.GetScheme(),
                                                          guest_url.GetHost()),
                   0.0);

  zoom_map->SetZoomLevelForHost(guest_url.GetHost(),
                                blink::ZoomFactorToZoomLevel(2.0));
  EXPECT_NEAR(GetZoomLevel(instance), 1.5, kZoomEpsilon);
  EXPECT_NEAR(
      content::EvalJs(guest_frame, "window.devicePixelRatio").ExtractDouble(),
      1.5 * guest_view->GetDeviceScaleFactor(), kZoomEpsilon);

  instance->host().Zoom(mojom::ZoomAction::kReset, ZoomSource::kHotkey);
  ASSERT_OK(WaitForZoomFactor(instance, 1.0, 1.0));
  ASSERT_OK(RunUntilNear<double>(
      [&]() {
        return content::EvalJs(guest_frame, "window.devicePixelRatio")
            .ExtractDouble();
      },
      1.0 * guest_view->GetDeviceScaleFactor(), kZoomEpsilon));
  EXPECT_DOUBLE_EQ(zoom_map->GetZoomLevelForHostAndScheme(guest_url.GetScheme(),
                                                          guest_url.GetHost()),
                   blink::ZoomFactorToZoomLevel(2.0));
}

}  // namespace glic
