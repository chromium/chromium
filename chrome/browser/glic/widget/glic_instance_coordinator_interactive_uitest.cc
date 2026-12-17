// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"

#include <algorithm>
#include <memory>

#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "build/buildflag.h"
#include "chrome/browser/background/glic/glic_background_mode_manager.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/glic_warming_checks.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_interactive_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/widget/glic_view.h"
#include "chrome/browser/glic/widget/glic_widget.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_tracker.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/tabs/glic/tab_strip_glic_button.h"
#include "chrome/browser/ui/views/tabs/tab_strip_action_container.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/background_script_executor.h"
#include "ui/base/interaction/state_observer.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/test/ui_controls.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/test/virtual_display_util.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/interaction_test_util_views.h"
#include "ui/views/interaction/widget_focus_observer.h"
#include "ui/views/test/button_test_api.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace glic {

namespace {

#if !BUILDFLAG(IS_CHROMEOS)
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTab);
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // anonymous namespace

class GlicInstanceCoordinatorUiTest : public GlicBrowserInteractiveTest {
 public:
  GlicInstanceCoordinatorUiTest() {
    SetGlicPagePath("/glic/test_client/index.html");
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        ::switches::kGlicHostLogging);
  }
  ~GlicInstanceCoordinatorUiTest() override = default;

  void SetPreviousPosition(gfx::Point position) {
    GetProfile()->GetPrefs()->SetInteger(prefs::kGlicPreviousPositionX,
                                         position.x());
    GetProfile()->GetPrefs()->SetInteger(prefs::kGlicPreviousPositionY,
                                         position.y());
  }

  void SimulateGlicHotkey() {
    // TODO: Actually implement the hotkey when we know what it is.
    service()->ToggleUI(nullptr, /*prevent_close=*/false,
                        mojom::InvocationSource::kOsHotkey);
  }

  Host* GetGlicHost() {
    auto* instance = GetOnlyGlicInstance();
    return instance ? &instance->host() : nullptr;
  }

  TestResult<void> WaitForWebClientState(mojom::WebClientState expected_state) {
    return RunUntilEqual(
        [this]() {
          auto* host = GetGlicHost();
          return host ? host->web_client_state()
                      : mojom::WebClientState::kUninitialized;
        },
        expected_state, "WaitForWebClientState");
  }

  views::Widget* GetGlicWidget() {
    auto* instance = GetOnlyGlicInstance();
    if (!instance) {
      return nullptr;
    }
    views::View* view = instance->GetActiveEmbedderGlicViewForTesting();
    return view ? view->GetWidget() : nullptr;
  }

  mojom::PanelStateKind GetPanelKind() {
    auto* instance = GetOnlyGlicInstance();
    return instance ? instance->GetPanelState()->kind
                    : mojom::PanelStateKind::kHidden;
  }

  TestResult<GlicInstanceImpl*> OpenFloatingGlic() {
    coordinator().Toggle(/*browser=*/nullptr, /*prevent_close=*/true,
                         mojom::InvocationSource::kOsButton);
    ASSIGN_OR_RETURN(GlicInstanceImpl * instance, WaitForGlicOpen());
    RETURN_IF_ERROR(WaitForGlicClient(instance));
    RegisterConversation(instance, "conversation_id_default");
    return instance;
  }

  void SimulateAcceleratorPress(const ui::Accelerator& accelerator) {
    CHECK(GetGlicWidget());
    gfx::NativeWindow target_window = GetGlicWidget()->GetNativeWindow();
#if defined(USE_AURA)
    ui::test::EventGenerator event_generator(target_window->GetRootWindow(),
                                             target_window);
#else
    ui::test::EventGenerator event_generator(target_window);
#endif
    event_generator.set_target(ui::test::EventGenerator::Target::WINDOW);
    event_generator.PressAndReleaseKeyAndModifierKeys(accelerator.key_code(),
                                                      accelerator.modifiers());
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       ShowAndCloseDetachedWidget) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenFloatingGlic());
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DoNotCrashOnBrowserClose) {
  ASSERT_OK(OpenFloatingGlic());
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  chrome::CloseAllBrowsers();
  observer.Wait();
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest, DoNotCrashWhenReopening) {
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenFloatingGlic());
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_OK(OpenFloatingGlic());
}

