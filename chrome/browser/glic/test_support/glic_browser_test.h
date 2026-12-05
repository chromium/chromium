// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_BROWSER_TEST_H_
#define CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_BROWSER_TEST_H_

#include <map>
#include <memory>
#include <sstream>
#include <string_view>
#include <type_traits>
#include <vector>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/function_ref.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/glic/common/local_hotkey_manager.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic_no_webview_contents_manager.h"
#include "chrome/browser/glic/host/glic_overlay.mojom.h"
#include "chrome/browser/glic/host/glic_overlay_ui.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/public/service/glic_activity_manager.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_tab_added_waiter.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/test_result.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/feature_engagement/test/scoped_iph_feature_list.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/base_window.h"
#include "ui/base/test/ui_controls.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/test/base/android/android_ui_test_utils.h"
#include "ui/android/accelerator_manager_android.h"
#include "ui/android/window_android.h"
#else
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"
#endif

#if defined(TOOLKIT_VIEWS)
#include "chrome/browser/ui/views/side_panel/side_panel_coordinator.h"
#include "ui/views/test/mock_activation_controller.h"
#endif

namespace glic {

#if BUILDFLAG(IS_ANDROID)
void SetActivityOrientationForTesting(content::WebContents* web_contents,
                                      int orientation);
bool FocusExternalAndroidViewForTesting(content::WebContents* web_contents);
#endif

#if BUILDFLAG(IS_ANDROID)
#define SKIP_TEST_FOR_NON_DESKTOP_ANDROID()            \
  if (!base::android::device_info::is_desktop()) {     \
    GTEST_SKIP() << "Skipping on non-desktop Android"; \
  }
#else
#define SKIP_TEST_FOR_NON_DESKTOP_ANDROID()
#endif

#if BUILDFLAG(IS_ANDROID)
#define SKIP_NEEDS_ANDROID_IMPL(message) \
  if (true) {                            \
    GTEST_SKIP() << message;             \
  }
#else
#define SKIP_NEEDS_ANDROID_IMPL(message)
#endif

// Runs `get_value` until it returns `expected_value`. Returns a
// TestResult<> indicating success or failure.
// Note, `type_identity_t` ensures T's type is inferred from `expected_value`.
template <typename T, typename Compare>
[[nodiscard]] TestResult<> RunUntilComparisonPasses(
    base::FunctionRef<std::type_identity_t<T>()> get_value,
    const T& expected_value,
    Compare compare,
    std::string_view op_name,
    std::string_view message = std::string_view()) {
  using ValueType = std::remove_reference_t<T>;
  if (compare(get_value(), expected_value)) {
    return base::ok();
  }
  std::vector<ValueType> ignored_values;
  if (base::test::RunUntil(
          [get_value, expected_value, &ignored_values, compare]() {
            ValueType value = get_value();
            if (compare(value, expected_value)) {
              return true;
            }
            if (ignored_values.empty() || ignored_values.back() != value) {
              ignored_values.push_back(value);
            }
            return false;
          })) {
    return base::ok();
  }
  std::stringstream ss;
  ss << message << " Expected " << op_name << " "
     << base::ToString(expected_value) << ", saw values: {";
  for (const auto& value : ignored_values) {
    ss << base::ToString(value) << ", ";
  }
  ss << "}";
  return base::unexpected(ss.str());
}

template <typename T>
[[nodiscard]] TestResult<> RunUntilEqual(
    base::FunctionRef<std::type_identity_t<T>()> get_value,
    const T& expected_value,
    std::string_view message = std::string_view()) {
  return RunUntilComparisonPasses<T>(get_value, expected_value,
                                     std::equal_to<T>(), "==", message);
}

template <typename T>
[[nodiscard]] TestResult<> RunUntilNotEqual(
    base::FunctionRef<std::type_identity_t<T>()> get_value,
    const T& unexpected_value,
    std::string_view message = std::string_view()) {
  return RunUntilComparisonPasses<T>(get_value, unexpected_value,
                                     std::not_equal_to<T>(), "!=", message);
}

template <typename T>
[[nodiscard]] TestResult<> RunUntilNear(
    base::FunctionRef<std::type_identity_t<T>()> get_value,
    const T& expected_value,
    double tolerance = 0.001,
    std::string_view message = std::string_view()) {
  return RunUntilComparisonPasses<T>(
      get_value, expected_value,
      [tolerance](const T& a, const T& b) {
        return std::abs(a - b) <= tolerance;
      },
      "~=", message);
}

template <typename Callable>
[[nodiscard]] TestResult<> RunUntilNull(
    Callable&& get_value,
    std::string_view message = std::string_view()) {
  using ReturnType = std::invoke_result_t<Callable>;
  static_assert(std::is_pointer_v<ReturnType>, "ReturnType must be a pointer");
  return RunUntilComparisonPasses<ReturnType>(
      std::forward<Callable>(get_value), nullptr, std::equal_to<ReturnType>(),
      "==", message);
}

template <typename Callable>
[[nodiscard]] TestResult<> RunUntilNotNull(
    Callable&& get_value,
    std::string_view message = std::string_view()) {
  using ReturnType = std::invoke_result_t<Callable>;
  static_assert(std::is_pointer_v<ReturnType>, "ReturnType must be a pointer");
  return RunUntilComparisonPasses<ReturnType>(
      std::forward<Callable>(get_value), nullptr,
      std::not_equal_to<ReturnType>(), "!=", message);
}

template <typename T>
[[nodiscard]] TestResult<> RunUntilGreaterThan(
    base::FunctionRef<std::type_identity_t<T>()> get_value,
    const T& threshold,
    std::string_view message = std::string_view()) {
  return RunUntilComparisonPasses<T>(get_value, threshold, std::greater<T>(),
                                     ">", message);
}

template <typename T>
[[nodiscard]] TestResult<> RunUntilLessThan(
    base::FunctionRef<std::type_identity_t<T>()> get_value,
    const T& threshold,
    std::string_view message = std::string_view()) {
  return RunUntilComparisonPasses<T>(get_value, threshold, std::less<T>(), "<",
                                     message);
}

template <typename Trigger>
[[nodiscard]] bool RunUntil(Trigger&& trigger, std::string_view message) {
  if (base::test::RunUntil(std::forward<Trigger>(trigger))) {
    return true;
  }
  LOG(ERROR) << message;
  return false;
}

[[nodiscard]] inline TestResult<> WaitForUserActionCount(
    const base::UserActionTester& user_action_tester,
    std::string_view action,
    int expected_count) {
  return RunUntilEqual<int>(
      [&]() { return user_action_tester.GetActionCount(action); },
      expected_count,
      base::StrCat({"User action ", action,
                    " count != ", base::NumberToString(expected_count)}));
}

[[nodiscard]] inline TestResult<> WaitForWindowActive(
    BrowserWindowInterface* browser) {
  return RunUntilEqual(
      [&]() { return GetLastActiveBrowserWindowInterfaceWithAnyProfile(); },
      browser, "Window did not become active");
}

[[nodiscard]] inline TestResult<> ActivateWindow(
    BrowserWindowInterface* browser) {
  browser->GetWindow()->Activate();
  return WaitForWindowActive(browser);
}

[[nodiscard]] inline TestResult<> WaitForSidePanelState(
    tabs::TabInterface* tab,
    GlicSidePanelCoordinator::State expected_state) {
  auto* side_panel_coordinator = GlicSidePanelCoordinator::GetForTab(tab);
  if (!side_panel_coordinator) {
    return base::unexpected("GlicSidePanelCoordinator not found for tab");
  }
  return RunUntilEqual([&]() { return side_panel_coordinator->state(); },
                       expected_state,
                       "Timeout waiting for side panel state to match");
}

class GlicInstanceImpl;

template <typename T>
class GlicBrowserTestMixin : public T {
 public:
  template <typename... Args>
  explicit GlicBrowserTestMixin(Args&&... args)
      : T(std::forward<Args>(args)...) {
    std::vector<base::test::FeatureRefAndParams> enabled_features = {
        {features::kGlicMultiInstance, {}},
#if BUILDFLAG(IS_ANDROID)
        {chrome::android::kTabBottomSheet, {}},
#endif
    // TODO(crbug.com/516793173): Remove this compile-time check once C++
    // browser tests automatically inherit --force-desktop-android just like
    // Java.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
        {chrome::android::kEnableAndroidSidePanel, {}},
        {chrome::android::kEnableAndroidSidePanelLogs, {}},
        {features::kGlicAndroidSidePanel, {}},
#endif
    };

    glic_test_environment_.SetGlicPagePath(
        "/glic/browser_tests/minimal_client.html");
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
    // Globally block all In-Product Help (IPH) triggers in all Glic browser
    // tests to avoid flakiness caused by unexpected IPH popups (e.g., adaptive
    // top toolbar customization cues on Android), which can make glic hide.
    scoped_iph_feature_list_.InitWithNoFeaturesAllowed();
  }
  ~GlicBrowserTestMixin() override = default;

