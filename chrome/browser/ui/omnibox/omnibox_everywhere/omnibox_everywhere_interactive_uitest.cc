// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <vector>

#include "base/check_deref.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_aim_eligibility_service.h"
#include "chrome/browser/background/omnibox_everywhere/omnibox_everywhere_background_mode_manager.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/prefs/session_startup_pref.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/sessions/session_restore.h"
#include "chrome/browser/status_icons/status_tray.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_context_menu_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_ui_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_widget_delegate.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/profiles/profile_picker.h"
#include "chrome/browser/ui/startup/startup_browser_creator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/mojom/omnibox_everywhere.mojom.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/contextual_search/pref_names.h"
#include "components/keep_alive_registry/keep_alive_registry.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/permissions/permission_request_manager.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/page/draggable_region.mojom.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ozone_buildflags.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/test/ui_controls.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/display/screen.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/menu/menu_config.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/interaction/interactive_views_test.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_client_view.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/browser/view_type_utils.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"
#include "media/base/media_switches.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/base_paths_win.h"
#include "base/files/scoped_temp_dir.h"
#include "base/test/scoped_path_override.h"
#endif

namespace omnibox_everywhere {

namespace {

OmniboxEverywhereController* GetController() {
  return g_browser_process->GetFeatures()->omnibox_everywhere_controller();
}

OmniboxEverywhereUIManager* GetUIManager() {
  return GetController()->ui_manager();
}

}  // namespace

class OmniboxEverywhereBrowserTest : public InteractiveBrowserTest {
 public:
  OmniboxEverywhereBrowserTest() {
#if BUILDFLAG(IS_MAC)
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{omnibox::kOmniboxEverywhere},
        /*disabled_features=*/{kOmniboxEverywhereNativeScreenPicker,
                               media::kUseSCContentSharingPicker});
#else
    feature_list_.InitAndEnableFeature(omnibox::kOmniboxEverywhere);
#endif
  }
  ~OmniboxEverywhereBrowserTest() override = default;

  void SetUp() override {
#if BUILDFLAG(IS_WIN)
    ASSERT_TRUE(temp_start_menu_dir_.CreateUniqueTempDir());
    start_menu_override_.emplace(base::DIR_START_MENU,
                                 temp_start_menu_dir_.GetPath());
    taskbar_pins_override_.emplace(base::DIR_TASKBAR_PINS);
    implicit_app_shortcuts_override_.emplace(base::DIR_IMPLICIT_APP_SHORTCUTS);
#endif
    InteractiveBrowserTest::SetUp();
  }

  void TearDownOnMainThread() override {
    // If Chrome was launched without a browser window (e.g. via
    // --omnibox-everywhere) or all browser windows closed while background mode
    // was enabled, trigger a clean shutdown while the message loop is still
    // running so keep-alives are released before
    // BrowserProcessImpl::StartTearDown.
    if (GlobalBrowserCollection::GetInstance()->IsEmpty() &&
        !browser_shutdown::IsTryingToQuit()) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&chrome::CloseAllBrowsersAndQuit));
    }
    InteractiveBrowserTest::TearDownOnMainThread();
  }

  // Simulates triggering the global hotkey to show or dismiss the Omnibox
  // Everywhere widget.
  auto InvokeViaHotkey() {
    return Do([]() {
      OmniboxEverywhereController* controller = GetController();
      controller->OnKeyPressed(
          ui::Accelerator(ui::VKEY_SPACE, ui::EF_ALT_DOWN));
    });
  }

  // Moves the mouse cursor to `offset` relative to the top-left origin (0, 0)
  // of `view`, converting view-local coordinates to absolute screen
  // coordinates.
  auto MoveMouseInView(ElementSpecifier view, gfx::Point offset) {
    return MoveMouseTo(
        view,
        base::BindLambdaForTesting([this, offset](ui::TrackedElement* el) {
          views::View* v = AsView<views::View>(el);
          return views::View::ConvertPointToScreen(v, offset);
        }));
  }

  // Checks whether the Omnibox Everywhere widget exists and matches the
  // `expected_visible` state.
  auto CheckWidgetVisible(bool expected_visible) {
    return CheckResult(
        []() {
          OmniboxEverywhereController* controller = GetController();
          views::Widget* widget = controller->ui_manager()->widget();
          return controller->IsVisible() && widget && widget->IsVisible();
        },
        expected_visible);
  }

  // Waits for the Omnibox Everywhere widget to reach `active` activation state.
  auto WaitForWidgetActiveState(bool active) {
    return Do([active]() {
      OmniboxEverywhereController* controller = GetController();
      if (controller && controller->ui_manager()->widget()) {
        views::test::WaitForWidgetActive(controller->ui_manager()->widget(),
                                         active);
      }
    });
  }

  // Assigns a Kombucha element name to the widget's contents view for element
  // targeting in test steps.
  auto NameOmniboxContentsView(std::string_view name) {
    return NameView(
        name, base::BindOnce([]() -> views::View* {
          OmniboxEverywhereController* controller = GetController();
          return controller->ui_manager()->widget_delegate()->GetContentsView();
        }));
  }

  // Instruments the WebUI WebContents view and waits for the search input
  // element (`cr-searchbox-input`) to render in the DOM.
  auto WaitForOmniboxWebUIReady(ui::ElementIdentifier web_contents_id) {
    DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kSearchInputLoadedEvent);
    StateChange search_input_loaded;
    search_input_loaded.where = {
        "omnibox-everywhere-app",
        "omnibox-everywhere-omnibox",
        "cr-searchbox-input",
    };
    search_input_loaded.event = kSearchInputLoadedEvent;
    return Steps(InstrumentNonTabWebView(
                     web_contents_id, base::BindOnce([]() -> views::View* {
                       OmniboxEverywhereController* controller =
                           GetController();
                       return controller->ui_manager()
                           ->widget_delegate()
                           ->GetContentsView();
                     })),
                 WaitForStateChange(web_contents_id, search_input_loaded));
  }

  // Waits until the WebUI draggable regions have been received by the browser
  // process and applied to the widget delegate.
  auto WaitForDraggableRegions() {
    return CheckResult(
        []() {
          OmniboxEverywhereController* controller = GetController();
          return base::test::RunUntil([controller]() {
            return controller && controller->ui_manager() &&
                   controller->ui_manager()
                       ->draggable_region_for_testing()
                       .has_value() &&
                   !controller->ui_manager()
                        ->draggable_region_for_testing()
                        ->isEmpty();
          });
        },
        true);
  }

  // Moves the cursor to `query` in `web_contents_id` and waits until the
  // browser's cached draggable region reports `expected_draggable` at that
  // point.
  auto WaitForPointDraggable(ui::ElementIdentifier web_contents_id,
                             const DeepQuery& query,
                             bool expected_draggable) {
    return Steps(
        MoveMouseTo(web_contents_id, query),
        CheckResult(
            [expected_draggable]() {
              OmniboxEverywhereController* controller = GetController();
              views::View* contents_view = controller->ui_manager()
                                               ->widget_delegate()
                                               ->GetContentsView();
              gfx::Point point_in_contents =
                  display::Screen::Get()->GetCursorScreenPoint();
              views::View::ConvertPointFromScreen(contents_view,
                                                  &point_in_contents);
              return base::test::RunUntil(
                  [controller, point_in_contents, expected_draggable]() {
                    return controller && controller->ui_manager() &&
                           controller->ui_manager()->IsPointInDraggableRegion(
                               point_in_contents) == expected_draggable;
                  });
            },
            true));
  }

  // Dismisses the widget with the hotkey: hides it in the ephemeral model, and
  // demotes (deactivates) it in the persistent model.
  auto DismissViaHotkey() {
    if (prefs::IsEphemeralModelEnabled()) {
      return Steps(InvokeViaHotkey(), CheckWidgetVisible(false));
    }
    return Steps(InvokeViaHotkey(), CheckWidgetVisible(true),
                 WaitForWidgetActiveState(false));
  }

  // Simulates dragging the mouse from `start_point` to `end_point` within
  // `view`. Crosses the drag threshold to ensure window drag handlers are
  // triggered.
  auto DragMouseInView(ElementSpecifier view,
                       gfx::Point start_point,
                       gfx::Point end_point) {
    const gfx::Point threshold_point = start_point + gfx::Vector2d(15, 15);
    return Steps(MoveMouseInView(view, start_point),
                 InSameContext(ClickMouse(ui_controls::LEFT, /*release=*/false),
                               MoveMouseInView(view, threshold_point),
                               MoveMouseInView(view, end_point),
                               ReleaseMouse(ui_controls::LEFT)));
  }

  // Tests that OpenUrl creates a browser window when no other browsers are
  // open, and updates widget visibility according to `ephemeral` mode.
  void TestOpenUrlCreatesBrowserWhenNoBrowsers(bool ephemeral) {
    Profile* profile = browser()->GetProfile();
    set_exit_when_last_browser_closes(false);

    auto* controller = GetController();
    ASSERT_TRUE(controller);

    // Show the Omnibox Everywhere widget.
    controller->OnInvoke(InvocationSource::kGlobalHotkey, profile);
    EXPECT_TRUE(controller->IsVisible());

    // Close the existing browser window so 0 browser windows exist.
    CloseBrowserSynchronously(browser());
    EXPECT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());
    EXPECT_TRUE(controller->IsVisible());

    // Trigger OpenUrl from the Omnibox Everywhere service.
    auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile);
    ASSERT_TRUE(service);
    service->OpenUrl(GURL("chrome://version/"),
                     ui::mojom::WindowOpenDisposition::kCurrentTab,
                     ui::PAGE_TRANSITION_TYPED);

    // Verify that a new browser window was created.
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
    if (ephemeral) {
      // In ephemeral mode, the popup widget is closed.
      EXPECT_FALSE(controller->IsVisible());
    } else {
      // In persistent mode, the popup widget remains visible and is demoted.
      EXPECT_TRUE(controller->IsVisible());
      EXPECT_FALSE(controller->ui_manager()->IsActive());
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
#if BUILDFLAG(IS_WIN)
  base::ScopedTempDir temp_start_menu_dir_;
  std::optional<base::ScopedPathOverride> start_menu_override_;
  std::optional<base::ScopedPathOverride> taskbar_pins_override_;
  std::optional<base::ScopedPathOverride> implicit_app_shortcuts_override_;
#endif
};

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest, ShowAndCloseWidget) {
  OmniboxEverywhereUIManager ui_manager;

  EXPECT_FALSE(ui_manager.widget());

  // Show the widget.
  ui_manager.ShowForProfile(browser()->GetProfile(),
                            browser()->GetWindow()->GetNativeWindow());

  views::Widget* widget = ui_manager.widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  // Check the widget delegate and its properties.
  views::WidgetDelegate* delegate = widget->widget_delegate();
  ASSERT_TRUE(delegate);
  EXPECT_TRUE(delegate->CanActivate());
  EXPECT_FALSE(delegate->CanMaximize());
  EXPECT_EQ(!omnibox_everywhere::prefs::IsEphemeralModelEnabled(),
            delegate->CanMinimize());
  EXPECT_FALSE(delegate->CanResize());

  // Close (hide) the widget.
  ui_manager.Close();
  EXPECT_FALSE(widget->IsVisible());
  EXPECT_TRUE(ui_manager.widget());

  // Shutdown destroys the widget.
  ui_manager.Shutdown();
  EXPECT_FALSE(ui_manager.widget());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest, FocusAndActivationState) {
  OmniboxEverywhereUIManager ui_manager;

  ui_manager.ShowForProfile(browser()->GetProfile(),
                            browser()->GetWindow()->GetNativeWindow());
  views::Widget* widget = ui_manager.widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  views::test::WaitForWidgetActive(widget, true);
  EXPECT_TRUE(widget->IsActive());

  ui_manager.Close();
  EXPECT_FALSE(widget->IsVisible());
  ui_manager.Shutdown();
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       SynthesizesMouseEventOnMenuClosed) {
  OmniboxEverywhereUIManager ui_manager;

  ui_manager.ShowForProfile(browser()->GetProfile(),
                            browser()->GetWindow()->GetNativeWindow());
  views::Widget* widget = ui_manager.widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  ASSERT_TRUE(ui_manager.contents_wrapper_for_testing());
  content::WebContents* web_contents =
      ui_manager.contents_wrapper_for_testing()->web_contents();
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));

  auto* rwh = web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);

  ASSERT_TRUE(web_contents->GetWebUI());
  auto* controller =
      web_contents->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
  ASSERT_TRUE(controller);

  // 1. Verify OnContextMenuClosed forwards a synthetic mouse event to the host.
  {
    content::RenderWidgetHostMouseEventMonitor monitor(rwh);
    controller->OnContextMenuClosed();
    EXPECT_TRUE(monitor.EventWasReceived());
    EXPECT_TRUE(
        monitor.event().GetType() == blink::WebInputEvent::Type::kMouseMove ||
        monitor.event().GetType() == blink::WebInputEvent::Type::kMouseLeave);
  }

  // 2. Verify OnScreenshotMenuClosed forwards a synthetic mouse event to the
  // host.
  {
    content::RenderWidgetHostMouseEventMonitor monitor(rwh);
    controller->OnScreenshotMenuClosed();
    EXPECT_TRUE(monitor.EventWasReceived());
    EXPECT_TRUE(
        monitor.event().GetType() == blink::WebInputEvent::Type::kMouseMove ||
        monitor.event().GetType() == blink::WebInputEvent::Type::kMouseLeave);
  }

  ui_manager.Close();
  ui_manager.Shutdown();
}

