// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_ui_manager.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/process/kill.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_context_menu_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_fre_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_region_select_overlay.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_taskbar_pin_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_widget_delegate.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/ntp_tiles/custom_links_pref_names.h"
#include "components/ntp_tiles/enterprise/enterprise_shortcuts_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/base/mojom/themes.mojom.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/display/display.h"
#include "ui/display/display_list.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/controls/menu/menu_runner_handler.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/menu_runner_test_api.h"
#include "ui/views/test/mock_activation_controller.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_utils.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
// clang-format off
#include <windows.h>
#include <shlobj.h>  // Must be before propkey.
// clang-format on

#include <propkey.h>
#include <propsys.h>
#include <shellapi.h>
#include <wrl/client.h>

#include "base/files/file_util.h"
#include "base/win/scoped_propvariant.h"
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#include "ui/views/win/hwnd_util.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/webui/cr_components/searchbox/cached_screen_session_store.h"
#endif

namespace omnibox_everywhere {

namespace {

using Modal = OmniboxEverywhereUIManager::Modal;

class ScopedScreenOverride {
 public:
  explicit ScopedScreenOverride(display::Screen* new_screen)
      : old_screen_(display::Screen::SetScreenInstance(nullptr)) {
    display::Screen::SetScreenInstance(new_screen);
  }
  ~ScopedScreenOverride() {
    display::Screen::SetScreenInstance(nullptr);
    if (old_screen_) {
      display::Screen::SetScreenInstance(old_screen_);
    }
  }

 private:
  raw_ptr<display::Screen> old_screen_;
};

class TestWebUIContentsWrapper : public WebUIContentsWrapper {
 public:
  explicit TestWebUIContentsWrapper(Profile* profile)
      : WebUIContentsWrapper(GURL(""), profile, 0, true, true, true, "Test") {}
  ~TestWebUIContentsWrapper() override = default;

  void ReloadWebContents() override {}

  base::WeakPtr<WebUIContentsWrapper> GetWeakPtr() override {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // content::WebContentsDelegate:
  void PreHandleDragUpdate(const content::DropData& /*drop_data*/,
                           const gfx::PointF& /*client_pt*/) override {
    if (auto* ui_manager =
            static_cast<OmniboxEverywhereUIManager*>(GetHost().get())) {
      ui_manager->OnDragEntered();
    }
  }

  void PreHandleDragExit() override {
    if (auto* ui_manager =
            static_cast<OmniboxEverywhereUIManager*>(GetHost().get())) {
      ui_manager->OnDragExited();
    }
  }

  // content::WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override {
    if (auto* ui_manager =
            static_cast<OmniboxEverywhereUIManager*>(GetHost().get())) {
      ui_manager->OnRendererProcessGone(status);
    }
  }

 private:
  base::WeakPtrFactory<TestWebUIContentsWrapper> weak_ptr_factory_{this};
};

class TestMenuRunnerHandler : public views::MenuRunnerHandler {
 public:
  TestMenuRunnerHandler() = default;
  ~TestMenuRunnerHandler() override = default;

  void RunMenuAt(views::Widget* parent,
                 views::MenuButtonController* button_controller,
                 const gfx::Rect& bounds,
                 views::MenuAnchorPosition anchor,
                 ui::mojom::MenuSourceType source_type,
                 int32_t types) override {}
};

class TestingOmniboxEverywhereService : public OmniboxEverywhereService {
 public:
  explicit TestingOmniboxEverywhereService(Profile* profile)
      : OmniboxEverywhereService(profile) {}
  ~TestingOmniboxEverywhereService() override = default;

  void MaybeShowLensPromo() override { ++maybe_show_lens_promo_count_; }
  void EndLensPromo() override { ++end_lens_promo_count_; }

  int maybe_show_lens_promo_count() const {
    return maybe_show_lens_promo_count_;
  }
  int end_lens_promo_count() const { return end_lens_promo_count_; }

 private:
  int maybe_show_lens_promo_count_ = 0;
  int end_lens_promo_count_ = 0;
};

}  // namespace

class OmniboxEverywhereUIManagerTest : public ChromeViewsTestBase {
 public:
  OmniboxEverywhereUIManagerTest() = default;
  ~OmniboxEverywhereUIManagerTest() override = default;

  void SetUp() override {
    feature_list_.InitAndEnableFeature(omnibox::kOmniboxEverywhere);
    set_native_widget_type(NativeWidgetType::kDesktop);
#if BUILDFLAG(IS_WIN)
    // Showing a persistent widget creates the Start Menu shortcut that the
    // Shell requires for taskbar pinning. Keep that out of the real profile.
    ASSERT_TRUE(temp_start_menu_dir_.CreateUniqueTempDir());
    start_menu_override_.emplace(base::DIR_START_MENU,
                                 temp_start_menu_dir_.GetPath());
    taskbar_pins_override_.emplace(base::DIR_TASKBAR_PINS);
    implicit_app_shortcuts_override_.emplace(base::DIR_IMPLICIT_APP_SHORTCUTS);
#endif
    ChromeViewsTestBase::SetUp();
  }

  std::unique_ptr<OmniboxEverywhereUIManager> CreateUIManager() {
    auto ui_manager =
        std::make_unique<OmniboxEverywhereUIManager>(base::BindRepeating(
            [](Profile* profile) -> std::unique_ptr<WebUIContentsWrapper> {
              return std::make_unique<TestWebUIContentsWrapper>(profile);
            }));
    ui_manager->context_menu_controller_for_testing()
        ->SetMenuRunnerFactoryForTesting(base::BindRepeating(
            [](base::RepeatingClosure* last_on_closed, ui::MenuModel* model,
               base::RepeatingClosure on_closed) {
              *last_on_closed = on_closed;
              auto runner = std::make_unique<views::MenuRunner>(
                  model,
                  views::MenuRunner::HAS_MNEMONICS |
                      views::MenuRunner::CONTEXT_MENU,
                  std::move(on_closed));
              views::test::MenuRunnerTestAPI(runner.get())
                  .SetMenuRunnerHandler(
                      std::make_unique<TestMenuRunnerHandler>());
              return runner;
            },
            base::Unretained(&last_context_menu_closed_callback_)));
    return ui_manager;
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  TestingProfile profile_;
  base::RepeatingClosure last_context_menu_closed_callback_;
#if BUILDFLAG(IS_WIN)
  base::ScopedTempDir temp_start_menu_dir_;
  std::optional<base::ScopedPathOverride> start_menu_override_;
  std::optional<base::ScopedPathOverride> taskbar_pins_override_;
  std::optional<base::ScopedPathOverride> implicit_app_shortcuts_override_;
#endif
};

// Fixture for tests that drive OnWidgetActivationChanged() by hand and assert
// on state that a real OS activation event would clobber (e.g. the deferred
// dismissal timer, or the exact number of ActivateAndFocus() calls). Emulates
// activation so that other test processes competing for foreground on the
// bots cannot deliver spurious activation changes to the widget.
class OmniboxEverywhereUIManagerEmulatedActivationTest
    : public OmniboxEverywhereUIManagerTest {
 private:
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  // Must be created before SetUp() creates any widgets.
  views::test::MockActivationController mock_activation_controller_;
#endif
};

TEST_F(OmniboxEverywhereUIManagerTest, ShowAndCloseWidget) {
  auto ui_manager = CreateUIManager();

  // Initially, no widget should exist.
  EXPECT_FALSE(ui_manager->widget());

  // Showing the UI manager for a profile should instantiate and display a
  // widget.
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Closing the UI manager should trigger hiding the widget.
  ui_manager->Close();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_TRUE(ui_manager->widget());

  // Shutdown should destroy the widget.
  ui_manager->Shutdown();
  EXPECT_FALSE(ui_manager->widget());
}

TEST_F(OmniboxEverywhereUIManagerTest, ShowWhileWidgetIsHidden) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* first_widget = ui_manager->widget();
  ASSERT_TRUE(first_widget);

  // Close (hide) the widget.
  ui_manager->Close();
  EXPECT_FALSE(first_widget->IsVisible());

  // Showing it again immediately should reactivate the existing hidden widget.
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* second_widget = ui_manager->widget();
  ASSERT_TRUE(second_widget);
  EXPECT_TRUE(second_widget->IsVisible());
  EXPECT_EQ(first_widget, second_widget);

  // Clean up.
  ui_manager->Shutdown();
  EXPECT_FALSE(ui_manager->widget());
}

// Verifies that when the widget is first shown on a standard display, its
// initial bounds are centered and initialized with the default resting height
// (kDefaultRestingHeight) and fixed width (kPopupFixedWidth) to prevent visual
// resize flashing before WebUI auto-resize occurs.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_InitialBoundsMatchRestingHeight \
  DISABLED_InitialBoundsMatchRestingHeight
#else
#define MAYBE_InitialBoundsMatchRestingHeight InitialBoundsMatchRestingHeight
#endif
TEST_F(OmniboxEverywhereUIManagerTest, MAYBE_InitialBoundsMatchRestingHeight) {
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreDismissed,
                                  true);
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const int expected_width =
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth();
  const int expected_x = (1920 - expected_width) / 2;
  EXPECT_EQ(widget->GetWindowBoundsInScreen(),
            gfx::Rect(expected_x, 464, expected_width,
                      omnibox_everywhere::OmniboxEverywhereUIManager::
                          kDefaultRestingHeight));

  ui_manager->Shutdown();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_InitialBoundsMatchFreModalRestingHeight \
  DISABLED_InitialBoundsMatchFreModalRestingHeight
#else
#define MAYBE_InitialBoundsMatchFreModalRestingHeight \
  InitialBoundsMatchFreModalRestingHeight
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_InitialBoundsMatchFreModalRestingHeight) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  const int expected_width =
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth();
  const int expected_x = (1920 - expected_width) / 2;

  // 1. Fresh profile with kOmniboxEverywhereFre enabled starts at
  // FreStage::kIntroModal and uses kFreModalRestingHeight.
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service && service->fre_controller());
  ASSERT_EQ(service->fre_controller()->GetCurrentStage(),
            FreStage::kIntroModal);
  {
    auto ui_manager = CreateUIManager();
    ui_manager->ShowForProfile(&profile_, GetContext());
    views::Widget* widget = ui_manager->widget();
    ASSERT_TRUE(widget);

    const int expected_fre_y =
        (1080 - omnibox_everywhere::OmniboxEverywhereUIManager::
                    kFreModalRestingHeight) /
        2;
    EXPECT_EQ(widget->GetWindowBoundsInScreen(),
              gfx::Rect(expected_x, expected_fre_y, expected_width,
                        omnibox_everywhere::OmniboxEverywhereUIManager::
                            kFreModalRestingHeight));
    ui_manager->Shutdown();
  }

  // 2. When FreStage transitions to kShortcutSetupChin (intro modal dismissed),
  // initial bounds use kDefaultRestingHeight.
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreIntroDismissed,
                                  true);
  ASSERT_EQ(service->fre_controller()->GetCurrentStage(),
            FreStage::kShortcutSetupChin);
  {
    auto ui_manager = CreateUIManager();
    ui_manager->ShowForProfile(&profile_, GetContext());
    views::Widget* widget = ui_manager->widget();
    ASSERT_TRUE(widget);

    EXPECT_EQ(widget->GetWindowBoundsInScreen(),
              gfx::Rect(expected_x, 464, expected_width,
                        omnibox_everywhere::OmniboxEverywhereUIManager::
                            kDefaultRestingHeight));
    ui_manager->Shutdown();
  }

  // 3. When kOmniboxEverywhereFre feature is disabled on a fresh profile,
  // initial bounds use kDefaultRestingHeight.
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreIntroDismissed,
                                  false);
  base::test::ScopedFeatureList disable_fre;
  disable_fre.InitAndDisableFeature(omnibox::kOmniboxEverywhereFre);
  {
    auto ui_manager = CreateUIManager();
    ui_manager->ShowForProfile(&profile_, GetContext());
    views::Widget* widget = ui_manager->widget();
    ASSERT_TRUE(widget);

    EXPECT_EQ(widget->GetWindowBoundsInScreen(),
              gfx::Rect(expected_x, 464, expected_width,
                        omnibox_everywhere::OmniboxEverywhereUIManager::
                            kDefaultRestingHeight));
    ui_manager->Shutdown();
  }
}

TEST_F(OmniboxEverywhereUIManagerTest, SmallLoomniboxBounds) {
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreDismissed,
                                  true);
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhere,
      {{"DynamicSizing", "false"}, {"smallLoomnibox", "true"}});

  EXPECT_EQ(
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth(),
      omnibox_everywhere::OmniboxEverywhereUIManager::kPopupSmallFixedWidth);

  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  EXPECT_EQ(
      widget->GetWindowBoundsInScreen(),
      gfx::Rect(
          732, 464,
          omnibox_everywhere::OmniboxEverywhereUIManager::kPopupSmallFixedWidth,
          omnibox_everywhere::OmniboxEverywhereUIManager::
              kDefaultRestingHeight));

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, DynamicSizingBounds_PersistentMode) {
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreDismissed,
                                  true);
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhere, {{"DynamicSizing", "true"}});

  EXPECT_EQ(
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth(),
      omnibox_everywhere::OmniboxEverywhereUIManager::
          kDynamicPopupSmallFixedWidth);

  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const gfx::Rect initial_bounds = widget->GetWindowBoundsInScreen();
  EXPECT_EQ(initial_bounds,
            gfx::Rect(724, 464,
                      omnibox_everywhere::OmniboxEverywhereUIManager::
                          kDynamicPopupSmallFixedWidth,
                      omnibox_everywhere::OmniboxEverywhereUIManager::
                          kDefaultRestingHeight));

  // Simulating auto-resize expansion to full width.
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(omnibox_everywhere::OmniboxEverywhereUIManager::
                    kDynamicPopupLargeFixedWidth,
                300));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(),
            omnibox_everywhere::OmniboxEverywhereUIManager::
                kDynamicPopupLargeFixedWidth);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 300);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().CenterPoint().x(),
            initial_bounds.CenterPoint().x());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().y(), initial_bounds.y());

  // Simulating auto-resize collapse back to resting width restores initial
  // bounds.
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(omnibox_everywhere::OmniboxEverywhereUIManager::
                    kDynamicPopupSmallFixedWidth,
                omnibox_everywhere::OmniboxEverywhereUIManager::
                    kDefaultRestingHeight));
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), initial_bounds);

  // Expanding when parked flush with the left edge clamps to work_area.x().
  const gfx::Rect work_area = display1.work_area();
  widget->SetBounds(
      gfx::Rect(work_area.x(), initial_bounds.y(),
                OmniboxEverywhereUIManager::kDynamicPopupSmallFixedWidth,
                OmniboxEverywhereUIManager::kDefaultRestingHeight));
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(OmniboxEverywhereUIManager::kDynamicPopupLargeFixedWidth, 300));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().x(), work_area.x());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(),
            OmniboxEverywhereUIManager::kDynamicPopupLargeFixedWidth);

  // Collapse back to small width and park flush with the right edge; expanding
  // clamps to work_area.right().
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(OmniboxEverywhereUIManager::kDynamicPopupSmallFixedWidth,
                OmniboxEverywhereUIManager::kDefaultRestingHeight));
  widget->SetBounds(
      gfx::Rect(work_area.right() -
                    OmniboxEverywhereUIManager::kDynamicPopupSmallFixedWidth,
                initial_bounds.y(),
                OmniboxEverywhereUIManager::kDynamicPopupSmallFixedWidth,
                OmniboxEverywhereUIManager::kDefaultRestingHeight));
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(OmniboxEverywhereUIManager::kDynamicPopupLargeFixedWidth, 300));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().right(), work_area.right());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(),
            OmniboxEverywhereUIManager::kDynamicPopupLargeFixedWidth);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, DynamicSizingBounds_EphemeralMode) {
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreDismissed,
                                  true);
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhere, {{"DynamicSizing", "true"}});

  EXPECT_EQ(
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth(),
      omnibox_everywhere::OmniboxEverywhereUIManager::
          kDynamicPopupLargeFixedWidth);
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DynamicSizingBounds_PersistentModeMediumWidth600) {
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreDismissed,
                                  true);
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kOmniboxEverywhere,
      {{"DynamicSizing", "true"}, {"DynamicSizingWidth", "600"}});

  EXPECT_EQ(
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth(),
      omnibox_everywhere::OmniboxEverywhereUIManager::
          kDynamicPopupSmallFixedWidth);
  EXPECT_EQ(omnibox_everywhere::OmniboxEverywhereUIManager::
                GetPopupExpandedFixedWidth(),
            omnibox_everywhere::OmniboxEverywhereUIManager::
                kDynamicPopupMediumFixedWidth);

  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const gfx::Rect initial_bounds = widget->GetWindowBoundsInScreen();
  EXPECT_EQ(initial_bounds.width(),
            omnibox_everywhere::OmniboxEverywhereUIManager::
                kDynamicPopupSmallFixedWidth);

  // Simulating auto-resize expansion to 600px mode (664px window width).
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(omnibox_everywhere::OmniboxEverywhereUIManager::
                    kDynamicPopupMediumFixedWidth,
                300));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(),
            omnibox_everywhere::OmniboxEverywhereUIManager::
                kDynamicPopupMediumFixedWidth);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 300);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().CenterPoint().x(),
            initial_bounds.CenterPoint().x());

  ui_manager->Shutdown();
}