constexpr char kActivateSurfaceIncompatibilityNotice[] =
    "Programmatic window activation does not work on the Weston reference "
    "implementation of Wayland used on Linux testbots. It also doesn't work "
    "reliably on Linux in general. For this reason, some of these tests which "
    "use ActivateSurface() may be skipped on machine configurations which do "
    "not reliably support them.";

// TODO(393203136): Once tests can observe window controller state rather than
// polling, make a test like this one with glic initially attached.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       HotkeyDetachedWithNotNormalBrowser) {
  BrowserWindowInterface* const pwa =
      PlatformBrowserTest::CreateBrowserForApp("app name", GetProfile());
  pwa->GetWindow()->Activate();
  SimulateGlicHotkey();
  ASSERT_OK(WaitForGlicOpen());
  EXPECT_EQ(GetPanelKind(), mojom::PanelStateKind::kDetached);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       HotkeyOpensDetachedWithMinimizedBrowser) {
  RunTestSequence(
      // Ensure the browser starts active before minimizing so the hotkey would
      // otherwise open Glic attached to it.
      SetOnIncompatibleAction(OnIncompatibleAction::kSkipTest,
                              kActivateSurfaceIncompatibilityNotice),
      ActivateSurface(kBrowserViewElementId));
  if (IsSkipped()) {
    return;
  }
  browser()->GetWindow()->Minimize();
  ASSERT_TRUE(
      RunUntil([this]() { return browser()->GetWindow()->IsMinimized(); },
               "Browser did not minimize"));
  SimulateGlicHotkey();
  ASSERT_OK(WaitForGlicOpen());
  EXPECT_EQ(GetPanelKind(), mojom::PanelStateKind::kDetached);
}

#if BUILDFLAG(IS_WIN)
// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_HotkeyOpensDetachedWithNonActiveBrowser) {
  RunTestSequence(
      // Glic should open attached to active browser.
      SetOnIncompatibleAction(OnIncompatibleAction::kSkipTest,
                              kActivateSurfaceIncompatibilityNotice),
      ActivateSurface(kBrowserViewElementId));
  if (IsSkipped()) {
    return;
  }

  // This will make some other window the foreground window.
  browser()->GetWindow()->Deactivate();

  SimulateGlicHotkey();
  ASSERT_OK(WaitForGlicOpen());
  EXPECT_EQ(GetPanelKind(), mojom::PanelStateKind::kDetached);
}
#endif  // BUILDFLAG(IS_WIN)

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       ESCWhenDetachedActiveCloses) {
  RunTestSequence(
      OpenGlicFloatingWindow(),
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              kActivateSurfaceIncompatibilityNotice),
      InAnyContext(ActivateSurface(kGlicHostElementId)));
  SimulateAcceleratorPress(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  ASSERT_OK(WaitForGlicClose());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       ESCWhenAttachedActiveCloses) {
  RunTestSequence(
      OpenGlicFloatingWindow(),
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              kActivateSurfaceIncompatibilityNotice),
      InAnyContext(ActivateSurface(kGlicHostElementId)));
  SimulateAcceleratorPress(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));
  ASSERT_OK(WaitForGlicClose());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest, OpenMenuItemShows) {
  RunTestSequence(
      SetOnIncompatibleAction(OnIncompatibleAction::kIgnoreAndContinue,
                              kActivateSurfaceIncompatibilityNotice),
      // The menu item resolves its target browser via
      // GetActiveGlicEligibleBrowser(), which on Mac requires the browser
      // to be active.
      ActivateSurface(kBrowserViewElementId));
  GlicBackgroundModeManager::GetInstance()->ToggleUI(
      /*prevent_close=*/true, mojom::InvocationSource::kOsButtonMenu);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(GetPanelKind(), mojom::PanelStateKind::kAttached);
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
}