class OmniboxEverywhereEphemeralBrowserTest
    : public OmniboxEverywhereBrowserTest {
 public:
  void SetUpOnMainThread() override {
    OmniboxEverywhereBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        prefs::kOmniboxEverywhereEphemeralModel, true);
  }
};

namespace {

class EligibleAimEligibilityService : public ChromeAimEligibilityService {
 public:
  explicit EligibleAimEligibilityService(PrefService& pref_service)
      : ChromeAimEligibilityService(pref_service,
                                    /*template_url_service=*/nullptr,
                                    /*url_loader_factory=*/nullptr,
                                    /*identity_manager=*/nullptr,
                                    /*configuration=*/{}) {}

  variations::VariationsService* GetVariationsService() const override {
    return nullptr;
  }
  bool IsAimEligible() const override { return true; }
  bool IsFuseboxEligible() const override { return true; }
  bool IsAimAllowedByDse() const override { return true; }
  // Provide an explicit SearchboxConfig so InputStateModel populates
  // allowed_input_types even on Google-branded builds where
  // fieldtrial_testing_config.json is disabled.
  const omnibox::SearchboxConfig* GetSearchboxConfig() const override {
    static const base::NoDestructor<omnibox::SearchboxConfig> kConfig([]() {
      omnibox::SearchboxConfig config;
      config.mutable_rule_set();
      config.add_input_type_configs()->set_input_type(
          omnibox::INPUT_TYPE_LENS_IMAGE);
      config.add_input_type_configs()->set_input_type(
          omnibox::INPUT_TYPE_LENS_FILE);
      config.add_input_type_configs()->set_input_type(
          omnibox::INPUT_TYPE_BROWSER_TAB);
      return config;
    }());
    return kConfig.get();
  }
};

class MockOmniboxEverywherePage : public mojom::Page {
 public:
  mojo::PendingRemote<mojom::Page> BindAndGetRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }
  void FlushForTesting() { receiver_.FlushForTesting(); }

  MOCK_METHOD(void, OnContextMenuClosed, (), (override));
  MOCK_METHOD(void, OnOverflowMenuClosed, (), (override));
  MOCK_METHOD(void,
              OpenComposebox,
              (mojom::ComposeboxInitialStatePtr initial_state),
              (override));
  MOCK_METHOD(void, OnContextUploadCancelled, (), (override));
  MOCK_METHOD(void, FocusInput, (), (override));
  MOCK_METHOD(void, OnDemoted, (), (override));
  MOCK_METHOD(void,
              UpdateOtherEligibleProfilesForSwitch,
              (std::vector<mojom::OtherEligibleProfileInfoPtr> profiles),
              (override));

 private:
  mojo::Receiver<mojom::Page> receiver_{this};
};

}  // namespace

// Runs Omnibox Everywhere in ephemeral mode with AI Mode eligible (bots are
// ineligible by default).
class OmniboxEverywhereAimEligibleBrowserTest
    : public OmniboxEverywhereEphemeralBrowserTest {
 public:
  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    OmniboxEverywhereEphemeralBrowserTest::SetUpBrowserContextKeyedServices(
        context);
    AimEligibilityServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindOnce([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
          return std::make_unique<EligibleAimEligibilityService>(
              CHECK_DEREF(Profile::FromBrowserContext(context)->GetPrefs()));
        }));
  }
};

// When the context menu has no items (empty SearchboxConfig with content
// sharing disabled), `ShowContextActionMenu()` skips running the empty menu and
// notifies the page that the menu closed.
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereAimEligibleBrowserTest,
                       EmptyContextActionMenuDoesNotShow) {
  browser()->GetProfile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  testing::NiceMock<MockOmniboxEverywherePage> mock_page;
  mojo::Remote<mojom::PageHandler> page_handler_remote;

  OmniboxEverywhereUIManager ui_manager;
  ui_manager.ShowForProfile(browser()->GetProfile(),
                            browser()->GetWindow()->GetNativeWindow());
  views::Widget* widget = ui_manager.widget();
  ASSERT_TRUE(widget);
  EXPECT_TRUE(widget->IsVisible());

  ASSERT_TRUE(ui_manager.contents_wrapper_for_testing());
  content::WebContents* web_contents =
      ui_manager.contents_wrapper_for_testing()->web_contents();
  ASSERT_TRUE(web_contents);
  ASSERT_TRUE(content::WaitForLoadStop(web_contents));
  ASSERT_TRUE(web_contents->GetWebUI());
  auto* controller =
      web_contents->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
  ASSERT_TRUE(controller);
  ASSERT_FALSE(controller->file_selector_for_testing());

  static_cast<mojom::PageHandlerFactory*>(controller)
      ->CreatePageHandler(mock_page.BindAndGetRemote(),
                          page_handler_remote.BindNewPipeAndPassReceiver());
  EXPECT_CALL(mock_page, OnContextMenuClosed()).Times(1);

  controller->ShowContextActionMenu(gfx::Rect(10, 10, 20, 20));
  mock_page.FlushForTesting();
  EXPECT_TRUE(controller->file_selector_for_testing());
  EXPECT_EQ(views::MenuController::GetActiveInstance(), nullptr);

  ui_manager.Close();
  ui_manager.Shutdown();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ShowAndDismissViaHotkey DISABLED_ShowAndDismissViaHotkey
#else
#define MAYBE_ShowAndDismissViaHotkey ShowAndDismissViaHotkey
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       MAYBE_ShowAndDismissViaHotkey) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  EXPECT_FALSE(controller->IsVisible());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  RunTestSequence(InvokeViaHotkey(), CheckWidgetVisible(true),
                  WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
                  InvokeViaHotkey(), CheckWidgetVisible(false));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_CopyPasteSupportInQueryBox DISABLED_CopyPasteSupportInQueryBox