  // Overrides the HTTPS server that hosts the Glic guest page (default:
  // `T::embedded_https_test_server()`). Call from the fixture constructor,
  // before `SetUpCommandLine()`. The server must outlive the fixture's
  // `GlicTestEnvironment` (e.g. own it in a base class declared before this
  // mixin).
  void set_glic_https_test_server(
      net::test_server::EmbeddedTestServer* server) {
    glic_https_test_server_ = server;
  }
  net::test_server::EmbeddedTestServer* GetGlicHttpsTestServer() {
    return glic_https_test_server_ ? glic_https_test_server_.get()
                                   : &T::embedded_https_test_server();
  }

  // PlatformBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    T::SetUpCommandLine(command_line);
    // Binds the Glic HTTPS server so the guest URL is known here. Fixtures
    // that configure its certificate (e.g. `SetCertHostnames()`) must do so
    // before this, e.g. in their constructor or `SetUp()`.
    CHECK(glic_test_environment_.InitializeEmbeddedTestServers(
        GetGlicHttpsTestServer()));
    // TODO(crbug.com/516793173): Remove this switch once C++ browser tests
    // automatically inherit --force-desktop-android just like Java.
#if BUILDFLAG(IS_DESKTOP_ANDROID)
    // This is needed to force is_desktop() to return true for desktop Android
    // builds.
    command_line->AppendSwitch(switches::kForceDesktopAndroid);
#endif
#if BUILDFLAG(IS_ANDROID)
    // Disable the first-run experience (FRE) so that when we launch a new
    // ChromeTabbedActivity in tests, it shows the browser window instead of the
    // FRE onboarding screens.
    command_line->AppendSwitch("disable-fre");
    command_line->AppendSwitch("disable-startup-promos-for-testing");
#endif
  }

  void SetUp() override {
    if (!glic::GlicEnabling::IsOsVersionSupported()) {
      GTEST_SKIP() << "OS version not supported by Glic";
    }
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    // Instantiate the MockActivationController early before calling T::SetUp().
    // During T::SetUp(), InProcessBrowserTest creates and shows the default
    // startup browser window. If the mock controller is already active at that
    // time, DesktopWindowTreeHostPlatform skips acquiring its native
    // paint-as-active lock. This prevents the default window from being
    // permanently locked active, allowing mock deactivation to work correctly
    // during the test.
    if (!ui_controls::IsUIControlsEnabled()) {
      activation_controller_ =
          std::make_unique<views::test::MockActivationController>();
    }
#endif
    T::SetUp();
  }

  void SetUpOnMainThread() override {
    T::SetUpOnMainThread();

    // Cache a weak pointer to the test profile. Tests may close all browser
    // windows during the test body, causing `T::GetProfile()` (which relies on
    // `browser()`) to return nullptr during teardown or later helper calls,
    // while the Profile itself remains alive. Using a WeakPtr ensures safe
    // access and auto-invalidates if the Profile is destroyed.
    Profile* profile = T::GetProfile();
    CHECK(profile);
    weak_profile_ = profile->GetWeakPtr();

    // Disable side panel animations on supported platforms.
    if (IsSidePanelEnabled()) {
      SidePanelUI* side_panel_ui = SidePanelUI::From(GetBrowser());
      CHECK(side_panel_ui);
      side_panel_ui->SetNoDelaysForTesting(true);
      side_panel_ui->DisableAnimationsForTesting();
    }

    CHECK(glic_test_environment_.SetupEmbeddedTestServers(
        T::embedded_test_server(), GetGlicHttpsTestServer()));
    T::GetTabListInterface()
        ->GetActiveTab()
        ->GetBrowserWindowInterface()
        ->GetWindow()
        ->Activate();
  }