// Verifies that on displays with dimensions smaller than the fixed popup width,
// widget bounds calculation clamps width and coordinates to remain fully within
// the visible work area without overflowing or negative positioning.
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CalculateBoundsClampsToSmallDisplays \
  DISABLED_CalculateBoundsClampsToSmallDisplays
#else
#define MAYBE_CalculateBoundsClampsToSmallDisplays \
  CalculateBoundsClampsToSmallDisplays
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_CalculateBoundsClampsToSmallDisplays) {
  profile_.GetPrefs()->SetBoolean(omnibox_everywhere::prefs::kFreDismissed,
                                  true);
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  // Display smaller than default popup width.
  const int popup_width =
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth();
  const int small_display_width = popup_width - 28;
  display::Display small_display(1, gfx::Rect(0, 0, small_display_width, 600));
  test_screen.display_list().AddDisplay(small_display,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  // Width is clamped to work area width and x starts at 0 (non-negative).
  EXPECT_EQ(widget->GetWindowBoundsInScreen().x(), 0);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(), small_display_width);
  EXPECT_EQ(
      widget->GetWindowBoundsInScreen().height(),
      omnibox_everywhere::OmniboxEverywhereUIManager::kDefaultRestingHeight);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, FileChooserStateTracking) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kFileChooser));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnFileChooserOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kFileChooser));
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnFileChooserClosed();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kFileChooser));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
}

#if BUILDFLAG(IS_MAC)
TEST_F(OmniboxEverywhereUIManagerTest, CreatesCachedScreenSessionStore) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_TRUE(
      CachedScreenSessionStore::FromWebContents(ui_manager->web_contents()));
}
#endif  // BUILDFLAG(IS_MAC)

TEST_F(OmniboxEverywhereUIManagerTest, DismissOnDeactivationInEphemeralMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Advance time past the activation grace period.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));

  // Simulating deactivation (active = false) in ephemeral mode after the grace
  // period should hide the widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));
  EXPECT_TRUE(ui_manager->widget());
}