#else
#define MAYBE_CopyPasteSupportInQueryBox CopyPasteSupportInQueryBox
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       MAYBE_CopyPasteSupportInQueryBox) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);
  const DeepQuery kSearchInputElement = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "cr-searchbox-input",
      "#input",
  };

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      // Enter initial text into search input and verify.
      ExecuteJsAt(kOmniboxWebContentsId, kSearchInputElement,
                  "el => { el.focus(); el.value = 'initial query'; "
                  "el.dispatchEvent(new "
                  "Event('input', {bubbles: true})); }"),
      CheckJsResultAt(kOmniboxWebContentsId, kSearchInputElement,
                      "el => el.value", "initial query"),
      // Simulate paste into the query input element.
      ExecuteJsAt(
          kOmniboxWebContentsId, kSearchInputElement,
          "el => { "
          "  el.focus(); "
          "  el.select(); "
          "  const dataTransfer = new DataTransfer(); "
          "  dataTransfer.setData('text/plain', 'pasted search query'); "
          "  const pasteEvent = new ClipboardEvent('paste', { "
          "    clipboardData: dataTransfer, "
          "    bubbles: true, "
          "    cancelable: true "
          "  }); "
          "  el.dispatchEvent(pasteEvent); "
          "  if (!pasteEvent.defaultPrevented) { "
          "    el.value = 'pasted search query'; "
          "    el.dispatchEvent(new Event('input', {bubbles: true})); "
          "  } "
          "}"),
      // Verify query box value has updated to the pasted text.
      CheckJsResultAt(kOmniboxWebContentsId, kSearchInputElement,
                      "el => el.value", "pasted search query"),
      InvokeViaHotkey(), CheckWidgetVisible(false));
}

class OmniboxEverywherePersistentBrowserTest
    : public OmniboxEverywhereBrowserTest {
 public:
  void SetUpOnMainThread() override {
    OmniboxEverywhereBrowserTest::SetUpOnMainThread();
    g_browser_process->local_state()->SetBoolean(
        prefs::kOmniboxEverywhereEphemeralModel, false);
  }
};

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_IgnoreDragToMoveInNoDragRegion IgnoreDragToMoveInNoDragRegion
#else
#define MAYBE_IgnoreDragToMoveInNoDragRegion \
  DISABLED_IgnoreDragToMoveInNoDragRegion
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_IgnoreDragToMoveInNoDragRegion) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP()
        << "Window drag is not supported under Wayland test compositor.";
  }
#endif

  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  gfx::Point initial_origin;
  gfx::Point drag_target;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const DeepQuery kSearchInputElement = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "cr-searchbox-input",
      "#input",
  };

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      // Empty input is draggable; typing text must turn it non-draggable so
      // pointer drags select text instead of moving the window.
      ExecuteJsAt(kOmniboxWebContentsId, kSearchInputElement,
                  "el => { el.focus(); el.value = 'query'; "
                  "el.dispatchEvent(new Event('input', {bubbles: true})); }"),
      WaitForPointDraggable(kOmniboxWebContentsId, kSearchInputElement, false),
      Do([&]() {
        initial_origin = controller->ui_manager()
                             ->widget()
                             ->GetWindowBoundsInScreen()
                             .origin();
        drag_target = display::Screen::Get()->GetCursorScreenPoint() +
                      gfx::Vector2d(50, 0);
      }),
      // Drag horizontally within the non-draggable search input element.
      InSameContextAs(kOmniboxWebContentsId,
                      ClickMouse(ui_controls::LEFT, /*release=*/false),
                      MoveMouseTo(std::ref(drag_target)),
                      ReleaseMouse(ui_controls::LEFT)),
      Check([&]() {
        views::Widget* widget = controller->ui_manager()->widget();
        return widget->GetWindowBoundsInScreen().origin() == initial_origin;
      }),
      DismissViaHotkey());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_DragToMoveWindowFromEmptySearchInput \
  DragToMoveWindowFromEmptySearchInput
#else
#define MAYBE_DragToMoveWindowFromEmptySearchInput \
  DISABLED_DragToMoveWindowFromEmptySearchInput
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_DragToMoveWindowFromEmptySearchInput) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  gfx::Point initial_origin;
  gfx::Point threshold_target;
  gfx::Point drag_target;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const DeepQuery kSearchInputElement = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "cr-searchbox-input",
      "#input",
  };
  const DeepQuery kOmniboxElement = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
  };

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      WaitForPointDraggable(kOmniboxWebContentsId, kSearchInputElement, true),
      Do([&]() {
        initial_origin = controller->ui_manager()
                             ->widget()
                             ->GetWindowBoundsInScreen()
                             .origin();
        const gfx::Point start = display::Screen::Get()->GetCursorScreenPoint();
        threshold_target = start + gfx::Vector2d(15, 0);
        drag_target = start + gfx::Vector2d(50, 0);
      }),
      // Cross the drag threshold first, so the move loop sees the rest of the
      // drag.
      InSameContextAs(kOmniboxWebContentsId,
                      ClickMouse(ui_controls::LEFT, /*release=*/false),
                      MoveMouseTo(std::ref(threshold_target)),
                      MoveMouseTo(std::ref(drag_target)),
                      ReleaseMouse(ui_controls::LEFT)),
      Check([&]() {
        views::Widget* widget = controller->ui_manager()->widget();
        return widget->GetWindowBoundsInScreen().origin() != initial_origin;
      }),
      // Dragging from empty input must not open zero-suggest dropdown.
      CheckJsResultAt(kOmniboxWebContentsId, kOmniboxElement,
                      "el => el.dropdownIsVisible", false),
      DismissViaHotkey());
}

// A click on the empty, draggable search input is held in the browser until
// release, then still reaches the page and focuses the input.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_ClickFocusesEmptySearchInput ClickFocusesEmptySearchInput
#else
#define MAYBE_ClickFocusesEmptySearchInput DISABLED_ClickFocusesEmptySearchInput
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_ClickFocusesEmptySearchInput) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  gfx::Point initial_origin;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const DeepQuery kSearchInputElement = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "cr-searchbox-input",
      "#input",
  };

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      // Blur the input and record whether the next click focuses it.
      ExecuteJsAt(
          kOmniboxWebContentsId, kSearchInputElement,
          "el => { el.blur(); window.clickFocusedInput = new Promise("
          "    resolve => el.addEventListener('click', "
          "        () => resolve(el.getRootNode().activeElement === el),"
          "        {once: true})); }"),
      WaitForPointDraggable(kOmniboxWebContentsId, kSearchInputElement, true),
      Do([&]() {
        initial_origin = controller->ui_manager()
                             ->widget()
                             ->GetWindowBoundsInScreen()
                             .origin();
      }),
      InSameContextAs(kOmniboxWebContentsId, ClickMouse(ui_controls::LEFT)),
      CheckJsResultAt(kOmniboxWebContentsId, kSearchInputElement,
                      "el => window.clickFocusedInput", true),
      Check([&]() {
        return controller->ui_manager()
                   ->widget()
                   ->GetWindowBoundsInScreen()
                   .origin() == initial_origin;
      }),
      DismissViaHotkey());
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_DragToMoveWindowInDraggableRegion \
  DragToMoveWindowInDraggableRegion
#else
#define MAYBE_DragToMoveWindowInDraggableRegion \
  DISABLED_DragToMoveWindowInDraggableRegion
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_DragToMoveWindowInDraggableRegion) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP()
        << "Window drag is not supported under Wayland test compositor.";
  }
#endif

  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  gfx::Point initial_origin;
  const char kContentsView[] = "OmniboxContentsView";
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      WaitForDraggableRegions(), Do([&]() {
        initial_origin = controller->ui_manager()
                             ->widget()
                             ->GetWindowBoundsInScreen()
                             .origin();
      }),
      NameOmniboxContentsView(kContentsView),
      DragMouseInView(kContentsView, gfx::Point(10, 5), gfx::Point(110, 5)),
      Check([&]() {
        views::Widget* widget = controller->ui_manager()->widget();
        return widget->GetWindowBoundsInScreen().origin() != initial_origin;
      }),
      DismissViaHotkey());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest, VoicePermissionState) {
  OmniboxEverywhereUIManager ui_manager;
  ui_manager.ShowForProfile(browser()->GetProfile(),
                            browser()->GetWindow()->GetNativeWindow());

  ASSERT_TRUE(ui_manager.contents_wrapper_for_testing());
  content::WebContents* contents =
      ui_manager.contents_wrapper_for_testing()->web_contents();
  ASSERT_TRUE(contents);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  EXPECT_EQ(extensions::GetViewType(contents),
            extensions::mojom::ViewType::kComponent);
#endif
  EXPECT_TRUE(permissions::PermissionRequestManager::FromWebContents(contents));

  ui_manager.Close();
  EXPECT_FALSE(ui_manager.widget()->IsVisible());
  ui_manager.Shutdown();
  EXPECT_FALSE(ui_manager.widget());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       BindsProductionHandlersOnlyInPopup) {
  GetController()->OnInvoke(InvocationSource::kGlobalHotkey,
                            browser()->GetProfile());
  content::WebContents* popup_contents = GetUIManager()->web_contents();
  ASSERT_TRUE(popup_contents);
  ASSERT_TRUE(content::WaitForLoadStop(popup_contents));
  ASSERT_TRUE(popup_contents->GetWebUI());
  auto* popup_ui =
      popup_contents->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
  ASSERT_TRUE(popup_ui);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return popup_ui->omnibox_handler() != nullptr; }));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUIOmniboxEverywhereURL)));
  content::WebContents* tab_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(tab_contents->GetWebUI());
  auto* tab_ui =
      tab_contents->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
  ASSERT_TRUE(tab_ui);

  mojo::Remote<composebox::mojom::PageHandlerFactory> composebox_factory;
  tab_ui->BindInterface(composebox_factory.BindNewPipeAndPassReceiver());
  composebox_factory.FlushForTesting();
  EXPECT_FALSE(composebox_factory.is_connected());

  mojo::Remote<searchbox::mojom::PageHandlerFactory> searchbox_factory;
  tab_ui->BindInterface(tab_contents->GetPrimaryMainFrame(),
                        searchbox_factory.BindNewPipeAndPassReceiver());
  searchbox_factory.FlushForTesting();
  EXPECT_FALSE(searchbox_factory.is_connected());

  mojo::Remote<omnibox_everywhere::mojom::PageHandlerFactory> page_factory;
  tab_ui->BindInterface(page_factory.BindNewPipeAndPassReceiver());
  page_factory.FlushForTesting();
  EXPECT_FALSE(page_factory.is_connected());
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_RetainPositionOnReinvoke DISABLED_RetainPositionOnReinvoke
#else
#define MAYBE_RetainPositionOnReinvoke RetainPositionOnReinvoke
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       MAYBE_RetainPositionOnReinvoke) {
#if BUILDFLAG(IS_OZONE)
  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    GTEST_SKIP()
        << "Window drag is not supported under Wayland test compositor.";
  }