#if BUILDFLAG(IS_WIN)
// On Windows, the OsButton toggles opening and closing floaty, because floaty
// will never be active when the os button is clicked.
// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_OsButtonToggles) {
  GlicBackgroundModeManager::GetInstance()->ToggleUI(
      /*prevent_close=*/false, mojom::InvocationSource::kOsButton);
  ASSERT_OK_AND_ASSIGN(auto* instance, WaitForGlicOpen());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(GetPanelKind(), mojom::PanelStateKind::kDetached);
  GlicBackgroundModeManager::GetInstance()->ToggleUI(
      /*prevent_close=*/false, mojom::InvocationSource::kOsButton);
  ASSERT_OK(WaitForGlicClose(instance));
}
#endif  // BUILDFLAG(IS_WIN)

// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_ClientUnresponsiveThenError) {
  const DeepQuery kMockGlicClientHangButton = {"#hang"};
  GlicHistogramTester histogram_tester;
  RunTestSequence(OpenGlicFloatingWindow(),
                  ClickMockGlicElement(kMockGlicClientHangButton, true));
  ASSERT_OK(WaitForWebClientState(mojom::WebClientState::kUnresponsive));
  // Client should show error after showing the unresponsive UI for 5s.
  ASSERT_OK(WaitForWebClientState(mojom::WebClientState::kError));
  histogram_tester.ExpectTotalCount(
      "Glic.Host.WebClientUnresponsiveState.Duration", 1);
  histogram_tester.ExpectTotalCount("Glic.Host.WebClientUnresponsiveState", 2);
  // One sample in the WebClientUnresponsiveState.ENTERED_FROM_CUSTOM_HEARTBEAT
  // (1) bucket.
  histogram_tester.ExpectBucketCount("Glic.Host.WebClientUnresponsiveState", 1,
                                     1);
  // One sample in the WebClientUnresponsiveState.EXITED (4) bucket.
  histogram_tester.ExpectBucketCount("Glic.Host.WebClientUnresponsiveState", 4,
                                     1);
}

// ASAN builds are slow enough that the responsiveness check actually sometimes
// triggers just while setting this up, before we deactivate the window.
// Rather than adjust the timeouts to make this test even slower, just disable
// it for those builds (as well as similarly slow sanitizer builds).
#if defined(ADDRESS_SANITIZER) || defined(THREAD_SANITIZER) || \
    defined(MEMORY_SANITIZER)
#define MAYBE_ClientUnresponsiveWhileBrowserNotActive \
  DISABLED_ClientUnresponsiveWhileBrowserNotActive
#else
// TODO(b/453696965): Broken in multi-instance.
#define MAYBE_ClientUnresponsiveWhileBrowserNotActive \
  DISABLED_ClientUnresponsiveWhileBrowserNotActive
#endif
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       MAYBE_ClientUnresponsiveWhileBrowserNotActive) {
  const base::TimeDelta kTimeToWait = base::Seconds(7);
  ASSERT_GT(kTimeToWait,
            base::Milliseconds(
                features::kGlicClientResponsivenessCheckTimeoutMs.Get() +
                features::kGlicClientResponsivenessCheckIntervalMs.Get()));

  // This is another window to which we can give focus. It's not otherwise
  // guaranteed that we can reliably make all relevant windows inactive
  // (this is subtle and platform-specific, unfortunately).
  auto other_widget = std::make_unique<views::Widget>();

  const DeepQuery kMockGlicClientHangButton = {"#hang"};
  GlicHistogramTester histogram_tester;
  RunTestSequence(
      OpenGlicFloatingWindow(), ObserveState(views::test::kCurrentWidgetFocus),
      WithView(kBrowserViewElementId,
               [&](BrowserView* browser_view) {
                 views::Widget::InitParams params{
                     views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                     views::Widget::InitParams::TYPE_WINDOW};
                 params.bounds = gfx::Rect(0, 0, 200, 200);
                 params.context = browser_view->GetWidget()->GetNativeWindow();
                 other_widget->Init(std::move(params));
                 other_widget->Show();
                 browser_view->GetWidget()->Deactivate();
                 other_widget->Activate();
               }),
      WaitForState(views::test::kCurrentWidgetFocus, other_widget.get()),
      // This click dispatches via JavaScript and doesn't change focus.
      ClickMockGlicElement(kMockGlicClientHangButton, true));
  WaitForDuration(kTimeToWait);
  EXPECT_EQ(GetGlicHost()->web_client_state(),
            mojom::WebClientState::kResponsive);
  histogram_tester.ExpectTotalCount("Glic.Host.WebClientUnresponsiveState", 0);
  browser()->GetWindow()->Activate();
  ASSERT_OK(WaitForWebClientState(mojom::WebClientState::kUnresponsive));
  // ENTERED_FROM_CUSTOM_HEARTBEAT (1)
  histogram_tester.ExpectBucketCount("Glic.Host.WebClientUnresponsiveState", 1,
                                     1);
}