// Deactivation caused by a mouse press in another window (e.g. the start of a
// file drag from Finder) must not hide the widget until the button is released:
// releasing during a drag over the WebContents re-focuses the widget, whereas
// releasing elsewhere dismisses it.
TEST_F(OmniboxEverywhereUIManagerEmulatedActivationTest,
       DeactivationWhileMouseButtonDownDefersDismissal) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto* test_service = static_cast<TestingOmniboxEverywhereService*>(
      OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &profile_, base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            return std::make_unique<TestingOmniboxEverywhereService>(
                Profile::FromBrowserContext(context));
          })));
  ASSERT_TRUE(test_service);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(ui_manager->web_contents());
  ASSERT_TRUE(ui_manager->web_contents()->GetDelegate());
  EXPECT_EQ(1, test_service->maybe_show_lens_promo_count());
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));

  // Press in another window; the widget stays visible while the button is held.
  ui::test::EventGenerator generator(views::GetRootWindow(widget),
                                     widget->GetNativeWindow());
  generator.MoveMouseTo(gfx::Point(10, 10));
  generator.PressLeftButton();
  ASSERT_TRUE(widget->IsMouseButtonDown());
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::
          kPendingDismissalPollInterval *
      4);
  EXPECT_TRUE(widget->IsVisible());

  // Dropping onto the WebContents (PreHandleDragUpdate without a subsequent
  // PreHandleDragExit) keeps the widget visible and re-focuses it.
  ui_manager->web_contents()->GetDelegate()->PreHandleDragUpdate(
      content::DropData(), gfx::PointF());
  generator.ReleaseLeftButton();
  ASSERT_FALSE(widget->IsMouseButtonDown());
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::
          kPendingDismissalPollInterval);
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_EQ(2, test_service->maybe_show_lens_promo_count());

  // A subsequent press and release where the drag exits before mouse-up
  // resolves to dismissal.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  generator.PressLeftButton();
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  ui_manager->web_contents()->GetDelegate()->PreHandleDragUpdate(
      content::DropData(), gfx::PointF());
  ui_manager->web_contents()->GetDelegate()->PreHandleDragExit();
  generator.ReleaseLeftButton();
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::
          kPendingDismissalPollInterval);
  EXPECT_FALSE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissOnSpaceSwitchInEphemeralMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Simulating the widget becoming invisible on screen (e.g., active Space
  // change on macOS) in ephemeral mode should close/hide the widget.
  ui_manager->OnWidgetVisibilityOnScreenChanged(widget, /*visible=*/false);
  EXPECT_FALSE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, NoDismissOnSpaceSwitchInPersistentMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // In persistent mode, changing active space should not close/hide the widget.
  ui_manager->OnWidgetVisibilityOnScreenChanged(widget, /*visible=*/false);
  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DismissOnSpaceSwitchBypassedDuringModalDialog) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark a modal dialog as open.
  ui_manager->OnPermissionPromptChanged(/*is_showing=*/true,
                                        gfx::Size(100, 100));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  // Becoming invisible on screen while a modal dialog is open should NOT close
  // the widget.
  ui_manager->OnWidgetVisibilityOnScreenChanged(widget, /*visible=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DismissOnSpaceSwitchBypassedDuringContextMenu) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Simulate context menu open.
  ui_manager->context_menu_controller_for_testing()->HandleContextMenu(
      content::ContextMenuParams());
  EXPECT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  // Becoming invisible on screen while a context menu is open should NOT close
  // the widget.
  ui_manager->OnWidgetVisibilityOnScreenChanged(widget, /*visible=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, ShowOverflowMenu) {
  auto ui_manager = CreateUIManager();

  // Without a widget, ShowOverflowMenu immediately runs the closed callback.
  base::test::TestFuture<void> no_widget_closed;
  ui_manager->ShowOverflowMenu(gfx::Rect(100, 100, 28, 28),
                               ui::mojom::MenuSourceType::kMouse,
                               no_widget_closed.GetCallback());
  EXPECT_TRUE(no_widget_closed.IsReady());
  EXPECT_FALSE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  // A deactivation queued while no menu was open (e.g. the WebContents losing
  // focus as the button is clicked) is cancelled when the menu opens.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  base::test::TestFuture<void> closed;
  ui_manager->ShowOverflowMenu(gfx::Rect(100, 100, 28, 28),
                               ui::mojom::MenuSourceType::kMouse,
                               closed.GetCallback());
  task_environment()->FastForwardBy(base::TimeDelta());
  EXPECT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_FALSE(closed.IsReady());
}

TEST_F(OmniboxEverywhereUIManagerTest, DeferAutoResizeWhileOverflowMenuOpen) {
  auto ui_manager = CreateUIManager();
  // Use the real Views MenuController so an un-deferred SetBounds() would
  // trigger MenuController::OnWidgetBoundsChanged() and cancel the menu.
  ui_manager->context_menu_controller_for_testing()
      ->SetMenuRunnerFactoryForTesting({});
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const gfx::Size initial_size = widget->GetSize();
  const int updated_height = initial_size.height() + 120;

  base::test::TestFuture<void> closed;
  ui_manager->ShowOverflowMenu(gfx::Rect(100, 100, 28, 28),
                               ui::mojom::MenuSourceType::kMouse,
                               closed.GetCallback());
  ASSERT_TRUE(views::MenuController::GetActiveInstance());
  ASSERT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  // Auto-resize while the overflow menu is open must be deferred so
  // MenuController::OnWidgetBoundsChanged() does not cancel the menu.
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(initial_size.width(), updated_height));
  EXPECT_EQ(widget->GetSize(), initial_size);
  EXPECT_TRUE(views::MenuController::GetActiveInstance());
  EXPECT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());
  EXPECT_FALSE(closed.IsReady());

  // Closing the menu flushes the pending auto-resize.
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_TRUE(closed.IsReady());
  EXPECT_EQ(widget->GetSize().height(), updated_height);
  task_environment()->FastForwardBy(base::TimeDelta());

  // Closing the popup while an overflow menu holds a pending resize must
  // flush offscreen and not leave a stale size that overwrites a later live
  // resize after reopening.
  base::test::TestFuture<void> closed_on_hide;
  ui_manager->ShowOverflowMenu(gfx::Rect(100, 100, 28, 28),
                               ui::mojom::MenuSourceType::kMouse,
                               closed_on_hide.GetCallback());
  ASSERT_TRUE(views::MenuController::GetActiveInstance());
  const int collapsed_height = initial_size.height();
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(initial_size.width(), collapsed_height));
  EXPECT_EQ(widget->GetSize().height(), updated_height);

  ui_manager->Close();
  EXPECT_TRUE(closed_on_hide.IsReady());
  EXPECT_EQ(widget->GetSize().height(), collapsed_height);
  task_environment()->FastForwardBy(base::TimeDelta());

  ui_manager->ShowForProfile(&profile_, GetContext());
  const int reopened_height = updated_height + 40;
  ui_manager->ResizeDueToAutoResize(
      ui_manager->web_contents(),
      gfx::Size(initial_size.width(), reopened_height));
  EXPECT_EQ(widget->GetSize().height(), reopened_height);

  // Opening and closing a subsequent menu with no resize must preserve the
  // live height.
  base::test::TestFuture<void> closed_again;
  ui_manager->ShowOverflowMenu(gfx::Rect(100, 100, 28, 28),
                               ui::mojom::MenuSourceType::kMouse,
                               closed_again.GetCallback());
  ASSERT_TRUE(views::MenuController::GetActiveInstance());
  views::MenuController::GetActiveInstance()->Cancel(
      views::MenuController::ExitType::kAll);
  EXPECT_TRUE(closed_again.IsReady());
  EXPECT_EQ(widget->GetSize().height(), reopened_height);
  task_environment()->FastForwardBy(base::TimeDelta());
}

// TODO(crbug.com/546604786): Deactivation within grace period tests are flaky
// on Linux due to lack of window manager activation synchronization in tests.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_DeactivationWithinGracePeriodReactivatesWidget \
  DISABLED_DeactivationWithinGracePeriodReactivatesWidget
#else
#define MAYBE_DeactivationWithinGracePeriodReactivatesWidget \
  DeactivationWithinGracePeriodReactivatesWidget
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_DeactivationWithinGracePeriodReactivatesWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Advance time within the grace period (e.g. 100ms < 500ms).
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Simulating deactivation (active = false) within the grace period should NOT
  // hide the widget, but instead reactivate it and keep it visible.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return widget->IsActive(); }));
  EXPECT_TRUE(widget->IsVisible());

  // Advance time past the grace period.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod);

  // Deactivation after the grace period has elapsed should cleanly dismiss.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));
}

// TODO(crbug.com/546604786): Explicit close within grace period tests are flaky
// on Linux due to lack of window manager activation synchronization in tests.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_ExplicitCloseWithinGracePeriodStaysClosed \
  DISABLED_ExplicitCloseWithinGracePeriodStaysClosed
#else
#define MAYBE_ExplicitCloseWithinGracePeriodStaysClosed \
  ExplicitCloseWithinGracePeriodStaysClosed
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_ExplicitCloseWithinGracePeriodStaysClosed) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Advance time within the grace period (e.g. 100ms < 500ms).
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Simulate deactivation within the grace period, which schedules
  // reactivation.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);

  // Explicitly closing the widget (e.g. Esc key) within the grace period should
  // cancel the reactivation task and hide the widget.
  ui_manager->Close();
  EXPECT_FALSE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       PersistentDeactivationDemotesWidgetAndKeepsVisible) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Advance time past the activation grace period.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));

  // Simulating deactivation (active = false) in persistent mode demotes the
  // widget (is_demoted_ == true) while keeping it visible on the desktop layer.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return ui_manager->is_demoted(); }));
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Re-invoking ShowForProfile restores active state (clears demoted state).
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  ui_manager->Close();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       PersistentDeactivationWithinGracePeriodReactivatesWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_TRUE(ui_manager->IsActive());

  // Advance time within the grace period (e.g. 100ms < 500ms).
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Simulating deactivation (active = false) within the grace period should NOT
  // demote the widget, but instead schedule reactivation and keep it visible.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return ui_manager->IsActive(); }));
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->is_demoted());

  // Advance time past the grace period.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod);

  // Deactivation after the grace period has elapsed should cleanly demote.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return ui_manager->is_demoted(); }));
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());

  ui_manager->Close();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       PersistentDeactivationBypassedDuringFileChooser) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_TRUE(ui_manager->IsActive());

  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));

  ui_manager->OnFileChooserOpened();
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  // Simulating deactivation while file chooser is open should NOT demote.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_TRUE(widget->IsVisible());

  ui_manager->OnFileChooserClosed();
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());

  // Deactivation after file chooser is closed should cleanly demote.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return ui_manager->is_demoted(); }));
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());

  ui_manager->Close();
}

// Tests that Demote() deactivates and keeps the widget visible.
#if BUILDFLAG(IS_WIN)
#define MAYBE_DemoteWidget DemoteWidget
#else
#define MAYBE_DemoteWidget DISABLED_DemoteWidget
#endif
TEST_F(OmniboxEverywhereUIManagerTest, MAYBE_DemoteWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Demote() should deactivate and keep visible.
  ui_manager->Demote();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Calling Demote() again while already demoted is a safe no-op.
  ui_manager->Demote();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // Calling ShowForProfile again activates.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  ui_manager->Close();
}

// Tests that Demote() when OE is inactive does not deactivate other active
// windows.
#if BUILDFLAG(IS_WIN)
#define MAYBE_DemoteWhenInactiveDoesNotDeactivateOtherWidget \
  DemoteWhenInactiveDoesNotDeactivateOtherWidget
#else
#define MAYBE_DemoteWhenInactiveDoesNotDeactivateOtherWidget \
  DISABLED_DemoteWhenInactiveDoesNotDeactivateOtherWidget
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_DemoteWhenInactiveDoesNotDeactivateOtherWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* oe_widget = ui_manager->widget();
  ASSERT_TRUE(oe_widget);
  EXPECT_TRUE(oe_widget->IsVisible());
  views::test::WaitForWidgetActive(oe_widget, true);
  EXPECT_TRUE(ui_manager->IsActive());

  // Create and activate a separate widget.
  auto other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  views::test::WaitForWidgetActive(other_widget.get(), true);

  // OE widget is visible but inactive.
  EXPECT_TRUE(oe_widget->IsVisible());
  EXPECT_FALSE(oe_widget->IsActive());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_TRUE(other_widget->IsActive());

  // Demote() should demote OE without deactivating `other_widget`.
  ui_manager->Demote();
  EXPECT_TRUE(oe_widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_TRUE(other_widget->IsActive());

  ui_manager->Close();
}

// Tests that Demote() cancels any open context menu before demoting.
#if BUILDFLAG(IS_WIN)
#define MAYBE_DemoteCancelsOpenContextMenu DemoteCancelsOpenContextMenu
#else
#define MAYBE_DemoteCancelsOpenContextMenu DISABLED_DemoteCancelsOpenContextMenu
#endif
TEST_F(OmniboxEverywhereUIManagerTest, MAYBE_DemoteCancelsOpenContextMenu) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());

  auto* rfh = ui_manager->contents_wrapper_for_testing()
                  ->web_contents()
                  ->GetPrimaryMainFrame();
  content::ContextMenuParams params;
  params.is_editable = true;

  bool menu_runner_created = false;
  ui_manager->context_menu_controller_for_testing()
      ->SetMenuRunnerFactoryForTesting(base::BindRepeating(
          [](bool* created, ui::MenuModel* model,
             base::RepeatingClosure on_closed) {
            *created = true;
            auto runner = std::make_unique<views::MenuRunner>(
                model,
                views::MenuRunner::HAS_MNEMONICS |
                    views::MenuRunner::CONTEXT_MENU,
                on_closed);
            views::test::MenuRunnerTestAPI(runner.get())
                .SetMenuRunnerHandler(
                    std::make_unique<TestMenuRunnerHandler>());
            return runner;
          },
          &menu_runner_created));

  ui_manager->HandleContextMenu(*rfh, params);
  EXPECT_TRUE(menu_runner_created);
  EXPECT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  // Demote() while context menu is open should cancel the runner and demote.
  ui_manager->Demote();
  EXPECT_FALSE(ui_manager->context_menu_controller_for_testing()->IsOpen());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());
  EXPECT_EQ(ui_manager->widget()->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  ui_manager->Close();
}

// Tests that Demote() is a no-op while a file chooser is open.
#if BUILDFLAG(IS_WIN)
#define MAYBE_DemoteBypassedDuringFileChooser DemoteBypassedDuringFileChooser
#else
#define MAYBE_DemoteBypassedDuringFileChooser \
  DISABLED_DemoteBypassedDuringFileChooser
#endif
TEST_F(OmniboxEverywhereUIManagerTest, MAYBE_DemoteBypassedDuringFileChooser) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  views::test::WaitForWidgetActive(ui_manager->widget(), true);

  ui_manager->OnFileChooserOpened();
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  ui_manager->Demote();
  // Demote should have returned early, leaving widget active.
  EXPECT_TRUE(ui_manager->IsActive());

  ui_manager->OnFileChooserClosed();
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());

  ui_manager->Close();
}

// Tests that closing a context menu in persistent mode leaves the widget
// visible.
TEST_F(OmniboxEverywhereUIManagerTest,
       ContextMenuClosedInPersistentModeDoesNotDismiss) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  ui_manager->context_menu_controller_for_testing()->HandleContextMenu(
      content::ContextMenuParams());
  ASSERT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  // Simulate deactivation while menu is open.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(widget->IsVisible());

  // Closing context menu while inactive in persistent mode leaves widget
  // visible.
  ASSERT_TRUE(last_context_menu_closed_callback_);
  last_context_menu_closed_callback_.Run();
  EXPECT_TRUE(widget->IsVisible());

  ui_manager->Close();
}

// Tests that CloseUI() demotes the widget in persistent mode.
#if BUILDFLAG(IS_WIN)
#define MAYBE_CloseUIInPersistentModeDemotesWidget \
  CloseUIInPersistentModeDemotesWidget
#else
#define MAYBE_CloseUIInPersistentModeDemotesWidget \
  DISABLED_CloseUIInPersistentModeDemotesWidget
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_CloseUIInPersistentModeDemotesWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  // CloseUI() in persistent mode should demote (deactivate and keep visible).
  ui_manager->CloseUI();
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_EQ(widget->GetZOrderLevel(), ui::ZOrderLevel::kNormal);

  ui_manager->Close();
}

// Tests that CloseUI() closes and hides the widget in ephemeral mode.
TEST_F(OmniboxEverywhereUIManagerTest, CloseUIInEphemeralModeClosesWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // CloseUI() in ephemeral mode should close/hide the widget.
  ui_manager->CloseUI();
  EXPECT_FALSE(ui_manager->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissBypassedDuringFileChooser) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark file chooser as open.
  ui_manager->OnFileChooserOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kFileChooser));

  // Simulating deactivation while a file chooser is open should NOT close the
  // widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Clean up: closing file chooser and triggering deactivation after grace
  // period should hide the widget in ephemeral mode.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnFileChooserClosed();
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));
}

TEST_F(OmniboxEverywhereUIManagerTest, MultiProfileSwapping) {
  TestingProfile profile2;
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(ui_manager->profile(), &profile_);
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  // Swapping to profile2 should update the active profile on the same UIManager
  // shell.
  ui_manager->ShowForProfile(&profile2, GetContext());
  EXPECT_EQ(ui_manager->profile(), &profile2);
  EXPECT_TRUE(ui_manager->widget());

  // Clean up.
  ui_manager->Shutdown();
  EXPECT_FALSE(ui_manager->widget());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowForProfileReactivatesExistingWidget) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // ShowForProfile when already visible for the same profile should NOT close
  // the widget.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_TRUE(widget->IsVisible());

  ui_manager->Close();
}

TEST_F(OmniboxEverywhereUIManagerTest, ShutdownSynchronouslyDestroysResources) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->contents_wrapper_for_testing());

  ui_manager->Shutdown();

  EXPECT_FALSE(ui_manager->widget());
  EXPECT_FALSE(ui_manager->contents_wrapper_for_testing());
  EXPECT_EQ(ui_manager->profile(), nullptr);
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kFileChooser));
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kPermissionPrompt));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ShowPositionsOnTargetDisplay DISABLED_ShowPositionsOnTargetDisplay
#else
#define MAYBE_ShowPositionsOnTargetDisplay ShowPositionsOnTargetDisplay
#endif
TEST_F(OmniboxEverywhereUIManagerTest, MAYBE_ShowPositionsOnTargetDisplay) {
  // Create and set up a TestScreen with two displays.
  // Display 1: 0, 0, 800, 600 (Primary)
  // Display 2: 800, 0, 1024, 768 (Secondary)
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 800, 600));
  display::Display display2(2, gfx::Rect(800, 0, 1024, 768));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);
  test_screen.display_list().AddDisplay(
      display2, display::DisplayList::Type::NOT_PRIMARY);

  // Set the fake cursor on the second display.
  test_screen.set_cursor_screen_point(gfx::Point(1200, 300));

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  gfx::Rect widget_bounds = widget->GetWindowBoundsInScreen();

  // Verify that the widget was positioned on the secondary display (nearest to
  // cursor).
  display::Display current_display =
      display::Screen::Get()->GetDisplayMatching(widget_bounds);
  EXPECT_NE(current_display.id(),
            display::Screen::Get()->GetPrimaryDisplay().id());

  ui_manager->Close();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_PreservePositionAcrossDisplaysOnReinvoke \
  DISABLED_PreservePositionAcrossDisplaysOnReinvoke
#else
#define MAYBE_PreservePositionAcrossDisplaysOnReinvoke \
  PreservePositionAcrossDisplaysOnReinvoke
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_PreservePositionAcrossDisplaysOnReinvoke) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 800, 600));
  display::Display display2(2, gfx::Rect(800, 0, 1024, 768));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);
  test_screen.display_list().AddDisplay(
      display2, display::DisplayList::Type::NOT_PRIMARY);

  // Set the fake cursor on the second display initially.
  test_screen.set_cursor_screen_point(gfx::Point(1200, 300));

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  gfx::Rect initial_bounds = widget->GetWindowBoundsInScreen();

  // Move the cursor to the first display and re-invoke ShowForProfile.
  test_screen.set_cursor_screen_point(gfx::Point(100, 100));
  ui_manager->ShowForProfile(&profile_, GetContext());

  // The widget bounds should remain unchanged on the secondary display.
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), initial_bounds);

  ui_manager->Close();
}

TEST_F(OmniboxEverywhereUIManagerTest, DrivePickerStateTracking) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kDrivePicker));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnDrivePickerOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kDrivePicker));
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnDrivePickerClosed();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kDrivePicker));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissBypassedDuringDrivePicker) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark drive picker as open.
  ui_manager->OnDrivePickerOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kDrivePicker));

  // Simulating deactivation while drive picker is open should NOT close the
  // widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Clean up: closing drive picker and triggering deactivation after grace
  // period should hide the widget in ephemeral mode.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnDrivePickerClosed();
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));
}

TEST_F(OmniboxEverywhereUIManagerTest,
       CloseCancelsModalAndHidesWidgetWhenChooserOpen) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  // Open file chooser.
  ui_manager->OnFileChooserOpened();
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  // Close() while file chooser is open cancels open modal state and hides the
  // widget while preserving the widget and its WebContents.
  ui_manager->Close();
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
}

// Regression test for crbug.com/567673370: Close() can run inside a call on the
// WebContents itself (e.g. OpenURLFromTab), so with a modal open it must
// cancel open modal state and hide the widget while keeping both the widget and
// the WebContents alive.
TEST_F(OmniboxEverywhereUIManagerTest,
       CloseWithModalOpenCancelsModalAndKeepsWidgetAndContents) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  WebUIContentsWrapper* contents_wrapper =
      ui_manager->contents_wrapper_for_testing();
  ASSERT_TRUE(contents_wrapper);
  content::WebContents* web_contents = ui_manager->web_contents();
  ASSERT_TRUE(web_contents);

  ui_manager->OnDrivePickerOpened();
  ui_manager->Close();

  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kDrivePicker));
  EXPECT_EQ(ui_manager->contents_wrapper_for_testing(), contents_wrapper);
  EXPECT_EQ(ui_manager->web_contents(), web_contents);
  EXPECT_FALSE(web_contents->ShouldIgnoreInputEventsForTesting());

  // The next show re-activates the existing widget and contents.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_EQ(ui_manager->web_contents(), web_contents);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       BrowserCollectionObserverNoCrashWhenNull) {
  auto ui_manager = CreateUIManager();
  MockBrowserWindowInterface mock_browser;
  ui_manager->OnBrowserActivated(&mock_browser);
  ui_manager->OnBrowserClosed(&mock_browser);
}

TEST_F(OmniboxEverywhereUIManagerTest, DraggableRegionsChanged) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget_delegate());

  std::vector<blink::mojom::DraggableRegionPtr> regions;

  auto drag_region = blink::mojom::DraggableRegion::New();
  drag_region->bounds = gfx::Rect(0, 0, 800, 600);
  drag_region->draggable = true;
  regions.push_back(std::move(drag_region));

  auto no_drag_input_region = blink::mojom::DraggableRegion::New();
  no_drag_input_region->bounds = gfx::Rect(100, 30, 400, 50);
  no_drag_input_region->draggable = false;
  regions.push_back(std::move(no_drag_input_region));

  ui_manager->DraggableRegionsChanged(regions, nullptr);

  // Background point (draggable region).
  EXPECT_TRUE(ui_manager->IsPointInDraggableRegion(gfx::Point(10, 10)));
  EXPECT_TRUE(ui_manager->IsPointInDraggableRegion(gfx::Point(600, 40)));

  // Points inside search input (non-draggable region).
  EXPECT_FALSE(ui_manager->IsPointInDraggableRegion(gfx::Point(200, 40)));
  EXPECT_FALSE(ui_manager->IsPointInDraggableRegion(gfx::Point(400, 50)));
}

// The manager must end a pending drag whenever the release may not reach it:
// on deactivation, demotion, hiding, and when a modal blocks input.
TEST_F(OmniboxEverywhereUIManagerTest, PendingDragEndsWithWidgetLifecycle) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());

  std::vector<blink::mojom::DraggableRegionPtr> regions;
  auto drag_region = blink::mojom::DraggableRegion::New();
  drag_region->bounds = gfx::Rect(0, 0, 800, 600);
  drag_region->draggable = true;
  regions.push_back(std::move(drag_region));
  ui_manager->DraggableRegionsChanged(regions, nullptr);

  // Sends a left-button `type` event at (`x`, 10). Returns whether it was
  // hidden from the renderer.
  auto send = [&](blink::WebInputEvent::Type type, int x) {
    blink::WebMouseEvent event(type, blink::WebInputEvent::kLeftButtonDown,
                               base::TimeTicks::Now());
    event.button = blink::WebMouseEvent::Button::kLeft;
    event.SetPositionInWidget(x, 10);
    const gfx::Point origin =
        ui_manager->widget()->GetWindowBoundsInScreen().origin();
    event.SetPositionInScreen(origin.x() + x, origin.y() + 10);
    return ui_manager->PreHandleMouseEvent(event);
  };
  auto press = [&] { send(blink::WebInputEvent::Type::kMouseDown, 10); };
  // A move past the drag threshold starts a drag only while a press is
  // pending.
  auto starts_drag = [&] {
    return send(blink::WebInputEvent::Type::kMouseMove, 60);
  };

  press();
  EXPECT_TRUE(starts_drag());
  ui_manager->OnWidgetActivationChanged(ui_manager->widget(), false);

  press();
  ui_manager->OnWidgetActivationChanged(ui_manager->widget(), false);
  EXPECT_FALSE(starts_drag());

  press();
  ui_manager->Demote();
  EXPECT_FALSE(starts_drag());

  press();
  ui_manager->Close();
  EXPECT_FALSE(starts_drag());

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  press();
  ui_manager->OnFileChooserOpened();
  EXPECT_FALSE(starts_drag());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       NonDraggableRegionTakesPrecedenceOverSubsequentDraggableRegion) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget_delegate());

  std::vector<blink::mojom::DraggableRegionPtr> regions;

  // Non-draggable region added before the overlapping draggable region.
  auto no_drag_region = blink::mojom::DraggableRegion::New();
  no_drag_region->bounds = gfx::Rect(100, 100, 200, 200);
  no_drag_region->draggable = false;
  regions.push_back(std::move(no_drag_region));

  // Large draggable region enclosing the non-draggable region added afterwards.
  auto drag_region = blink::mojom::DraggableRegion::New();
  drag_region->bounds = gfx::Rect(0, 0, 800, 600);
  drag_region->draggable = true;
  regions.push_back(std::move(drag_region));

  ui_manager->DraggableRegionsChanged(regions, nullptr);

  // Inner non-draggable area should remain non-draggable.
  EXPECT_FALSE(ui_manager->IsPointInDraggableRegion(gfx::Point(150, 150)));

  // Draggable background area outside should remain draggable.
  EXPECT_TRUE(ui_manager->IsPointInDraggableRegion(gfx::Point(10, 10)));
}

TEST_F(OmniboxEverywhereUIManagerTest, EarlyDraggableRegionsChangedPreserved) {
  auto ui_manager = CreateUIManager();
  std::vector<blink::mojom::DraggableRegionPtr> regions;

  auto drag_region = blink::mojom::DraggableRegion::New();
  drag_region->bounds = gfx::Rect(0, 0, 800, 600);
  drag_region->draggable = true;
  regions.push_back(std::move(drag_region));

  // Trigger region update BEFORE ShowUI / widget creation.
  ui_manager->DraggableRegionsChanged(regions, nullptr);

  // Now create widget via ShowForProfile.
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget_delegate());

  // The cached region should still apply once the widget exists.
  EXPECT_TRUE(ui_manager->IsPointInDraggableRegion(gfx::Point(10, 10)));
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissBypassedDuringContextMenu) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark context menu as open.
  ui_manager->context_menu_controller_for_testing()->HandleContextMenu(
      content::ContextMenuParams());
  EXPECT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  // Simulating deactivation while context menu is open should NOT close the
  // widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Clean up: closing context menu and triggering deactivation after grace
  // period should close the widget in ephemeral mode.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ASSERT_TRUE(last_context_menu_closed_callback_);
  last_context_menu_closed_callback_.Run();
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));
  EXPECT_TRUE(ui_manager->widget());
}

TEST_F(OmniboxEverywhereUIManagerTest, CloseCancelsOpenContextMenu) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());

  auto* rfh = ui_manager->contents_wrapper_for_testing()
                  ->web_contents()
                  ->GetPrimaryMainFrame();
  content::ContextMenuParams params;
  params.is_editable = true;

  bool menu_runner_created = false;
  ui_manager->context_menu_controller_for_testing()
      ->SetMenuRunnerFactoryForTesting(base::BindRepeating(
          [](bool* created, ui::MenuModel* model,
             base::RepeatingClosure on_closed) {
            *created = true;
            auto runner = std::make_unique<views::MenuRunner>(
                model,
                views::MenuRunner::HAS_MNEMONICS |
                    views::MenuRunner::CONTEXT_MENU,
                on_closed);
            views::test::MenuRunnerTestAPI(runner.get())
                .SetMenuRunnerHandler(
                    std::make_unique<TestMenuRunnerHandler>());
            return runner;
          },
          &menu_runner_created));

  ui_manager->HandleContextMenu(*rfh, params);
  EXPECT_TRUE(menu_runner_created);
  EXPECT_TRUE(ui_manager->context_menu_controller_for_testing()->IsOpen());

  // Calling Close() while context menu is open should cancel the runner and
  // reset state.
  ui_manager->Close();
  EXPECT_FALSE(ui_manager->context_menu_controller_for_testing()->IsOpen());
  EXPECT_FALSE(ui_manager->widget()->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DestroyWidgetClearsWebViewContextMenuController) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->widget_delegate());

  views::View* contents_view = ui_manager->widget_delegate()->GetContentsView();
  ASSERT_TRUE(contents_view);
  EXPECT_EQ(contents_view->context_menu_controller(),
            ui_manager->context_menu_controller_for_testing());

  // Shutdown() calls DestroyWidgetAndWebContents(), which posts the widget for
  // deferred deletion. Before the task queue drains, the WebView's context menu
  // controller pointer must already be cleared so it cannot dangle if the
  // manager is destroyed first.
  ui_manager->Shutdown();
  EXPECT_EQ(contents_view->context_menu_controller(), nullptr);
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowContextMenuForViewOpensBackgroundContextMenu) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->widget_delegate());

  views::View* contents_view = ui_manager->widget_delegate()->GetContentsView();
  ASSERT_TRUE(contents_view);

  // Trigger context menu via views::ContextMenuController (e.g. right-click on
  // draggable background region).
  contents_view->ShowContextMenu(gfx::Point(50, 50),
                                 ui::mojom::MenuSourceType::kMouse);

  const ui::SimpleMenuModel* model =
      ui_manager->context_menu_controller_for_testing()->model_for_testing();
  ASSERT_TRUE(model);
#if BUILDFLAG(IS_WIN)
  EXPECT_EQ(model->GetItemCount(), 8u);
#else
  EXPECT_EQ(model->GetItemCount(), 5u);
#endif  // BUILDFLAG(IS_WIN)
  EXPECT_EQ(model->GetCommandIdAt(0),
            omnibox_everywhere::OmniboxEverywhereContextMenuController::
                kManageSearchEngines);
  EXPECT_EQ(model->GetTypeAt(1), ui::MenuModel::ItemType::TYPE_SEPARATOR);
  EXPECT_EQ(model->GetCommandIdAt(2),
            omnibox_everywhere::OmniboxEverywhereContextMenuController::
                kShowShortcuts);
  EXPECT_EQ(model->GetCommandIdAt(3),
            omnibox_everywhere::OmniboxEverywhereContextMenuController::
                kCustomizeKeyboardShortcut);
  EXPECT_EQ(
      model->GetCommandIdAt(4),
      omnibox_everywhere::OmniboxEverywhereContextMenuController::kSettings);
#if BUILDFLAG(IS_WIN)
  EXPECT_EQ(model->GetTypeAt(5), ui::MenuModel::ItemType::TYPE_SEPARATOR);
  EXPECT_EQ(
      model->GetCommandIdAt(6),
      omnibox_everywhere::OmniboxEverywhereContextMenuController::kMinimize);
  EXPECT_EQ(model->GetCommandIdAt(7),
            omnibox_everywhere::OmniboxEverywhereContextMenuController::kClose);
#endif  // BUILDFLAG(IS_WIN)
}

#if BUILDFLAG(IS_WIN)
TEST_F(OmniboxEverywhereUIManagerTest, ExecuteCloseCommandHidesWidget) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->IsVisible());

  ui_manager->context_menu_controller_for_testing()->ExecuteCommand(
      omnibox_everywhere::OmniboxEverywhereContextMenuController::kClose, 0);

  // Close hides the widget but keeps it reshowable via hotkey or tray icon.
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_FALSE(ui_manager->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, ExecuteMinimizeCommandKeepsWidgetAlive) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->IsVisible());

  ui_manager->context_menu_controller_for_testing()->ExecuteCommand(
      omnibox_everywhere::OmniboxEverywhereContextMenuController::kMinimize, 0);

  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsMinimized());
  EXPECT_TRUE(ui_manager->web_contents());
}

TEST_F(OmniboxEverywhereUIManagerTest, ShowRestoresMinimizedWidget) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());

  ui_manager->Minimize();
  ASSERT_TRUE(ui_manager->widget()->IsMinimized());

  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_FALSE(ui_manager->widget()->IsMinimized());
  EXPECT_TRUE(ui_manager->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, MinimizeDoesNotEndFreSession) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->IsVisible());

  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  ASSERT_TRUE(service->fre_controller());

  PrefService* prefs = profile_.GetPrefs();
  // Simulate the WebUI recording an impression when the FRE is shown.
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(1, prefs->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));

  // Minimizing and restoring does not end the FRE session, so a subsequent
  // IncrementImpression() in the same session does not increment the count.
  ui_manager->context_menu_controller_for_testing()->ExecuteCommand(
      omnibox_everywhere::OmniboxEverywhereContextMenuController::kMinimize, 0);
  ui_manager->ShowForProfile(&profile_, GetContext());
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(1, prefs->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));

  // Closing the widget ends the FRE session so the next open can record an
  // impression.
  ui_manager->context_menu_controller_for_testing()->ExecuteCommand(
      omnibox_everywhere::OmniboxEverywhereContextMenuController::kClose, 0);
  ui_manager->ShowForProfile(&profile_, GetContext());
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(2, prefs->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(OmniboxEverywhereUIManagerTest, DemotePreservesAndCloseEndsFreSession) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  ASSERT_TRUE(ui_manager->IsVisible());

  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  ASSERT_TRUE(service->fre_controller());

  PrefService* prefs = profile_.GetPrefs();
  // Session 1: Record an impression while visible; duplicate calls in the same
  // session are ignored.
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(1, prefs->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));

  // Demoting the widget (persistent mode deactivation) does not end the FRE
  // session or count as a new impression when re-activated.
  ui_manager->Demote();
  ui_manager->ShowForProfile(&profile_, GetContext());
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(1, prefs->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));

  // Closing the widget ends the FRE session so the next ShowForProfile() can
  // record the 2nd impression.
  ui_manager->Close();
  ui_manager->ShowForProfile(&profile_, GetContext());
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(2, prefs->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));
  // Stage stays latched at kIntroModal until the session ends.
  EXPECT_EQ(omnibox_everywhere::FreStage::kIntroModal,
            service->fre_controller()->GetCurrentStage());

  // Closing the widget (including when a modal dialog is open) ends the FRE
  // session and unlatches the stage to kShortcutSetupChin.
  ui_manager->OnDrivePickerOpened();
  ui_manager->Close();
  ui_manager->OnDrivePickerClosed();
  EXPECT_EQ(omnibox_everywhere::FreStage::kShortcutSetupChin,
            service->fre_controller()->GetCurrentStage());
}

// TODO(crbug.com/546710681): Re-enable test on linux
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_LINUX)
#define MAYBE_ResizeDueToAutoResizeUpdatesWidgetBounds \
  DISABLED_ResizeDueToAutoResizeUpdatesWidgetBounds
#else
#define MAYBE_ResizeDueToAutoResizeUpdatesWidgetBounds \
  ResizeDueToAutoResizeUpdatesWidgetBounds
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_ResizeDueToAutoResizeUpdatesWidgetBounds) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  display::Screen* old_screen = display::Screen::SetScreenInstance(nullptr);
  display::Screen::SetScreenInstance(&test_screen);
  base::ScopedClosureRunner screen_restorer(base::BindOnce(
      [](display::Screen* old_screen) {
        display::Screen::SetScreenInstance(nullptr);
        display::Screen::SetScreenInstance(old_screen);
      },
      old_screen));
  test_screen.display_list().AddDisplay(
      display::Display(1, gfx::Rect(0, 0, 1920, 1080)),
      display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const int popup_width =
      omnibox_everywhere::OmniboxEverywhereUIManager::GetPopupFixedWidth();

  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(), popup_width);

  // Resize above minimum height should resize the widget height directly.
  ui_manager->ResizeDueToAutoResize(nullptr, gfx::Size(popup_width, 150));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 150);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(), popup_width);

  // Resize below minimum height (56) should clamp to 56.
  ui_manager->ResizeDueToAutoResize(nullptr, gfx::Size(popup_width, 30));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 56);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(), popup_width);

  // Even if widget width was temporarily modified (e.g. edge clamping),
  // ResizeDueToAutoResize enforces the fixed width.
  gfx::Rect clamped_bounds = widget->GetWindowBoundsInScreen();
  clamped_bounds.set_width(400);
  widget->SetBounds(clamped_bounds);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(), 400);

  ui_manager->ResizeDueToAutoResize(nullptr, gfx::Size(popup_width, 200));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 200);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().width(), popup_width);

  // While dragging, AutoResize should be deferred.
  ui_manager->OnWidgetUserDragStarted(widget);
  ui_manager->ResizeDueToAutoResize(nullptr, gfx::Size(popup_width, 300));
  // Size remains unchanged during drag.
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 200);

  // When drag ends, the pending AutoResize is applied.
  ui_manager->OnWidgetUserDragEnded(widget);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 300);

  // While the screenshare picker is open, AutoResize should also be deferred
  // so the hidden window frame is not updated mid-picker.
  ui_manager->OnScreensharePickerOpened();
  ui_manager->ResizeDueToAutoResize(nullptr, gfx::Size(popup_width, 250));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 300);

  // When the screenshare picker closes, the pending AutoResize is applied.
  ui_manager->OnScreensharePickerClosed();
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), 250);

  ui_manager->Close();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_OnWidgetUserDragEndedAdjustsToFitWorkArea \
  DISABLED_OnWidgetUserDragEndedAdjustsToFitWorkArea
#else
#define MAYBE_OnWidgetUserDragEndedAdjustsToFitWorkArea \
  OnWidgetUserDragEndedAdjustsToFitWorkArea
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_OnWidgetUserDragEndedAdjustsToFitWorkArea) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  // Use a top work area offset (50) safely below the native macOS menu bar
  // (which can be up to ~38pt on MacBook screens with a notch) so AppKit does
  // not constrain the native window below work_area.origin().
  display1.set_work_area(gfx::Rect(0, 50, 1920, 1030));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const gfx::Rect work_area = display1.work_area();
  const int widget_width = widget->GetWindowBoundsInScreen().width();
  const int widget_height = widget->GetWindowBoundsInScreen().height();

  // Simulate dragging the widget past the right/bottom edge of the work area.
  ui_manager->OnWidgetUserDragStarted(widget);
  gfx::Rect offscreen_right_bottom(work_area.right() - 50,
                                   work_area.bottom() - 50, widget_width,
                                   widget_height);
  widget->SetBounds(offscreen_right_bottom);
  EXPECT_FALSE(work_area.Contains(widget->GetWindowBoundsInScreen()));

  // Ending the user drag clamps bounds back within the work area.
  ui_manager->OnWidgetUserDragEnded(widget);

  EXPECT_TRUE(work_area.Contains(widget->GetWindowBoundsInScreen()));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().right(), work_area.right());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().bottom(), work_area.bottom());

  // Simulate dragging the widget past the top/left edge.
  ui_manager->OnWidgetUserDragStarted(widget);
  gfx::Rect offscreen_top_left(work_area.x() - 100, work_area.y() - 100,
                               widget_width, widget_height);
  widget->SetBounds(offscreen_top_left);
  EXPECT_FALSE(work_area.Contains(widget->GetWindowBoundsInScreen()));

  ui_manager->OnWidgetUserDragEnded(widget);

  EXPECT_TRUE(work_area.Contains(widget->GetWindowBoundsInScreen()));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().origin(), work_area.origin());

  ui_manager->Shutdown();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ResizeDueToAutoResizeAdjustsToFitWorkArea \
  DISABLED_ResizeDueToAutoResizeAdjustsToFitWorkArea
#else
#define MAYBE_ResizeDueToAutoResizeAdjustsToFitWorkArea \
  ResizeDueToAutoResizeAdjustsToFitWorkArea
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_ResizeDueToAutoResizeAdjustsToFitWorkArea) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  display1.set_work_area(gfx::Rect(0, 50, 1920, 1030));
  // Add a second display stacked directly below display1 to verify that
  // expanding the dropdown near the bottom of display1 clamps within display1
  // rather than jumping to display2.
  display::Display display2(2, gfx::Rect(0, 1080, 1920, 1080));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);
  test_screen.display_list().AddDisplay(
      display2, display::DisplayList::Type::NOT_PRIMARY);
  test_screen.set_cursor_screen_point(gfx::Point(500, 500));

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const gfx::Rect work_area = display1.work_area();
  const int widget_width = widget->GetWindowBoundsInScreen().width();
  const int widget_height = widget->GetWindowBoundsInScreen().height();

  // Position the widget near the bottom of the work area (still fully inside).
  gfx::Rect near_bottom(work_area.x() + 100, work_area.bottom() - widget_height,
                        widget_width, widget_height);
  widget->SetBounds(near_bottom);
  EXPECT_TRUE(work_area.Contains(widget->GetWindowBoundsInScreen()));

  // Simulate the suggestions dropdown opening via AutoResize (expanding height
  // to 500px), which would overflow past the bottom of the work area.
  const int expanded_height = 500;
  ui_manager->ResizeDueToAutoResize(ui_manager->web_contents(),
                                    gfx::Size(widget_width, expanded_height));

  EXPECT_TRUE(work_area.Contains(widget->GetWindowBoundsInScreen()));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().height(), expanded_height);
  EXPECT_EQ(widget->GetWindowBoundsInScreen().bottom(), work_area.bottom());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().y(),
            work_area.bottom() - expanded_height);

  ui_manager->Shutdown();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_OnWidgetBoundsChangedAdjustsToFitWorkArea \
  DISABLED_OnWidgetBoundsChangedAdjustsToFitWorkArea
#else
#define MAYBE_OnWidgetBoundsChangedAdjustsToFitWorkArea \
  OnWidgetBoundsChangedAdjustsToFitWorkArea
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_OnWidgetBoundsChangedAdjustsToFitWorkArea) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);

  display::Display display1(1, gfx::Rect(0, 0, 1920, 1080));
  display1.set_work_area(gfx::Rect(0, 50, 1920, 1030));
  test_screen.display_list().AddDisplay(display1,
                                        display::DisplayList::Type::PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const gfx::Rect work_area = display1.work_area();
  const int widget_width = widget->GetWindowBoundsInScreen().width();
  const int widget_height = widget->GetWindowBoundsInScreen().height();

  // Moving or resizing the widget outside of the work area when not dragging
  // should immediately clamp it back into the work area.
  gfx::Rect offscreen_right_bottom(work_area.right() - 50,
                                   work_area.bottom() - 50, widget_width,
                                   widget_height);
  widget->SetBounds(offscreen_right_bottom);

  EXPECT_TRUE(work_area.Contains(widget->GetWindowBoundsInScreen()));
  EXPECT_EQ(widget->GetWindowBoundsInScreen().right(), work_area.right());
  EXPECT_EQ(widget->GetWindowBoundsInScreen().bottom(), work_area.bottom());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       RebuildWidgetOnEphemeralModelPrefChangeWhenVisible) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* original_widget = ui_manager->widget();
  content::WebContents* original_web_contents = ui_manager->web_contents();
  ASSERT_TRUE(original_widget);
  ASSERT_TRUE(original_web_contents);
  EXPECT_TRUE(original_widget->IsVisible());

  // Changing the ephemeral model pref should defer rebuilding the widget so
  // the WebContents is not destroyed synchronously during pref notification.
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  EXPECT_EQ(ui_manager->widget(), original_widget);
  EXPECT_EQ(ui_manager->web_contents(), original_web_contents);

  task_environment()->FastForwardBy(base::TimeDelta());

  views::Widget* rebuilt_widget = ui_manager->widget();
  ASSERT_TRUE(rebuilt_widget);
  EXPECT_TRUE(rebuilt_widget->IsVisible());
  EXPECT_NE(original_widget, rebuilt_widget);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       RebuildWidgetOnEphemeralModelPrefChangeWhenHidden) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* original_widget = ui_manager->widget();
  ASSERT_TRUE(original_widget);
  EXPECT_TRUE(original_widget->IsVisible());

  // Hide the widget.
  ui_manager->Close();
  EXPECT_FALSE(original_widget->IsVisible());

  // Changing the ephemeral pref while hidden should defer cleaning up the old
  // widget until the current call stack unwinds.
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  EXPECT_EQ(ui_manager->widget(), original_widget);

  task_environment()->FastForwardBy(base::TimeDelta());
  EXPECT_FALSE(ui_manager->widget());

  // Showing again creates a new widget with the updated ephemeral settings.
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       KeepPaintingOnMostVisitedPrefChangeWhenHidden) {
  profile_.GetPrefs()->SetBoolean(ntp_prefs::kNtpCustomLinksVisible, true);
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Hide the widget and advance past the initial post-hide capture window.
  ui_manager->Close();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_EQ(ui_manager->widget(), widget);
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kPostHideCaptureDuration);
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingCaptured());

  // Changing a most-visited pref while hidden keeps the widget alive (so its
  // position is preserved) and briefly keeps WebContents painting offscreen so
  // Blink applies the Mojo update before the widget is next shown.
  profile_.GetPrefs()->SetBoolean(ntp_prefs::kNtpCustomLinksVisible, false);
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_TRUE(ui_manager->web_contents()->IsBeingCaptured());

  // Showing again reuses the existing widget and stops the offscreen capture.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingCaptured());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       KeepWidgetOnMostVisitedPrefChangeWhenVisible) {
  profile_.GetPrefs()->SetBoolean(ntp_prefs::kNtpCustomLinksVisible, true);
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());

  // Changing a most-visited pref while visible should keep the widget alive for
  // in-place dynamic update via Mojo.
  profile_.GetPrefs()->SetBoolean(ntp_prefs::kNtpCustomLinksVisible, false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       KeepPaintingOnOmniboxEverywhereShowShortcutsPrefChangeWhenHidden) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Hide the widget and advance past the initial post-hide capture window.
  ui_manager->Close();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_EQ(ui_manager->widget(), widget);
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kPostHideCaptureDuration);
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingCaptured());

  // Changing profile show shortcuts pref while hidden keeps the widget alive
  // and briefly keeps WebContents painting offscreen.
  profile_.GetPrefs()->SetInteger(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
      std::to_underlying(
          omnibox_everywhere::prefs::ShowShortcutsPrefValue::kNone));
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_TRUE(ui_manager->web_contents()->IsBeingCaptured());

  ui_manager->Shutdown();
}

// Regression test for crbug.com/579037685: changing a most-visited or shortcuts
// preference while hidden can run synchronously inside a Mojo call on the
// popup's WebContents (such as `MostVisitedHandler`), so it must keep both the
// widget and `contents_wrapper_` alive.
TEST_F(OmniboxEverywhereUIManagerTest,
       MostVisitedPrefChangeWhenHiddenKeepsWidgetAndContents) {
  TestingProfile other_profile;
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(ui_manager->contents_wrapper_for_testing());
  ASSERT_TRUE(ui_manager->web_contents());
  base::WeakPtr<content::WebContents> first_profile_web_contents =
      ui_manager->web_contents()->GetWeakPtr();

  {
    WebUIContentsWrapper* contents_wrapper =
        ui_manager->contents_wrapper_for_testing();
    content::WebContents* web_contents = ui_manager->web_contents();

    ui_manager->Close();
    ASSERT_EQ(ui_manager->widget(), widget);
    EXPECT_FALSE(widget->IsVisible());

    profile_.GetPrefs()->SetInteger(
        omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
        std::to_underlying(
            omnibox_everywhere::prefs::ShowShortcutsPrefValue::kNone));

    EXPECT_EQ(ui_manager->widget(), widget);
    EXPECT_EQ(ui_manager->contents_wrapper_for_testing(), contents_wrapper);
    EXPECT_EQ(ui_manager->web_contents(), web_contents);

    // Re-showing for the same profile reuses the existing widget and
    // WebContents.
    ui_manager->ShowForProfile(&profile_, GetContext());
    EXPECT_EQ(ui_manager->widget(), widget);
    EXPECT_EQ(ui_manager->web_contents(), web_contents);
  }

  // Switching to a different profile must still replace the first profile's
  // widget and WebContents.
  ui_manager->Close();
  profile_.GetPrefs()->SetInteger(
      omnibox_everywhere::prefs::kOmniboxEverywhereShowShortcuts,
      std::to_underlying(
          omnibox_everywhere::prefs::ShowShortcutsPrefValue::kShortcuts));
  ASSERT_EQ(ui_manager->widget(), widget);
  ASSERT_TRUE(first_profile_web_contents);

  ui_manager->ShowForProfile(&other_profile, GetContext());
  EXPECT_FALSE(first_profile_web_contents);
  ASSERT_TRUE(ui_manager->web_contents());
  EXPECT_EQ(ui_manager->web_contents()->GetBrowserContext(), &other_profile);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       KeepPaintingOnCustomLinksListPrefChangeWhenHidden) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Hide the widget and advance past the initial post-hide capture window.
  ui_manager->Close();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_EQ(ui_manager->widget(), widget);
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kPostHideCaptureDuration);
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingCaptured());

  // Updating custom links (e.g. shortcut added, deleted, or reordered) while
  // hidden keeps the widget alive and briefly keeps WebContents painting
  // offscreen to prevent tile flicker upon reopen.
  {
    ScopedListPrefUpdate update(profile_.GetPrefs(),
                                ntp_tiles::prefs::kCustomLinksList);
    update->Append("https://example.com");
  }
  EXPECT_EQ(ui_manager->widget(), widget);
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_TRUE(ui_manager->web_contents()->IsBeingCaptured());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, ScreensharePickerStateTracking) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnScreensharePickerOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnScreensharePickerClosed();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       CancelChromeDefaultPickerRestoresWidget) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());

  ui_manager->OnScreensharePickerOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->widget()->IsVisible());

  EXPECT_TRUE(ui_manager->CancelChromeDefaultPicker());
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       CancelChromeDefaultPickerReturnsFalseWhenNotOpen) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());

  EXPECT_FALSE(ui_manager->CancelChromeDefaultPicker());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       CancelChromeDefaultPickerSuppressesRestoreWhenTargetProfileDiffers) {
  TestingProfile other_profile;
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());

  ui_manager->OnScreensharePickerOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->widget()->IsVisible());

  // When invoked for a different profile, the picker is cancelled but the old
  // profile's widget is not restored/focused (preventing visual flicker).
  EXPECT_TRUE(ui_manager->CancelChromeDefaultPicker(&other_profile));
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->widget()->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissBypassedDuringScreensharePicker) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark screenshare picker as open. Opening the screenshare picker hides the
  // widget to prevent it from obstructing screen capture.
  ui_manager->OnScreensharePickerOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kScreensharePicker));
  EXPECT_FALSE(widget->IsVisible());

  // Simulating deactivation while screenshare picker is open should NOT destroy
  // the widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_FALSE(widget->IsVisible());

  // Closing screenshare picker restores and activates the widget.
  ui_manager->OnScreensharePickerClosed();
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Clean up: triggering deactivation after grace period should hide the widget
  // in ephemeral mode.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DismissBypassedDuringScreenshareDisclosure) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Show screenshare disclosure dialog.
  ui_manager->ShowScreenshotDisclosureDialog(base::DoNothing());
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kScreenshareDisclosure));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  views::Widget* disclosure_widget =
      ui_manager->disclosure_dialog_widget_for_testing();
  ASSERT_TRUE(disclosure_widget);
  EXPECT_EQ(
      widget->GetColorProvider()->GetColor(kColorNewTabPageBackground),
      disclosure_widget->GetColorProvider()->GetColor(
          ui::kColorDialogBackground));
  EXPECT_EQ(
      widget->GetColorProvider()->GetColor(kColorNewTabPageBackground),
      disclosure_widget->GetColorProvider()->GetColor(
          ui::kColorBubbleBackground));

  // Simulating deactivation while screenshare disclosure dialog is open
  // should NOT destroy or hide the widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Closing screenshare disclosure restores active state.
  views::test::WidgetDestroyedWaiter waiter(disclosure_widget);
  disclosure_widget->Close();
  waiter.Wait();
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());
}

TEST_F(OmniboxEverywhereUIManagerTest, ScreenshareDisclosure_AcceptFlow) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(ui_manager->web_contents());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  base::test::TestFuture<void> accepted_future;
  base::test::TestFuture<void> cancelled_future;
  ui_manager->ShowScreenshotDisclosureDialog(accepted_future.GetCallback(),
                                             cancelled_future.GetCallback());

  views::Widget* disclosure_widget =
      ui_manager->disclosure_dialog_widget_for_testing();
  ASSERT_TRUE(disclosure_widget);
  const int expected_visible_width =
      views::LayoutProvider::Get()->GetSnappedDialogWidth(
          widget->GetWindowBoundsInScreen().width() -
          (omnibox::kOmniboxEverywhereDynamicSizingParam.Get() ? 64 : 48) - 4);
  views::BubbleFrameView* frame_view = disclosure_widget->widget_delegate()
                                           ->AsBubbleDialogDelegate()
                                           ->GetBubbleFrameView();
  ASSERT_TRUE(frame_view);
  EXPECT_EQ(frame_view->GetContentsBounds().width(), expected_visible_width);
  EXPECT_EQ(disclosure_widget->GetWindowBoundsInScreen().y() +
                frame_view->GetInsets().top(),
            widget->GetWindowBoundsInScreen().y() + 26);
  EXPECT_EQ(disclosure_widget->GetWindowBoundsInScreen().CenterPoint().x(),
            widget->GetWindowBoundsInScreen().CenterPoint().x());
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
  views::DialogDelegate* delegate =
      disclosure_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(delegate);

  views::test::WidgetDestroyedWaiter waiter(disclosure_widget);
  delegate->AcceptDialog();
  waiter.Wait();

  EXPECT_TRUE(accepted_future.Wait());
  EXPECT_FALSE(cancelled_future.IsReady());
  EXPECT_FALSE(
      ui_manager->IsModalOpenForTesting(Modal::kScreenshareDisclosure));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(OmniboxEverywhereUIManagerTest, ScreenshareDisclosure_CancelFlow) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(ui_manager->web_contents());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  base::test::TestFuture<void> accepted_future;
  base::test::TestFuture<void> cancelled_future;
  ui_manager->ShowScreenshotDisclosureDialog(accepted_future.GetCallback(),
                                             cancelled_future.GetCallback());

  views::Widget* disclosure_widget =
      ui_manager->disclosure_dialog_widget_for_testing();
  ASSERT_TRUE(disclosure_widget);
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kScreenshareDisclosure));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
  EXPECT_EQ(disclosure_widget->GetZOrderLevel(), widget->GetZOrderLevel());
  views::DialogDelegate* delegate =
      disclosure_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_TRUE(delegate);

  views::test::WidgetDestroyedWaiter waiter(disclosure_widget);
  delegate->CancelDialog();
  waiter.Wait();

  EXPECT_FALSE(accepted_future.IsReady());
  EXPECT_TRUE(cancelled_future.Wait());
  EXPECT_FALSE(
      ui_manager->IsModalOpenForTesting(Modal::kScreenshareDisclosure));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ScreenshareDisclosure_ShutdownWhileOpen) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());

  bool accepted = false;
  bool cancelled = false;
  ui_manager->ShowScreenshotDisclosureDialog(
      base::BindOnce([](bool* a) { *a = true; }, &accepted),
      base::BindOnce([](bool* c) { *c = true; }, &cancelled));

  EXPECT_TRUE(ui_manager->disclosure_dialog_widget_for_testing());

  ui_manager->Shutdown();

  EXPECT_FALSE(accepted);
  EXPECT_FALSE(cancelled);
  EXPECT_FALSE(ui_manager->widget());
  EXPECT_FALSE(ui_manager->disclosure_dialog_widget_for_testing());
  EXPECT_FALSE(
      ui_manager->IsModalOpenForTesting(Modal::kScreenshareDisclosure));
}

TEST_F(OmniboxEverywhereUIManagerTest,
       AcquiresAndReleasesKeepAliveOnWidgetLifecycle) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE_UI));

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget()->IsVisible());
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE_UI));

  // Closing the widget releases the keep-alive.
  ui_manager->Close();
  EXPECT_TRUE(base::test::RunUntil([]() {
    return !KeepAliveRegistry::GetInstance()->IsOriginRegistered(
        KeepAliveOrigin::OMNIBOX_EVERYWHERE_UI);
  }));

  // Showing again re-acquires the keep-alive.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_TRUE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE_UI));

  // Shutdown cleans up the widget and releases keep-alive.
  ui_manager->Shutdown();
  EXPECT_FALSE(KeepAliveRegistry::GetInstance()->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE_UI));
}

#if BUILDFLAG(IS_WIN)
TEST_F(OmniboxEverywhereUIManagerTest, WindowPropertiesEphemeralMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);

  Microsoft::WRL::ComPtr<IPropertyStore> pps;
  ASSERT_HRESULT_SUCCEEDED(
      SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&pps)));

  base::win::ScopedPropVariant pv;
  ASSERT_HRESULT_SUCCEEDED(
      pps->GetValue(PKEY_AppUserModel_PreventPinning, pv.Receive()));
  EXPECT_EQ(pv.get().vt, VT_BOOL);
  EXPECT_EQ(pv.get().boolVal, VARIANT_TRUE);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, WindowPropertiesPersistentMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);

  Microsoft::WRL::ComPtr<IPropertyStore> pps;
  ASSERT_HRESULT_SUCCEEDED(
      SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&pps)));

  // Verify AppUserModelID.
  base::win::ScopedPropVariant pv_appid;
  ASSERT_HRESULT_SUCCEEDED(
      pps->GetValue(PKEY_AppUserModel_ID, pv_appid.Receive()));
  EXPECT_EQ(pv_appid.get().vt, VT_LPWSTR);
  EXPECT_NE(
      std::wstring(pv_appid.get().pwszVal).find(L"app_search_with_chrome"),
      std::wstring::npos);

  // Verify RelaunchCommand.
  base::win::ScopedPropVariant pv_relaunch;
  ASSERT_HRESULT_SUCCEEDED(
      pps->GetValue(PKEY_AppUserModel_RelaunchCommand, pv_relaunch.Receive()));
  EXPECT_EQ(pv_relaunch.get().vt, VT_LPWSTR);
  std::wstring relaunch_command = pv_relaunch.get().pwszVal;
  EXPECT_NE(relaunch_command.find(L"chrome_proxy.exe"), std::wstring::npos);
  EXPECT_NE(relaunch_command.find(L"--omnibox-everywhere"), std::wstring::npos);

  // Verify WS_MINIMIZEBOX is present on the window style.
  EXPECT_NE(0, ::GetWindowLong(hwnd, GWL_STYLE) & WS_MINIMIZEBOX);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       SysCommandMinimizeMinimizesInPersistentMode) {
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_FALSE(widget->IsMinimized());

  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);

  // In persistent mode nothing intercepts the system command, so the window
  // minimizes natively.
  ::SendMessage(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
  EXPECT_TRUE(::IsIconic(hwnd));
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_FALSE(ui_manager->IsActive());
  EXPECT_FALSE(ui_manager->IsVisible());

  // Showing/reactivating restores the widget.
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(ui_manager->IsVisible());
  EXPECT_TRUE(ui_manager->IsActive());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowWindowMinimizeClosesWidgetInEphemeralMode) {
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);
  EXPECT_TRUE(ui_manager->IsVisible());

  // Exercise a minimize source that bypasses WM_SYSCOMMAND entirely (e.g.
  // Win+D, Aero Shake, or external ShowWindow) to verify
  // OnWidgetShowStateChanged covers non-SC_MINIMIZE paths.
  ::ShowWindow(hwnd, SW_MINIMIZE);
  EXPECT_FALSE(ui_manager->IsVisible());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       SysCommandMinimizeAllowedWhileModalDialogOpen) {
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);
  ASSERT_FALSE(::IsIconic(hwnd));

  ui_manager->OnDrivePickerOpened();
  ASSERT_TRUE(ui_manager->HasOpenModalDialog());

  // Native minimization is allowed while a modal dialog is open so the user
  // can minimize the window via the taskbar or window controls without the
  // widget or delegate being destroyed.
  constexpr WPARAM kReservedSysCommandBits = 0x0002;
  ::SendMessage(hwnd, WM_SYSCOMMAND, SC_MINIMIZE | kReservedSysCommandBits, 0);
  EXPECT_TRUE(::IsIconic(hwnd));
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_FALSE(ui_manager->IsVisible());
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget_delegate());

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(::IsIconic(hwnd));
  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(ui_manager->IsVisible());

  ui_manager->OnDrivePickerClosed();
  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       MinimizeDoesNotCloseEphemeralWidgetWhileModalDialogOpen) {
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(widget->IsVisible());

  ui_manager->OnDrivePickerOpened();
  ASSERT_TRUE(ui_manager->HasOpenModalDialog());

  // In ephemeral mode, minimizing while a modal dialog is open must allow
  // native minimization rather than calling Close() (which runs
  // CleanUpWidget() and destroys the widget and delegate owning the dialog).
  widget->Minimize();
  EXPECT_TRUE(widget->IsMinimized());
  EXPECT_FALSE(ui_manager->IsVisible());
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(ui_manager->widget_delegate());

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(widget->IsMinimized());
  EXPECT_TRUE(ui_manager->IsVisible());

  // Once the modal closes, minimizing in ephemeral mode really closes the
  // widget.
  ui_manager->OnDrivePickerClosed();
  ASSERT_FALSE(ui_manager->HasOpenModalDialog());
  ui_manager->widget()->Minimize();
  EXPECT_FALSE(ui_manager->IsVisible());
  EXPECT_FALSE(widget->IsVisible());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, MinimizeClosesWidgetInEphemeralMode) {
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // In ephemeral mode, minimizing (from any source) closes/hides the widget on
  // all platforms.
  widget->Minimize();
  EXPECT_FALSE(ui_manager->IsVisible());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DisableTaskbarPinningDoesNotAffectOpenWidget) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);

  // The check reports that no usable shortcut could be obtained.
  ui_manager->DisableTaskbarPinning();

  // The Shell ignores PreventPinning once the AUMID is set, so the open widget
  // keeps its pinning state; suppression applies to later widgets.
  Microsoft::WRL::ComPtr<IPropertyStore> pps;
  ASSERT_HRESULT_SUCCEEDED(
      SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&pps)));
  base::win::ScopedPropVariant pv;
  ASSERT_HRESULT_SUCCEEDED(
      pps->GetValue(PKEY_AppUserModel_PreventPinning, pv.Receive()));
  EXPECT_EQ(pv.get().vt, VT_EMPTY);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DisableTaskbarPinningAppliesToLaterWidgets) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ASSERT_FALSE(ui_manager->widget());

  ui_manager->DisableTaskbarPinning();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  HWND hwnd = views::HWNDForWidget(widget);
  ASSERT_NE(hwnd, nullptr);

  Microsoft::WRL::ComPtr<IPropertyStore> pps;
  ASSERT_HRESULT_SUCCEEDED(
      SHGetPropertyStoreForWindow(hwnd, IID_PPV_ARGS(&pps)));
  base::win::ScopedPropVariant pv;
  ASSERT_HRESULT_SUCCEEDED(
      pps->GetValue(PKEY_AppUserModel_PreventPinning, pv.Receive()));
  EXPECT_EQ(pv.get().vt, VT_BOOL);
  EXPECT_EQ(pv.get().boolVal, VARIANT_TRUE);

  // Suppressing pinning must not cost the widget its own taskbar grouping and
  // icon, which the AppUserModelId provides.
  base::win::ScopedPropVariant pv_appid;
  ASSERT_HRESULT_SUCCEEDED(
      pps->GetValue(PKEY_AppUserModel_ID, pv_appid.Receive()));
  EXPECT_EQ(pv_appid.get().vt, VT_LPWSTR);
  EXPECT_NE(
      std::wstring(pv_appid.get().pwszVal).find(L"app_search_with_chrome"),
      std::wstring::npos);

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, CreateStartMenuShortcut) {
  auto ui_manager = CreateUIManager();
  base::test::TestFuture<bool> future;
  ui_manager->CreateStartMenuShortcut(future.GetCallback());
  EXPECT_TRUE(future.Get());
  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, StartMenuShortcutRetriesOnFailure) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  // Point DIR_START_MENU at a regular file so shortcut creation fails.
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath not_a_directory =
      temp_dir.GetPath().Append(FILE_PATH_LITERAL("not_a_directory"));
  ASSERT_TRUE(base::WriteFile(not_a_directory, "content"));
  {
    base::ScopedPathOverride invalid_start_menu(base::DIR_START_MENU,
                                                not_a_directory,
                                                /*is_absolute=*/true,
                                                /*create=*/false);
    ui_manager->ShowForProfile(&profile_, GetContext());
    ASSERT_TRUE(ui_manager->widget());
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return ui_manager->taskbar_pinning_disabled_for_testing(); }));
    EXPECT_FALSE(ui_manager->start_menu_shortcut_requested_for_testing());
  }

  // Close the open widget so that a subsequent ShowForProfile creates a new
  // one.
  ui_manager->widget()->CloseNow();
  ASSERT_FALSE(ui_manager->widget());

  // With a valid Start Menu directory restored, creating the next persistent
  // widget retries shortcut creation and restores taskbar pinning.
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !ui_manager->taskbar_pinning_disabled_for_testing(); }));
  EXPECT_TRUE(ui_manager->start_menu_shortcut_requested_for_testing());

  ui_manager->Shutdown();
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowRegionSelectOverlay_CreateAndDismiss) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  auto ui_manager = CreateUIManager();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback());

  OmniboxEverywhereRegionSelectOverlay* overlay =
      ui_manager->region_select_overlay_for_testing();
  ASSERT_TRUE(overlay);
  views::Widget* overlay_widget = overlay->GetActiveWidgetForTesting();
  ASSERT_TRUE(overlay_widget);
  EXPECT_TRUE(overlay_widget->IsVisible());

  // Close the overlay widget (simulating Escape / dismiss).
  overlay_widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);

  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_FALSE(ui_manager->region_select_overlay_for_testing());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowRegionSelectOverlay_ReentrancyCancelsPreviousOverlay) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  auto ui_manager = CreateUIManager();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future1;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future1.GetCallback());
  EXPECT_TRUE(ui_manager->region_select_overlay_for_testing());

  base::test::TestFuture<const SkBitmap&> future2;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future2.GetCallback());

  // The first overlay should be cancelled cleanly with empty bitmap.
  EXPECT_TRUE(future1.IsReady());
  EXPECT_TRUE(future1.Get().empty());
  EXPECT_FALSE(future2.IsReady());
  EXPECT_TRUE(ui_manager->region_select_overlay_for_testing());

  ui_manager->Shutdown();
  EXPECT_TRUE(future2.IsReady());
  EXPECT_TRUE(future2.Get().empty());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowRegionSelectOverlay_ShutdownOrCleanUpDismisses) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  auto ui_manager = CreateUIManager();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback());
  EXPECT_TRUE(ui_manager->region_select_overlay_for_testing());

  // CleanUpWidget / Shutdown cleanly destroys overlay and resolves callback.
  ui_manager->Shutdown();
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
  EXPECT_FALSE(ui_manager->region_select_overlay_for_testing());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowRegionSelectOverlayForDisplays_CreateAndDismiss) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);
  test_screen.display_list().AddDisplay(
      display::Display(1, gfx::Rect(0, 0, 800, 600)),
      display::DisplayList::Type::PRIMARY);
  test_screen.display_list().AddDisplay(
      display::Display(2, gfx::Rect(800, 0, 800, 600)),
      display::DisplayList::Type::NOT_PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  SkBitmap red_bitmap;
  red_bitmap.allocN32Pixels(800, 600);
  red_bitmap.eraseColor(SK_ColorRED);
  SkBitmap blue_bitmap;
  blue_bitmap.allocN32Pixels(800, 600);
  blue_bitmap.eraseColor(SK_ColorBLUE);

  OmniboxEverywhereUIManager::RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, red_bitmap);
  params.screenshots.emplace(2, blue_bitmap);

  base::test::TestFuture<
      const OmniboxEverywhereUIManager::RegionSelectDisplaysResult&>
      future;
  ui_manager->ShowRegionSelectOverlayForDisplays(params, future.GetCallback());

  OmniboxEverywhereRegionSelectOverlay* overlay =
      ui_manager->region_select_overlay_for_testing();
  ASSERT_TRUE(overlay);
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  // Each display has a widget that shows the screenshot of that display.
  ASSERT_EQ(overlay->widgets_for_testing().size(), 2u);
  EXPECT_EQ(overlay->GetBitmapForWidgetForTesting(0).getColor(0, 0),
            SK_ColorRED);
  EXPECT_EQ(overlay->GetBitmapForWidgetForTesting(1).getColor(0, 0),
            SK_ColorBLUE);

  // Close an overlay widget (simulating Escape / dismiss).
  views::Widget* overlay_widget = overlay->GetActiveWidgetForTesting();
  ASSERT_TRUE(overlay_widget);
  overlay_widget->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome,
            OmniboxEverywhereUIManager::RegionSelectDisplaysResult::Outcome::
                kCancelled);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_FALSE(ui_manager->region_select_overlay_for_testing());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowRegionSelectOverlayForDisplays_CancelsPreviousOverlay) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  auto ui_manager = CreateUIManager();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future1;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future1.GetCallback());
  EXPECT_TRUE(ui_manager->region_select_overlay_for_testing());

  OmniboxEverywhereUIManager::RegionSelectDisplaysParams params;
  params.screenshots.emplace(display::Screen::Get()->GetPrimaryDisplay().id(),
                             bitmap);
  base::test::TestFuture<
      const OmniboxEverywhereUIManager::RegionSelectDisplaysResult&>
      future2;
  ui_manager->ShowRegionSelectOverlayForDisplays(params, future2.GetCallback());

  // The first overlay is cancelled with an empty bitmap.
  ASSERT_TRUE(future1.IsReady());
  EXPECT_TRUE(future1.Get().empty());
  EXPECT_FALSE(future2.IsReady());
  EXPECT_TRUE(ui_manager->region_select_overlay_for_testing());

  ui_manager->Shutdown();
  ASSERT_TRUE(future2.IsReady());
  EXPECT_EQ(future2.Get().outcome,
            OmniboxEverywhereUIManager::RegionSelectDisplaysResult::Outcome::
                kCancelled);
  EXPECT_TRUE(future2.Get().bitmap.empty());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowRegionSelectOverlayForDisplays_ShareRequestClosesOverlay) {
  display::test::TestScreen test_screen(/*create_display=*/false,
                                        /*register_screen=*/false);
  ScopedScreenOverride screen_override(&test_screen);
  test_screen.display_list().AddDisplay(
      display::Display(1, gfx::Rect(0, 0, 800, 600)),
      display::DisplayList::Type::PRIMARY);
  test_screen.display_list().AddDisplay(
      display::Display(2, gfx::Rect(800, 0, 800, 600)),
      display::DisplayList::Type::NOT_PRIMARY);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  SkBitmap bitmap;
  bitmap.allocN32Pixels(800, 600);
  bitmap.eraseColor(SK_ColorRED);

  // Display 2 has no screenshot, so it shows a share-screen bubble.
  OmniboxEverywhereUIManager::RegionSelectDisplaysParams params;
  params.screenshots.emplace(1, bitmap);

  base::test::TestFuture<
      const OmniboxEverywhereUIManager::RegionSelectDisplaysResult&>
      future;
  ui_manager->ShowRegionSelectOverlayForDisplays(params, future.GetCallback());

  OmniboxEverywhereRegionSelectOverlay* overlay =
      ui_manager->region_select_overlay_for_testing();
  ASSERT_TRUE(overlay);
  ASSERT_EQ(overlay->access_widgets_for_testing().size(), 1u);
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  views::Widget* access_widget = overlay->access_widgets_for_testing()[0].get();
  views::Button* share_button =
      views::ElementTrackerViews::GetInstance()->GetUniqueViewAs<views::Button>(
          OmniboxEverywhereRegionSelectOverlay::kShareScreenButtonElementId,
          views::ElementTrackerViews::GetContextForWidget(access_widget));
  ASSERT_TRUE(share_button);
  views::test::ButtonTestApi(share_button).NotifyDefaultMouseClick();

  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ(future.Get().outcome,
            OmniboxEverywhereUIManager::RegionSelectDisplaysResult::Outcome::
                kShareDisplayRequested);
  EXPECT_TRUE(future.Get().bitmap.empty());
  EXPECT_FALSE(ui_manager->region_select_overlay_for_testing());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  // Flush the `DeleteSoon()` destruction of the overlay cleanly.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  ui_manager->Shutdown();
}
TEST_F(OmniboxEverywhereUIManagerTest, HasOpenModalDialog_RegionSelectOverlay) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback());
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->region_select_overlay_for_testing()
      ->GetActiveWidgetForTesting()
      ->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
  EXPECT_TRUE(future.IsReady());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->IsScreenshareCaptureInProgress());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       CancelChromeDefaultPickerDoesNotCancelRegionSelectOverlay) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback());
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());

  // Region selection overlay covers the entire screen and is unaffected by
  // CancelChromeDefaultPicker().
  EXPECT_FALSE(ui_manager->CancelChromeDefaultPicker());
  EXPECT_FALSE(future.IsReady());
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(ui_manager->IsScreenshareCaptureInProgress());

  ui_manager->Shutdown();
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().empty());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       DismissBypassedDuringRegionSelectOverlay) {
  using RegionCaptureSource = OmniboxEverywhereUIManager::RegionCaptureSource;
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  SkBitmap bitmap;
  bitmap.allocN32Pixels(100, 100);
  bitmap.eraseColor(SK_ColorRED);

  base::test::TestFuture<const SkBitmap&> future;
  ui_manager->ShowRegionSelectOverlay(
      bitmap, RegionCaptureSource::AllDisplays(), future.GetCallback());
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  // Simulating deactivation while region select overlay is open should NOT
  // close the widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Dismiss overlay and simulate deactivation after grace period.
  ui_manager->region_select_overlay_for_testing()
      ->GetActiveWidgetForTesting()
      ->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
  EXPECT_TRUE(future.IsReady());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());

  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, PermissionPromptStateTracking) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kPermissionPrompt));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnPermissionPromptChanged(/*is_showing=*/true,
                                        gfx::Size(100, 100));
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kPermissionPrompt));
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnPermissionPromptChanged(/*is_showing=*/false, gfx::Size());
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kPermissionPrompt));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
}