#endif

  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  gfx::Point dragged_origin;
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const char kContentsView[] = "OmniboxContentsView";
  auto reposition_step = Steps(
      WaitForDraggableRegions(), NameOmniboxContentsView(kContentsView),
      DragMouseInView(kContentsView, gfx::Point(10, 5), gfx::Point(110, 5)),
      Do([&]() {
        dragged_origin = controller->ui_manager()
                             ->widget()
                             ->GetWindowBoundsInScreen()
                             .origin();
      }));

  RunTestSequence(InvokeViaHotkey(), CheckWidgetVisible(true),
                  WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
                  std::move(reposition_step),
                  // Dismiss via hotkey.
                  InvokeViaHotkey(), CheckWidgetVisible(false),
                  // Re-invoke via hotkey.
                  InvokeViaHotkey(), CheckWidgetVisible(true), Check([&]() {
                    return controller->ui_manager()
                               ->widget()
                               ->GetWindowBoundsInScreen()
                               .origin() == dragged_origin;
                  }),
                  InvokeViaHotkey(), CheckWidgetVisible(false));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_RetainInputTextOnReinvoke DISABLED_RetainInputTextOnReinvoke
#else
#define MAYBE_RetainInputTextOnReinvoke RetainInputTextOnReinvoke
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       MAYBE_RetainInputTextOnReinvoke) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const DeepQuery kSearchInputQuery{
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "cr-searchbox-input",
  };
  const DeepQuery kInputElementQuery{
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "cr-searchbox-input",
      "#input",
  };

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      ExecuteJsAt(
          kOmniboxWebContentsId, kSearchInputQuery,
          "el => { "
          "el.setInputText('hello wor'); "
          "el.dispatchEvent(new CustomEvent('searchbox-input-text-updated', "
          "{ detail: { value: 'hello wor', isComposing: false }, bubbles: "
          "true, composed: true })); }"),
      // Dismiss via hotkey.
      InvokeViaHotkey(), CheckWidgetVisible(false),
      // Re-invoke via hotkey.
      InvokeViaHotkey(), CheckWidgetVisible(true),
      CheckJsResultAt(kOmniboxWebContentsId, kInputElementQuery,
                      "el => el.value", "hello wor"),
      InvokeViaHotkey(), CheckWidgetVisible(false));
}

#if BUILDFLAG(IS_WIN)
#define MAYBE_ShowAndDemoteViaHotkey ShowAndDemoteViaHotkey
#else
#define MAYBE_ShowAndDemoteViaHotkey DISABLED_ShowAndDemoteViaHotkey
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywherePersistentBrowserTest,
                       MAYBE_ShowAndDemoteViaHotkey) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  EXPECT_FALSE(controller->IsVisible());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  RunTestSequence(
      // First hotkey press: Shows widget and activates.
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      // Second hotkey press: Demotes widget (remains visible, but inactive).
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(false),
      // Third hotkey press: Re-activates widget.
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywherePersistentBrowserTest,
                       DemoteOnQuerySubmitInPersistentMode) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  EXPECT_FALSE(controller->IsVisible());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  RunTestSequence(
      // Show widget and activate.
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      // Submit query via OmniboxEverywhereService.
      Do([this]() {
        auto* service = OmniboxEverywhereServiceFactory::GetForProfile(
            browser()->GetProfile());
        ASSERT_TRUE(service);
        service->OpenUrl(GURL("https://www.google.com/search?q=test"),
                         ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                         ui::PAGE_TRANSITION_GENERATED);
      }),
      // In persistent mode, submitting a query should demote the widget
      // (remains visible, but deactivated).
      CheckWidgetVisible(true), WaitForWidgetActiveState(false));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       CloseOnQuerySubmitInEphemeralMode) {
  OmniboxEverywhereController* controller = GetController();
  ASSERT_TRUE(controller);

  EXPECT_FALSE(controller->IsVisible());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  RunTestSequence(
      // Show widget and activate.
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      // Submit query via OmniboxEverywhereService.
      Do([this]() {
        auto* service = OmniboxEverywhereServiceFactory::GetForProfile(
            browser()->GetProfile());
        ASSERT_TRUE(service);
        service->OpenUrl(GURL("https://www.google.com/search?q=test"),
                         ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                         ui::PAGE_TRANSITION_GENERATED);
      }),
      // In ephemeral mode, submitting a query should close the widget.
      CheckWidgetVisible(false));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_StatusIconLifecycle DISABLED_StatusIconLifecycle_
#else
#define MAYBE_StatusIconLifecycle StatusIconLifecycle
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_StatusIconLifecycle) {
  StatusTray* status_tray = g_browser_process->status_tray();
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);

  if (!status_tray) {
    GTEST_SKIP() << "StatusTray is not supported on this platform.";
  }

  // Initially enabled pref is true, status icon should exist.
  EXPECT_TRUE(status_tray->HasStatusIconOfTypeForTesting(
      StatusTray::OMNIBOX_EVERYWHERE_ICON));

  // Disable enabled pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereEnabled, false);
  EXPECT_FALSE(status_tray->HasStatusIconOfTypeForTesting(
      StatusTray::OMNIBOX_EVERYWHERE_ICON));

  // Re-enable enabled pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereEnabled, true);
  EXPECT_TRUE(status_tray->HasStatusIconOfTypeForTesting(
      StatusTray::OMNIBOX_EVERYWHERE_ICON));

  // Background mode pref should not affect the status icon.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, false);
  EXPECT_TRUE(status_tray->HasStatusIconOfTypeForTesting(
      StatusTray::OMNIBOX_EVERYWHERE_ICON));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest, BackgroundModeKeepAlive) {
  Profile* profile = browser()->GetProfile();
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  KeepAliveRegistry* keep_alive_registry = KeepAliveRegistry::GetInstance();
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(profile_manager);
  ASSERT_TRUE(keep_alive_registry);
  ASSERT_TRUE(local_state);

  // Background mode should initially be disabled.
  EXPECT_FALSE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kOmniboxEverywhere));

  // Enable background mode pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);

  // Verify both ScopedProfileKeepAlive and ScopedKeepAlive are held.
  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kOmniboxEverywhere));
  EXPECT_TRUE(keep_alive_registry->IsKeepingAlive());
  EXPECT_TRUE(keep_alive_registry->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE));

  // Disable background mode pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, false);

  // Wait until ScopedProfileKeepAlive is released on UI thread.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !profile_manager->HasKeepAliveForTesting(
        profile, ProfileKeepAliveOrigin::kOmniboxEverywhere);
  }));

  // Re-enable background mode pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);
  EXPECT_TRUE(profile_manager->HasKeepAliveForTesting(
      profile, ProfileKeepAliveOrigin::kOmniboxEverywhere));

  // Disabling the main enabled pref resets everything, including keep-alives.
  local_state->SetBoolean(prefs::kOmniboxEverywhereEnabled, false);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return !profile_manager->HasKeepAliveForTesting(
        profile, ProfileKeepAliveOrigin::kOmniboxEverywhere);
  }));

  // Clean up prefs.
  local_state->SetBoolean(prefs::kOmniboxEverywhereEnabled, true);
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, false);
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_StatusIconContextMenuOpensSearchSettings \
  DISABLED_StatusIconContextMenuOpensSearchSettings
#else
#define MAYBE_StatusIconContextMenuOpensSearchSettings \
  StatusIconContextMenuOpensSearchSettings
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_StatusIconContextMenuOpensSearchSettings) {
  StatusTray* status_tray = g_browser_process->status_tray();
  if (!status_tray) {
    GTEST_SKIP() << "StatusTray is not supported on this platform.";
  }

  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Enable background mode so background_mode_manager is active.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);
  ASSERT_TRUE(controller->background_mode_manager());

  auto* delegate = static_cast<StatusIconMenuModel::Delegate*>(
      controller->background_mode_manager());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInitialTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSettingsTab);

  RunTestSequence(
      InstrumentTab(kInitialTab),
      NavigateWebContents(kInitialTab, GURL(chrome::kChromeUIVersionURL)),
      InstrumentNextTab(kSettingsTab, AnyBrowser()), Do([delegate]() {
        delegate->ExecuteCommand(
            IDC_OMNIBOX_EVERYWHERE_STATUS_ICON_MENU_SETTINGS, 0);
      }),
      WaitForWebContentsReady(kSettingsTab,
                              chrome::GetSettingsUrl(chrome::kSearchSubPage)),
      CheckResult([this] { return browser()->tab_strip_model()->count(); }, 2,
                  "CheckTabCount"));

  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, false);
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_StatusIconContextMenuOpensCustomizeKeyboardShortcut \
  DISABLED_StatusIconContextMenuOpensCustomizeKeyboardShortcut
#else
#define MAYBE_StatusIconContextMenuOpensCustomizeKeyboardShortcut \
  StatusIconContextMenuOpensCustomizeKeyboardShortcut