  void TearDownOnMainThread() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_.reset();
#endif
    // Explicitly shut down the warming pool to destroy any active warmed
    // WebContents before GlicBrowserTest drains pending UI/Mojo tasks and
    // the fixture's ScopedFeatureList destructor runs.
    if (weak_profile_ && GlicKeyedService::Get(weak_profile_.get())) {
      coordinator().GetWebContentsWarmingPoolForTesting().Shutdown();
    }
    T::TearDownOnMainThread();
    // Ensure all pending UI thread tasks (such as Mojo disconnects or Android
    // JNI cleanup tasks) have finished running before the test fixture is
    // destroyed (which destroys ScopedFeatureList).
    base::RunLoop().RunUntilIdle();
  }

  void TearDown() override {
    T::TearDown();
#if BUILDFLAG(IS_ANDROID)
    // On Android, BrowserTestBase::SetUp() releases the BEST_EFFORT execution
    // fence and tears down the browser at the end of SetUp() without shutting
    // down ThreadPoolInstance. Flush any queued background tasks before ~Test()
    // destroys the fixture's ScopedFeatureList instances.
    if (auto* thread_pool = base::ThreadPoolInstance::Get()) {
      thread_pool->FlushForTesting();
    }
#endif
  }

  // Toggles the Glic UI.
  // If `prevent_close` is true, the Glic window will be set to prevent
  // closing on deactivation (if applicable).
  void ToggleGlicForActiveTab(bool prevent_close = false) {
    auto* service = GlicKeyedService::Get(T::GetProfile());
    auto* bwi =
        T::GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
    if (prevent_close) {
      service->ShowUI(bwi, mojom::InvocationSource::kTopChromeButton);
    } else {
      service->ToggleUI(bwi, false, mojom::InvocationSource::kTopChromeButton);
    }
  }

  // Opens the Glic UI on the active tab and returns it.
  [[nodiscard]] TestResult<GlicInstanceImpl*> OpenGlicForActiveTab() {
    ToggleGlicForActiveTab(/*prevent_close=*/true);
    return WaitForGlicOpen(T::GetTabListInterface()->GetActiveTab());
  }

  // Opens the Glic UI on the given tab and returns the instance.
  [[nodiscard]] TestResult<GlicInstanceImpl*> OpenGlicForTab(
      tabs::TabInterface* tab) {
    auto* service = GlicKeyedService::Get(T::GetProfile());
    service->ShowUI(tab->GetBrowserWindowInterface(),
                    mojom::InvocationSource::kTopChromeButton);
    return WaitForGlicOpen(tab);
  }

  // Simulates a user input submission, triggering OnUserInputSubmitted on the
  // client handler.
  void SimulateUserInputSubmitted(
      GlicInstanceImpl* instance = nullptr,
      mojom::WebClientMode mode = mojom::WebClientMode::kText,
      mojom::PromptType prompt_type = mojom::PromptType::kUnspecified) {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    CHECK(instance);
    ASSERT_OK(WaitForGlicClient(instance));
    GlicWebClientAccess* client = instance->host().GetPrimaryWebClient();
    CHECK(client);
    client->OnUserInputSubmittedForTesting(mode, prompt_type);
  }

  // Simulates a direct user click inside the Glic guest WebContents,
  // triggering WebContentsObserver::DidGetUserInteraction().
  void SimulateGuestUserInteraction(GlicInstanceImpl* instance = nullptr) {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    ASSERT_NE(nullptr, instance);
    ASSERT_OK(WaitForGlicClient(instance));
    content::WebContents* guest_contents =
        instance->host().web_client_contents();
    ASSERT_NE(nullptr, guest_contents);
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(guest_contents);
    blink::WebMouseEvent mouse_event(blink::WebInputEvent::Type::kMouseDown,
                                     blink::WebInputEvent::kNoModifiers,
                                     base::TimeTicks::Now());
    mouse_event.button = blink::WebMouseEvent::Button::kLeft;
    mouse_event.SetPositionInWidget(1, 1);
    mouse_event.click_count = 1;
    content::RenderWidgetHost* rwh =
        guest_contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
    ASSERT_NE(nullptr, rwh);
    rwh->ForwardMouseEvent(mouse_event);
    mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
    rwh->ForwardMouseEvent(mouse_event);
  }

  [[nodiscard]] TestResult<> WaitForInstanceDeletion(
      base::WeakPtr<GlicInstanceImpl> instance) {
    return RunUntilEqual<GlicInstanceImpl*>([&]() { return instance.get(); },
                                            nullptr);
  }

  [[nodiscard]] TestResult<> WaitForInstanceAwakened(
      GlicInstance* instance = nullptr) {
    auto* instance_impl = GetInstanceImpl(instance);
    return RunUntilEqual<bool>(
        [&]() { return instance_impl->IsHibernated(); }, false,
        "WaitForInstanceAwakened: instance did not wake up");
  }

  [[nodiscard]] TestResult<> WaitForInstanceActive(
      GlicInstance* instance = nullptr) {
    auto* instance_impl = GetInstanceImpl(instance);
    if (!instance_impl) {
      return base::unexpected("WaitForInstanceActive: instance is null");
    }
    return RunUntilEqual<bool>(
        [&]() { return instance_impl->IsActive(); }, true,
        "WaitForInstanceActive: instance did not become active");
  }

  [[nodiscard]] TestResult<GlicInstanceImpl*> WaitForInstanceWithConversationId(
      tabs::TabInterface* tab,
      const std::string& expected_conversation_id) {
    auto result = RunUntilEqual<std::string>(
        [&]() {
          auto* instance = GetInstanceForTab(tab);
          if (!instance) {
            return std::string("no instance bound to tab");
          }
          return instance->conversation_id().value_or("");
        },
        expected_conversation_id,
        "WaitForInstanceWithConversationId: timeout waiting for conversation "
        "ID");
    if (!result) {
      return base::unexpected(result.error());
    }
    return GetInstanceForTab(tab);
  }

  void RegisterConversation(GlicInstance* instance,
                            const std::string& conversation_id) {
    CHECK(instance);
    auto info = mojom::ConversationInfo::New();
    info->conversation_id = conversation_id;
    static_cast<GlicInstanceImpl*>(instance)->RegisterConversation(
        std::move(info), base::DoNothing());
  }

  // Registers a conversation and submits input to prevent the instance from
  // being deleted when closed.
  void PreventDeletionOnClose(
      GlicInstanceImpl* instance = nullptr,
      const std::string& conversation_id = "test_conversation") {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    CHECK(instance);
    if (!instance->conversation_id().has_value()) {
      RegisterConversation(instance, conversation_id);
    }
    instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                   mojom::PromptType::kUnspecified);
  }

  // Keeps a blank instance alive on close without registering a conversation.
  void PreventBlankDeletionOnClose(GlicInstanceImpl* instance = nullptr) {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    CHECK(instance);
    instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                   mojom::PromptType::kUnspecified);
  }

  void CloseAllEmbeddersAndPreventDeletion(
      GlicInstanceImpl* instance = nullptr) {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    CHECK(instance);
    PreventDeletionOnClose(instance);
    instance->CloseAllEmbedders({});
  }

  [[nodiscard]] TestResult<> CloseAllEmbeddersAndWait(
      GlicInstanceImpl* instance = nullptr) {
    CloseAllEmbeddersAndPreventDeletion(instance);
    return WaitForGlicClose(instance);
  }

  // Opens the Glic UI on the active tab and detaches it.
  [[nodiscard]] TestResult<GlicInstanceImpl*> OpenGlicForActiveTabAndDetach() {
    ASSIGN_OR_RETURN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
    if (instance->IsDetached()) {
      return instance;
    }
    instance->Detach(*T::GetTabListInterface()->GetActiveTab());
    bool success = RunUntil([instance]() { return instance->IsDetached(); },
                            "Failed to wait for Glic to detach");
    if (!success) {
      return base::unexpected("Failed to wait for Glic to detach");
    }
    return instance;
  }

  // Waits for the Glic UI to be open and visible. Defaults to the only glic
  // instance, but can be specified. Returns the opened instance or nullptr if
  // it fails to open.
  [[nodiscard]] TestResult<GlicInstanceImpl*> WaitForGlicOpen(
      GlicInstance* instance = nullptr) {
    std::optional<InstanceId> id =
        instance ? std::make_optional(instance->id()) : std::nullopt;
    bool success = RunUntil(
        [this, id]() {
          GlicInstance* target =
              id ? GetInstanceById(*id) : GetOnlyGlicInstance();
          return target && target->IsShowing();
        },
        "Failed to wait for Glic to open");
    if (!success) {
      return base::unexpected("Failed to wait for Glic to open");
    }
    auto* result = id ? GetInstanceById(*id) : GetOnlyGlicInstance();
    if (!result) {
      return base::unexpected("Glic instance not found after opening");
    }
    return result;
  }

  // Waits for the Glic UI to be open and visible for a specific tab. Returns
  // the opened instance or nullptr if it fails to open.
  [[nodiscard]] TestResult<GlicInstanceImpl*> WaitForGlicOpen(
      tabs::TabInterface* tab) {
    bool success = RunUntil(
        [this, tab]() {
          GlicInstance* instance = GetInstanceForTab(tab);
          return instance && instance->IsShowing();
        },
        "Failed to wait for Glic to open for tab");
    if (!success) {
      return base::unexpected("Failed to wait for Glic to open for tab");
    }
    auto* instance = GetInstanceForTab(tab);
    if (!instance) {
      return base::unexpected("Glic instance not found for tab after opening");
    }
    return instance;
  }

  // Waits for the Glic UI to be closed. Defaults to the only glic instance,
  // but can be specified.
  TestResult<> WaitForGlicClose(GlicInstanceImpl* instance = nullptr) {
    std::optional<InstanceId> id =
        instance ? std::make_optional(instance->id()) : std::nullopt;
    bool success = RunUntil(
        [this, id]() {
          GlicInstanceImpl* target =
              id ? GetInstanceById(*id) : GetOnlyGlicInstance();
          if (!target) {
            return true;
          }
          return !target->HasActiveEmbedder() && !target->IsShowing();
        },
        "Failed to close Glic UI");
    if (!success) {
      return base::unexpected("Failed to close Glic UI");
    }
    return base::ok();
  }

  // Waits for the Glic instance to reach the expected hibernation state.
  [[nodiscard]] TestResult<> WaitForGlicHibernated(
      GlicInstanceImpl* instance,
      bool expected_hibernated = true) {
    return RunUntilEqual<bool>(
        [instance]() { return instance->IsHibernated(); }, expected_hibernated,
        base::StrCat({"Instance hibernation state != ",
                      expected_hibernated ? "true" : "false"}));
  }

  // Closes Glic for a given tab and waits for it to close.
  TestResult<> CloseGlicForTabAndWait(tabs::TabInterface* tab) {
    GlicInstanceImpl* instance = GetInstanceForTab(tab);
    if (!instance) {
      return base::ok();
    }
    base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();
    instance->Close(SidePanelEmbedderKey(tab), CloseOptions());
    RETURN_IF_ERROR(
        WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kClosed));

    return WaitForWebUiContentsVisibility(weak_instance.get(),
                                          content::Visibility::HIDDEN);
  }

  [[nodiscard]] TestResult<> FocusGlic(GlicInstanceImpl* instance) {
    GlicUiEmbedder* embedder = instance->GetActiveEmbedder();
    if (!embedder) {
      return base::unexpected("GlicInstance has no active embedder");
    }
    embedder->Focus();
    bool success = base::test::RunUntil([&]() {
      return instance->GetActiveEmbedder() &&
             instance->GetActiveEmbedder()->HasFocus();
    });
    if (!success) {
      return base::unexpected("Timed out waiting for Glic to gain focus");
    }
    return base::ok();
  }

  double GetZoomLevel(GlicInstanceImpl* instance) {
    content::WebContents* guest_contents =
        instance->host().web_client_contents();
    if (!guest_contents) {
      return 1.0;
    }
    double zoom_level = content::HostZoomMap::GetZoomLevel(guest_contents);
    return blink::ZoomLevelToZoomFactor(zoom_level);
  }

  [[nodiscard]] TestResult<> WaitForPanelWillOpenComplete(
      GlicInstanceImpl* instance) {
    if (base::test::RunUntil(
            [&]() { return instance->host().IsPrimaryClientOpen(); })) {
      return base::ok();
    }
    return base::unexpected("Timeout waiting for PanelWillOpen to complete");
  }

  [[nodiscard]] TestResult<> WaitForGuestFrameSubmission(
      GlicInstanceImpl* instance = nullptr) {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    if (!instance) {
      return base::unexpected("No Glic instance available");
    }
    content::RenderFrameHost* guest_frame =
        instance->host().GetGuestMainFrame();
    if (!guest_frame) {
      return base::unexpected("No Guest frame available");
    }
    content::RenderFrameSubmissionObserver frame_observer(guest_frame);
    frame_observer.WaitForAnyFrameSubmission();
    return base::ok();
  }

  void WaitForDuration(base::TimeDelta duration) {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), duration);
    run_loop.Run();
  }

  [[nodiscard]] TestResult<GlicInstanceImpl*> WaitForGlicInstanceBoundToTab(
      tabs::TabInterface* tab) {
    bool success =
        RunUntil([this, tab]() { return GetInstanceForTab(tab) != nullptr; },
                 "Failed to wait for Glic to be bound to tab");
    if (!success) {
      return base::unexpected("Failed to wait for Glic to be bound to tab");
    }
    return GetInstanceForTab(tab);
  }

  // Returns the only glic instance. CHECK fails if there is ever more than one.
  GlicInstanceImpl* GetOnlyGlicInstance() {
    return static_cast<GlicInstanceImpl*>(
        ::glic::GetOnlyGlicInstance(weak_profile_.get()));
  }

  // Returns the glic instance bound to the given tab. Returns nullptr if not
  // found.
  GlicInstanceImpl* GetInstanceForTab(tabs::TabInterface* tab) {
    return static_cast<GlicInstanceImpl*>(
        ::glic::GetInstanceForTab(weak_profile_.get(), tab));
  }

  // Returns the glic instance with the given id. Returns nullptr if not found.
  GlicInstanceImpl* GetInstanceById(InstanceId id) {
    return static_cast<GlicInstanceImpl*>(
        ::glic::GetInstanceById(weak_profile_.get(), id));
  }

  GlicInstanceCoordinatorImpl& coordinator() {
    return static_cast<GlicInstanceCoordinatorImpl&>(
        service()->instance_coordinator());
  }

  GlicActivityManager& activity_manager() {
    return service()->activity_manager();
  }

  // Opens a new tab with the given URL and wait for load to complete.
  tabs::TabInterface* CreateAndActivateTab(TabListInterface* tab_list,
                                           const GURL& url) {
    CHECK(tab_list);
    tabs::TabInterface* new_tab = tab_list->OpenTab(url, -1);
    tab_list->ActivateTab(new_tab->GetHandle());
#if BUILDFLAG(IS_ANDROID)
    // On phones the new tab animation selects the new tab again when it ends.
    // Wait for it, so that it can't undo a subsequent tab switch.
    android_ui_test_utils::WaitForBrowsingLayout(
        new_tab->GetBrowserWindowInterface());
#endif
    CHECK(content::WaitForLoadStop(new_tab->GetContents()));
    return new_tab;
  }

  tabs::TabInterface* CreateAndActivateTab(const GURL& url) {
    return CreateAndActivateTab(T::GetTabListInterface(), url);
  }

  tabs::TabInterface* CreateAndActivateTab(BrowserWindowInterface* browser,
                                           const GURL& url) {
    return CreateAndActivateTab(TabListInterface::From(browser), url);
  }

  // Opens a new background tab with the given URL and waits for load to
  // complete.
  tabs::TabInterface* CreateBackgroundTab(TabListInterface* tab_list,
                                          const GURL& url) {
    CHECK(tab_list);
    tabs::TabInterface* new_tab =
        tab_list->OpenTab(url, -1, /*foreground=*/false);
    CHECK(new_tab);
    CHECK(content::WaitForLoadStop(new_tab->GetContents()));
    return new_tab;
  }

  tabs::TabInterface* CreateBackgroundTab(const GURL& url) {
    return CreateBackgroundTab(T::GetTabListInterface(), url);
  }

  tabs::TabInterface* CreateBackgroundTab(BrowserWindowInterface* browser,
                                          const GURL& url) {
    return CreateBackgroundTab(TabListInterface::From(browser), url);
  }

  // Navigates an existing tab to the given URL and waits for load to complete.
  void NavigateTab(tabs::TabInterface& tab, const GURL& url) {
    content::NavigationController::LoadURLParams params(url);
    params.transition_type = ui::PageTransition::PAGE_TRANSITION_LINK;
    tab.GetContents()->GetController().LoadURLWithParams(params);
    CHECK(content::WaitForLoadStop(tab.GetContents()));
  }

  // Creates a new browser window and returns it. On Desktop, it will also
  // automatically create a blank tab.
  // TODO(crbug.com/530318599): CreateBrowserWindow() does not create a tab on
  // Desktop. Fix the Desktop implementation of CreateBrowserWindow() to match
  // Android, then remove the #if/#else and just use the #if part.
  [[nodiscard]] BrowserWindowInterface* CreateAdditionalBrowserWindow() {
    BrowserWindowInterface* browser = nullptr;
#if BUILDFLAG(IS_ANDROID)
    BrowserWindowCreateParams create_params = BrowserWindowCreateParams(
        BrowserWindowInterface::Type::TYPE_NORMAL, *T::GetProfile(),
        /*from_user_gesture=*/false);
    base::test::TestFuture<BrowserWindowInterface*> future;
    CreateBrowserWindow(std::move(create_params), future.GetCallback());
    browser = future.Get();
#else
    browser = T::CreateBrowser(T::GetProfile());
#endif
    CHECK(browser);
    CHECK(WaitForWindowActive(browser).has_value());
    CHECK(TabListInterface::From(browser)->GetActiveTab());
    return browser;
  }

  content::Visibility GetContentsVisibility(GlicInstanceImpl* instance) {
    EXPECT_TRUE(instance);
    content::WebContents* webui_contents = instance->host().webui_contents();
    return webui_contents ? webui_contents->GetVisibility()
                          : content::Visibility::HIDDEN;
  }

  std::string VisibilityAsString(content::Visibility visibility) {
    switch (visibility) {
      case content::Visibility::HIDDEN:
        return "HIDDEN";
      case content::Visibility::OCCLUDED:
        return "OCCLUDED";
      case content::Visibility::VISIBLE:
        return "VISIBLE";
    }
    return "UNKNOWN";
  }

  [[nodiscard]] TestResult<> WaitForWebUiContentsVisibility(
      GlicInstanceImpl* instance,
      content::Visibility visibility) {
    return RunUntilEqual(
        [&]() { return VisibilityAsString(GetContentsVisibility(instance)); },
        VisibilityAsString(visibility),
        "Timeout waiting for webui WebContents visibility to be " +
            VisibilityAsString(visibility));
  }

  void ActivateTab(tabs::TabInterface* tab) {
    CHECK(tab);
    auto* tab_list = TabListInterface::From(tab->GetBrowserWindowInterface());
    CHECK(tab_list);
    tab_list->ActivateTab(tab->GetHandle());
  }

  tabs::TabInterface* CreateUserInitiatedTab(const GURL& url) {
#if BUILDFLAG(IS_ANDROID)
    auto* tab_list = T::GetTabListInterface();
    CHECK(tab_list) << "TabListInterface is null";
    auto* tab_model = static_cast<TabModel*>(tab_list);
    Profile* profile = T::GetProfile();
    CHECK(profile) << "Profile is null";

    std::unique_ptr<content::WebContents> web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(profile));
    web_contents->GetController().LoadURL(
        url, content::Referrer(), ui::PAGE_TRANSITION_LINK, std::string());
    tabs::TabInterface* new_tab =
        tab_model->CreateTab(nullptr, std::move(web_contents), -1,
                             TabModel::TabLaunchType::FROM_CHROME_UI, false);
    tab_model->ActivateTab(new_tab->GetHandle());
    // As in `CreateAndActivateTab()`, wait for the new tab animation to end.
    android_ui_test_utils::WaitForBrowsingLayout(
        new_tab->GetBrowserWindowInterface());
    CHECK(content::WaitForLoadStop(new_tab->GetContents()));
    return new_tab;