TEST_F(OmniboxEverywhereUIManagerTest,
       HasOpenModalDialogUpdatesCorrectly_PermissionPrompt) {
  auto ui_manager = CreateUIManager();
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());

  ui_manager->OnPermissionPromptChanged(/*is_showing=*/true,
                                        gfx::Size(100, 100));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  ui_manager->OnPermissionPromptChanged(/*is_showing=*/false, gfx::Size());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissBypassedDuringPermissionPrompt) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark permission prompt as showing.
  ui_manager->OnPermissionPromptChanged(/*is_showing=*/true,
                                        gfx::Size(100, 100));
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kPermissionPrompt));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  // Simulating deactivation while permission prompt is open should NOT close
  // the widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Mark permission prompt as closed and simulate deactivation after grace
  // period.
  ui_manager->OnPermissionPromptChanged(/*is_showing=*/false, gfx::Size());
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kPermissionPrompt));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());

  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, HotkeyDropdownStateTracking) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kHotkeyDropdown));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnHotkeyDropdownOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kHotkeyDropdown));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  // Closing another modal while the hotkey dropdown is open must release
  // input-blocking while keeping HasOpenModalDialog() true.
  ui_manager->OnPermissionPromptChanged(/*is_showing=*/true,
                                        gfx::Size(100, 100));
  EXPECT_TRUE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());
  ui_manager->OnPermissionPromptChanged(/*is_showing=*/false, gfx::Size());
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  ui_manager->OnHotkeyDropdownClosed();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kHotkeyDropdown));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
}