#endif
IN_PROC_BROWSER_TEST_F(
    OmniboxEverywhereBrowserTest,
    MAYBE_StatusIconContextMenuOpensCustomizeKeyboardShortcut) {
  StatusTray* status_tray = g_browser_process->status_tray();
  if (!status_tray) {
    GTEST_SKIP() << "StatusTray is not supported on this platform.";
  }

  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Enable background mode so background_mode_manager is active.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);
  ASSERT_TRUE(controller->background_mode_manager());

  auto* delegate = static_cast<StatusIconMenuModel::Delegate*>(
      controller->background_mode_manager());

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kInitialTab);
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kSettingsTab);

  RunTestSequence(
      InstrumentTab(kInitialTab),
      NavigateWebContents(kInitialTab, GURL(chrome::kChromeUIVersionURL)),
      InstrumentNextTab(kSettingsTab, AnyBrowser()), Do([delegate]() {
        delegate->ExecuteCommand(
            IDC_OMNIBOX_EVERYWHERE_STATUS_ICON_MENU_CUSTOMIZE_KEYBOARD_SHORTCUT,
            0);
      }),
      WaitForWebContentsReady(kSettingsTab,
                              chrome::GetSettingsUrl(chrome::kSearchSubPage)),
      CheckResult([this] { return browser()->tab_strip_model()->count(); }, 2,
                  "CheckTabCount"));

  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, false);
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_TargetProfileUpdatesOnBrowserActivation \
  DISABLED_TargetProfileUpdatesOnBrowserActivation
#else
#define MAYBE_TargetProfileUpdatesOnBrowserActivation \
  TargetProfileUpdatesOnBrowserActivation
#endif

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_TargetProfileUpdatesOnBrowserActivation) {
  Profile* profile1 = browser()->GetProfile();
  ASSERT_TRUE(profile1);

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Activating the first browser window sets controller's target profile to
  // profile1.
  controller->OnBrowserActivated(browser());
  EXPECT_EQ(profile1, controller->target_profile());

  // Create a secondary profile and browser window.
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  ASSERT_TRUE(profile_manager);
  base::FilePath profile2_path =
      profile_manager->GenerateNextProfileDirectoryPath();
  profiles::testing::CreateProfileSync(profile_manager, profile2_path);
  Profile* profile2 = profile_manager->GetProfile(profile2_path);
  ASSERT_TRUE(profile2);

  BrowserWindowInterface* browser2 = CreateBrowser(profile2);
  ASSERT_TRUE(browser2);

  // Activating browser2 updates controller's target profile to profile2.
  controller->OnBrowserActivated(browser2);
  EXPECT_EQ(profile2, controller->target_profile());

  // Re-activating browser1 updates target profile back to profile1.
  controller->OnBrowserActivated(browser());
  EXPECT_EQ(profile1, controller->target_profile());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       PRE_RestoresTargetProfileAcrossRestart) {
  Profile* profile = browser()->GetProfile();
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(profile);
  ASSERT_TRUE(local_state);

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Set target profile to profile1 in initial session.
  controller->SetTargetProfile(profile);

  // Verify profile1 path was persisted in local state.
  EXPECT_EQ(local_state->GetFilePath(prefs::kLastTargetProfileDir),
            profile->GetPath());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       RestoresTargetProfileAcrossRestart) {
  Profile* profile = browser()->GetProfile();
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(profile);
  ASSERT_TRUE(local_state);

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Verify local state persisted profile1 path across restart.
  EXPECT_EQ(local_state->GetFilePath(prefs::kLastTargetProfileDir),
            profile->GetPath());

  // Verify controller restored profile1 as target profile on startup.
  EXPECT_EQ(profile, controller->target_profile());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       ShutdownWithBackgroundModeEnabled) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);

  set_exit_when_last_browser_closes(false);

  // Enable background mode pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);

  // Close the browser window synchronously first. Since background mode is
  // enabled, this should not shut down the browser process.
  CloseBrowserSynchronously(browser());

  // Post a task to quit the browser once the main message loop starts.
  // This ensures that the quit flow executes while the main RunLoop is running,
  // preventing CHECK failures in BrowserProcessImpl::StartTearDown.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&chrome::CloseAllBrowsersAndQuit));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       ShutdownWithOpenBrowserAndBackgroundModeEnabled) {
  PrefService* local_state = g_browser_process->local_state();

  set_exit_when_last_browser_closes(false);

  // Enable background mode pref.
  local_state->SetBoolean(prefs::kOmniboxEverywhereBackgroundMode, true);

  auto* keep_alive_registry = KeepAliveRegistry::GetInstance();
  ASSERT_TRUE(keep_alive_registry->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE));

  // Quit the browser while a browser window is still open.
  // This exercises BrowserCloseManager::CloseBrowsers(), which must exit
  // background mode and release the keep-alive so the process can terminate.
  ui_test_utils::BrowserDestroyedObserver observer(browser());
  chrome::CloseAllBrowsersAndQuit();
  observer.Wait();

  EXPECT_TRUE(browser_shutdown::IsTryingToQuit());
  EXPECT_TRUE(GlobalBrowserCollection::GetInstance()->IsEmpty());
  EXPECT_FALSE(keep_alive_registry->IsOriginRegistered(
      KeepAliveOrigin::OMNIBOX_EVERYWHERE));
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_OpenUrlCreatesBrowserBeforeClosingPopupWhenNoBrowsers \
  DISABLED_OpenUrlCreatesBrowserBeforeClosingPopupWhenNoBrowsers
#else
#define MAYBE_OpenUrlCreatesBrowserBeforeClosingPopupWhenNoBrowsers \
  OpenUrlCreatesBrowserBeforeClosingPopupWhenNoBrowsers
#endif
IN_PROC_BROWSER_TEST_F(
    OmniboxEverywhereEphemeralBrowserTest,
    MAYBE_OpenUrlCreatesBrowserBeforeClosingPopupWhenNoBrowsers) {
  TestOpenUrlCreatesBrowserWhenNoBrowsers(/*ephemeral=*/true);
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_OpenUrlCreatesBrowserBeforeDemotingPopupWhenNoBrowsers \
  DISABLED_OpenUrlCreatesBrowserBeforeDemotingPopupWhenNoBrowsers
#else
#define MAYBE_OpenUrlCreatesBrowserBeforeDemotingPopupWhenNoBrowsers \
  OpenUrlCreatesBrowserBeforeDemotingPopupWhenNoBrowsers
#endif
IN_PROC_BROWSER_TEST_F(
    OmniboxEverywherePersistentBrowserTest,
    MAYBE_OpenUrlCreatesBrowserBeforeDemotingPopupWhenNoBrowsers) {
  TestOpenUrlCreatesBrowserWhenNoBrowsers(/*ephemeral=*/false);
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       OpenUrlDoesNotTriggerSessionRestoreWhenNoBrowsers) {
  Profile* profile = browser()->GetProfile();
  set_exit_when_last_browser_closes(false);

  // Set startup pref to restore last session.
  SessionStartupPref::SetStartupPref(
      profile, SessionStartupPref(SessionStartupPref::LAST));

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Show the Omnibox Everywhere widget.
  controller->OnInvoke(InvocationSource::kGlobalHotkey, profile);
  EXPECT_TRUE(controller->IsVisible());

  // Close the existing browser window so 0 browser windows exist.
  CloseBrowserSynchronously(browser());
  EXPECT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_TRUE(controller->IsVisible());

  // Trigger OpenUrl from the Omnibox Everywhere service.
  auto* service = OmniboxEverywhereServiceFactory::GetForProfile(profile);
  ASSERT_TRUE(service);
  service->OpenUrl(GURL("chrome://version/"),
                   ui::mojom::WindowOpenDisposition::kCurrentTab,
                   ui::PAGE_TRANSITION_TYPED);

  // Verify that only one browser window was created and session restore was
  // not triggered.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_FALSE(SessionRestore::IsRestoring(profile));
  EXPECT_FALSE(controller->IsVisible());
}

class OmniboxEverywhereCommandLineBrowserTest
    : public OmniboxEverywhereBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    OmniboxEverywhereBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kOmniboxEverywhere);
  }
};

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#define MAYBE_LaunchesWidgetOnStartup LaunchesWidgetOnStartup
#else
#define MAYBE_LaunchesWidgetOnStartup DISABLED_LaunchesWidgetOnStartup
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereCommandLineBrowserTest,
                       MAYBE_LaunchesWidgetOnStartup) {
  auto* controller = GetController();
  ASSERT_TRUE(controller);

  // Verify that the Omnibox Everywhere widget is visible on startup when
  // launched with --omnibox-everywhere.
  EXPECT_TRUE(controller->IsVisible());
  ASSERT_TRUE(controller->target_profile());
  EXPECT_FALSE(controller->target_profile()->IsOffTheRecord());
}

// Provides the SearchFromDesktopEnabled policy through a mock policy provider.
class OmniboxEverywherePolicyBrowserTest : public OmniboxEverywhereBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    OmniboxEverywhereBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  // Sets the SearchFromDesktopEnabled policy to `enabled`.
  void SetSearchFromDesktopPolicy(bool enabled) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kSearchFromDesktopEnabled,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(enabled), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