#else
    return CreateAndActivateTab(url);
#endif
  }

  // Simulates a click on a link with the given modifiers.
  // On Android, this uses a tap with modifiers, and injects a viewport meta tag
  // to ensure coordinates are correct.
  void SimulateLinkClick(tabs::TabInterface* tab,
                         bool ctrl_key,
                         bool shift_key) {
    content::WebContents* contents = tab->GetContents();
    std::string link_id = "simulator-link";
    std::string script = base::StringPrintf(
        R"(
          (() => {
            const meta = document.createElement('meta');
            meta.name = 'viewport';
            meta.content = 'width=device-width,minimum-scale=1';
            document.head.appendChild(meta);

            const a = document.createElement('a');
            a.id = '%s';
            a.href = 'about:blank';
            a.innerText = 'Click me';
            a.style.position = 'fixed';
            a.style.left = '0';
            a.style.top = '0';
            a.style.width = '100vw';
            a.style.height = '100vh';
            a.style.zIndex = '9999';
            document.body.appendChild(a);
          })();
        )",
        link_id.c_str());

    content::RenderFrameSubmissionObserver frame_observer(contents);

    frame_observer.SetWaitForNextFrame();
    EXPECT_TRUE(content::ExecJs(contents, script));

    // Wait for the next frame to ensure the element is visible to the
    // compositor. Without this wait, the click might happen too early and not
    // trigger the navigation.
    frame_observer.WaitForNextFrameSubmission();

    int modifiers = 0;
    if (ctrl_key) {
#if BUILDFLAG(IS_MAC)
      modifiers |= blink::WebInputEvent::kMetaKey;
#else
      modifiers |= blink::WebInputEvent::kControlKey;
#endif
    }
    if (shift_key) {
      modifiers |= blink::WebInputEvent::kShiftKey;
    }

    gfx::Point point = gfx::ToFlooredPoint(
        content::GetCenterCoordinatesOfElementWithId(contents, link_id));