TEST_F(OmniboxEverywhereUIManagerTest, TaskbarPinModalStateTracking) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());

  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kTaskbarPin));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  // Releasing the modal when it is not open does not post a deactivation check.
  ui_manager->SetTaskbarPinModalOpen(false);
  EXPECT_FALSE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());

  // Opening the taskbar pin modal prevents deactivation dismissal while
  // keeping WebUI input enabled (e.g. so the user can click "X").
  ui_manager->SetTaskbarPinModalOpen(true);
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kTaskbarPin));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());
  EXPECT_FALSE(ui_manager->HasOpenModalDialog({Modal::kTaskbarPin}));
  EXPECT_FALSE(ui_manager->web_contents()->ShouldIgnoreInputEventsForTesting());

  // Excluding only the taskbar pin modal still reports other open modals.
  ui_manager->OnHotkeyDropdownOpened();
  EXPECT_TRUE(ui_manager->HasOpenModalDialog({Modal::kTaskbarPin}));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog(
      {Modal::kHotkeyDropdown, Modal::kTaskbarPin}));
  ui_manager->OnHotkeyDropdownClosed();

  // Releasing the modal posts a deactivation check.
  ui_manager->SetTaskbarPinModalOpen(false);
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kTaskbarPin));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());

  // Re-opening cancels the pending check, and OnTaskbarPinSucceeded clears
  // the modal without scheduling a deactivation check.
  ui_manager->SetTaskbarPinModalOpen(true);
  EXPECT_FALSE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());
  ui_manager->OnTaskbarPinSucceeded();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kTaskbarPin));
  EXPECT_FALSE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());
  EXPECT_TRUE(ui_manager->IsVisible());
}