// Launches with --omnibox-everywhere while SearchFromDesktopEnabled is false,
// like an existing Start Menu or pinned taskbar shortcut would.
class OmniboxEverywhereDisabledByPolicyCommandLineBrowserTest
    : public OmniboxEverywherePolicyBrowserTest {
 public:
  OmniboxEverywhereDisabledByPolicyCommandLineBrowserTest() {
    // Launch with only --omnibox-everywhere, without the about:blank URL that
    // `InProcessBrowserTest` appends by default.
    set_open_about_blank_on_browser_launch(false);
  }

  void SetUpInProcessBrowserTestFixture() override {
    OmniboxEverywherePolicyBrowserTest::SetUpInProcessBrowserTestFixture();
    SetSearchFromDesktopPolicy(false);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    OmniboxEverywherePolicyBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(switches::kOmniboxEverywhere);
  }
};

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereDisabledByPolicyCommandLineBrowserTest,
                       FallsBackToBrowserWindowWhenDisabledByPolicy) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);
  EXPECT_TRUE(
      local_state->IsManagedPreference(prefs::kOmniboxEverywhereEnabled));
  EXPECT_FALSE(local_state->GetBoolean(prefs::kOmniboxEverywhereEnabled));

  auto* controller = GetController();
  ASSERT_TRUE(controller);
  EXPECT_FALSE(controller->IsEnabled());
  EXPECT_FALSE(controller->IsVisible());

  // Launching with --omnibox-everywhere while disabled by policy should fall
  // back to opening a standard browser window instead of silently exiting.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywherePolicyBrowserTest,
                       StartupProfilePickerOnlySkippedWhenEnabled) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);
  local_state->SetInteger(
      ::prefs::kBrowserProfilePickerAvailabilityOnStartup,
      static_cast<int>(ProfilePicker::AvailabilityOnStartup::kForced));

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitch(switches::kOmniboxEverywhere);

  // While enabled, --omnibox-everywhere skips the startup Profile Picker
  // because `OmniboxEverywhereController` picks the profile.
  EXPECT_EQ(StartupProfileMode::kBrowserWindow,
            GetStartupProfilePath(base::FilePath(), command_line,
                                  /*ignore_profile_picker=*/false)
                .mode);

  // While disabled by policy, the switch is ignored and the Profile Picker is
  // shown as for a normal launch.
  SetSearchFromDesktopPolicy(false);
  EXPECT_EQ(StartupProfileMode::kProfilePicker,
            GetStartupProfilePath(base::FilePath(), command_line,
                                  /*ignore_profile_picker=*/false)
                .mode);

  local_state->ClearPref(::prefs::kBrowserProfilePickerAvailabilityOnStartup);
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywherePolicyBrowserTest,
                       DynamicRefreshClosesWidgetAndBlocksInvocation) {
  auto* controller = GetController();
  ASSERT_TRUE(controller);
  EXPECT_TRUE(controller->IsEnabled());
  controller->OnInvoke(InvocationSource::kGlobalHotkey, browser()->GetProfile(),
                       browser()->GetWindow()->GetNativeWindow());
  ASSERT_TRUE(controller->IsVisible());

  // Disabling via dynamic policy refresh destroys the open widget and blocks
  // subsequent invocations.
  SetSearchFromDesktopPolicy(false);
  EXPECT_FALSE(controller->IsEnabled());
  EXPECT_FALSE(controller->IsVisible());
  EXPECT_FALSE(controller->ui_manager()->widget());
  controller->OnInvoke(InvocationSource::kGlobalHotkey, browser()->GetProfile(),
                       browser()->GetWindow()->GetNativeWindow());
  EXPECT_FALSE(controller->IsVisible());

  // Re-enabling via dynamic policy refresh allows invoking again.
  SetSearchFromDesktopPolicy(true);
  EXPECT_TRUE(controller->IsEnabled());
  controller->OnInvoke(InvocationSource::kGlobalHotkey, browser()->GetProfile(),
                       browser()->GetWindow()->GetNativeWindow());
  EXPECT_TRUE(controller->IsVisible());
  controller->Hide();
}

#if BUILDFLAG(IS_CHROMEOS)
#define MAYBE_ProfileAvatarUpdatesWhenGAIAPictureLoads \
  DISABLED_ProfileAvatarUpdatesWhenGAIAPictureLoads