// Note: ChromeOS maintains account auth as a part of OS User session.
// So invalidation is not supported.
// TODO(crbug.com/450629835): Revisit if we figure out actual flow we need
// reauth.
#if !BUILDFLAG(IS_CHROMEOS)
// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_InvalidatedAccountWhileLoadingGlic) {
  SimulateGlicHotkey();
  InvalidateAccount(GetProfile());
  RunTestSequence(WaitForAndInstrumentGlic(/*wait_for_client=*/false));
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn));
  RunTestSequence(
      InAnyContext(ClickElement(kGlicHostElementId, {"#signInButton"},
                                ui_controls::LEFT, ui_controls::kNoAccelerator,
                                ExecuteJsMode::kFireAndForget)),
      WaitForHide(kGlicHostElementId));
  // Without a pause here, we will 'sign-in' before the callback is
  // registered to listen for it. This isn't a bug because it takes real
  // users finite time to actually sign-in.
  WaitForDuration(base::Milliseconds(500));
  ReauthAccount(GetProfile());
  ASSERT_OK(WaitForGlicOpen());
  ASSERT_OK(WaitForGlicClient());
}

// TODO(b/453696965): Broken in multi-instance, requirements have changed.
// Update this test.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_InvalidatedAccountSignInOnGlicOpenFlow) {
  InvalidateAccount(GetProfile());
  SimulateGlicHotkey();
  EXPECT_EQ(GetGlicWidget(), nullptr);
  RunTestSequence(InstrumentTab(kFirstTab), WaitForWebContentsReady(kFirstTab));
  // Without a pause here, we will 'sign-in' before the callback
  // is registered to listen for it. This isn't a bug because it
  // takes real users finite time to actually sign-in.
  WaitForDuration(base::Milliseconds(500));
  ReauthAccount(GetProfile());
  ASSERT_OK(WaitForGlicOpen());
  ASSERT_OK(WaitForGlicClient());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Not supported on ChromeOS (auth is part of OS session).
#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_AccountInvalidatedWhileGlicOpen \
  DISABLED_AccountInvalidatedWhileGlicOpen
#else
#define MAYBE_AccountInvalidatedWhileGlicOpen AccountInvalidatedWhileGlicOpen
#endif
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       MAYBE_AccountInvalidatedWhileGlicOpen) {
  ASSERT_OK(OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient());
  InvalidateAccount(GetProfile());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn));
  ReauthAccount(GetProfile());
  ASSERT_OK(WaitForErrorPanelType(std::nullopt));
  ASSERT_OK(WaitForGlicClient());
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DetachedWidgetIsTrackedByOcclusionTracker) {
  ASSERT_OK(OpenFloatingGlic());
  EXPECT_TRUE(
      std::ranges::contains(PictureInPictureWindowManager::GetInstance()
                                ->GetOcclusionTracker()
                                ->GetPictureInPictureWidgetsForTesting(),
                            GetGlicWidget()));
}

// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_TestInitialBounds) {
  // The GlicButton and Tabstrip are not actually shown until a tab is created.
  chrome::AddTabAt(browser(), GURL("about:blank"), 0, true);
  // Calculate default location offset from work area.
  gfx::Point top_right =
      display::Screen::Get()->GetPrimaryDisplay().work_area().top_right();
  int expected_x = top_right.x() - GlicWidget::GetInitialSize().width() -
                   glic::kDefaultDetachedTopRightDistance;
  int expected_y = top_right.y() + glic::kDefaultDetachedTopRightDistance;
  gfx::Point default_origin(expected_x, expected_y);

  // Check that with no saved position the default location is used.
  gfx::Rect initial_bounds =
      GlicWidget::GetInitialBounds(nullptr, GlicWidget::GetInitialSize());
  EXPECT_EQ(initial_bounds.origin(), default_origin);

  // Initial bounds with browser are valid and not default location.
  initial_bounds =
      GlicWidget::GetInitialBounds(browser(), GlicWidget::GetInitialSize());
  EXPECT_NE(initial_bounds.origin(), default_origin);

  // Use default location if Glic button location results in an invalid widget
  // location. Move browser window so that it is mostly off the screen to the
  // right.
  browser()->GetWindow()->SetBounds(
      {{top_right.x() + 500, top_right.y() + 50}, {900, 900}});
  initial_bounds =
      GlicWidget::GetInitialBounds(browser(), GlicWidget::GetInitialSize());
  EXPECT_EQ(initial_bounds.origin(), default_origin);

  gfx::Rect screen_bounds =
      display::Screen::Get()->GetPrimaryDisplay().bounds();

  struct TestPair {
    gfx::Point test;
    gfx::Point expected;
    std::string msg;
  };

  std::vector<TestPair> test_points = {
      {{10, 20}, {10, 20}, "Valid position on screen"},

      // Valid positions off each corner.
      {{-20, -2}, {-20, -2}, "Valid top-left"},
      {{-20, screen_bounds.height() - 100},
       {-20, screen_bounds.height() - 100},
       "Valid bottom left"},
      {{screen_bounds.width() - initial_bounds.width() + 20,
        screen_bounds.height() - 100},
       {screen_bounds.width() - initial_bounds.width() + 20,
        screen_bounds.height() - 100},
       "Valid bottom right"},
      {{screen_bounds.width() - initial_bounds.width() + 20, -2},
       {screen_bounds.width() - initial_bounds.width() + 20, -2},
       "Valid top right"},

      // Invalid positions off of each edge
      {{10, -5}, default_origin, "Invalid top"},
      {{-400, 10}, default_origin, "Invalid left"},
      {{10, screen_bounds.height() + 600}, default_origin, "Invalid bottom"},
      {{screen_bounds.width() + 400, 10}, default_origin, "Invalid right"},
  };

  for (auto& t : test_points) {
    SetPreviousPosition(t.test);
    initial_bounds =
        GlicWidget::GetInitialBounds(nullptr, GlicWidget::GetInitialSize());
    EXPECT_EQ(initial_bounds.origin(), t.expected) << t.msg;
  }
}

// Note: ChromeOS maintains account auth as a part of OS User session,
// and Profile is coupled with the User. Thus, deletion Profile
// during the use should not happen.
#if !BUILDFLAG(IS_CHROMEOS)
// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       DISABLED_PermanentlyDeleteProfile) {
  ProfileManager* const profile_manager = g_browser_process->profile_manager();
  Profile& profile1 = profiles::testing::CreateProfileSync(
      profile_manager, profile_manager->GenerateNextProfileDirectoryPath());
  BrowserWindowInterface* const browser1 =
      PlatformBrowserTest::CreateBrowser(&profile1);
  GlicKeyedService* const service1 =
      GlicKeyedServiceFactory::GetGlicKeyedService(browser1->GetProfile());
  ::glic::SetFRECompletion(browser1->GetProfile(),
                           prefs::FreStatus::kCompleted);
  EXPECT_TRUE(service1->enabling().HasConsented());

  // Open glic
  g_browser_process->local_state()->SetBoolean(prefs::kGlicLauncherEnabled,
                                               true);
  service1->ToggleUI(nullptr, false, mojom::InvocationSource::kOsHotkey);
  EXPECT_TRUE(service1->instance_coordinator().IsAnyPanelShowing());

  // Delete the second profile
  ui_test_utils::BrowserDestroyedObserver observer(browser1);
  profile_manager->GetDeleteProfileHelper().MaybeScheduleProfileForDeletion(
      browser1->GetProfile()->GetPath(), base::DoNothing(),
      ProfileMetrics::DELETE_PROFILE_USER_MANAGER);
  observer.Wait();

  EXPECT_FALSE(service1->instance_coordinator().IsAnyPanelShowing());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