namespace {

// Drives `pin_controller` into an in-flight pin request attached to
// `ui_manager`, leaving the OS callback pending. Both pointers must be non-null
// and outlive this struct.
struct PendingTaskbarPin {
  PendingTaskbarPin(OmniboxEverywhereUIManager* ui_manager,
                    PrefService* local_state)
      : ui_manager(raw_ref<OmniboxEverywhereUIManager>::from_ptr(ui_manager)),
        local_state(raw_ref<PrefService>::from_ptr(local_state)),
        controller(
            *local_state,
            base::BindRepeating([](base::OnceCallback<void(bool)> callback) {
              std::move(callback).Run(true);
            }),
            base::BindRepeating(
                [](base::OnceCallback<void(bool)>* out,
                   base::OnceCallback<void(bool)> callback) {
                  *out = std::move(callback);
                },
                &pending_os_callback),
            ui_manager) {
    local_state->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
    ui_manager->set_taskbar_pin_controller(&controller);
  }

  ~PendingTaskbarPin() {
    ui_manager->set_taskbar_pin_controller(nullptr);
    omnibox_everywhere::prefs::ResetLocalStatePrefs(&local_state.get());
  }

  void Start() {
    for (int i = 0;
         i < OmniboxEverywhereTaskbarPinController::kInitialQueryThreshold;
         ++i) {
      controller.OnQueryCompleted();
    }
    controller.MaybeCheckEligibility();
    ASSERT_EQ(TaskbarPinNudgeState::kOffer, controller.state());
    controller.OnPinClicked(pin_result.GetCallback());
    ASSERT_TRUE(ui_manager->IsModalOpenForTesting(
        OmniboxEverywhereUIManager::Modal::kTaskbarPin));
    ASSERT_TRUE(pending_os_callback);
  }