#if BUILDFLAG(IS_ANDROID)
    content::SimulateTapWithModifiersAt(contents, modifiers, point);
#else
    content::SimulateMouseClickAt(contents, modifiers,
                                  blink::WebMouseEvent::Button::kLeft, point);
#endif
  }

  TestResult<> WaitForActiveEmbedderToMatchTab(GlicInstanceImpl* instance,
                                               tabs::TabInterface* tab) {
    CHECK(tab);
    CHECK(instance);
    return RunUntilEqual(
        [&]() { return instance->GetActiveEmbedderTabForTesting(); }, tab,
        "Timeout waiting for active embedder to match tab");
  }

  TestResult<> WaitForEmbedderActivationOrPeek(GlicInstanceImpl* instance,
                                               tabs::TabInterface* tab) {
    CHECK(tab);
    CHECK(instance);

    auto* side_panel_coordinator = GlicSidePanelCoordinator::GetForTab(tab);
    bool supports_peek =
        side_panel_coordinator && side_panel_coordinator->SupportsPeek();

    if (supports_peek) {
      RETURN_IF_ERROR(RunUntilEqual(
          [&]() { return instance->GetEmbedderForTab(tab) != nullptr; }, true,
          "Timeout waiting for embedder to bind"));
      RETURN_IF_ERROR(
          WaitForSidePanelState(tab, GlicSidePanelCoordinator::State::kPeek));
      return WaitForWebUiContentsVisibility(instance,
                                            content::Visibility::HIDDEN);
    } else {
      RETURN_IF_ERROR(RunUntilEqual(
          [&]() { return instance->GetActiveEmbedderTabForTesting(); }, tab,
          "Timeout waiting for active embedder to match tab"));
      return WaitForWebUiContentsVisibility(instance,
                                            content::Visibility::VISIBLE);
    }
  }

  bool IsNoWebviewEnabled() {
    return GlicKeyedService::IsNoWebviewEnabled(T::GetProfile());
  }

  [[nodiscard]] TestResult<> WaitForWebUiState(mojom::WebUiState state) {
    if (IsNoWebviewEnabled()) {
      if (state == mojom::WebUiState::kReady) {
        return WaitForGlicClient();
      } else {
        return base::unexpected(
            "WaitForWebUiState does not work with GlicNoWebview");
      }
    }
    auto state_to_string = [](mojom::WebUiState state) -> std::string {
      std::stringstream ss;
      ss << state;
      return ss.str();
    };
    return RunUntilEqual(
        [&]() -> std::string {
          GlicInstanceImpl* instance = GetOnlyGlicInstance();
          if (!instance) {
            return "no instance";
          }
          return state_to_string(instance->host().GetPrimaryWebUiState());
        },
        state_to_string(state));
  }

  [[nodiscard]] TestResult<> WaitForErrorPanelType(
      std::optional<mojom::ErrorPanelType> expected_type,
      GlicInstance* instance = nullptr) {
    CHECK(IsNoWebviewEnabled())
        << "WaitForErrorPanelType only works with GlicNoWebview";
    auto type_to_string =
        [](std::optional<mojom::ErrorPanelType> type) -> std::string {
      if (!type) {
        return "none";
      }
      std::stringstream ss;
      ss << *type;
      return ss.str();
    };
    return RunUntilEqual(
        [&, instance, type_to_string]() -> std::string {
          GlicInstanceImpl* target = GetInstanceImpl(instance);
          if (!target) {
            return "no instance";
          }
          auto* manager = static_cast<GlicNoWebviewContentsManager*>(
              target->host().contents_manager());
          if (!manager) {
            return "no contents manager";
          }
          return type_to_string(manager->error_type());
        },
        type_to_string(expected_type), "Timeout waiting for error panel type");
  }

  [[nodiscard]] TestResult<> WaitForOverlayErrorPanel(
      mojom::ErrorPanelType error_panel_type,
      GlicInstance* instance = nullptr) {
    if (!IsNoWebviewEnabled()) {
      return base::unexpected(
          "kGlicNoWebview must be enabled to use WaitForOverlayErrorPanel()");
    }
    RETURN_IF_ERROR(WaitForErrorPanelType(error_panel_type, instance));
    GlicInstanceImpl* target = GetInstanceImpl(instance);
    if (target) {
      auto* manager = static_cast<GlicNoWebviewContentsManager*>(
          target->host().contents_manager());
      if (manager && manager->overlay_contents()) {
        if (!content::WaitForLoadStop(manager->overlay_contents())) {
          return base::unexpected("WaitForLoadStop failed on overlay_contents");
        }
      }
    }
    return base::ok();
  }

  [[nodiscard]] TestResult<> WaitForDisplayState(
      GlicNoWebviewContentsManager::DisplayState display_state,
      GlicInstance* instance = nullptr) {
    if (!IsNoWebviewEnabled()) {
      return WaitForWebUiState(mojom::WebUiState::kReady);
    }
    auto to_string =
        [](GlicNoWebviewContentsManager::DisplayState state) -> std::string {
      std::stringstream ss;
      ss << state;
      return ss.str();
    };
    return RunUntilEqual(
        [&, instance, to_string]() -> std::string {
          GlicInstanceImpl* target = GetInstanceImpl(instance);
          if (!target) {
            return "no instance";
          }
          auto* manager = static_cast<GlicNoWebviewContentsManager*>(
              target->host().contents_manager());
          if (!manager) {
            return "no contents manager";
          }
          return to_string(manager->state());
        },
        to_string(display_state));
  }

  // Waits until the glic guest is visible in the glic view. This does not
  // guarantee the glic view is itself visible.
  [[nodiscard]] TestResult<> WaitUntilGuestIsShowing(
      GlicInstance* instance = nullptr) {
    if (!IsNoWebviewEnabled()) {
      return WaitForWebUiState(mojom::WebUiState::kReady);
    }
    return WaitForDisplayState(
        GlicNoWebviewContentsManager::DisplayState::kShowingGuest, instance);
  }

  [[nodiscard]] TestResult<> WaitForGuestState(
      GlicNoWebviewContentsManager::GuestState guest_state,
      GlicInstance* instance = nullptr) {
    if (!IsNoWebviewEnabled()) {
      return base::unexpected(
          "WaitForGuestState only works with GlicNoWebview");
    }
    auto to_string =
        [](GlicNoWebviewContentsManager::GuestState state) -> std::string {
      switch (state) {
        case GlicNoWebviewContentsManager::GuestState::kLoading:
          return "kLoading";
        case GlicNoWebviewContentsManager::GuestState::kReady:
          return "kReady";
        case GlicNoWebviewContentsManager::GuestState::kLogin:
          return "kLogin";
        case GlicNoWebviewContentsManager::GuestState::kGuestError:
          return "kGuestError";
        case GlicNoWebviewContentsManager::GuestState::kSecurityInterstitial:
          return "kSecurityInterstitial";
      }
    };
    return RunUntilEqual(
        [&, instance, to_string]() -> std::string {
          GlicInstanceImpl* target = GetInstanceImpl(instance);
          if (!target) {
            return "no instance";
          }
          auto* manager = static_cast<GlicNoWebviewContentsManager*>(
              target->host().contents_manager());
          if (!manager) {
            return "no contents manager";
          }
          return to_string(manager->guest_state().get());
        },
        to_string(guest_state), "Timeout waiting for guest state");
  }
  GlicKeyedService* service() {
    GlicKeyedService* service = GlicKeyedService::Get(weak_profile_.get());
    CHECK(service);
    return service;
  }
  BrowserWindowInterface* GetBrowser() {
    return T::GetTabListInterface()
        ->GetActiveTab()
        ->GetBrowserWindowInterface();
  }

  // Returns a simple URL for testing that is guaranteed to load properly via
  // the embedded test server.
  GURL GetSimpleTestUrl() { return GetTestUrl("page.html"); }

  GURL GetTestUrl(const std::string& file_name) {
    return T::embedded_test_server()->GetURL("/test_data/" + file_name);
  }

  void SetGlicPagePath(const std::string& glic_page_path) {
    glic_test_environment_.SetGlicPagePath(glic_page_path);
  }

  // Adds a query param to the URL that will be used to load the mock glic.
  // Must be called before `SetUpCommandLine()`. Both `key` and `value` (if
  // specified) will be URL-encoded for safety.
  void AddMockGlicQueryParam(const std::string_view& key,
                             const std::string_view& value = "") {
    glic_test_environment_.AddMockGlicQueryParam(key, value);
  }

  GURL GetGuestURL() { return glic_test_environment_.GetGuestURL(); }

  // Waits for the glic client to become usable.
  //
  // This waits on `ClientLoadState`, not on the raw connection: a client that
  // connected and then failed is not something a test can drive, so waiting
  // for `kReady` is what callers actually want. It also makes the failure
  // message say which states were seen instead of just "not connected".
  [[nodiscard]] TestResult<void> WaitForGlicClient(
      GlicInstance* instance = nullptr) {
    auto* instance_impl = GetInstanceImpl(instance);
    return RunUntilEqual(
        [&]() { return instance_impl->host().client_load_state(); },
        ClientLoadState::kReady,
        "WaitForGlicClient: client did not become ready");
  }

  // Create an actor task for the instance.
  [[nodiscard]] TestResult<actor::TaskId> CreateActorTask(
      GlicInstance* instance = nullptr) {
    auto instance_impl = GetInstanceImpl(instance);
    base::test::TestFuture<
        base::expected<int32_t, glic::mojom::CreateTaskErrorReason>>
        create_task_future;
    RETURN_IF_ERROR(WaitForGlicClient(instance));
    instance_impl->GetActorTaskManager()
        ->GetClientSessionForTesting()
        ->CreateTask(actor::webui::mojom::TaskOptions::New(),
                     create_task_future.GetCallback());
    return create_task_future.Get()
        .transform(
            [](int32_t id) -> actor::TaskId { return actor::TaskId(id); })
        .transform_error([](const auto& e) -> std::string {
          std::stringstream ss;
          ss << "Failed to create actor task: " << e;
          return ss.str();
        });
  }

 protected:
  GlicTestEnvironment& glic_test_environment() {
    return glic_test_environment_;
  }

  GlicInstanceImpl* GetInstanceImpl(GlicInstance* instance = nullptr) {
    if (!instance) {
      instance = GetOnlyGlicInstance();
    }
    return static_cast<GlicInstanceImpl*>(instance);
  }

  ui::Accelerator GetAccelerator(LocalHotkeyManager::Command command) {
    if (command == LocalHotkeyManager::Command::kFocusToggle ||
        command == LocalHotkeyManager::Command::kCaptureRegion ||
        command == LocalHotkeyManager::Command::kPanelToggle) {
      return LocalHotkeyManager::GetDefaultAccelerator(command);
    }
    auto static_accels = LocalHotkeyManager::GetStaticAccelerators(command);
    CHECK(!static_accels.empty());
    return static_accels[0];
  }

  void TriggerHotkey(ui::Accelerator accelerator) {
#if BUILDFLAG(IS_ANDROID)
    gfx::NativeWindow window = GetBrowser()->GetWindow()->GetNativeWindow();
    CHECK(window);
    int accelerator_state = ui_controls::kNoAccelerator;
    if (accelerator.IsCtrlDown()) {
      accelerator_state |= ui_controls::kControl;
    }
    if (accelerator.IsShiftDown()) {
      accelerator_state |= ui_controls::kShift;
    }
    if (accelerator.IsAltDown()) {
      accelerator_state |= ui_controls::kAlt;
    }
    if (accelerator.IsCmdDown()) {
      accelerator_state |= ui_controls::kCommand;
    }
    ui_controls::SendKeyEvents(
        window, accelerator.key_code(),
        ui_controls::kKeyPress | ui_controls::kKeyRelease, accelerator_state);
#else
    views::Widget* widget = views::Widget::GetWidgetForNativeWindow(
        GetBrowser()->GetWindow()->GetNativeWindow());
    CHECK(widget);
    views::FocusManager* focus_manager = widget->GetFocusManager();
    CHECK(focus_manager);
    focus_manager->ProcessAccelerator(accelerator);
#endif
  }

  void TriggerHotkey(LocalHotkeyManager::Command command) {
    TriggerHotkey(GetAccelerator(command));
  }

  void TriggerCtrlWheel(content::WebContents* web_contents, bool zoom_in) {
    CHECK(web_contents);
    content::RenderWidgetHost* rwh =
        web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
    CHECK(rwh);

    blink::WebMouseWheelEvent wheel_event(
        blink::WebInputEvent::Type::kMouseWheel,
        blink::WebInputEvent::kControlKey, base::TimeTicks::Now());

    if (rwh->GetView()) {
      const gfx::Rect view_bounds = rwh->GetView()->GetViewBounds();
      const gfx::Point center_in_widget(view_bounds.width() / 2,
                                        view_bounds.height() / 2);
      wheel_event.SetPositionInWidget(center_in_widget.x(),
                                      center_in_widget.y());
      wheel_event.SetPositionInScreen(view_bounds.CenterPoint().x(),
                                      view_bounds.CenterPoint().y());
    }

    wheel_event.delta_units = ui::ScrollGranularity::kScrollByLine;
    wheel_event.delta_y =
        (zoom_in ? 1.0 : -1.0) * ui::MouseWheelEvent::kWheelDelta;
    wheel_event.wheel_ticks_y = (zoom_in ? 1.0 : -1.0);
    wheel_event.event_action =
        blink::WebMouseWheelEvent::EventAction::kPageZoom;
    wheel_event.phase = blink::WebMouseWheelEvent::kPhaseBegan;
    rwh->ForwardWheelEvent(wheel_event);
  }

  void TriggerCtrlWheel(GlicInstanceImpl* instance, bool zoom_in) {
    CHECK(instance);
    content::WebContents* web_contents = instance->host().webui_contents();
    TriggerCtrlWheel(web_contents, zoom_in);
  }

 private:
  // Hide functionality not available on Android to discourage use.
  // Callers can instead use, e.g. PlatformBrowserTest::browser(), or
  // redeclare PlatformBrowserTest::browser as public on the test fixture.