#else
#define MAYBE_ProfileAvatarUpdatesWhenGAIAPictureLoads \
  ProfileAvatarUpdatesWhenGAIAPictureLoads
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       MAYBE_ProfileAvatarUpdatesWhenGAIAPictureLoads) {
  Profile* profile = browser()->GetProfile();
  ProfileAttributesStorage& storage =
      g_browser_process->profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_TRUE(entry);

  // 1. Configure the profile to use a GAIA picture, but simulate cold startup
  // where the GAIA picture has not yet finished loading from cache/disk.
  entry->SetIsUsingGAIAPicture(true);
  entry->SetGAIAPicture(std::string(), gfx::Image());

  auto* controller = GetController();
  ASSERT_TRUE(controller);

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kAvatarUpdatedEvent);

  // 2. Compute the initial placeholder avatar data URL.
  gfx::Image initial_icon = profiles::GetSizedAvatarIcon(
      entry->GetAvatarIcon(OmniboxEverywhereUI::kProfileAvatarSizePx),
      OmniboxEverywhereUI::kProfileAvatarSizePx,
      OmniboxEverywhereUI::kProfileAvatarSizePx);
  const std::string initial_avatar_data_url =
      webui::GetBitmapDataUrl(initial_icon.AsBitmap());

  // 3. Create a unique GAIA avatar image (solid red) that will be
  // delivered when disk loading finishes.
  SkBitmap gaia_bitmap;
  gaia_bitmap.allocN32Pixels(OmniboxEverywhereUI::kProfileAvatarSizePx,
                             OmniboxEverywhereUI::kProfileAvatarSizePx);
  gaia_bitmap.eraseColor(SK_ColorRED);
  gfx::Image gaia_image = gfx::Image::CreateFrom1xBitmap(gaia_bitmap);
  const std::string expected_gaia_avatar_data_url =
      webui::GetBitmapDataUrl(gaia_bitmap);

  StateChange avatar_updated_to_gaia;
  avatar_updated_to_gaia.where = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "omnibox-everywhere-profile-icon",
      "img#profileIcon",
  };
  avatar_updated_to_gaia.test_function =
      base::StringPrintf(R"((el) => el && el.src === '%s')",
                         expected_gaia_avatar_data_url.c_str());
  avatar_updated_to_gaia.event = kAvatarUpdatedEvent;

  RunTestSequence(
      InvokeViaHotkey(), WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      CheckJsResult(
          kOmniboxWebContentsId,
          "() => {"
          "  const iconEl = document.querySelector('omnibox-everywhere-app')"
          "      .shadowRoot.querySelector('omnibox-everywhere-omnibox')"
          "      .shadowRoot.querySelector('omnibox-everywhere-profile-icon')"
          "      .shadowRoot.querySelector('img#profileIcon');"
          "  return iconEl ? iconEl.src : '';"
          "}",
          initial_avatar_data_url),
      Do([&]() { entry->SetGAIAPicture("gaia_picture_key", gaia_image); }),
      WaitForStateChange(kOmniboxWebContentsId, avatar_updated_to_gaia));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereAimEligibleBrowserTest,
                       ScreenshotSharingDisclosureFlow) {
  auto* controller = GetController();
  ASSERT_TRUE(controller);

  Profile* profile = browser()->GetProfile();
  ASSERT_TRUE(profile);
  PrefService* profile_prefs = profile->GetPrefs();
  ASSERT_TRUE(profile_prefs);

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);
  DEFINE_LOCAL_STATE_IDENTIFIER_VALUE(ui::test::PollingStateObserver<bool>,
                                      kScreenshotDisclosureAcceptedState);

  auto execute_screenshot_command = [&]() {
    content::WebContents* web_contents =
        controller->ui_manager()->web_contents();
    if (!web_contents || !web_contents->GetWebUI()) {
      return;
    }
    auto* omnibox_ui =
        web_contents->GetWebUI()->GetController()->GetAs<OmniboxEverywhereUI>();
    if (omnibox_ui) {
      auto* handler = omnibox_ui->GetContextualSearchboxHandler();
      if (handler && handler->screenshare_controller_for_testing()) {
        omnibox_ui->ShowScreenshotMenu(
            gfx::Rect(),
            handler->screenshare_controller_for_testing()->GetWeakPtr());
      }
      omnibox_ui->ExecuteCommand(OmniboxEverywhereUI::kScreenshotEntireScreen,
                                 /*event_flags=*/0);
    }
  };

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      PollState(kScreenshotDisclosureAcceptedState,
                [&]() {
                  return prefs::IsScreenshotDisclosureAccepted(profile_prefs);
                }),
      // Attempt to execute screenshot command before accepting disclosure.
      Do(execute_screenshot_command),
      // The disclosure dialog should be shown and tracked as open modal.
      InAnyContext(
          WaitForShow(views::DialogClientView::kCancelButtonElementId)),
      Check([&]() { return controller->ui_manager()->HasOpenModalDialog(); }),
      // Cancel/close the disclosure dialog by pressing Cancel.
      InAnyContext(
          PressButton(views::DialogClientView::kCancelButtonElementId),
          WaitForHide(views::DialogClientView::kCancelButtonElementId)),
      Check([&]() {
        return !controller->ui_manager()
                    ->disclosure_dialog_widget_for_testing() &&
               !prefs::IsScreenshotDisclosureAccepted(profile_prefs) &&
               !controller->ui_manager()->HasOpenModalDialog();
      }),
      // Subsequent screenshot attempt re-displays the disclosure dialog.
      Do(execute_screenshot_command),
      InAnyContext(WaitForShow(views::DialogClientView::kOkButtonElementId)),
      Check([&]() { return controller->ui_manager()->HasOpenModalDialog(); }),
      // Accepting the disclosure dialog sets the preference and opens the
      // screenshare picker dialog.
      InAnyContext(PressButton(views::DialogClientView::kOkButtonElementId),
                   WaitForHide(views::DialogClientView::kOkButtonElementId)),
      WaitForState(kScreenshotDisclosureAcceptedState, true), Check([&]() {
        return !controller->ui_manager()
                    ->disclosure_dialog_widget_for_testing() &&
               !controller->ui_manager()->IsModalOpenForTesting(
                   OmniboxEverywhereUIManager::Modal::kScreenshareDisclosure);
      }),
      // Dismiss the screenshare picker dialog that opened upon accepting
      // disclosure.
      InAnyContext(
          WaitForShow(views::DialogClientView::kCancelButtonElementId),
          PressButton(views::DialogClientView::kCancelButtonElementId),
          WaitForHide(views::DialogClientView::kCancelButtonElementId)),
      WaitForWidgetActiveState(true),
      // Subsequent attempts when accepted do not show disclosure dialog,
      // opening the screenshare picker dialog directly.
      Do(execute_screenshot_command), Check([&]() {
        return !controller->ui_manager()
                    ->disclosure_dialog_widget_for_testing();
      }),
      // Dismiss the second screenshare picker dialog via its Cancel button.
      InAnyContext(
          WaitForShow(views::DialogClientView::kCancelButtonElementId),
          PressButton(views::DialogClientView::kCancelButtonElementId),
          WaitForHide(views::DialogClientView::kCancelButtonElementId)),
      WaitForWidgetActiveState(true),
      // Dismiss the widget to cleanly release keep-alives.
      InvokeViaHotkey(), CheckWidgetVisible(false));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereEphemeralBrowserTest,
                       AiModeActionsRefusedWhenAiModeUnavailable) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  RunTestSequence(InvokeViaHotkey(), CheckWidgetVisible(true),
                  WaitForOmniboxWebUIReady(kOmniboxWebContentsId), Check([&]() {
                    content::WebContents* web_contents =
                        GetUIManager()->web_contents();
                    if (!web_contents || !web_contents->GetWebUI()) {
                      return false;
                    }
                    auto* omnibox_ui = web_contents->GetWebUI()
                                           ->GetController()
                                           ->GetAs<OmniboxEverywhereUI>();
                    if (!omnibox_ui) {
                      return false;
                    }
                    omnibox_ui->OpenComposebox(/*initial_state=*/nullptr);
                    return !omnibox_ui->is_composebox_mode() &&
                           !omnibox_ui->IsCommandIdEnabled(
                               OmniboxEverywhereUI::kScreenshotEntireScreen) &&
                           !omnibox_ui->IsCommandIdEnabled(
                               OmniboxEverywhereUI::kScreenshotWindow) &&
                           !omnibox_ui->IsCommandIdEnabled(
                               OmniboxEverywhereUI::kScreenshotRegion);
                  }),
                  // Dismiss the widget to cleanly release keep-alives.
                  InvokeViaHotkey(), CheckWidgetVisible(false));
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereBrowserTest,
                       OverflowMenuShowsCustomizeKeyboardShortcutAccelerator) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);
  base::ScopedClosureRunner reset_prefs(base::BindOnce([]() {
    if (g_browser_process && g_browser_process->local_state()) {
      g_browser_process->local_state()->ClearPref(
          prefs::kOmniboxEverywhereHotkey);
      g_browser_process->local_state()->ClearPref(prefs::kHotkeyEnabled);
    }
  }));
  local_state->ClearPref(prefs::kOmniboxEverywhereHotkey);
  local_state->ClearPref(prefs::kHotkeyEnabled);

  PrefService* profile_prefs = browser()->GetProfile()->GetPrefs();
  profile_prefs->SetBoolean(prefs::kFreDismissed, true);
  // Hide most visited tiles so opening the overflow menu does not trigger a
  // popup auto-resize that cancels the open Views menu.
  profile_prefs->SetInteger(
      prefs::kOmniboxEverywhereShowShortcuts,
      static_cast<int>(prefs::ShowShortcutsPrefValue::kNone));

  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);
  DEFINE_LOCAL_CUSTOM_ELEMENT_EVENT_TYPE(kOverflowMenuClosedEvent);

  const DeepQuery kOverflowMenuButton = {
      "omnibox-everywhere-app",
      "omnibox-everywhere-omnibox",
      "#overflowMenuButton",
  };

  StateChange overflow_menu_closed;
  overflow_menu_closed.where = kOverflowMenuButton;
  overflow_menu_closed.type = StateChange::Type::kExistsAndConditionTrue;
  overflow_menu_closed.test_function =
      "el => el.getAttribute('aria-expanded') === 'false'";
  overflow_menu_closed.event = kOverflowMenuClosedEvent;

  auto check_menu_item_shortcut = [this](std::u16string expected_shortcut) {
    return InAnyContext(
        WaitForShow(OmniboxEverywhereContextMenuController::
                        kCustomizeKeyboardShortcutMenuItem),
        MoveMouseTo(OmniboxEverywhereContextMenuController::
                        kCustomizeKeyboardShortcutMenuItem),
        CheckView(OmniboxEverywhereContextMenuController::
                      kCustomizeKeyboardShortcutMenuItem,
                  [expected_shortcut](views::MenuItemView* item) {
                    std::u16string accel_text;
                    const bool shown =
                        views::MenuConfig::instance().ShouldShowAcceleratorText(
                            item, &accel_text);
                    return expected_shortcut.empty()
                               ? !shown
                               : (shown && accel_text == expected_shortcut);
                  }));
  };

  auto check_overflow_menu_shortcut = [&](std::u16string expected_shortcut) {
    return Steps(
        MoveMouseTo(kOmniboxWebContentsId, kOverflowMenuButton),
        InSameContextAs(kOmniboxWebContentsId, ClickMouse(ui_controls::LEFT)),
        check_menu_item_shortcut(std::move(expected_shortcut)), Do([]() {
          GetUIManager()->context_menu_controller_for_testing()->Cancel();
        }),
        InAnyContext(WaitForHide(OmniboxEverywhereContextMenuController::
                                     kCustomizeKeyboardShortcutMenuItem)),
        WaitForStateChange(kOmniboxWebContentsId, overflow_menu_closed));
  };

  const std::u16string alt_space_text =
      ui::Accelerator(ui::VKEY_SPACE, ui::EF_ALT_DOWN).GetShortcutText();
  const std::u16string ctrl_shift_space_text =
      ui::Accelerator(ui::VKEY_SPACE, ui::EF_CONTROL_DOWN | ui::EF_SHIFT_DOWN)
          .GetShortcutText();

  int expected_body_height = 0;

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      CheckResult(
          []() {
            return content::WaitForLoadStop(GetUIManager()->web_contents());
          },
          true),
      Do([&expected_body_height]() {
        expected_body_height =
            content::EvalJs(
                GetUIManager()->web_contents(),
                "Math.round(document.body.getBoundingClientRect().height)")
                .ExtractInt();
      }),
      // Wait for Blink's initial auto-resize to sync the widget bounds so a
      // late ResizeDueToAutoResize does not cancel an open Views menu.
      CheckResult(
          [&expected_body_height]() {
            return base::test::RunUntil([expected_body_height]() {
              views::Widget* widget = GetUIManager()->widget();
              if (!widget || expected_body_height <= 0) {
                return false;
              }
              const gfx::Size size = widget->GetSize();
              return size.width() == OmniboxEverywhereUIManager::
                                         GetPopupExpandedFixedWidth() &&
                     size.height() == expected_body_height;
            });
          },
          true),
      WaitForPointDraggable(kOmniboxWebContentsId, kOverflowMenuButton, false),
      // Unbound by default: no accelerator shown in the 3-dot overflow menu.
      check_overflow_menu_shortcut(std::u16string()),
      // Binding a hotkey displays it in the 3-dot overflow menu.
      Do([local_state]() {
        local_state->SetString(prefs::kOmniboxEverywhereHotkey, "Alt+Space");
      }),
      check_overflow_menu_shortcut(alt_space_text),
      // Updating the hotkey is reflected on the next menu open.
      Do([local_state]() {
        local_state->SetString(prefs::kOmniboxEverywhereHotkey,
                               "Ctrl+Shift+Space");
      }),
      check_overflow_menu_shortcut(ctrl_shift_space_text),
#if BUILDFLAG(IS_WIN)
      // On Windows, the right-click Views context menu also shows the shortcut.
      MoveMouseTo(kOmniboxWebContentsId, kOverflowMenuButton),
      InSameContextAs(kOmniboxWebContentsId, ClickMouse(ui_controls::RIGHT)),
      check_menu_item_shortcut(ctrl_shift_space_text), Do([]() {
        GetUIManager()->context_menu_controller_for_testing()->Cancel();
      }),
      InAnyContext(WaitForHide(OmniboxEverywhereContextMenuController::
                                   kCustomizeKeyboardShortcutMenuItem)),
#endif  // BUILDFLAG(IS_WIN)
      DismissViaHotkey());
}