  const raw_ref<OmniboxEverywhereUIManager> ui_manager;
  const raw_ref<PrefService> local_state;
  base::OnceCallback<void(bool)> pending_os_callback;
  base::test::TestFuture<bool> pin_result;
  OmniboxEverywhereTaskbarPinController controller;
};

}  // namespace

TEST_F(OmniboxEverywhereUIManagerTest,
       ClosingWhileTaskbarPinPendingDoesNotScheduleDeactivationCheck) {
  auto ui_manager = CreateUIManager();
  PendingTaskbarPin pin(ui_manager.get(), g_browser_process->local_state());
  ui_manager->ShowForProfile(&profile_, GetContext());
  pin.Start();

  ui_manager->Close();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kTaskbarPin));
  EXPECT_FALSE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());
  EXPECT_TRUE(pin.pin_result.IsReady());
  EXPECT_FALSE(pin.pin_result.Get());
}

TEST_F(OmniboxEverywhereUIManagerTest, DemoteAllowedWhileTaskbarPinPending) {
  auto ui_manager = CreateUIManager();
  PendingTaskbarPin pin(ui_manager.get(), g_browser_process->local_state());
  ui_manager->ShowForProfile(&profile_, GetContext());
  pin.Start();

  EXPECT_TRUE(static_cast<OmniboxEverywhereWindowDragController::Delegate*>(
                  ui_manager.get())
                  ->CanStartWindowDrag());
  ui_manager->Demote();
  EXPECT_TRUE(ui_manager->is_demoted());
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kTaskbarPin));
  EXPECT_TRUE(pin.pin_result.IsReady());
  EXPECT_FALSE(pin.pin_result.Get());

  // Pin success must not steal focus while another modal is open.
  ui_manager->OnFileChooserOpened();
  ui_manager->OnTaskbarPinSucceeded();
  EXPECT_TRUE(ui_manager->is_demoted());
}

TEST_F(OmniboxEverywhereUIManagerTest, ClosingEndsTaskbarPinSession) {
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  base::ScopedClosureRunner reset_prefs(base::BindOnce(
      &omnibox_everywhere::prefs::ResetLocalStatePrefs, local_state));

  // Declared before `ui_manager` so that it outlives it.
  OmniboxEverywhereTaskbarPinController pin_controller(
      *local_state,
      base::BindRepeating([](base::OnceCallback<void(bool)> callback) {
        std::move(callback).Run(true);
      }),
      base::DoNothing(), /*delegate=*/nullptr);
  auto ui_manager = CreateUIManager();
  ui_manager->set_taskbar_pin_controller(&pin_controller);
  ui_manager->ShowForProfile(&profile_, GetContext());

  for (int i = 0;
       i < OmniboxEverywhereTaskbarPinController::kInitialQueryThreshold; ++i) {
    pin_controller.OnQueryCompleted();
  }
  pin_controller.MaybeCheckEligibility();
  ASSERT_EQ(TaskbarPinNudgeState::kOffer, pin_controller.state());
  ASSERT_TRUE(pin_controller.RecordImpression());

  ui_manager->Close();
  EXPECT_EQ(TaskbarPinNudgeState::kHidden, pin_controller.state());
  EXPECT_EQ(1, local_state->GetInteger(
                   omnibox_everywhere::prefs::kTaskbarPinNudgeIgnoreCount));
}

TEST_F(OmniboxEverywhereUIManagerTest, DismissBypassedDuringHotkeyDropdown) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Mark hotkey dropdown as open.
  ui_manager->OnHotkeyDropdownOpened();
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kHotkeyDropdown));
  EXPECT_TRUE(ui_manager->HasOpenModalDialog());

  // Simulating deactivation while hotkey dropdown is open should NOT close
  // the widget.
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());

  // Closing hotkey dropdown posts a deactivation check.
  ui_manager->OnHotkeyDropdownClosed();
  EXPECT_FALSE(ui_manager->IsModalOpenForTesting(Modal::kHotkeyDropdown));
  EXPECT_FALSE(ui_manager->HasOpenModalDialog());
  EXPECT_TRUE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());

  // Reopening the hotkey dropdown should cancel the pending deactivation task.
  ui_manager->OnHotkeyDropdownOpened();
  EXPECT_FALSE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kHotkeyDropdown));

  // Close it again, verify the pending task is scheduled, and run it.
  ui_manager->OnHotkeyDropdownClosed();
  EXPECT_TRUE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());
  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(
      ui_manager->is_modal_closed_deactivation_task_pending_for_testing());

  // Advance time past the grace period and simulate deactivation.
  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));
  ui_manager->OnWidgetActivationChanged(widget, /*active=*/false);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !widget->IsVisible(); }));

  ui_manager->Shutdown();
}

#if BUILDFLAG(IS_WIN)
#define MAYBE_PersistentModeDemotesAfterHotkeyDropdownClosedWhenInactive \
  PersistentModeDemotesAfterHotkeyDropdownClosedWhenInactive
#else
#define MAYBE_PersistentModeDemotesAfterHotkeyDropdownClosedWhenInactive \
  DISABLED_PersistentModeDemotesAfterHotkeyDropdownClosedWhenInactive
#endif
TEST_F(OmniboxEverywhereUIManagerTest,
       MAYBE_PersistentModeDemotesAfterHotkeyDropdownClosedWhenInactive) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  views::test::WaitForWidgetActive(widget, true);
  EXPECT_FALSE(ui_manager->is_demoted());

  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  ASSERT_TRUE(service->fre_controller());
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(1, profile_.GetPrefs()->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));

  task_environment()->FastForwardBy(
      omnibox_everywhere::OmniboxEverywhereUIManager::kActivationGracePeriod +
      base::Milliseconds(1));

  // Open hotkey dropdown and activate another widget so OE loses activation.
  ui_manager->OnHotkeyDropdownOpened();
  auto other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  views::test::WaitForWidgetActive(other_widget.get(), true);
  EXPECT_FALSE(widget->IsActive());
  EXPECT_FALSE(ui_manager->is_demoted());

  // Closing the hotkey dropdown while inactive in persistent mode demotes the
  // widget without ending the FRE session.
  ui_manager->OnHotkeyDropdownClosed();
  EXPECT_TRUE(base::test::RunUntil([&]() { return ui_manager->is_demoted(); }));
  EXPECT_TRUE(widget->IsVisible());

  // Reactivating still preserves the latched FRE session (no extra impression).
  ui_manager->ShowForProfile(&profile_, GetContext());
  service->fre_controller()->IncrementImpression(
      omnibox_everywhere::FreStage::kIntroModal);
  EXPECT_EQ(1, profile_.GetPrefs()->GetInteger(
                   omnibox_everywhere::prefs::kFreIntroImpressionCount));

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       CapturerCountMaintainedWhileHiddenForAutoResize) {
  auto ui_manager = CreateUIManager();

  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ASSERT_TRUE(ui_manager->web_contents());
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingCaptured());

  // Simulate widget expanding due to autocomplete matches.
  ui_manager->ResizeDueToAutoResize(ui_manager->web_contents(),
                                    gfx::Size(728, 300));
  EXPECT_EQ(widget->GetSize().height(), 300);

  // Close hides the widget immediately while temporarily keeping the
  // WebContents captured (`kHiddenButPainting`) so Blink AutoResize continues
  // offscreen.
  ui_manager->Close();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_TRUE(ui_manager->web_contents()->IsBeingCaptured());
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingVisiblyCaptured());

  // Simulate Blink AutoResize collapsing the dropdown back to resting height
  // (56px) while the widget is hidden.
  ui_manager->ResizeDueToAutoResize(ui_manager->web_contents(),
                                    gfx::Size(728, 56));
  EXPECT_EQ(widget->GetSize().height(), 56);

  // Once the post-hide capture window expires, the capture lock is released so
  // the WebContents enters `kHidden` with zero idle overhead.
  task_environment()->FastForwardBy(
      OmniboxEverywhereUIManager::kPostHideCaptureDuration);
  EXPECT_FALSE(ui_manager->web_contents()->IsBeingCaptured());
  EXPECT_EQ(widget->GetSize().height(), 56);

  // Re-showing the widget presents it at the collapsed height without flash.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_EQ(widget->GetSize().height(), 56);

  ui_manager->Shutdown();
  EXPECT_FALSE(ui_manager->web_contents());
}

TEST_F(OmniboxEverywhereUIManagerTest, LensPromoLifecycleInPersistentMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto* test_service = static_cast<TestingOmniboxEverywhereService*>(
      OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &profile_, base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            return std::make_unique<TestingOmniboxEverywhereService>(
                Profile::FromBrowserContext(context));
          })));
  ASSERT_TRUE(test_service);

  auto ui_manager = CreateUIManager();

  // 1. Invoking LB shows the Lens promo once.
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  EXPECT_EQ(1, test_service->maybe_show_lens_promo_count());
  EXPECT_EQ(0, test_service->end_lens_promo_count());
  EXPECT_FALSE(ui_manager->is_demoted());

  // 2. De-invoking via Demote() ends the promo impression.
  ui_manager->Demote();
  EXPECT_TRUE(ui_manager->is_demoted());
  EXPECT_EQ(1, test_service->end_lens_promo_count());

  // Calling Demote() again while already demoted is a no-op.
  ui_manager->Demote();
  EXPECT_EQ(1, test_service->end_lens_promo_count());

  // 3. Re-invoking via ShowForProfile starts a new impression check.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_EQ(2, test_service->maybe_show_lens_promo_count());

  // 4. Demoting and then reactivating via OS click / taskbar activation
  // (OnWidgetActivationChanged) also starts a new impression check.
  ui_manager->Demote();
  EXPECT_TRUE(ui_manager->is_demoted());
  EXPECT_EQ(2, test_service->end_lens_promo_count());

  ui_manager->OnWidgetActivationChanged(widget, /*active=*/true);
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_EQ(3, test_service->maybe_show_lens_promo_count());

#if BUILDFLAG(IS_WIN)
  // 5. Minimizing the widget ends the promo impression and marks it demoted;
  // restoring it restarts the promo once.
  widget->Minimize();
  EXPECT_TRUE(ui_manager->is_demoted());
  EXPECT_EQ(3, test_service->end_lens_promo_count());

  widget->Restore();
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_EQ(4, test_service->maybe_show_lens_promo_count());

  // 6. Minimizing an already-demoted widget does not double-end the promo,
  // and restoring it still restarts the promo once.
  ui_manager->Demote();
  EXPECT_TRUE(ui_manager->is_demoted());
  EXPECT_EQ(4, test_service->end_lens_promo_count());

  widget->Minimize();
  EXPECT_TRUE(ui_manager->is_demoted());
  EXPECT_EQ(4, test_service->end_lens_promo_count());

  widget->Restore();
  EXPECT_FALSE(ui_manager->is_demoted());
  EXPECT_EQ(5, test_service->maybe_show_lens_promo_count());