class GlicInstanceCoordinatorWithPreviousPostionUiTest
    : public GlicInstanceCoordinatorUiTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    // Set initial bounds via pref and check that they are used.
    Profile::FromBrowserContext(context)->GetPrefs()->SetInteger(
        prefs::kGlicPreviousPositionX, 20);
    Profile::FromBrowserContext(context)->GetPrefs()->SetInteger(
        prefs::kGlicPreviousPositionY, 10);
    GlicBrowserInteractiveTest::SetUpBrowserContextKeyedServices(context);
  }
};

// TODO(b/453696965): Broken in multi-instance.
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWithPreviousPostionUiTest,
                       DISABLED_TestInitialBounds) {
  // Check that the saved initial bounds are used.
  gfx::Rect initial_bounds =
      GlicWidget::GetInitialBounds(nullptr, GlicWidget::GetInitialSize());
  ASSERT_EQ(initial_bounds.origin(), gfx::Point(20, 10));
}

class GlicInstanceCoordinatorWithDelayedPreloadingUiTest
    : public GlicInstanceCoordinatorUiTest {
 public:
  GlicInstanceCoordinatorWithDelayedPreloadingUiTest() {
    features_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kGlicWarming, {{features::kGlicWarmingDelayMs.name, "0"}}}},
        /*disabled_features=*/{});
  }
  ~GlicInstanceCoordinatorWithDelayedPreloadingUiTest() override = default;

  void SetUp() override {
    // This will temporarily disable preloading to ensure that we don't load the
    // web client before we've initialized the embedded test server and can set
    // the correct URL.
    SetPrewarmingEnabledForTesting(false);
    GlicInstanceCoordinatorUiTest::SetUp();
  }

  void TearDown() override {
    GlicInstanceCoordinatorUiTest::TearDown();
    SetPrewarmingEnabledForTesting(true);
  }

 private:
  base::test::ScopedFeatureList features_;
};

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorWithDelayedPreloadingUiTest,
                       Preload) {
  SetPrewarmingEnabledForTesting(true);
  service()->TryPreload(GlicWarmingTrigger::kStartup);
  ASSERT_TRUE(RunUntil(
      [this]() {
        return coordinator()
            .GetWebContentsWarmingPoolForTesting()
            .HasWarmedContainerForTesting();
      },
      "Wait for warmed container"));
  RunTestSequence(
      PressButton(kGlicButtonElementId),
      InAnyContext(
          WaitForShow(kGlicViewElementId).SetMustRemainVisible(false)));
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       ActivateTabWithConversation_DifferentWindow) {
#if BUILDFLAG(IS_OZONE)
  // Programmatic window activation does not work on the Weston reference
  // implementation of Wayland used on Linux/ChromeOS testbots, and is
  // unreliable on Linux in general. In these environments, we completely skip
  // this test at runtime.
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    GTEST_SKIP() << "Programmatic window activation is not supported by the "
                    "active Ozone platform.";
  }