class OmniboxEverywhereUnboundedBrowserTest
    : public OmniboxEverywhereAimEligibleBrowserTest {
 public:
  OmniboxEverywhereUnboundedBrowserTest() {
    unbounded_feature_list_.InitAndEnableFeature(
        blink::features::kUnboundedElement);
  }
  ~OmniboxEverywhereUnboundedBrowserTest() override = default;

 protected:
  static content::WebContents* popup_contents() {
    return GetUIManager()->web_contents();
  }

  auto WaitForDialogUnboundedState(std::string dialog_expr,
                                   bool expected_open) {
    return CheckResult(
        [dialog_expr = std::move(dialog_expr), expected_open]() {
          const std::string script = base::StringPrintf(
              "new Promise(resolve => {"
              "  let remaining = 100;"
              "  const check = () => {"
              "    const d = %s;"
              "    if (%s) { resolve(true); return; }"
              "    if (--remaining <= 0) { resolve(false); return; }"
              "    setTimeout(check, 50);"
              "  };"
              "  check();"
              "})",
              dialog_expr.c_str(),
              expected_open
                  ? "Boolean(d && d.open && d.matches(':unbounded'))"
                  : "Boolean(!d || (!d.open && !d.matches(':unbounded')))");
          auto result = content::EvalJs(popup_contents(), script);
          return result.is_ok() && result.ExtractBool();
        },
        true);
  }

  // Observes `OnWidgetBoundsChanged` until the widget height matches the
  // settled WebUI `document.body` height.
  class WidgetResizeWaiter : public views::WidgetObserver {
   public:
    explicit WidgetResizeWaiter(views::Widget* widget) {
      observation_.Observe(widget);
    }

    void WaitForHeight(int expected_height) {
      if (observation_.GetSource()->GetSize().height() == expected_height) {
        return;
      }
      expected_height_ = expected_height;
      run_loop_.Run();
    }

    void OnWidgetBoundsChanged(views::Widget* widget,
                               const gfx::Rect& new_bounds) override {
      if (new_bounds.height() == expected_height_) {
        run_loop_.Quit();
      }
    }

   private:
    int expected_height_ = 0;
    base::RunLoop run_loop_;
    base::ScopedObservation<views::Widget, views::WidgetObserver> observation_{
        this};
  };

  auto WaitForHostAutoResizeSettled(int* out_height) {
    return Do([out_height]() {
      ASSERT_TRUE(base::test::RunUntil([]() {
        views::Widget* widget = GetUIManager()->widget();
        return widget && widget->GetSize().height() > 0;
      }));
      views::Widget* widget = GetUIManager()->widget();
      const int body_height =
          content::EvalJs(
              popup_contents(),
              "(async () => {"
              "  await document.fonts.ready;"
              "  const app = document.querySelector('omnibox-everywhere-app');"
              "  await app?.updateComplete;"
              "  const child = app?.shadowRoot?.querySelector("
              "      'omnibox-everywhere-omnibox, "
              "omnibox-everywhere-composebox');"
              "  await child?.updateComplete;"
              "  return await new Promise(resolve => {"
              "    let last = 0;"
              "    let stable = 0;"
              "    let remaining = 60;"
              "    const check = () => {"
              "      const h = Math.round("
              "          document.body.getBoundingClientRect().height);"
              "      if (h > 0 && h === last) {"
              "        if (++stable >= 4) { resolve(h); return; }"
              "      } else {"
              "        stable = 0;"
              "      }"
              "      last = h;"
              "      if (--remaining <= 0) { resolve(h); return; }"
              "      setTimeout(check, 50);"
              "    };"
              "    setTimeout(check, 50);"
              "  });"
              "})()")
              .ExtractInt();
      ASSERT_GT(body_height, 0);
      WidgetResizeWaiter(widget).WaitForHeight(body_height);
      *out_height = widget->GetSize().height();
    });
  }

 private:
  base::test::ScopedFeatureList unbounded_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereUnboundedBrowserTest,
                       OmniboxUnboundedMenusAndMutualExclusion) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const std::string kOmniboxExpr =
      "document.querySelector('omnibox-everywhere-app')"
      "?.shadowRoot?.querySelector('omnibox-everywhere-omnibox')";
  const std::string kContextDialogExpr =
      kOmniboxExpr +
      "?.shadowRoot?.querySelector('#context')"
      "?.shadowRoot?.querySelector('#menu')"
      "?.shadowRoot?.querySelector('#menu')"
      "?.shadowRoot?.querySelector('dialog')";
  const std::string kScreenshotDialogExpr =
      kOmniboxExpr +
      "?.shadowRoot?.querySelector('#screenshotMenu')"
      "?.shadowRoot?.querySelector('dialog')";
  const std::string kProfileDialogExpr =
      kOmniboxExpr +
      "?.shadowRoot?.querySelector('omnibox-everywhere-profile-icon')"
      "?.shadowRoot?.querySelector('#profileMenu')"
      "?.shadowRoot?.querySelector('dialog')";

  int baseline_height = 0;

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      CheckResult([]() { return content::WaitForLoadStop(popup_contents()); },
                  true),
      Do([&]() {
        ASSERT_TRUE(base::test::RunUntil([&]() {
          return content::EvalJs(
                     popup_contents(),
                     "Boolean(" + kOmniboxExpr +
                         "?.shadowRoot?.querySelector('#context')"
                         "?.shadowRoot?.querySelector('#entrypointButton')"
                         "?.shadowRoot?.querySelector('#entrypoint'))")
              .ExtractBool();
        }));
        // Expand the omnibox from its collapsed pill state so the '+' context
        // entrypoint is visible before measuring `baseline_height`; otherwise
        // opening the context menu sets `is-context-menu-open` and triggers a
        // pill-to-card expansion resize.
        ASSERT_TRUE(content::ExecJs(popup_contents(),
                                    "(async () => {"
                                    "  const omnibox = " +
                                        kOmniboxExpr +
                                        ";"
                                        "  omnibox.setInputText('a');"
                                        "  await omnibox.updateComplete;"
                                        "})()"));
      }),
      WaitForHostAutoResizeSettled(&baseline_height),
      // 1. Open Omnibox '+' context menu and verify it promotes to :unbounded
      // without resizing the host widget.
      Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            kOmniboxExpr +
                ".shadowRoot.querySelector('#context')"
                ".shadowRoot.querySelector('#entrypointButton')"
                ".shadowRoot.querySelector('#entrypoint').click();"));
      }),
      WaitForDialogUnboundedState(kContextDialogExpr, true),
      CheckResult(
          [&]() {
            return content::EvalJs(popup_contents(),
                                   kOmniboxExpr + ".isContextMenuOpen")
                .ExtractBool();
          },
          true),
      CheckResult(
          [&]() {
            return GetUIManager()->widget()->GetSize().height() ==
                   baseline_height;
          },
          true),
      // 2. Open screenshot menu and verify mutual exclusion closes '+'.
      Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            kOmniboxExpr +
                ".shadowRoot.querySelector('#lensSearchButton').click();"));
      }),
      WaitForDialogUnboundedState(kScreenshotDialogExpr, true),
      WaitForDialogUnboundedState(kContextDialogExpr, false),
      CheckResult(
          [&]() {
            return content::EvalJs(popup_contents(),
                                   kOmniboxExpr + ".isScreenshotMenuOpen")
                .ExtractBool();
          },
          true),
      // 3. Open profile switcher menu and verify it promotes to :unbounded,
      // then closes cleanly without dismissing the host widget.
      Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            kOmniboxExpr +
                ".shadowRoot.querySelector('omnibox-everywhere-profile-icon')"
                ".shadowRoot.querySelector('#profileContainer').click();"));
      }),
      WaitForDialogUnboundedState(kProfileDialogExpr, true), Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            kOmniboxExpr +
                ".shadowRoot.querySelector('omnibox-everywhere-profile-icon')"
                ".shadowRoot.querySelector('#profileMenu').close();"));
      }),
      WaitForDialogUnboundedState(kProfileDialogExpr, false),
      CheckWidgetVisible(true), DismissViaHotkey());
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereUnboundedBrowserTest,
                       ComposeboxUnboundedMenusAndImageHeightStability) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kOmniboxWebContentsId);

  const std::string kAppExpr =
      "document.querySelector('omnibox-everywhere-app')";
  const std::string kComposeboxExpr =
      kAppExpr + "?.shadowRoot?.querySelector('omnibox-everywhere-composebox')";
  const std::string kContextDialogExpr =
      kComposeboxExpr +
      "?.shadowRoot?.querySelector('#contextEntrypoint')"
      "?.shadowRoot?.querySelector('#menu')"
      "?.shadowRoot?.querySelector('#menu')"
      "?.shadowRoot?.querySelector('dialog')";
  const std::string kScreenshotDialogExpr =
      kComposeboxExpr +
      "?.shadowRoot?.querySelector('#screenshotMenu')"
      "?.shadowRoot?.querySelector('dialog')";

  int baseline_height = 0;

  RunTestSequence(
      InvokeViaHotkey(), CheckWidgetVisible(true),
      WaitForWidgetActiveState(true),
      WaitForOmniboxWebUIReady(kOmniboxWebContentsId),
      CheckResult([]() { return content::WaitForLoadStop(popup_contents()); },
                  true),
      // Switch to Composebox and attach an image (regression test for
      // b/593494959).
      Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            "(async () => { await " + kAppExpr +
                ".openComposebox({files: [{"
                "  token: '00000000000000000000000000000001',"
                "  fileInfo: {"
                "    fileName: 'screenshot.png',"
                "    mimeType: 'image/png',"
                "    imageDataUrl: "
                "'data:image/"
                "png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFc"
                "SJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==',"
                "    isDeletable: true,"
                "    selectionTime: new Date(),"
                "  },"
                "}]});"
                "const cb = " +
                kComposeboxExpr +
                ";"
                "await cb.updateComplete; })()"));
      }),
      CheckResult(
          [&]() {
            auto res = content::EvalJs(
                popup_contents(),
                base::StringPrintf(
                    "new Promise(resolve => {"
                    "  let remaining = 100;"
                    "  const check = () => {"
                    "    const cb = %s;"
                    "    if (cb?.showFileCarousel && "
                    "cb.shadowRoot?.querySelector('#contextEntrypoint')) {"
                    "      resolve(true); return;"
                    "    }"
                    "    if (--remaining <= 0) { resolve(false); return; }"
                    "    setTimeout(check, 50);"
                    "  };"
                    "  check();"
                    "})",
                    kComposeboxExpr.c_str()));
            return res.is_ok() && res.ExtractBool();
          },
          true),
      WaitForHostAutoResizeSettled(&baseline_height),
      // Open Composebox '+' context menu and verify :unbounded and that
      // Composebox height does not increase (b/593494959).
      Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            kComposeboxExpr +
                ".shadowRoot.querySelector('#contextEntrypoint')"
                ".shadowRoot.querySelector('#entrypointButton')"
                ".shadowRoot.querySelector('#entrypoint').click();"));
      }),
      WaitForDialogUnboundedState(kContextDialogExpr, true),
      CheckResult(
          [&]() {
            return GetUIManager()->widget()->GetSize().height() ==
                   baseline_height;
          },
          true),
      // Open Composebox screenshot menu and verify mutual exclusion + stable
      // height.
      Do([&]() {
        ASSERT_TRUE(content::ExecJs(
            popup_contents(),
            kComposeboxExpr +
                ".shadowRoot.querySelector('#lensSearchButton').click();"));
      }),
      WaitForDialogUnboundedState(kScreenshotDialogExpr, true),
      WaitForDialogUnboundedState(kContextDialogExpr, false),
      CheckResult(
          [&]() {
            return GetUIManager()->widget()->GetSize().height() ==
                   baseline_height;
          },
          true),
      DismissViaHotkey());
}

}  // namespace omnibox_everywhere