#endif  // BUILDFLAG(IS_WIN)

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest, LensPromoLifecycleInEphemeralMode) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, true);
  }
  auto* test_service = static_cast<TestingOmniboxEverywhereService*>(
      OmniboxEverywhereServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          &profile_, base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            return std::make_unique<TestingOmniboxEverywhereService>(
                Profile::FromBrowserContext(context));
          })));
  ASSERT_TRUE(test_service);

  auto ui_manager = CreateUIManager();

  // Invoking LB shows the Lens promo.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(1, test_service->maybe_show_lens_promo_count());
  EXPECT_EQ(0, test_service->end_lens_promo_count());

  // Closing/hiding LB in ephemeral mode ends the promo impression once via
  // ReleaseKeepAlives().
  ui_manager->Close();
  EXPECT_EQ(1, test_service->end_lens_promo_count());

  // Re-invoking LB attempts to show the promo again as a fresh invocation.
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(2, test_service->maybe_show_lens_promo_count());

  ui_manager->Shutdown();
}

// Verifies that the Omnibox Everywhere widget is not hardcoded to kLight and
// reflects both OS PreferredColorScheme (when BrowserColorScheme is kSystem)
// and Chrome's explicit BrowserColorScheme (kLight / kDark).
TEST_F(OmniboxEverywhereUIManagerTest,
       WidgetRespectsBrowserColorSchemeAndOSTheme) {
  ui::MockOsSettingsProvider os_settings;
  os_settings.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  auto* theme_service = ThemeServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(theme_service);
  theme_service->UseDefaultTheme();
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kSystem);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  EXPECT_FALSE(widget->color_mode_override().has_value());
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kLight, widget->GetColorMode());
  const SkColor light_bg =
      widget->GetColorProvider()->GetColor(kColorOmniboxResultsBackground);

  os_settings.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark, widget->GetColorMode());
  const SkColor dark_bg =
      widget->GetColorProvider()->GetColor(kColorOmniboxResultsBackground);
  EXPECT_NE(light_bg, dark_bg);

  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kLight, widget->GetColorMode());
  EXPECT_EQ(light_bg, widget->GetColorProvider()->GetColor(
                          kColorOmniboxResultsBackground));

  os_settings.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  theme_service->SetBrowserColorScheme(ThemeService::BrowserColorScheme::kDark);
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark, widget->GetColorMode());
  EXPECT_EQ(dark_bg, widget->GetColorProvider()->GetColor(
                         kColorOmniboxResultsBackground));

  ui_manager->Shutdown();
}

// Verifies that the Omnibox Everywhere widget ignores Chrome browser color
// themes and OS accent color tinting (always using the unthemed GM3 baseline
// palette), while updating its Light/Dark mode when switching profiles.
TEST_F(OmniboxEverywhereUIManagerTest,
       WidgetRespectsChromeThemeAndProfileSwitch) {
  ui::MockOsSettingsProvider os_settings;
  os_settings.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  auto* theme_service = ThemeServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(theme_service);
  theme_service->UseDefaultTheme();
  theme_service->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);

  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);

  const SkColor baseline_surface =
      widget->GetColorProvider()->GetColor(ui::kColorSysSurface);
  const SkColor baseline_omnibox_bg =
      widget->GetColorProvider()->GetColor(kColorOmniboxResultsBackground);
  auto expect_unthemed_baseline = [](views::Widget* w) {
    const ui::ColorProviderKey key = w->GetColorProviderKeyForTesting();
    EXPECT_EQ(ui::ColorProviderKey::UserColorSource::kBaseline,
              key.user_color_source);
    EXPECT_FALSE(key.user_color.has_value());
    EXPECT_FALSE(key.scheme_variant.has_value());
    EXPECT_EQ(nullptr, key.custom_theme.get());
    const ui::ColorProvider* cp = w->GetColorProvider();
    EXPECT_EQ(cp->GetColor(kColorNewTabPageBackground),
              cp->GetColor(ui::kColorMenuBackground));
    EXPECT_EQ(cp->GetColor(kColorNewTabPageBackground),
              cp->GetColor(ui::kColorDialogBackground));
    EXPECT_EQ(cp->GetColor(kColorNewTabPageBackground),
              cp->GetColor(ui::kColorBubbleBackground));
    EXPECT_EQ(SK_AlphaOPAQUE,
              SkColorGetA(cp->GetColor(
                  kColorOmniboxComposeboxContextEntrypointBackground)));
  };

  theme_service->SetUserColorAndBrowserColorVariant(
      SK_ColorBLUE, ui::mojom::BrowserColorVariant::kTonalSpot);
  os_settings.SetAccentColor(SK_ColorGREEN);
  expect_unthemed_baseline(widget);
  EXPECT_EQ(baseline_surface,
            widget->GetColorProvider()->GetColor(ui::kColorSysSurface));
  EXPECT_EQ(baseline_omnibox_bg, widget->GetColorProvider()->GetColor(
                                     kColorOmniboxResultsBackground));

  theme_service->BuildAutogeneratedThemeFromColor(SK_ColorRED);
  expect_unthemed_baseline(widget);
  EXPECT_EQ(baseline_surface,
            widget->GetColorProvider()->GetColor(ui::kColorSysSurface));

  TestingProfile profile_2;
  auto* theme_service_2 = ThemeServiceFactory::GetForProfile(&profile_2);
  ASSERT_TRUE(theme_service_2);
  theme_service_2->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kDark);
  theme_service_2->SetUserColorAndBrowserColorVariant(
      SK_ColorMAGENTA, ui::mojom::BrowserColorVariant::kVibrant);

  ui_manager->ShowForProfile(&profile_2, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_EQ(ui::ColorProviderKey::ColorMode::kDark,
            ui_manager->widget()->GetColorMode());
  expect_unthemed_baseline(ui_manager->widget());
  EXPECT_NE(
      baseline_surface,
      ui_manager->widget()->GetColorProvider()->GetColor(ui::kColorSysSurface));
  EXPECT_EQ(
      ui_manager->widget()->GetColorProvider()->GetColor(
          kColorOmniboxResultsBackground),
      ui_manager->widget()->GetColorProvider()->GetColor(
          ui::kColorMenuBackground));

  ui_manager->Shutdown();
}

#if BUILDFLAG(IS_WIN)
// Fakes whether the widget is on the current virtual desktop, and records the
// windows that were checked.
class OmniboxEverywhereUIManagerVirtualDesktopTest
    : public OmniboxEverywhereUIManagerTest {
 protected:
  std::unique_ptr<OmniboxEverywhereUIManager> CreateUIManager() {
    auto ui_manager = OmniboxEverywhereUIManagerTest::CreateUIManager();
    ui_manager->SetIsOnCurrentVirtualDesktopCallbackForTesting(
        base::BindLambdaForTesting([this](HWND hwnd) {
          queried_hwnds_.push_back(hwnd);
          return on_current_desktop_;
        }));
    return ui_manager;
  }

  bool on_current_desktop_ = true;
  std::vector<HWND> queried_hwnds_;
};

// Tests that re-invoking reuses the widget when it is on the current virtual
// desktop.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ReshowReusesWidgetOnCurrentDesktop) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  // A newly created widget opens on the current desktop.
  EXPECT_TRUE(queried_hwnds_.empty());

  ui_manager->Close();
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(widget, ui_manager->widget());
  EXPECT_TRUE(widget->IsVisible());
  EXPECT_EQ(queried_hwnds_, std::vector<HWND>{views::HWNDForWidget(widget)});

  ui_manager->Shutdown();
}

// Tests that re-invoking recreates the widget and `WebContents` at the same
// position when the widget is on another virtual desktop.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ReshowRecreatesWidgetOnOtherDesktop) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* old_widget = ui_manager->widget();
  ASSERT_TRUE(old_widget);
  ASSERT_TRUE(ui_manager->web_contents());
  // Use a WeakPtr rather than comparing raw pointers, since the new
  // `WebContents` can be allocated at the address of the destroyed one.
  base::WeakPtr<content::WebContents> old_web_contents =
      ui_manager->web_contents()->GetWeakPtr();
  gfx::Rect bounds = old_widget->GetWindowBoundsInScreen();
  bounds.Offset(10, 10);
  old_widget->SetBounds(bounds);
  bounds = old_widget->GetRestoredBounds();

  ui_manager->Close();
  on_current_desktop_ = false;
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* new_widget = ui_manager->widget();
  ASSERT_TRUE(new_widget);
  EXPECT_NE(old_widget, new_widget);
  EXPECT_TRUE(new_widget->IsVisible());
  EXPECT_EQ(bounds.origin(), new_widget->GetRestoredBounds().origin());
  EXPECT_FALSE(old_web_contents);
  ASSERT_TRUE(ui_manager->web_contents());
  auto* web_view = views::AsViewClass<views::WebView>(
      ui_manager->widget_delegate()->GetContentsView());
  ASSERT_TRUE(web_view);
  EXPECT_EQ(ui_manager->web_contents(), web_view->web_contents());

  ui_manager->Shutdown();
}

// Tests that a demoted persistent widget on another virtual desktop is
// recreated as an active, non-demoted widget at the same position.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ReshowRecreatesDemotedWidgetOnOtherDesktop) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* old_widget = ui_manager->widget();
  ASSERT_TRUE(old_widget);
  const gfx::Point origin = old_widget->GetRestoredBounds().origin();
  ui_manager->Demote();
  ASSERT_TRUE(ui_manager->is_demoted());

  on_current_desktop_ = false;
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* new_widget = ui_manager->widget();
  ASSERT_TRUE(new_widget);
  EXPECT_NE(old_widget, new_widget);
  EXPECT_TRUE(new_widget->IsVisible());
  EXPECT_FALSE(ui_manager->is_demoted());
  views::test::WaitForWidgetActive(new_widget, true);
  EXPECT_TRUE(ui_manager->IsActive());
  EXPECT_EQ(origin, new_widget->GetRestoredBounds().origin());

  ui_manager->Shutdown();
}

// Tests that recreating a demoted persistent widget on another virtual desktop
// recreates its WebContents and ends the active FRE session, so the next
// impression is counted.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ReshowDemotedWidgetOnOtherDesktopStartsNewFreSession) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* old_widget = ui_manager->widget();
  ASSERT_TRUE(old_widget);

  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(&profile_);
  ASSERT_TRUE(service);
  ASSERT_TRUE(service->fre_controller());
  PrefService* prefs = profile_.GetPrefs();

  service->fre_controller()->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(1, prefs->GetInteger(prefs::kFreIntroImpressionCount));

  ui_manager->Demote();
  on_current_desktop_ = false;
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_NE(old_widget, ui_manager->widget());

  // Re-invoking on another virtual desktop recreates the WebContents and starts
  // a new FRE session.
  service->fre_controller()->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(2, prefs->GetInteger(prefs::kFreIntroImpressionCount));

  // Further impressions in the new session are not counted again.
  service->fre_controller()->IncrementImpression(FreStage::kIntroModal);
  EXPECT_EQ(2, prefs->GetInteger(prefs::kFreIntroImpressionCount));

  ui_manager->Shutdown();
}

// Tests that a minimized persistent widget on another virtual desktop is
// recreated restored, at its restored position.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ReshowRecreatesMinimizedWidgetOnOtherDesktop) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* old_widget = ui_manager->widget();
  ASSERT_TRUE(old_widget);
  const gfx::Point origin = old_widget->GetRestoredBounds().origin();
  ui_manager->Minimize();
  ASSERT_TRUE(old_widget->IsMinimized());

  on_current_desktop_ = false;
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* new_widget = ui_manager->widget();
  ASSERT_TRUE(new_widget);
  EXPECT_NE(old_widget, new_widget);
  EXPECT_TRUE(new_widget->IsVisible());
  EXPECT_FALSE(new_widget->IsMinimized());
  EXPECT_EQ(origin, new_widget->GetRestoredBounds().origin());

  ui_manager->Shutdown();
}

// Tests that the widget is left alone while a modal dialog is open, since
// recreating it would dismiss the dialog.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ReshowLeavesWidgetWithOpenDialog) {
  if (g_browser_process && g_browser_process->local_state()) {
    g_browser_process->local_state()->SetBoolean(
        prefs::kOmniboxEverywhereEphemeralModel, false);
  }
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  views::Widget* widget = ui_manager->widget();
  ASSERT_TRUE(widget);
  ui_manager->OnFileChooserOpened();

  on_current_desktop_ = false;
  ui_manager->ShowForProfile(&profile_, GetContext());
  EXPECT_EQ(widget, ui_manager->widget());
  EXPECT_TRUE(ui_manager->IsModalOpenForTesting(Modal::kFileChooser));
  EXPECT_TRUE(queried_hwnds_.empty());

  ui_manager->OnFileChooserClosed();
  ui_manager->Shutdown();
}

// Tests that switching profiles creates a new widget without checking the old
// widget's virtual desktop.
TEST_F(OmniboxEverywhereUIManagerVirtualDesktopTest,
       ProfileSwitchDoesNotCheckDesktop) {
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->widget());

  on_current_desktop_ = false;
  TestingProfile profile_2;
  ui_manager->ShowForProfile(&profile_2, GetContext());
  ASSERT_TRUE(ui_manager->widget());
  EXPECT_TRUE(queried_hwnds_.empty());

  ui_manager->Shutdown();
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(OmniboxEverywhereUIManagerTest,
       ShowForProfileReconstructsAfterRendererCrash) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  // Verify persistent mode also tears down the widget on renderer exit instead
  // of demoting.
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  base::HistogramTester histogram_tester;
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());
  base::WeakPtr<content::WebContents> old_web_contents =
      ui_manager->web_contents()->GetWeakPtr();
  EXPECT_TRUE(ui_manager->IsVisible());

  static_cast<content::MockRenderProcessHost*>(
      old_web_contents->GetPrimaryMainFrame()->GetProcess())
      ->SimulateCrash();
  EXPECT_FALSE(ui_manager->IsVisible());
  EXPECT_FALSE(old_web_contents);
  EXPECT_FALSE(ui_manager->widget());
  histogram_tester.ExpectUniqueSample(
      "OmniboxEverywhere.RendererProcessGoneStatus",
      base::TERMINATION_STATUS_PROCESS_CRASHED, 1);

  // Late modal-close callbacks (such as OnScreensharePickerClosed) must not
  // re-show a blank window after teardown.
  ui_manager->OnScreensharePickerOpened();
  ui_manager->OnScreensharePickerClosed();
  EXPECT_FALSE(ui_manager->IsVisible());

  ui_manager->ShowForProfile(&profile_, GetContext());
  content::WebContents* new_web_contents = ui_manager->web_contents();
  ASSERT_TRUE(new_web_contents);
  EXPECT_FALSE(new_web_contents->IsCrashed());
  EXPECT_TRUE(ui_manager->IsVisible());

  ui_manager->Shutdown();
}

TEST_F(OmniboxEverywhereUIManagerTest,
       RendererNormalTerminationTearsDownWidgetAndRecordsHistogram) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  ASSERT_TRUE(g_browser_process);
  ASSERT_TRUE(g_browser_process->local_state());
  g_browser_process->local_state()->SetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEphemeralModel, false);

  base::HistogramTester histogram_tester;
  auto ui_manager = CreateUIManager();
  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());
  base::WeakPtr<content::WebContents> old_web_contents =
      ui_manager->web_contents()->GetWeakPtr();
  EXPECT_TRUE(ui_manager->IsVisible());

  static_cast<content::MockRenderProcessHost*>(
      old_web_contents->GetPrimaryMainFrame()->GetProcess())
      ->SimulateRenderProcessExit(base::TERMINATION_STATUS_NORMAL_TERMINATION,
                                  0);
  EXPECT_FALSE(ui_manager->IsVisible());
  EXPECT_FALSE(old_web_contents);
  EXPECT_FALSE(ui_manager->widget());
  histogram_tester.ExpectUniqueSample(
      "OmniboxEverywhere.RendererProcessGoneStatus",
      base::TERMINATION_STATUS_NORMAL_TERMINATION, 1);

  ui_manager->ShowForProfile(&profile_, GetContext());
  ASSERT_TRUE(ui_manager->web_contents());
  EXPECT_TRUE(ui_manager->IsVisible());

  ui_manager->Shutdown();
}

}  // namespace omnibox_everywhere