#if !BUILDFLAG(IS_ANDROID)
  // Alternative: CreateAndActivateTab(GURL("about:blank"))
  using T::AddBlankTabAndShow;
  // Alternative: GetBrowser()
  using T::browser;
  // Alternative:
  // chrome/browser/ui/browser_window/public/create_browser_window.h.
  using T::CreateBrowser;
  using T::CreateBrowserForApp;
  using T::CreateBrowserForPopup;
  using T::CreateIncognitoBrowser;
  using T::OpenURLOffTheRecord;
#endif
  GlicTestEnvironment glic_test_environment_;
  // Optional override for the HTTPS server hosting the guest; see
  // set_glic_https_test_server(). Not owned.
  raw_ptr<net::test_server::EmbeddedTestServer> glic_https_test_server_ =
      nullptr;
  base::test::ScopedFeatureList scoped_feature_list_;
  feature_engagement::test::ScopedIphFeatureList scoped_iph_feature_list_;
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  std::unique_ptr<views::test::MockActivationController> activation_controller_;
#endif
  // Weak reference to the main test profile initialized during setup, allowing
  // safe profile access during teardown even if all browser windows were
  // closed.
  base::WeakPtr<Profile> weak_profile_;
};

using GlicBrowserTest = GlicBrowserTestMixin<PlatformBrowserTest>;

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TEST_SUPPORT_GLIC_BROWSER_TEST_H_