#endif

  BrowserWindowInterface* window_a = browser();
  auto* tab_list_a = TabListInterface::From(window_a);
  tabs::TabInterface* tab_a = tab_list_a->GetActiveTab();
  ASSERT_TRUE(tab_a);

  {
    GlicInvokeOptions options(mojom::InvocationSource::kTabContextMenu);
    options.target = Target(*tab_a, NewConversation());
    options.tab_sharing =
        TabSharingOptions({tab_a->GetHandle()}, GlicPinTrigger::kContextMenu);
    coordinator().Invoke(std::move(options));
  }

  glic::GlicInstance* instance = coordinator().GetInstanceForTab(tab_a);
  ASSERT_TRUE(instance);

  {
    auto conversation_info = glic::mojom::ConversationInfo::New();
    conversation_info->conversation_id = "test_conversation_id";
    static_cast<glic::GlicInstanceImpl*>(instance)->RegisterConversation(
        std::move(conversation_info), base::DoNothing());
  }

  BrowserWindowInterface* window_b =
      ui_test_utils::OpenNewEmptyWindowAndWaitUntilActivated(GetProfile());
  ASSERT_TRUE(window_b);

  EXPECT_TRUE(ui_test_utils::IsBrowserActive(window_b));
  EXPECT_FALSE(ui_test_utils::IsBrowserActive(window_a));

  ui_test_utils::BrowserActivationWaiter waiter_a(window_a);

  glic::GlicInstanceCoordinator::ActivateTabResult cxx_result =
      coordinator().ActivateTabWithConversation("test_conversation_id");
  EXPECT_EQ(cxx_result,
            glic::GlicInstanceCoordinator::ActivateTabResult::kSuccess);

  waiter_a.WaitForActivation();

  EXPECT_EQ(tab_list_a->GetActiveTab(), tab_a);
}

IN_PROC_BROWSER_TEST_F(GlicInstanceCoordinatorUiTest,
                       ActivateTabWithConversation_SelectsMostRecentlyActive) {
  BrowserWindowInterface* window_a = browser();
  auto* tab_list_a = TabListInterface::From(window_a);
  tabs::TabInterface* tab_1 = tab_list_a->GetActiveTab();
  ASSERT_TRUE(tab_1);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  tabs::TabInterface* tab_2 = tab_list_a->GetActiveTab();
  ASSERT_TRUE(tab_2);
  ASSERT_NE(tab_1, tab_2);

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  tabs::TabInterface* tab_3 = tab_list_a->GetActiveTab();
  ASSERT_TRUE(tab_3);
  ASSERT_NE(tab_2, tab_3);

  // Create an instance with tab 1
  {
    GlicInvokeOptions options(mojom::InvocationSource::kTabContextMenu);
    options.target = Target(*tab_1, NewConversation());
    options.tab_sharing =
        TabSharingOptions({tab_1->GetHandle()}, GlicPinTrigger::kContextMenu);
    coordinator().Invoke(std::move(options));
  }
  glic::GlicInstance* instance = coordinator().GetInstanceForTab(tab_1);
  ASSERT_TRUE(instance);

  // Pin tab 2 to the instance
  {
    GlicInvokeOptions options(mojom::InvocationSource::kTabContextMenu);
    options.target = Target(*tab_2, instance->id());
    options.tab_sharing =
        TabSharingOptions({tab_2->GetHandle()}, GlicPinTrigger::kContextMenu);
    options.supersede_if_in_progress = true;
    coordinator().Invoke(std::move(options));
  }

  ASSERT_EQ(coordinator().GetInstanceForTab(tab_1),
            coordinator().GetInstanceForTab(tab_2));

  {
    auto conversation_info = glic::mojom::ConversationInfo::New();
    conversation_info->conversation_id = "test_conversation_id";
    static_cast<glic::GlicInstanceImpl*>(instance)->RegisterConversation(
        std::move(conversation_info), base::DoNothing());
  }

  tab_list_a->ActivateTab(tab_1->GetHandle());
  tab_list_a->ActivateTab(tab_2->GetHandle());
  tab_list_a->ActivateTab(tab_3->GetHandle());

  EXPECT_EQ(tab_list_a->GetActiveTab(), tab_3);

  glic::GlicInstanceCoordinator::ActivateTabResult cxx_result =
      coordinator().ActivateTabWithConversation("test_conversation_id");
  EXPECT_EQ(cxx_result,
            glic::GlicInstanceCoordinator::ActivateTabResult::kSuccess);

  EXPECT_EQ(tab_list_a->GetActiveTab(), tab_2);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace glic
