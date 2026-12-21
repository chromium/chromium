// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/json/json_reader.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/utils.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/timer/elapsed_timer.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/ui/actor_ui_state_manager.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "chrome/browser/actor/ui/states/tab_indicator_state.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_cui_tracker.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_passkeys.h"
#include "chrome/browser/glic/selection/selection_context.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/glic_invoke_handler.h"
#include "chrome/browser/glic/service/glic_invoke_preparation.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/metrics/glic_instance_helper_metrics.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_histogram_tester.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/structured_metrics_test_util.h"
#include "chrome/browser/glic/test_support/test_result.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/enterprise/data_controls/core/browser/prefs.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/memory_coordinator_browsertest_util.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#endif

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
#include "components/metrics/structured/event.h"
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/test/test_structured_metrics_recorder.h"
#endif

#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/android/application_status_listener.h"
#include "base/feature_list.h"
#include "base/location.h"
#include "base/metrics/field_trial.h"
#include "base/task/sequenced_task_runner.h"
#include "content/public/browser/visibility.h"
#else
#include <memory>

#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog_test_helper.h"
#include "chrome/browser/glic/test_support/fake_glic_side_panel_coordinator.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/test/base/ui_test_utils.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#endif

namespace glic {

namespace {

mojom::AdditionalContextPtr CreateMockAdditionalContext(
    const std::string& mime_type = "image/png",
    const std::vector<uint8_t>& data = {0x89, 0x50, 0x4E, 0x47}) {
  auto context_mojom = mojom::AdditionalContext::New();
  context_mojom->source = mojom::AdditionalContextSource::kShareContextMenu;
  context_mojom->name = "https://example.com/image.png";

  auto context_data = mojom::ContextData::New();
  context_data->mime_type = mime_type;
  context_data->data = mojo_base::BigBuffer(data);

  context_mojom->parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(context_data)));

  return context_mojom;
}

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
std::optional<int64_t> GetInvokeStartedMetric(
    metrics::structured::TestStructuredMetricsRecorder& recorder,
    std::string_view metric) {
  return GetSingleEventIntMetric(
      recorder.GetEvents(),
      metrics::structured::events::v2::glic::InvokeStarted().event_name(),
      metric);
}

std::optional<int64_t> GetInvokeTerminatedMetric(
    metrics::structured::TestStructuredMetricsRecorder& recorder,
    std::string_view metric) {
  return GetSingleEventIntMetric(
      recorder.GetEvents(),
      metrics::structured::events::v2::glic::InvokeTerminated().event_name(),
      metric);
}
#endif  // BUILDFLAG(STRUCTURED_METRICS_ENABLED)

}  // namespace

class GlicInvokeBrowserTest : public GlicBrowserTestMixin<PlatformBrowserTest> {
 public:
  GlicInvokeBrowserTest() = default;
  ~GlicInvokeBrowserTest() override = default;

 protected:
  static InvokeWithAutoSubmitPasskey GetPassKey() {
    return InvokeWithAutoSubmitPasskeyProvider::GetPassKey();
  }

  static InvokeErrorDiagnosticsPasskey GetErrorDiagnosticsPassKey() {
    return InvokeErrorDiagnosticsPasskeyProvider::GetPassKey();
  }

  static void SetOnErrorWithDiagnostics(
      GlicInvokeOptions& options,
      base::OnceCallback<void(GlicInvokeError, std::string)> callback) {
    options.SetOnErrorWithDiagnostics(GetErrorDiagnosticsPassKey(),
                                      std::move(callback));
  }

  // Puts `instance` into live (audio) mode, as the web client would.
  [[nodiscard]] TestResult<> EnterLiveMode(GlicInstanceImpl* instance) {
    RETURN_IF_ERROR(WaitForGlicClient(instance));
    instance->OnInteractionModeChange(mojom::WebClientMode::kAudio);
    if (!instance->IsLiveMode()) {
      return base::unexpected("EnterLiveMode: instance is not in live mode");
    }
    return base::ok();
  }

  // Opens Glic for the active tab, detaches it into the floating panel, and
  // puts it into live mode. The active tab stays bound to the instance.
  [[nodiscard]] TestResult<GlicInstanceImpl*> OpenLiveModeFloatyForActiveTab() {
    ASSIGN_OR_RETURN(GlicInstanceImpl * instance,
                     OpenGlicForActiveTabAndWaitIdle());
    if (!instance->IsDetached()) {
      instance->Detach(*GetTabListInterface()->GetActiveTab());
      bool success = RunUntil([instance]() { return instance->IsDetached(); },
                              "Failed to wait for Glic to detach");
      if (!success) {
        return base::unexpected("Failed to wait for Glic to detach");
      }
    }
    RETURN_IF_ERROR(EnterLiveMode(instance));
    return instance;
  }

  // Opens glic for the active tab and waits until it is fully idle: the
  // invocation that opened the panel has terminated and the client has
  // finished loading.
  //
  // `OpenGlicForActiveTab()` only waits for the panel to be open; the
  // invocation that opened it may still be running. Tests that manipulate the
  // client load state must wait for it, otherwise that invocation observes the
  // manipulated state and records an extra `Glic.InvokeResult2` sample. Driving
  // the open with an invocation of our own lets us wait for it to report
  // completion, which happens after `WaitForClientReadyTask` has run and so
  // also means the client is ready.
  [[nodiscard]] TestResult<GlicInstanceImpl*>
  OpenGlicForActiveTabAndWaitIdle() {
    tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
    base::test::TestFuture<void> success_future;
    GlicInvokeOptions options(glic::Target(*tab),
                              mojom::InvocationSource::kTopChromeButton);
    options.on_success = success_future.GetCallback();

    coordinator().Invoke(std::move(options));

    if (!success_future.Wait()) {
      return base::unexpected("Timed out opening glic for the active tab");
    }
    GlicInstanceImpl* instance = GetInstanceForTab(tab);
    if (!instance) {
      return base::unexpected("No glic instance is bound to the active tab");
    }
    return instance;
  }

  // Makes the web client go away for good by crashing the guest renderer, and
  // waits for the resulting load failure to reach the host.
  //
  // `Host` derives readiness from the web client connection, and hosts can
  // only report failure, so a test cannot fake a non-ready client while a
  // healthy one is connected; it has to actually become unusable. Navigating
  // the guest away drops the load and keeps the client up, so the renderer is
  // killed instead to reach the host.
  [[nodiscard]] TestResult<> DisconnectWebClient(GlicInstanceImpl* instance) {
    content::RenderProcessHost* client_process =
        instance->host().GetWebClientRenderProcessHost();
    if (!client_process) {
      return base::unexpected("Glic has no web client render process");
    }
    {
      content::ScopedAllowRendererCrashes allow_crashes(client_process);
      content::RenderProcessHostWatcher process_gone(
          client_process,
          content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
      if (!client_process->Shutdown(content::RESULT_CODE_KILLED)) {
        return base::unexpected(
            "Failed to shut down web client render process");
      }
      process_gone.Wait();
    }
    // Losing the client makes the host page report a load failure. Waiting for
    // it means the reported state has settled, so the tests below can drive it
    // without racing against that report.
    return WaitForClientLoadState(instance, ClientLoadState::kError);
  }

#if BUILDFLAG(IS_ANDROID)
  // On Android, child terminations only report TERMINATION_STATUS_OOM_PROTECTED
  // or TERMINATION_STATUS_NORMAL_TERMINATION, both of which map to
  // kGuestProcessGone.
  static constexpr auto kDisconnectedClientErrorReason =
      ClientLoadErrorReason::kGuestProcessGone;
  static constexpr std::string_view kDisconnectedClientDiagnostic =
      "stage=WAIT_FOR_CLIENT_READY;load_state_at_start=LOADING;"
      "load_error=GUEST_PROCESS_GONE";
#else
  static constexpr auto kDisconnectedClientErrorReason =
      ClientLoadErrorReason::kGuestProcessKilled;
  static constexpr std::string_view kDisconnectedClientDiagnostic =
      "stage=WAIT_FOR_CLIENT_READY;load_state_at_start=LOADING;"
      "load_error=GUEST_PROCESS_KILLED";
#endif

  // Waits for `instance`'s host to reach `expected_state` via `Host::Observer`.
  [[nodiscard]] TestResult<> WaitForClientLoadState(
      GlicInstanceImpl* instance,
      ClientLoadState expected_state) {
    if (instance->host().client_load_state() == expected_state) {
      return base::ok();
    }
    class StateObserver : public Host::Observer {
     public:
      StateObserver(Host& host, ClientLoadState target) : target_(target) {
        observation_.Observe(&host);
      }
      void ClientLoadStateChanged(ClientLoadState state) override {
        if (state == target_) {
          observation_.Reset();
          future_.SetValue();
        }
      }
      bool Wait() { return future_.Wait(); }

     private:
      const ClientLoadState target_;
      base::ScopedObservation<Host, Host::Observer> observation_{this};
      base::test::TestFuture<void> future_;
    };
    StateObserver observer(instance->host(), expected_state);
    if (!observer.Wait()) {
      return base::unexpected(
          "Timed out waiting for Host::client_load_state()");
    }
    return base::ok();
  }

  void AddDataControlsRule(std::string_view rule_json) {
    ScopedListPrefUpdate list(GetProfile()->GetPrefs(),
                              data_controls::kDataControlsRulesPref);
    list->Append(base::test::ParseJsonDict(rule_json));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithInvalidTab) {
  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = ExistingTab{tabs::TabHandle::Null()};
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidTab);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.InvocationSource",
                                      mojom::InvocationSource::kOsButton, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kInvalidTab, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kInvalidTab, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithTabDestroyedBeforeInvoke) {
  // 1. Create a new tab and get its handle.
  tabs::TabInterface* tab = CreateUserInitiatedTab(GURL("about:blank"));
  tabs::TabHandle handle = tab->GetHandle();
  ASSERT_TRUE(handle.Get());

  // 2. Close/destroy the tab.
  tab->Close();
  ASSERT_FALSE(handle.Get());

  // 3. Try to invoke Glic targeting the destroyed tab.
  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = ExistingTab{handle};
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // 4. It should fail with GlicInvokeError::kTabClosed because the handle is
  // invalid now.
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kTabClosed);
  histogram_tester.ExpectUniqueSample("Glic.Invoke.InvocationSource",
                                      mojom::InvocationSource::kOsButton, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kTabClosed, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kTabClosed, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithEmptyConversationId) {
  base::test::TestFuture<GlicInvokeError> error_future;
  base::test::TestFuture<GlicInvokeError, std::string> diagnostics_future;
  GlicInvokeOptions options(glic::Target(glic::ConversationId("")),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  SetOnErrorWithDiagnostics(options, diagnostics_future.GetCallback());
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConversationId);
  EXPECT_EQ(
      diagnostics_future.Get(),
      std::make_tuple(GlicInvokeError::kInvalidConversationId, std::string()));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithValidConversationIdSmokeTest) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(
      glic::Target(*tab, glic::ConversationId("test-conversation-id")),
      mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  EXPECT_FALSE(GetInstanceForTab(tab));

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithNewConversationSpawnsNewInstance) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance1, OpenGlicForActiveTab());
  EXPECT_EQ(GetInstanceForTab(tab), instance1);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab, glic::NewConversation{}),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  auto* instance2 = GetInstanceForTab(tab);
  ASSERT_TRUE(instance2);
  EXPECT_NE(instance1, instance2);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeFailsWhenProfileNotEnabled) {
  ScopedGlicCapability scoped_glic_capability(GetProfile(), false);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kProfileNotEnabled);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ToggleOpensSidePanelForAnchoredIneligibleUser) {
  GlicHistogramTester histogram_tester;
  ScopedGlicCapability scoped_glic_capability(GetProfile(), false);
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(GetProfile()));
  ASSERT_TRUE(GlicEnabling::ShouldShowGlicButton(GetProfile()));
  ASSERT_FALSE(GlicEnabling::IsEnabledForProfile(GetProfile()));
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kIneligibleAccount);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(tab);

  service()->ToggleUI(tab->GetBrowserWindowInterface(),
                      /*prevent_close=*/false,
                      mojom::InvocationSource::kTopChromeButton);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  // The toggle is a regular invocation: the panel opens so the WebUI can show
  // the ineligibility screen, which it reports as a client load failure, and
  // the invocation fails fast with kClientLoadError rather than being
  // rejected up front.
  ASSERT_OK(WaitForClientLoadState(instance, ClientLoadState::kError));
  EXPECT_FALSE(instance->IsInvoking());
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.TopChromeButton",
                                      GlicInvokeError::kClientLoadError, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kClientLoadError, 1);
  histogram_tester.ExpectBucketCount("Glic.InvokeResult2",
                                     GlicInvokeError::kProfileNotEnabled, 0);

  // Toggling a second time should close the side panel cleanly.
  service()->ToggleUI(tab->GetBrowserWindowInterface(),
                      /*prevent_close=*/false,
                      mojom::InvocationSource::kTopChromeButton);

  ASSERT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithInvalidInstanceId) {
  base::test::TestFuture<GlicInvokeError> error_future;
  InstanceId invalid_id("non-existent-instance-id");
  GlicInvokeOptions options(glic::Target(invalid_id),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInstanceNotFound);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWhenWebClientAlreadySet) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  // Open Glic to set it up.
  ASSERT_OK(OpenGlicForActiveTab());

  auto* instance = GetInstanceForTab(tab);

  // Wait until setup is complete
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return instance->host().IsWebClientConnected(); }));

  // Now, invoke should hit the fast path.
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // The success callback should be called relatively quickly via fast-pathing
  // through IsReady(), without waiting for WebClientConnected. However, it is
  // still asynchronous due to the Mojo IPC, so we must Wait().
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeBeforeWebClientSet) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  // Call invoke. This will create the instance and wait for WebClientSet.
  coordinator().Invoke(std::move(options));

  // The success callback should be called after observing WebClientSet.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeCallsOnClientConnected) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<base::WeakPtr<GlicInstance>> connected_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.on_client_connected = connected_future.GetCallback();

  // Verify there is no connected web client before starting.
  auto* instance_before = GetInstanceForTab(tab);
  EXPECT_TRUE(!instance_before ||
              !instance_before->host().IsWebClientConnected());

  // Call invoke. This will create the instance and wait for WebClientSet.
  coordinator().Invoke(std::move(options));

  // The connected callback should be called after observing WebClientSet.
  EXPECT_TRUE(connected_future.Wait());

  // Verify that there is a connected web client when our callback fires.
  base::WeakPtr<GlicInstance> instance = connected_future.Get();
  ASSERT_TRUE(instance);
  auto* instance_impl = static_cast<GlicInstanceImpl*>(instance.get());
  EXPECT_TRUE(instance_impl->host().IsWebClientConnected());

  // Verify that the passed instance is the correct one.
  EXPECT_EQ(instance.get(), GetInstanceForTab(tab));

  // The success callback should be called after full completion.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithoutActionableOptionsSucceeds) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  // Call invoke without any actionable fields (empty prompts, empty payload,
  // etc.).
  coordinator().Invoke(std::move(options));

  // The success callback should be called immediately after panel creation.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithActionableOptionsSucceeds) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.prompts.push_back("Actionable prompt");
  options.on_success = success_future.GetCallback();

  // Call invoke with an actionable field to ensure the IPC triggers correctly.
  coordinator().Invoke(std::move(options));

  // The success callback should be called after the web client acks the mojo
  // call.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeCallsOnConversationIdReady) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<std::string> conversation_id_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.on_conversation_id_ready =
      conversation_id_future.GetCallback();

  // Call invoke with auto-submit.
  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  // Simulate the client registering a conversation.
  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(instance);

  const std::string expected_conversation_id = "test_conversation_id";
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = expected_conversation_id;
  instance->RegisterConversation(std::move(info), base::DoNothing());

  // The callback should be called with the correct conversation ID.
  EXPECT_EQ(conversation_id_future.Get(), expected_conversation_id);

  // The success callback should be called after full completion.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithAutoSubmitHidden) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<std::string> conversation_id_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.on_conversation_id_ready =
      conversation_id_future.GetCallback();
  auto_submit_options.show_panel = false;

  // Call invoke with auto-submit in background (hidden).
  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(instance);

  // Simulate the client registering a conversation (which completes the flow).
  const std::string expected_conversation_id = "test_conversation_id";
  auto info = mojom::ConversationInfo::New();
  info->conversation_id = expected_conversation_id;
  instance->RegisterConversation(std::move(info), base::DoNothing());

  // The conversation ID should be passed to our callback.
  EXPECT_EQ(conversation_id_future.Get(), expected_conversation_id);

  // The success callback should be called after full completion.
  EXPECT_TRUE(success_future.Wait());

  // The instance should be connected.
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  // BUT the panel must NOT be showing and its visibility must be HIDDEN.
  EXPECT_FALSE(instance->IsShowing());
  EXPECT_OK(
      WaitForActiveContentsVisibility(instance, content::Visibility::HIDDEN));
}

#if BUILDFLAG(IS_ANDROID)
namespace {

void NotifyAndFlushApplicationState(base::android::ApplicationState state) {
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(state);
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Invokes Glic with auto-submit on `tab` without showing the panel, and returns
// the instance. The client stays in hidden initialization.
GlicInstanceImpl* InvokeHidden(GlicInstanceCoordinatorImpl& coordinator,
                               tabs::TabInterface& tab,
                               InvokeWithAutoSubmitPasskey passkey) {
  GlicInvokeOptions options(glic::Target(tab),
                            mojom::InvocationSource::kOsButton);
  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.show_panel = false;
  coordinator.InvokeWithAutoSubmit(passkey, std::move(options),
                                   std::move(auto_submit_options));
  return coordinator.GetInstanceImplForTab(&tab);
}

// Reloads the host while offscreen rendering is active and checks that the new
// contents, not the destroyed ones, are attached to the offscreen window. Then
// stops hidden initialization and checks that the new contents are detached
// from the offscreen window before showing the panel.
void ExpectReloadMovesOffscreenRenderingToNewContents(
    GlicInstanceImpl& instance,
    tabs::TabInterface& tab) {
  ASSERT_TRUE(instance.is_offscreen_rendering_active_for_testing());
  content::WebContents* old_contents = instance.host().web_client_contents();
  ASSERT_TRUE(old_contents);
  content::WebContentsDestroyedWatcher old_contents_watcher(old_contents);

  instance.host().Reload();
  EXPECT_TRUE(old_contents_watcher.IsDestroyed());

  EXPECT_TRUE(instance.is_offscreen_rendering_active_for_testing());
  content::WebContents* new_contents = instance.host().web_client_contents();
  ASSERT_TRUE(new_contents);
  gfx::NativeWindow offscreen_window = new_contents->GetTopLevelNativeWindow();
  ASSERT_TRUE(offscreen_window);
  EXPECT_NE(offscreen_window, tab.GetContents()->GetTopLevelNativeWindow());

  instance.SetHiddenInitializing(false);
  EXPECT_FALSE(instance.is_offscreen_rendering_active_for_testing());
  EXPECT_FALSE(new_contents->GetTopLevelNativeWindow());

  instance.Show(ShowOptions::ForSidePanel(tab));
  EXPECT_TRUE(instance.IsShowing());
}

// Destroys the host contents while offscreen rendering is active, then shows
// the panel. Offscreen rendering must stop with the destroyed contents and
// must not stay attached to the contents created for the panel.
void ExpectHibernateThenShowStopsOffscreenRendering(GlicInstanceImpl& instance,
                                                    tabs::TabInterface& tab) {
  ASSERT_TRUE(instance.is_offscreen_rendering_active_for_testing());
  content::WebContents* old_contents = instance.host().web_client_contents();
  ASSERT_TRUE(old_contents);
  content::WebContentsDestroyedWatcher old_contents_watcher(old_contents);

  instance.Hibernate(GlicHibernationReason::kAwakeLimit);
  EXPECT_TRUE(old_contents_watcher.IsDestroyed());
  EXPECT_FALSE(instance.is_offscreen_rendering_active_for_testing());

  instance.Show(ShowOptions::ForSidePanel(tab));
  EXPECT_FALSE(instance.is_offscreen_rendering_active_for_testing());
  EXPECT_TRUE(instance.IsShowing());
  ASSERT_TRUE(instance.host().web_client_contents());
}

}  // namespace

class GlicInvokeOffscreenRenderingDisabledBrowserTest
    : public GlicInvokeBrowserTest {
 public:
  GlicInvokeOffscreenRenderingDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kGlicAndroidOffscreenRendering);
  }

  void TearDownOnMainThread() override {
    NotifyAndFlushApplicationState(
        base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES);
    GlicInvokeBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInvokeOffscreenRenderingDisabledBrowserTest,
                       InvokeWithAutoSubmitHiddenDoesNotAttach) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<std::string> conversation_id_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.on_conversation_id_ready =
      conversation_id_future.GetCallback();
  auto_submit_options.show_panel = false;

  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(instance);
  NotifyAndFlushApplicationState(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());
  content::WebContents* contents = instance->host().web_client_contents();
  ASSERT_TRUE(contents);
  EXPECT_FALSE(contents->GetTopLevelNativeWindow());
}

class GlicInvokeOffscreenRenderingBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeOffscreenRenderingBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kGlicAndroidOffscreenRendering);
  }

  void TearDownOnMainThread() override {
    NotifyAndFlushApplicationState(
        base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES);
    GlicInvokeBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Offscreen rendering attaches to the guest WebContents only while Chrome is in
// the background, and detaches (restoring the host's expected visibility) when
// Chrome returns to the foreground or the panel is shown.
IN_PROC_BROWSER_TEST_F(GlicInvokeOffscreenRenderingBrowserTest,
                       InvokeWithAutoSubmitHiddenAttachesToGuestContents) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<std::string> conversation_id_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.on_conversation_id_ready =
      conversation_id_future.GetCallback();
  auto_submit_options.show_panel = false;

  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(instance);

  // While Chrome is in the foreground, offscreen rendering must not attach.
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());
  content::WebContents* guest = instance->host().web_client_contents();
  ASSERT_TRUE(guest);
  EXPECT_FALSE(guest->GetTopLevelNativeWindow());

  // Moving Chrome to the background attaches the guest WebContents to the
  // offscreen window.
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      true));
  EXPECT_TRUE(guest->GetTopLevelNativeWindow());

  // Returning Chrome to the foreground stops offscreen rendering and keeps
  // visibility synchronized with `Host`'s expected visibility (still `VISIBLE`
  // while hidden init override is active).
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      false));
  EXPECT_FALSE(guest->GetTopLevelNativeWindow());
  EXPECT_EQ(guest->GetVisibility(), content::Visibility::VISIBLE);

  // Clear `Host`'s visibility override in the foreground (as happens after
  // hidden init completes while actuating), then enter background and return to
  // foreground: offscreen rendering marks `guest` `VISIBLE` in the background
  // and `Stop()` must restore `HIDDEN` visibility.
  instance->host().SetWebContentsVisibilityOverride(std::nullopt);
  EXPECT_EQ(instance->host().web_contents_visibility(),
            content::Visibility::HIDDEN);
  EXPECT_EQ(guest->GetVisibility(), content::Visibility::HIDDEN);
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      true));
  EXPECT_EQ(guest->GetVisibility(), content::Visibility::VISIBLE);
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_RUNNING_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      false));
  EXPECT_EQ(guest->GetVisibility(), content::Visibility::HIDDEN);

  // Re-enter background while `Host`'s override is active, then clear the
  // override while already attached: `UpdateState()` (triggered via
  // `ContentsCreated()`) must re-apply `VISIBLE` on the attached `guest`.
  instance->host().SetWebContentsVisibilityOverride(
      content::Visibility::VISIBLE);
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      true));
  instance->host().SetWebContentsVisibilityOverride(std::nullopt);
  EXPECT_EQ(guest->GetVisibility(), content::Visibility::HIDDEN);
  instance->ContentsCreated();
  EXPECT_TRUE(instance->is_offscreen_rendering_active_for_testing());
  EXPECT_EQ(guest->GetVisibility(), content::Visibility::VISIBLE);

  // Showing the panel stops offscreen rendering.
  instance->Show(ShowOptions::ForSidePanel(*tab));
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());
  EXPECT_TRUE(instance->IsShowing());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeOffscreenRenderingBrowserTest,
                       ReloadMovesOffscreenRenderingToNewGuestContents) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicInstanceImpl* instance = InvokeHidden(coordinator(), *tab, GetPassKey());
  ASSERT_TRUE(instance);
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      true));
  ExpectReloadMovesOffscreenRenderingToNewContents(*instance, *tab);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeOffscreenRenderingBrowserTest,
                       HibernateThenShowStopsOffscreenRendering) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicInstanceImpl* instance = InvokeHidden(coordinator(), *tab, GetPassKey());
  ASSERT_TRUE(instance);
  base::android::ApplicationStatusListener::NotifyApplicationStateChange(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  ASSERT_OK(RunUntilEqual(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); },
      true));
  ExpectHibernateThenShowStopsOffscreenRendering(*instance, *tab);
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeOffscreenRenderingBrowserTest,
    AwaitingResponseKeepsOffscreenRenderingActiveUntilStopped) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  // Panel is visible, so offscreen rendering is inactive.
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());

  // Closing the panel while awaiting a response only attaches offscreen
  // rendering once Chrome is in the background. Mark the instance non-blank
  // first so closing does not arm the 1-second blank-instance deletion timer.
  PreventDeletionOnClose(instance);
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());

  NotifyAndFlushApplicationState(
      base::android::APPLICATION_STATE_HAS_STOPPED_ACTIVITIES);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return instance->is_offscreen_rendering_active_for_testing(); }));

  // Completing the response detaches offscreen rendering.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponseReady(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());

  // Re-entering kResponding while hidden re-attaches offscreen rendering, and
  // showing the panel detaches it.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_TRUE(instance->is_offscreen_rendering_active_for_testing());
  instance->Show(ShowOptions::ForSidePanel(*tab));
  EXPECT_FALSE(instance->is_offscreen_rendering_active_for_testing());
}
#endif

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithWaitForPanelOpen) {
  // Create a tab with a loaded page to measure width.
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

#if !BUILDFLAG(IS_ANDROID)
  // Measure page width before invocation.
  int width_before =
      content::EvalJs(tab->GetContents(), "window.innerWidth").ExtractInt();
#endif  // !BUILDFLAG(IS_ANDROID)

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.wait_for_panel_open = true;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  // The success callback should be called after the panel is showing and
  // stabilized.
  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(instance->IsShowing());

#if !BUILDFLAG(IS_ANDROID)
  // Measure page width after invocation. It should be smaller because the
  // side panel takes up space.
  int width_after =
      content::EvalJs(tab->GetContents(), "window.innerWidth").ExtractInt();
  EXPECT_LT(width_after, width_before);
#endif  // !BUILDFLAG(IS_ANDROID)
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithOnPanelOpened) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

  base::test::TestFuture<void> panel_opened_future;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.wait_for_panel_open = true;
  options.on_panel_opened = panel_opened_future.GetCallback();
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  // on_panel_opened should be called.
  EXPECT_TRUE(panel_opened_future.Wait());
  EXPECT_TRUE(instance->IsShowing());

  // success should also be called eventually.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    InvokeWithWaitForPanelOpenFiresOnPanelOpenedEvenIfClosedDuringStabilization) {
  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());

  base::test::TestFuture<base::WeakPtr<GlicInstance>> connected_future;
  base::test::TestFuture<void> panel_opened_future;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.wait_for_panel_open = true;
  options.on_client_connected = connected_future.GetCallback();
  options.on_panel_opened = panel_opened_future.GetCallback();
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_TRUE(instance->IsShowing());

  // Wait for `on_client_connected` (which runs right before the 300ms
  // `StabilizationTask` timer completes), then close the panel while
  // stabilization is still in flight.
  ASSERT_TRUE(connected_future.Wait());
  EXPECT_FALSE(panel_opened_future.IsReady());

  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_FALSE(instance->IsShowing());

  // Because showing the instance did open a visible panel, `on_panel_opened`
  // still fires once stabilization completes.
  EXPECT_TRUE(panel_opened_future.Wait());
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeOnInactiveBackgroundTabDoesNotFireOnPanelOpened) {
  tabs::TabInterface* background_tab = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* foreground_tab = CreateAndActivateTab(GetSimpleTestUrl());
  ASSERT_NE(foreground_tab, background_tab);
  ASSERT_FALSE(background_tab->IsActivated());

  for (bool wait_for_panel_open : {false, true}) {
    SCOPED_TRACE(wait_for_panel_open);
    base::test::TestFuture<void> panel_opened_future;
    base::test::TestFuture<void> success_future;
    GlicInvokeOptions options(glic::Target(*background_tab),
                              mojom::InvocationSource::kOsButton);
    options.wait_for_panel_open = wait_for_panel_open;
    options.on_panel_opened = panel_opened_future.GetCallback();
    options.on_success = success_future.GetCallback();

    coordinator().Invoke(std::move(options));

    EXPECT_TRUE(success_future.Wait());
    EXPECT_FALSE(panel_opened_future.IsReady());
  }
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       HiddenInvokeDoesNotFireOnPanelOpened) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> panel_opened_future;
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<std::string> conversation_id_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_panel_opened = panel_opened_future.GetCallback();
  options.on_success = success_future.GetCallback();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.on_conversation_id_ready =
      conversation_id_future.GetCallback();
  auto_submit_options.show_panel = false;

  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(instance);

  auto info = mojom::ConversationInfo::New();
  info->conversation_id = "hidden_test_conversation_id";
  instance->RegisterConversation(std::move(info), base::DoNothing());

  EXPECT_EQ(conversation_id_future.Get(), "hidden_test_conversation_id");
  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(panel_opened_future.IsReady());
}

// Two invocations that both require a client invoke (here, because they carry
// prompts) cannot run simultaneously on the same instance.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ClientInvokeWhileClientInvokeInProgress) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.prompts = {"first prompt"};

  coordinator().Invoke(std::move(options1));

  base::test::TestFuture<GlicInvokeError> error_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.prompts = {"second prompt"};
  options2.on_error = error_future2.GetCallback();

  // Try to invoke again while the first one is still in progress for the same
  // instance.
  coordinator().Invoke(std::move(options2));

  // The second invoke should fail synchronously.
  EXPECT_EQ(error_future2.Get(), GlicInvokeError::kInvokeInProgress);
}

// Invocations that only show the UI don't send anything to the web client, so
// several of them may be in progress at once on the same instance.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       SimultaneousInvokesWithoutClientInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<GlicInvokeError> error_future1;
  base::test::TestFuture<void> success_future1;
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.on_error = error_future1.GetCallback();
  options1.on_success = success_future1.GetCallback();

  coordinator().Invoke(std::move(options1));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  base::test::TestFuture<GlicInvokeError> error_future2;
  base::test::TestFuture<void> success_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.on_error = error_future2.GetCallback();
  options2.on_success = success_future2.GetCallback();

  // Invoke again, targeting the same instance, while the first invocation is
  // still in progress.
  coordinator().Invoke(std::move(options2));
  EXPECT_EQ(GetInstanceForTab(tab), instance);

  EXPECT_TRUE(success_future1.Wait());
  EXPECT_TRUE(success_future2.Wait());
  EXPECT_FALSE(error_future1.IsReady());
  EXPECT_FALSE(error_future2.IsReady());
}

// An invocation that requires a client invoke isn't blocked by an in-progress
// invocation that only shows the UI.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ClientInvokeWhileShowOnlyInvokeInProgress) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<GlicInvokeError> error_future1;
  base::test::TestFuture<void> success_future1;
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.on_error = error_future1.GetCallback();
  options1.on_success = success_future1.GetCallback();

  coordinator().Invoke(std::move(options1));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  base::test::TestFuture<GlicInvokeError> error_future2;
  base::test::TestFuture<void> success_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.prompts = {"a prompt"};
  options2.on_error = error_future2.GetCallback();
  options2.on_success = success_future2.GetCallback();

  coordinator().Invoke(std::move(options2));
  EXPECT_EQ(GetInstanceForTab(tab), instance);

  EXPECT_TRUE(success_future1.Wait());
  EXPECT_TRUE(success_future2.Wait());
  EXPECT_FALSE(error_future1.IsReady());
  EXPECT_FALSE(error_future2.IsReady());
}

// An invocation that only shows the UI isn't blocked by an in-progress
// invocation that requires a client invoke.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ShowOnlyInvokeWhileClientInvokeInProgress) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<GlicInvokeError> error_future1;
  base::test::TestFuture<void> success_future1;
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.prompts = {"a prompt"};
  options1.on_error = error_future1.GetCallback();
  options1.on_success = success_future1.GetCallback();

  coordinator().Invoke(std::move(options1));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  base::test::TestFuture<GlicInvokeError> error_future2;
  base::test::TestFuture<void> success_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.on_error = error_future2.GetCallback();
  options2.on_success = success_future2.GetCallback();

  coordinator().Invoke(std::move(options2));
  EXPECT_EQ(GetInstanceForTab(tab), instance);

  EXPECT_TRUE(success_future1.Wait());
  EXPECT_TRUE(success_future2.Wait());
  EXPECT_FALSE(error_future1.IsReady());
  EXPECT_FALSE(error_future2.IsReady());
}

// Once the first client invoke has completed, a second one can proceed.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ClientInvokeAfterClientInvokeCompletes) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future1;
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.prompts = {"first prompt"};
  options1.on_success = success_future1.GetCallback();

  coordinator().Invoke(std::move(options1));
  EXPECT_TRUE(success_future1.Wait());

  base::test::TestFuture<GlicInvokeError> error_future2;
  base::test::TestFuture<void> success_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.prompts = {"second prompt"};
  options2.on_error = error_future2.GetCallback();
  options2.on_success = success_future2.GetCallback();

  coordinator().Invoke(std::move(options2));

  EXPECT_TRUE(success_future2.Wait());
  EXPECT_FALSE(error_future2.IsReady());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeSupersedesInProgress) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<GlicInvokeError> error_future1;
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.prompts = {"first prompt"};
  options1.on_error = error_future1.GetCallback();

  coordinator().Invoke(std::move(options1));

  base::test::TestFuture<void> success_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.prompts = {"second prompt"};
  options2.supersede_if_in_progress = true;
  options2.on_success = success_future2.GetCallback();

  // Try to invoke again while the first one is still in progress for the same
  // instance, but this time specify that it should supersede the first.
  coordinator().Invoke(std::move(options2));

  // The first invoke should fail synchronously.
  EXPECT_EQ(error_future1.Get(), GlicInvokeError::kSuperseded);

  // The second invoke should succeed.
  EXPECT_TRUE(success_future2.Wait());
}

// An invocation that only shows the UI never conflicts, so it has nothing to
// supersede: an in-progress client invoke is left alone.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ShowOnlyInvokeDoesNotSupersedeClientInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<GlicInvokeError> error_future1;
  base::test::TestFuture<void> success_future1;
  GlicInvokeOptions options1(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options1.prompts = {"a prompt"};
  options1.on_error = error_future1.GetCallback();
  options1.on_success = success_future1.GetCallback();

  coordinator().Invoke(std::move(options1));

  base::test::TestFuture<void> success_future2;
  GlicInvokeOptions options2(glic::Target(*tab),
                             mojom::InvocationSource::kOsButton);
  options2.supersede_if_in_progress = true;
  options2.on_success = success_future2.GetCallback();

  coordinator().Invoke(std::move(options2));

  EXPECT_TRUE(success_future1.Wait());
  EXPECT_TRUE(success_future2.Wait());
  EXPECT_FALSE(error_future1.IsReady());
}

// TODO(crbug.com/564285975): Re-enable the test.
#if BUILDFLAG(IS_CHROMEOS) && !defined(NDEBUG)
#define MAYBE_InvokeFailsOnTabClosed DISABLED_InvokeFailsOnTabClosed
#else
#define MAYBE_InvokeFailsOnTabClosed InvokeFailsOnTabClosed
#endif
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, MAYBE_InvokeFailsOnTabClosed) {
  // Add a new tab so we don't close the browser when we close the active tab.
  CreateAndActivateTab(GURL("about:blank"));

  // Go back to the original tab and open Glic.
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ActivateTab(tab1);

  ASSERT_OK(OpenGlicForActiveTab());

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab1),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // Destroy the instance while Invoke is in progress by closing the tab it is
  // bound to.
  tab1->Close();

  // The error should be kTabClosed.
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kTabClosed);
}

// TODO(crbug.com/564531222): Fix flakiness and enable on linux-chromeos-dbg
// bot.
#if BUILDFLAG(IS_CHROMEOS) && !defined(NDEBUG)
#define MAYBE_InvokeFailsOnInstanceDestruction \
  DISABLED_InvokeFailsOnInstanceDestruction
#else
#define MAYBE_InvokeFailsOnInstanceDestruction InvokeFailsOnInstanceDestruction
#endif
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       MAYBE_InvokeFailsOnInstanceDestruction) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();

  ASSERT_OK(OpenGlicForActiveTab());

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab1),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // Destroy the instance while Invoke is in progress.
  auto* instance = coordinator().GetInstanceForTab(tab1);
  ASSERT_TRUE(instance);
  coordinator().RemoveInstance(instance->id(),
                               InstanceRemovalReason::kArchived);

  // Since Glic was archived without the tab closing, the invocation should
  // fail with kInstanceDestroyedArchived.
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInstanceDestroyedArchived);
}

class GlicInvokeNonConnectingBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeNonConnectingBrowserTest() {
    SetGlicPagePath("/non_existent.html");
  }
};

IN_PROC_BROWSER_TEST_F(GlicInvokeNonConnectingBrowserTest,
                       InvokeWithTabClosedSurvivingInstance) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));

  // Go back to tab1 to invoke on it.
  ActivateTab(tab1);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab1),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  GlicInstanceImpl* instance = GetInstanceForTab(tab1);
  ASSERT_TRUE(instance);

  // Associate tab2 with the same instance to keep it alive when tab1 closes.
  GlicInvokeOptions options2(mojom::InvocationSource::kTabContextMenu);
  options2.target = Target(*tab2, instance->id());
  options2.tab_sharing =
      TabSharingOptions({tab2->GetHandle()}, GlicPinTrigger::kContextMenu);
  coordinator().Invoke(std::move(options2));

  // Close tab1 while Invoke is in progress.
  tab1->Close();

  // The error should be kTabClosed because the instance survives (due to tab2).
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kTabClosed);

  // Flush the message loop to ensure cleanup tasks complete.
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

// Serves a page that loads successfully but never bootstraps a web client, so
// invocations stay in their "wait for the client" phase, as they do when a real
// client is slow to load. The WebUI keeps showing its loading panel without
// reporting a load error for `kGlicMaxLoadingTimeMs` (20s), which is longer
// than these tests run. Blank instances are removed soon after their panel is
// closed.
class GlicInvokeNeverReadyClientBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeNeverReadyClientBrowserTest() {
    SetGlicPagePath("/title1.html");
    feature_list_.InitAndEnableFeatureWithParameters(
        kGlicRemoveBlankInstancesOnClose, {{"delay", "100ms"}});
  }

 protected:
#if !BUILDFLAG(IS_CHROMEOS)
  void ExpectSignOutWhileLoadingEndsWithInstanceDestroyedSignedOut(
      base::FunctionRef<void(signin::IdentityManager*)> sign_out) {
    GlicHistogramTester histogram_tester;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
    metrics::structured::TestStructuredMetricsRecorder recorder;
    recorder.Initialize();
#endif
    tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
    base::test::TestFuture<GlicInvokeError> error_future;
    GlicInvokeOptions options(glic::Target(*tab),
                              mojom::InvocationSource::kTopChromeButton);
    options.on_error = error_future.GetCallback();

    coordinator().Invoke(std::move(options));
    ASSERT_OK(WaitForGlicOpen(tab));

    auto* identity_manager =
        IdentityManagerFactory::GetForProfile(GetProfile());
    ASSERT_TRUE(identity_manager);
    ASSERT_TRUE(
        identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));

    sign_out(identity_manager);

    EXPECT_EQ(error_future.Get(), GlicInvokeError::kInstanceDestroyedSignedOut);
    EXPECT_TRUE(coordinator().GetInstances().empty());
    histogram_tester.ExpectUniqueSample(
        "Glic.InvokeResult2.TopChromeButton",
        GlicInvokeError::kInstanceDestroyedSignedOut, 1);
    histogram_tester.ExpectBucketCount("Glic.InvokeResult2",
                                       GlicInvokeError::kClientLoadError, 0);
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
    EXPECT_EQ(GetInvokeTerminatedMetric(recorder, "ClientLoadErrorReason"),
              std::nullopt);
    EXPECT_THAT(recorder.GetEvents(),
                testing::Not(testing::Contains(testing::Property(
                    &metrics::structured::Event::event_name,
                    metrics::structured::events::v2::glic::ClientLoadError()
                        .event_name()))));
#endif
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       InvokeTimeoutBehaviors) {
  // 1. Test custom short timeout
  base::test::TestFuture<GlicInvokeError> short_error_future;
  base::test::TestFuture<GlicInvokeError, std::string> short_diagnostics_future;
  GlicInvokeOptions short_options(mojom::InvocationSource::kOsButton);
  short_options.on_error = short_error_future.GetCallback();
  SetOnErrorWithDiagnostics(short_options,
                            short_diagnostics_future.GetCallback());
  short_options.timeout = base::Milliseconds(1);
  short_options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  coordinator().Invoke(std::move(short_options));

  // The first invoke should time out quickly and report the active task stage.
  EXPECT_EQ(short_error_future.Get(), GlicInvokeError::kTimeout);
  EXPECT_EQ(
      short_diagnostics_future.Get(),
      std::make_tuple(
          GlicInvokeError::kTimeout,
          std::string(
              "stage=WAIT_FOR_CLIENT_READY;load_state_at_start=LOADING")));

  // 2. Test that a longer timeout actually takes longer, ensuring the
  // specified duration isn't being ignored resulting in an instant timeout.
  base::test::TestFuture<GlicInvokeError> long_error_future;
  GlicInvokeOptions long_options(mojom::InvocationSource::kOsButton);
  long_options.on_error = long_error_future.GetCallback();
  long_options.timeout = base::Milliseconds(100);
  long_options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};

  base::ElapsedTimer elapsed_timer;
  coordinator().Invoke(std::move(long_options));

  // Wait for the timeout to occur.
  EXPECT_EQ(long_error_future.Get(), GlicInvokeError::kTimeout);

  // Verify it took at least some fraction of the longer timeout, proving
  // it didn't instantly time out like the short one.
  EXPECT_GE(elapsed_timer.Elapsed(), base::Milliseconds(50));
}

// Closing the panel while the client is still loading abandons the toolbar
// button's invocation right away (kPanelClosed); blank instance removal then
// destroys the instance.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ToggleCloseWhileLoadingEndsWithPanelClosed) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();

  service()->ToggleUI(browser, /*prevent_close=*/false,
                      mojom::InvocationSource::kTopChromeButton);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  // Toggle again to close the panel before the client connects.
  service()->ToggleUI(browser, /*prevent_close=*/false,
                      mojom::InvocationSource::kTopChromeButton);
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));

  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.TopChromeButton",
                                      GlicInvokeError::kPanelClosed, 1);
  // CUI 1 is resolved from the invocation, so it says the same thing.
  histogram_tester.ExpectUniqueSample(
      "Glic.CUI.WindowEntryPointInvocation.Outcome", GlicCuiOutcome::kAbandoned,
      1);
}

// Show-only invocations from other entry points are abandoned the same way
// when their panel is closed, and don't keep a blank instance alive either.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ShowOnlyInvokeEndsWithPanelClosed) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  instance->CloseAllEmbedders({});

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kPanelClosed);
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
}

// Regression test for crbug.com/575088540: synchronously closing the panel
// from inside `Show()` while the client is not ready destroys the running
// show-only `GlicInvokeHandler` (and `ShowInstanceTask`) before `Show()`
// returns to `ShowInstanceTask::Start()`.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       SynchronousCloseDuringShowCancelsInvokeWithoutUaf) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::CallbackListSubscription show_hide_subscription =
      coordinator().AddGlobalShowHideCallback(base::BindLambdaForTesting([&]() {
        if (GlicInstanceImpl* instance = GetInstanceForTab(tab);
            instance && instance->IsShowing()) {
          instance->DidCloseFor(SidePanelEmbedderKey(*tab),
                                EmbedderCloseReason::kExplicitlyClosed);
        }
      }));

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kPanelClosed);
}

// Backgrounding the panel (e.g. switching tabs) is not a close: the
// invocation keeps waiting for the client.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ShowOnlyInvokeSurvivesTabSwitch) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance));

  // Give the blank instance removal timer a chance to run.
  WaitForDuration(base::Milliseconds(300));
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(GetInstanceForTab(tab), instance);
}

// Invocations that send something to the web client keep a blank instance
// alive, as the client may still act on them.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ClientInvokeKeepsBlankInstanceAlive) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.prompts = {"a prompt"};
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));

  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  // Give the blank instance removal timer a chance to run.
  WaitForDuration(base::Milliseconds(300));

  EXPECT_FALSE(error_future.IsReady());
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  EXPECT_TRUE(instance->IsInvoking());
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       InvokeFailsOnDetachedTabDestroyed) {
  tabs::TabInterface* tab = GetTabListInterface()->OpenTab(
      GURL("about:blank"), -1, /*foreground=*/false);
  ASSERT_TRUE(tab);
  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  int tab_index = browser->GetTabStripModel()->GetIndexOfTab(tab);
  ASSERT_GE(tab_index, 0);

  std::unique_ptr<tabs::TabModel> detached_tab =
      browser->GetTabStripModel()->DetachTabAtForInsertion(tab_index);
  ASSERT_TRUE(detached_tab);

  base::test::TestFuture<GlicInvokeError> error_future;
  Target target;
  target.surface = ExistingTab{
      .tab = detached_tab->GetHandle(),
      .allow_windowless = true,
  };
  GlicInvokeOptions options(std::move(target),
                            mojom::InvocationSource::kActorTaskTabAdded);
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  detached_tab.reset();

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kTabClosed);
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
// Signing out while the client is still loading must remove the instance and
// end the invocation with `kInstanceDestroyedSignedOut` rather than letting
// `GlicWebContentsManagerImpl::OnProfileReadyStateChanged()` fail it first
// with `kClientLoadError` (`UNAVAILABLE`).
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       SignOutWhileLoadingEndsWithInstanceDestroyedSignedOut) {
  ExpectSignOutWhileLoadingEndsWithInstanceDestroyedSignedOut(
      [](signin::IdentityManager* identity_manager) {
        signin::ClearPrimaryAccount(identity_manager);
      });
}

// Same as above for `RemovePrimaryAccountButKeepTokens`, which skips token
// revocation and notifies `OnPrimaryAccountChanged(kCleared)` directly.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeNeverReadyClientBrowserTest,
    RemovePrimaryAccountKeepTokensWhileLoadingEndsWithInstanceDestroyedSignedOut) {
  ExpectSignOutWhileLoadingEndsWithInstanceDestroyedSignedOut(
      [](signin::IdentityManager* identity_manager) {
        ASSERT_TRUE(identity_manager->GetPrimaryAccountMutator()
                        ->RemovePrimaryAccountButKeepTokens(
                            signin_metrics::ProfileSignout::kTest));
      });
}

class GlicInvokeSignedOutBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeSignedOutBrowserTest() {
    glic_test_environment().SetForceSigninAndModelExecutionCapability(false);
    feature_list_.InitAndEnableFeature(features::kGlicShowForSignedOut);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// A profile that starts signed out under `kGlicShowForSignedOut` must keep its
// sign-in panel instance across `ProfileReadyStateChanged` notifications when
// there was no signed-in -> signed-out transition.
IN_PROC_BROWSER_TEST_F(GlicInvokeSignedOutBrowserTest,
                       ProfileReadyStateChangeKeepsSignInPanelWhenSignedOut) {
  auto* identity_manager = IdentityManagerFactory::GetForProfile(GetProfile());
  ASSERT_TRUE(identity_manager);
  ASSERT_FALSE(
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin));
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kTopChromeButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->IsShowing());
  ASSERT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);

  bool ready_state_notified = false;
  auto subscription =
      GlicKeyedService::Get(GetProfile())
          ->enabling()
          .RegisterProfileReadyStateChanged(base::BindLambdaForTesting(
              [&ready_state_notified]() { ready_state_notified = true; }));

  // Trigger a `ProfileReadyStateChanged` notification while still signed out.
  GlicKeyedService::Get(GetProfile())
      ->enabling()
      .SetCompletedFre(prefs::FreStatus::kNotStarted);

  EXPECT_TRUE(ready_state_notified);
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Hibernating a backgrounded instance while a show-only invocation is still
// waiting for the client to load must cancel the invocation immediately rather
// than leaving it stranded in WaitForClientReadyTask until timeout or tab
// close.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ShowOnlyInvokeEndsWithHibernatedOnMemoryPressure) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance));
  // Open a second showing instance so total awake count exceeds the critical
  // memory pressure floor (1) under `kGlicMaxAwakeInstances`.
  ASSERT_OK(OpenGlicForActiveTab());

  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  EXPECT_TRUE(instance->IsHibernated());
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInstanceHibernated);
}

// Firing the unconnected hibernation timer while a show-only
// invocation is waiting must hibernate via GlicInstanceImpl and cancel the
// invocation rather than stranding WaitForClientReadyTask.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ShowOnlyInvokeEndsWithHibernatedOnHibernationTimer) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance));

  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->unconnected_hibernation_timer_for_testing().IsRunning();
  }));

  manager->unconnected_hibernation_timer_for_testing().FireNow();
  EXPECT_TRUE(instance->IsHibernated());
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInstanceHibernated);
}

// Background hibernation (memory pressure or the unconnected hibernation timer)
// must not hibernate an instance while a client-invoke handler is actively
// running on it.
IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       ClientInvokeNotHibernatedOnMemoryPressureOrTimer) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.prompts = {"a prompt"};

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));

  CreateAndActivateTab(GURL("about:blank"));
  ASSERT_OK(WaitForGlicClose(instance));
  ASSERT_TRUE(instance->IsInvoking());
  // Open a second showing instance so total awake count exceeds the critical
  // memory pressure floor (1) under `kGlicMaxAwakeInstances`.
  ASSERT_OK(OpenGlicForActiveTab());

  content::test::ScopedMemoryLimitOverride scoped_memory_limit_override(
      GlicInstanceCoordinatorImpl::kMemoryConsumerName);
  scoped_memory_limit_override.SetLimit(base::kCriticalMemoryPressureThreshold);
  scoped_memory_limit_override.NotifyReleaseMemory();

  EXPECT_FALSE(instance->IsHibernated());
  EXPECT_TRUE(instance->IsInvoking());

  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
  ASSERT_TRUE(manager);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->unconnected_hibernation_timer_for_testing().IsRunning();
  }));

  manager->unconnected_hibernation_timer_for_testing().FireNow();
  ASSERT_FALSE(instance->IsHibernated());
  EXPECT_TRUE(manager->unconnected_hibernation_timer_for_testing().IsRunning());
  EXPECT_TRUE(instance->IsInvoking());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeSuccess) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
}

// Verifies that invoking with prompts doesn't cause any crashes or failures
// during the processing of options. Note: this acts as a smoke test and does
// not intercept the IPC to verify the prompts were actually delivered to the
// WebUI.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithPromptsSmokeTest) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.prompts = {"test prompt"};

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  ASSERT_OK(WaitForGlicClient(instance));
}

// Verifies that invoking with a skill_id doesn't cause any crashes or failures
// during the processing of options. Note: this acts as a smoke test and does
// not intercept the IPC to verify the skill_id was actually delivered to the
// WebUI.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithSkillIdSmokeTest) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.skill_id = "test_skill_id";

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  ASSERT_OK(WaitForGlicClient(instance));
}

// Verifies that invoking with an InvocationPayloadPtr doesn't cause crashes or
// failures during the mapping of source_or_payload.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithUniversalCartPayloadSmokeTest) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  // Construct options via payload branch instead of just InvocationSource enum.
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationPayload::NewUniversalCart(
                                mojom::UniversalCartPayload::New()));
  options.on_success = success_future.GetCallback();

  EXPECT_FALSE(GetInstanceForTab(tab));

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  ASSERT_OK(WaitForGlicClient(instance));
}

// Verifies that invoking with an explicit TargetSurface actuation target
// successfully configures and pipes through.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithTargetSurfaceActuationTargetSmokeTest) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.target.actuation_target = mojom::ActuationTarget::kTargetSurface;
  options.on_success = success_future.GetCallback();

  EXPECT_FALSE(GetInstanceForTab(tab));

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  ASSERT_OK(WaitForGlicClient(instance));
}

// TODO(crbug.com/528472503): Re-enable this test on Android once flakiness is
// fixed.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithClipboardPolicySuccess) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext containing PNG image data.
  auto context_mojom = mojom::AdditionalContext::New();
  context_mojom->source = mojom::AdditionalContextSource::kShareContextMenu;
  context_mojom->name = "https://example.com/image.png";

  auto context_data = mojom::ContextData::New();
  context_data->mime_type = "image/png";
  // The first 4 bytes of a valid PNG file header, so it isn't rejected.
  context_data->data =
      mojo_base::BigBuffer(std::vector<uint8_t>{0x89, 0x50, 0x4E, 0x47});

  context_mojom->parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(context_data)));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), rfh->GetGlobalId(), PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithClipboardPolicyNavigationSuccess) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext containing PNG image data.
  auto context_mojom = mojom::AdditionalContext::New();
  context_mojom->source = mojom::AdditionalContextSource::kShareContextMenu;
  context_mojom->name = "https://example.com/image.png";

  auto context_data = mojom::ContextData::New();
  context_data->mime_type = "image/png";
  // The first 4 bytes of a valid PNG file header, so it isn't rejected.
  context_data->data =
      mojo_base::BigBuffer(std::vector<uint8_t>{0x89, 0x50, 0x4E, 0x47});

  context_mojom->parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(context_data)));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), rfh->GetGlobalId(), PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  // Navigating the source tab after invocation starts should not cause the
  // paste policy check to fail.
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(),
                                     GURL("data:text/html,navigation")));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithPolicyCheckNone) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));

  // Create mock AdditionalContext containing PNG image data.
  auto context_mojom = mojom::AdditionalContext::New();
  context_mojom->source = mojom::AdditionalContextSource::kShareContextMenu;
  context_mojom->name = "https://example.com/image.png";

  auto context_data = mojom::ContextData::New();
  context_data->mime_type = "image/png";
  // The first 4 bytes of a valid PNG file header, so it isn't rejected.
  context_data->data =
      mojo_base::BigBuffer(std::vector<uint8_t>{0x89, 0x50, 0x4E, 0x47});

  context_mojom->parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(context_data)));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  // Supply the additional context and omit the source frame ID, but specify
  // PolicyCheck::kNone. This should bypass the validation tasks and succeed.
  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), content::GlobalRenderFrameHostId(),
      PolicyCheck::kNone);

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithClipboardPolicyNoSourceFrame) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext containing PNG image data.
  auto context_mojom = mojom::AdditionalContext::New();
  context_mojom->source = mojom::AdditionalContextSource::kShareContextMenu;
  context_mojom->name = "https://example.com/image.png";

  auto context_data = mojom::ContextData::New();
  context_data->mime_type = "image/png";
  // The first 4 bytes of a valid PNG file header, so it isn't rejected.
  context_data->data =
      mojo_base::BigBuffer(std::vector<uint8_t>{0x89, 0x50, 0x4E, 0x47});

  context_mojom->parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(context_data)));

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  // Supply the additional context but omit the source frame ID (pass
  // default/null ID)
  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), content::GlobalRenderFrameHostId(),
      PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextNoSourceFrame);
  EXPECT_FALSE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithClipboardPolicyBlocked) {
  // Set up Data Controls to block clipboard copy/paste.
  {
    ScopedListPrefUpdate list(GetProfile()->GetPrefs(),
                              data_controls::kDataControlsRulesPref);
    list->Append(*base::JSONReader::Read(
        R"({
          "destinations": { "os_clipboard": true },
          "restrictions": [{
            "class": "CLIPBOARD",
            "level": "BLOCK"
          }]
        })",
        base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  }

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext containing PNG image data.
  auto context_mojom = CreateMockAdditionalContext();

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), rfh->GetGlobalId(), PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextFailedCopyPolicy);
  EXPECT_FALSE(GetInstanceForTab(tab));
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithClipboardPastePolicyBlockedFloating) {
  // Set up Data Controls to allow copying to the clipboard (`os_clipboard` not
  // restricted) but block pasting into any destination URL (`PastePolicyTask`).
  {
    ScopedListPrefUpdate list(GetProfile()->GetPrefs(),
                              data_controls::kDataControlsRulesPref);
    list->Append(*base::JSONReader::Read(
        R"({
          "destinations": { "urls": ["*"] },
          "restrictions": [{
            "class": "CLIPBOARD",
            "level": "BLOCK"
          }]
        })",
        base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  }

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsDetached());

  auto context_mojom = CreateMockAdditionalContext();

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kWebDragDrop);
  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), rfh->GetGlobalId(), PolicyCheck::kClipboard);
  // The tab handle here is only a fallback surface; GetInvokeTarget() targets
  // the floating surface because the floaty is the active embedder.
  options.target = instance->GetInvokeTarget(
      /*fallback_surface=*/glic::Target::Surface(
          ExistingTab{tab->GetHandle()}));
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextFailedPastePolicy);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, PromptPolicyPasteBlocked) {
  AddDataControlsRule(
      R"({"destinations": {"gemini_in_chrome": true}, "restrictions": [{"class": "CLIPBOARD", "level": "BLOCK"}]})");

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  options.prompts = {"hello"};
  options.prompt_policy =
      PromptPolicy{rfh->GetGlobalId(), PolicyCheck::kClipboard};

  // The paste check runs against the Glic guest frame, which a
  // `gemini_in_chrome` destination rule blocks, so the invocation fails before
  // the prompt is sent.
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);

  coordinator().Invoke(std::move(options));

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextFailedPastePolicy);
  // TODO(crbug.com/570159046): Change to EXPECT_FALSE once a paste block no
  // longer leaves the panel open. The paste check runs after the panel opens,
  // so it stays open for now.
  EXPECT_TRUE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, PromptPolicyCopyBlocked) {
  AddDataControlsRule(
      R"({"sources": {"urls": ["*"]}, "restrictions": [{"class": "CLIPBOARD", "level": "BLOCK"}]})");

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  options.prompts = {"hello"};
  options.prompt_policy =
      PromptPolicy{rfh->GetGlobalId(), PolicyCheck::kClipboard};

  // The copy check runs before the panel is shown, so the invocation fails
  // without opening Glic. The helper fails on any other dialog type.
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyBlock);

  coordinator().Invoke(std::move(options));

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextFailedCopyPolicy);
  EXPECT_FALSE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, PromptPolicyAllowed) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.prompts = {"hello"};
  options.prompt_policy =
      PromptPolicy{rfh->GetGlobalId(), PolicyCheck::kClipboard};

  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
  EXPECT_FALSE(helper.dialog());
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       PromptPolicyCopyBlockedOsClipboard) {
  AddDataControlsRule(
      R"({"destinations": {"os_clipboard": true}, "restrictions": [{"class": "CLIPBOARD", "level": "BLOCK"}]})");

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  options.prompts = {"hello"};
  options.prompt_policy =
      PromptPolicy{rfh->GetGlobalId(), PolicyCheck::kClipboard};

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextFailedCopyPolicy);
  EXPECT_FALSE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, PromptPolicyNoSourceFrame) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  options.prompts = {"hello"};
  // An invalid ID simulates the frame being destroyed before the task starts.
  options.prompt_policy = PromptPolicy{content::GlobalRenderFrameHostId(-1, -1),
                                       PolicyCheck::kClipboard};

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextNoSourceFrame);
  EXPECT_FALSE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       PromptPolicyWithContextPolicyRejected) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  base::test::TestFuture<GlicInvokeError> error_future;
  base::test::TestFuture<GlicInvokeError, std::string> diagnostics_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  SetOnErrorWithDiagnostics(options, diagnostics_future.GetCallback());
  options.additional_context =
      AdditionalTabContext(CreateMockAdditionalContext(), rfh->GetGlobalId(),
                           PolicyCheck::kClipboard);
  options.prompts = {"hello"};
  options.prompt_policy =
      PromptPolicy{rfh->GetGlobalId(), PolicyCheck::kClipboard};

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConfiguration);
  EXPECT_EQ(
      diagnostics_future.Get(),
      std::make_tuple(GlicInvokeError::kInvalidConfiguration, std::string()));
  EXPECT_FALSE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithContextNoSourceFrame) {
  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext containing PNG image data.
  auto context_mojom = CreateMockAdditionalContext();

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  // Provide an invalid GlobalRenderFrameHostId to simulate the frame being
  // destroyed before the invoke task starts.
  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), content::GlobalRenderFrameHostId(-1, -1),
      PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  // The policy check should fail because it cannot find the source frame.
  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextNoSourceFrame);
  EXPECT_FALSE(GetInstanceForTab(tab));
}
class GlicInvokeBrowserTestWithoutActor : public GlicInvokeBrowserTest {
 public:
  GlicInvokeBrowserTestWithoutActor() {
    scoped_feature_list_.InitAndDisableFeature(::features::kGlicActor);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTestWithoutActor,
                       InvokeWithInvalidConfiguration) {
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.surface = DefaultSurface{
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface()};
  // Invoking with an actuating feature mode when ActorKeyedService is not
  // enabled will result in kInvalidConfiguration.
  options.feature_mode = mojom::FeatureMode::kActuation;
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConfiguration);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithInvalidContextData) {
  tabs::TabInterface* tab = CreateUserInitiatedTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext with an invalid mime_type.
  // ExtractThumbnailData() in glic_invoke_task.cc strictly checks for
  // "image/png", so "image/jpeg" will cause thumbnail_data to be empty.
  auto context_mojom = CreateMockAdditionalContext(
      "image/jpeg", std::vector<uint8_t>{0xFF, 0xD8, 0xFF, 0xE0});

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  // Trigger clipboard policy check.
  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), rfh->GetGlobalId(), PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(),
            GlicInvokeError::kAdditionalContextNoClipboardMetadata);

  // Since we failed the copy policy check (which happens first), we will have
  // stopped the flow before creating a glic instance.
  EXPECT_FALSE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeHiddenClientRevertsVisibilityOnFailure) {
  tabs::TabInterface* tab = CreateUserInitiatedTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  // Cancel the invocation after the client has connected.
  options.on_client_connected =
      base::BindOnce([](base::WeakPtr<GlicInstance> instance) {
        if (instance) {
          instance->CancelInvoke();
        }
      });

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.show_panel = false;

  auto instance_wp = coordinator()
                         .InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                               std::move(auto_submit_options))
                         .instance();

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kCancelled);

  ASSERT_TRUE(instance_wp);
  auto* host = &static_cast<GlicInstanceImpl*>(instance_wp.get())->host();

  content::WebContents* contents =
      host->contents_manager()->active_web_contents();
  if (contents) {
    EXPECT_EQ(contents->GetVisibility(), content::Visibility::HIDDEN);
  }
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithInvalidContextMultipleFormats) {
  tabs::TabInterface* tab = CreateUserInitiatedTab(GURL("about:blank"));
  ASSERT_TRUE(content::NavigateToURL(tab->GetContents(), GURL("about:blank")));

  // Create mock AdditionalContext with both image/png and text formats.
  auto context_mojom = CreateMockAdditionalContext();

  auto text_data = mojom::ContextData::New();
  text_data->mime_type = kMimeTypeGlicSelection;
  std::string my_text = "test";
  text_data->data = mojo_base::BigBuffer(
      std::vector<uint8_t>(my_text.begin(), my_text.end()));
  context_mojom->parts.push_back(
      mojom::AdditionalContextPart::NewData(std::move(text_data)));

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  content::RenderFrameHost* rfh = tab->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  // Trigger clipboard policy check. This will fail with kInvalidConfiguration
  // because having both formats is invalid for the clipboard metadata.
  options.additional_context = AdditionalTabContext(
      std::move(context_mojom), rfh->GetGlobalId(), PolicyCheck::kClipboard);

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConfiguration);
  EXPECT_FALSE(GetInstanceForTab(tab));
}
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithTabsToPin) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  tabs::TabInterface* tab2 = CreateUserInitiatedTab(GURL("about:blank"));
  // Ensure tab1 is active for Glic invocation.
  ActivateTab(tab1);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab1),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.tab_sharing.tabs_to_pin = {tab2->GetHandle()};
  options.tab_sharing.pin_trigger = GlicPinTrigger::kInstanceCreation;

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  auto* instance = GetInstanceForTab(tab1);
  ASSERT_TRUE(instance);

  // Verify that tab2 was pinned.
  auto usage = instance->GetSharingManagerInternal().GetPinnedTabUsage(
      tab2->GetHandle());
  ASSERT_TRUE(usage.has_value());
  EXPECT_EQ(usage->pin_event.trigger, GlicPinTrigger::kInstanceCreation);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithPinOnBindFalse) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.pin_on_bind = false;

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  EXPECT_FALSE(
      instance->GetSharingManagerInternal().IsTabPinned(tab->GetHandle()));
}

// This test is disabled on Android because incognito window creation
// behavior differs and is not supported by this test setup.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ResolveTargetSurfaceCreatesNewWindow) {
  Profile* incognito_profile =
      GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  // Initially there should be no browsers for incognito profile.
  EXPECT_EQ(ProfileBrowserCollection::GetForProfile(incognito_profile)
                ->GetLastActiveBrowser(),
            nullptr);

  BrowserWindowInterface* new_browser = nullptr;
  {
    // Call ResolveTargetSurface with incognito profile.
    GlicInvokeHandler::ResolvedTarget resolved =
        GlicInvokeHandler::ResolveTargetSurface(incognito_profile,
                                                glic::Target{});

    EXPECT_TRUE(
        std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
    auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
    EXPECT_TRUE(tab_surface.is_new);
    ASSERT_TRUE(tab_surface.tab);

    // Verify it created an incognito browser.
    new_browser = ProfileBrowserCollection::GetForProfile(incognito_profile)
                      ->GetLastActiveBrowser();
    ASSERT_TRUE(new_browser);
    EXPECT_TRUE(new_browser->GetProfile()->IsOffTheRecord());
  }

  // Clean up the new window.
  CloseBrowserSynchronously(new_browser);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ResolveTargetSurfaceSkipsAppWindow) {
  BrowserWindowInterface* app_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForApp(
          "test_app", /*trusted_source=*/true, gfx::Rect(), GetProfile(),
          /*user_gesture=*/true));
  app_browser->GetWindow()->Show();

  // 1. DefaultSurface targeting app_browser falls back to a normal browser.
  {
    BrowserWindowInterface* fallback_browser = nullptr;
    {
      Target target;
      target.surface = DefaultSurface{app_browser};
      auto resolved =
          GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);
      ASSERT_TRUE(
          std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
      auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
      fallback_browser = tab_surface.tab->GetBrowserWindowInterface();
      EXPECT_NE(fallback_browser, app_browser);
    }
    CloseBrowserSynchronously(fallback_browser);
  }

  // 2. NewTab targeting app_browser falls back to a normal browser.
  {
    BrowserWindowInterface* fallback_browser = nullptr;
    {
      Target target;
      target.surface = NewTab{app_browser};
      auto resolved =
          GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);
      ASSERT_TRUE(
          std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
      auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
      fallback_browser = tab_surface.tab->GetBrowserWindowInterface();
      EXPECT_NE(fallback_browser, app_browser);
    }
    CloseBrowserSynchronously(fallback_browser);
  }

  // 3. ExistingTab targeting app_browser's tab is rejected (resolves to
  // nullptr).
  {
    tabs::TabInterface* app_tab =
        TabListInterface::From(app_browser)
            ->OpenTab(GURL("about:blank"), -1, /*foreground=*/true);
    ASSERT_TRUE(app_tab);
    Target target;
    target.surface = ExistingTab{app_tab->GetHandle()};
    auto resolved =
        GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);
    ASSERT_TRUE(
        std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
    auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
    EXPECT_EQ(tab_surface.tab, nullptr);

    base::test::TestFuture<GlicInvokeError> error_future;
    GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
    options.target = std::move(target);
    options.on_error = error_future.GetCallback();
    coordinator().Invoke(std::move(options));
    EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidTab);

    Target windowless_target;
    windowless_target.surface = ExistingTab{
        .tab = app_tab->GetHandle(),
        .allow_windowless = true,
    };
    auto windowless_resolved = GlicInvokeHandler::ResolveTargetSurface(
        GetProfile(), windowless_target);
    ASSERT_TRUE(std::holds_alternative<GlicInvokeHandler::TabSurface>(
        windowless_resolved));
    EXPECT_EQ(std::get<GlicInvokeHandler::TabSurface>(windowless_resolved).tab,
              nullptr);

    base::test::TestFuture<GlicInvokeError> windowless_error_future;
    GlicInvokeOptions windowless_options(
        mojom::InvocationSource::kActorTaskTabAdded);
    windowless_options.target = std::move(windowless_target);
    windowless_options.on_error = windowless_error_future.GetCallback();
    coordinator().Invoke(std::move(windowless_options));
    EXPECT_EQ(windowless_error_future.Get(), GlicInvokeError::kInvalidTab);
  }

  CloseBrowserSynchronously(app_browser);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, ResolveTargetSurfaceDetachedTab) {
  // Open a new background tab and detach it to simulate a detached background
  // tab.
  tabs::TabInterface* tab = GetTabListInterface()->OpenTab(
      GURL("about:blank"), -1, /*foreground=*/false);
  ASSERT_TRUE(tab);
  ASSERT_TRUE(content::WaitForLoadStop(tab->GetContents()));
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  ASSERT_TRUE(browser);
  int tab_index = browser->GetTabStripModel()->GetIndexOfTab(tab);
  ASSERT_GE(tab_index, 0);

  std::unique_ptr<tabs::TabModel> detached_tab =
      browser->GetTabStripModel()->DetachTabAtForInsertion(tab_index);
  ASSERT_TRUE(detached_tab);
  EXPECT_EQ(detached_tab->GetBrowserWindowInterface(), nullptr);

  // 1. Without background actuation target or allow_windowless, detached tab is
  // rejected, even for kActorTaskTabAdded.
  {
    Target target;
    target.surface = ExistingTab{detached_tab->GetHandle()};
    target.actuation_target = mojom::ActuationTarget::kAgentDecides;
    auto resolved =
        GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);
    ASSERT_TRUE(
        std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
    auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
    EXPECT_EQ(tab_surface.tab, nullptr);

    base::test::TestFuture<GlicInvokeError> error_future;
    GlicInvokeOptions options(mojom::InvocationSource::kActorTaskTabAdded);
    options.target = std::move(target);
    options.on_error = error_future.GetCallback();
    coordinator().Invoke(std::move(options));
    EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidTab);
  }

  // 2. With background actuation target (kTargetSurface), detached tab is
  // allowed.
  {
    Target target;
    target.surface = ExistingTab{detached_tab->GetHandle()};
    target.actuation_target = mojom::ActuationTarget::kTargetSurface;
    auto resolved =
        GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);
    ASSERT_TRUE(
        std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
    auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
    EXPECT_EQ(tab_surface.tab, detached_tab.get());
  }

  // 3. With allow_windowless set, detached tab is allowed and Invoke succeeds.
  {
    Target target;
    target.surface = ExistingTab{
        .tab = detached_tab->GetHandle(),
        .allow_windowless = true,
    };
    target.actuation_target = mojom::ActuationTarget::kAgentDecides;
    auto resolved =
        GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);
    ASSERT_TRUE(
        std::holds_alternative<GlicInvokeHandler::TabSurface>(resolved));
    auto tab_surface = std::get<GlicInvokeHandler::TabSurface>(resolved);
    EXPECT_EQ(tab_surface.tab, detached_tab.get());

    base::test::TestFuture<void> success_future;
    GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
    options.target = std::move(target);
    options.on_success = success_future.GetCallback();
    coordinator().Invoke(std::move(options));
    EXPECT_TRUE(success_future.Wait());
    EXPECT_NE(GetInstanceForTab(detached_tab.get()), nullptr);
  }

  // Reattach the detached tab before test ends.
  browser->GetTabStripModel()->InsertDetachedTabAt(
      tab_index, std::move(detached_tab), AddTabTypes::ADD_NONE);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, ResolveTargetSurfaceFloating) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsDetached());

  Target target = instance->GetInvokeTarget(Target::Surface());
  EXPECT_TRUE(std::holds_alternative<Floating>(target.surface));

  GlicInvokeHandler::ResolvedTarget resolved =
      GlicInvokeHandler::ResolveTargetSurface(GetProfile(), target);

  EXPECT_TRUE(std::holds_alternative<Floating>(resolved));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithFloatingTarget) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsDetached());

  Target target = instance->GetInvokeTarget(Target::Surface());

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(std::move(target),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(instance->IsDetached());
}

// The floaty is kept when the targeted tab is already bound to it.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       PreserveActiveSurfaceKeepsBoundTabInFloaty) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));

  // Detaching leaves the tab bound to the instance.
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.preserve_active_surface = true;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  EXPECT_FALSE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));
}

// The option is opt-in; the same invocation without it moves to the tab.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       WithoutPreserveActiveSurfaceFloatyMovesToSidePanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
  EXPECT_FALSE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
}

// Targeting the floaty's conversation explicitly binds the tab to it.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       PreserveActiveSurfaceBindsTargetedTabToFloaty) {
  // Stop the instance from binding new tabs on its own.
  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(tab);
  ASSERT_FALSE(GetInstanceForTab(tab));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(
      glic::Target(*tab, glic::InstanceId(instance->id())),
      mojom::InvocationSource::kOsButton);
  options.preserve_active_surface = true;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  EXPECT_FALSE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  EXPECT_EQ(coordinator().GetInstances().size(), 1u);
}

// `DefaultConversation` asks for the tab's own conversation, so an unbound tab
// is not adopted by the floaty.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       PreserveActiveSurfaceLeavesUnboundTabOnItsOwnInstance) {
  // Stop the instance from binding new tabs on its own.
  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));

  tabs::TabInterface* tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(tab);
  ASSERT_FALSE(GetInstanceForTab(tab));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.preserve_active_surface = true;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * tab_instance,
                       WaitForGlicInstanceBoundToTab(tab));
  EXPECT_NE(tab_instance, instance);
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(tab_instance, tab));
  EXPECT_EQ(coordinator().GetInstances().size(), 2u);
}

// `kProceedInLiveMode` is the default: the conversation carries on in live
// mode in the floaty, rather than being pulled into the targeted tab's side
// panel. `preserve_active_surface` is not needed (or consulted) for this.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeProceedInLiveModeKeepsConversationInFloaty) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  ASSERT_EQ(options.target.live_mode_behavior,
            LiveModeBehavior::kProceedInLiveMode);
  ASSERT_FALSE(options.preserve_active_surface);
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  EXPECT_FALSE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));
}

// `kProceedInLiveMode` leaves the conversation where it is, so a live mode
// conversation in a side panel isn't dragged into the floaty.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeProceedInLiveModeKeepsSidePanelConversation) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
  ASSERT_OK(EnterLiveMode(instance));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));
  EXPECT_FALSE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
}

// In live mode the behavior supersedes `preserve_active_surface`, which would
// otherwise keep the conversation in the floaty.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    LiveModeForceSidePanelTextModeSupersedesPreserveActiveSurface) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.preserve_active_surface = true;
  options.target.live_mode_behavior = LiveModeBehavior::kForceSidePanelTextMode;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
  EXPECT_FALSE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
}

// `preserve_active_surface` still applies when the instance isn't in live
// mode, even if `kForceSidePanelTextMode` was requested.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeForceSidePanelTextModeIgnoredWhenNotInLiveMode) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_FALSE(instance->IsLiveMode());
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.preserve_active_surface = true;
  options.target.live_mode_behavior = LiveModeBehavior::kForceSidePanelTextMode;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  EXPECT_FALSE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));
}

// `kForceFloatingTextMode` keeps the conversation in the floaty, without the
// caller having to also set `preserve_active_surface`.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeForceFloatingTextModeKeepsConversationInFloaty) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.target.live_mode_behavior = LiveModeBehavior::kForceFloatingTextMode;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  EXPECT_FALSE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));
}

// A live mode conversation showing in a side panel is moved into the floaty,
// which is asked to open in text mode.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeForceFloatingTextModeRequestsTextMode) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndWaitIdle());
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
  ASSERT_OK(EnterLiveMode(instance));

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.target.live_mode_behavior = LiveModeBehavior::kForceFloatingTextMode;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  histogram_tester.ExpectUniqueSample("Glic.Instance.Floaty.InitialMode",
                                      mojom::WebClientMode::kText, 1);
}

// `kFail` rejects the invocation rather than disrupting live mode.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, LiveModeFailRejectsInvocation) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());
  ASSERT_EQ(GetInstanceForTab(tab), instance);

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.target.live_mode_behavior = LiveModeBehavior::kFail;
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kLiveModeActive);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kLiveModeActive, 1);
  // The conversation is left where it was.
  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
}

// `kFail` only applies to instances that are in live mode.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeFailIgnoredWhenNotInLiveMode) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_FALSE(instance->IsLiveMode());

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.target.live_mode_behavior = LiveModeBehavior::kFail;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
}

// `kForceSidePanelTextMode` steers the invocation towards a tab's side panel,
// so it can't be combined with a surface that always resolves to the floaty.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    LiveModeForceSidePanelTextModeWithFloatingTargetIsInvalid) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(instance->GetInvokeTarget(Target::Surface()),
                            mojom::InvocationSource::kOsButton);
  ASSERT_TRUE(std::holds_alternative<Floating>(options.target.surface));
  options.target.live_mode_behavior = LiveModeBehavior::kForceSidePanelTextMode;
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConfiguration);
  histogram_tester.ExpectUniqueSample(
      "Glic.InvokeResult2", GlicInvokeError::kInvalidConfiguration, 1);
}

// `kForceFloatingTextMode` can steer a `Floating` target: the conversation is
// already where it wants it, and the text mode request still applies.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeForceFloatingTextModeWithFloatingTargetIsValid) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(instance->GetInvokeTarget(Target::Surface()),
                            mojom::InvocationSource::kOsButton);
  options.target.live_mode_behavior = LiveModeBehavior::kForceFloatingTextMode;
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(success_future.Wait());
  EXPECT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
}

// `LastActiveOrNew` follows whichever surface the instance is already on, so
// neither of the surface-choosing behaviors could take effect.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    LiveModeForceSidePanelTextModeWithLastActiveOrNewIsInvalid) {
  BrowserWindowInterface* window =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.conversation = glic::InstanceId(instance->id());
  options.target.surface =
      glic::LastActiveOrNew{window, /*open_in_foreground=*/true};
  options.target.live_mode_behavior = LiveModeBehavior::kForceSidePanelTextMode;
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConfiguration);
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    LiveModeForceFloatingTextModeWithLastActiveOrNewIsInvalid) {
  BrowserWindowInterface* window =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.conversation = glic::InstanceId(instance->id());
  options.target.surface =
      glic::LastActiveOrNew{window, /*open_in_foreground=*/true};
  options.target.live_mode_behavior = LiveModeBehavior::kForceFloatingTextMode;
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConfiguration);
}

// `kFail` doesn't choose a surface, so it works with any of them.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       LiveModeFailWithLastActiveOrNewRejectsInvocation) {
  BrowserWindowInterface* window =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenLiveModeFloatyForActiveTab());

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.target.conversation = glic::InstanceId(instance->id());
  options.target.surface =
      glic::LastActiveOrNew{window, /*open_in_foreground=*/true};
  options.target.live_mode_behavior = LiveModeBehavior::kFail;
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kLiveModeActive);
}

// An instance can be bound to several tabs at once, but only one of its side
// panels is active at a time. An invocation that targets a specific tab must
// show on that tab, rather than following the instance to wherever it happens
// to be active. The two tabs live in separate windows so that both remain
// activated (an invocation on a non-activated tab would only create an
// inactive side panel). Desktop only: Android has a single active embedder and
// peeks the background window's tab instead of activating it.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeTargetsRequestedTabWhenActiveInAnotherTab) {
  // Keep the instance from binding to newly created tabs on its own, so that
  // the bindings under test are only the ones this test sets up.
  GetProfile()->GetPrefs()->SetBoolean(
      glic::prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);

  tabs::TabInterface* tab_a = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab_a));

  // Bind the instance to tab B, in a second window, and leave it active there.
  // This goes through Show() rather than Invoke() so that the setup does not
  // depend on the invocation routing that this test is exercising.
  BrowserWindowInterface* browser_b = CreateAdditionalBrowserWindow();
  tabs::TabInterface* tab_b =
      CreateAndActivateTab(browser_b, GURL("about:blank"));
  ASSERT_TRUE(tab_b);
  instance->Show(ShowOptions::ForSidePanel(*tab_b));
  ASSERT_OK(WaitForGlicInstanceBoundToTab(tab_b));
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab_b));

  // The instance is now bound to both tabs, and active on tab B.
  ASSERT_EQ(GetInstanceForTab(tab_a), instance);
  ASSERT_EQ(GetInstanceForTab(tab_b), instance);
  ASSERT_TRUE(tab_a->IsActivated());

  // Invoke against tab A while the instance is still active on tab B.
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab_a),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  ASSERT_TRUE(success_future.Wait());

  // The invocation must move to the targeted tab, not stay on tab B.
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab_a));

  // The invocation should have reused the existing instance.
  EXPECT_EQ(GetInstanceForTab(tab_a), instance);
  EXPECT_EQ(coordinator().GetInstances().size(), 1u);
}

#endif  // !BUILDFLAG(IS_ANDROID)

// TODO(crbug.com/504753617): Re-enable the test.
// TODO(b/565538504): Re-enable on Android.
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_ANDROID)
#define MAYBE_InvokeWithNewTab DISABLED_InvokeWithNewTab
#else
#define MAYBE_InvokeWithNewTab InvokeWithNewTab
#endif
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, MAYBE_InvokeWithNewTab) {
  BrowserWindowInterface* browser_window =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  int tab_count_before = GetTabListInterface()->GetTabCount();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(browser_window),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  GlicTestTabAddedWaiter waiter(GetProfile());

  coordinator().Invoke(std::move(options));

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_TRUE(success_future.Wait());

  // Verify a new tab was added.
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), tab_count_before + 1);

  // Verify the active tab is the new one.
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);
  EXPECT_EQ(active_tab, new_tab);

  // Verify it is not loading now.
  // TODO(crbug.com/503876352): assert that tab navigation has completed.
  // EXPECT_FALSE(active_tab->GetContents()->IsLoading());

  // Verify instance exists for the new tab.
  EXPECT_TRUE(GetInstanceForTab(active_tab));
}

#if BUILDFLAG(IS_ANDROID)
#define MAYBE_InvokeWithNewTabBackground DISABLED_InvokeWithNewTabBackground
#else
#define MAYBE_InvokeWithNewTabBackground InvokeWithNewTabBackground
#endif
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       MAYBE_InvokeWithNewTabBackground) {
  BrowserWindowInterface* browser_window =
      GetTabListInterface()->GetActiveTab()->GetBrowserWindowInterface();
  int tab_count_before = GetTabListInterface()->GetTabCount();
  tabs::TabInterface* active_tab_before = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(
      glic::Target(glic::NewTab{browser_window, /*open_in_foreground=*/false}),
      mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  GlicTestTabAddedWaiter waiter(GetProfile());

  coordinator().Invoke(std::move(options));

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);

  EXPECT_TRUE(success_future.Wait());

  // Verify a new tab was added.
  EXPECT_EQ(GetTabListInterface()->GetTabCount(), tab_count_before + 1);

  // Verify the active tab is STILL the old one.
  tabs::TabInterface* active_tab_after = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab_after);
  EXPECT_EQ(active_tab_after, active_tab_before);
  EXPECT_NE(active_tab_after, new_tab);

  // Verify instance exists for the new tab.
  EXPECT_TRUE(GetInstanceForTab(new_tab));
}

// This test is disabled on Android because creating a new window behavior
// differs and is not supported by this test setup.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithNewTabCreatesNewWindow) {
  size_t browser_count_before =
      GlobalBrowserCollection::GetInstance()->GetSize();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(glic::NewTab{}),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  // Verify a new browser window was created.
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(),
            browser_count_before + 1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest, InvokeWithAutoSubmitSuccess) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_TRUE(GetInstanceForTab(tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWaitsForFreCompletion_Arm2) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // The success callback should NOT be called yet because FRE is not completed.
  EXPECT_FALSE(success_future.IsReady());

  // Complete FRE.
  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

  // Now the success callback should be called.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWaitsForFreCompletion_AlwaysWaitMode) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.fre_override = mojom::FreOverride::kTrustFirstClick;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kAlways;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // The success callback should NOT be called yet because FRE is not completed.
  EXPECT_FALSE(success_future.IsReady());

  // Complete FRE.
  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

  // Now the success callback should be called.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeDoesNotWaitForFreCompletion_DefaultWaitMode) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  // With kDefault and an invocation source that doesn't mandate a client invoke
  // (like kOsButton), we skip waiting for FRE completion.
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.fre_override = mojom::FreOverride::kTrustFirstClick;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // The success callback SHOULD be called immediately because FRE wait is
  // skipped.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    InvokeWaitsForFreCompletion_DefaultWaitModeWithClientInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  // With kDefault and an invocation source that mandates a client invoke
  // (like kCaptureRegionHotkey), we should block on FRE completion.
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kCaptureRegionHotkey);
  options.fre_override = mojom::FreOverride::kTrustFirstClick;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // The success callback should NOT be called yet because FRE is not completed.
  EXPECT_FALSE(success_future.IsReady());

  // Complete FRE.
  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

  // Now the success callback should be called.
  EXPECT_TRUE(success_future.Wait());
}

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
// GlicInvokeHandler fills the InvokeStarted FRE metrics from the profile's
// consent status and NeedsFreCompletion(): an unconsented invocation that
// carries a prompt waits for the FRE.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeStartedRecordsFreStateWhenWaitingForFre) {
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.prompts = {"Hello"};
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(base::test::RunUntil([&] {
    return GetInvokeStartedMetric(recorder, "WaitsForFre").has_value();
  }));
  // structured.xml GlicFreStatus::NOT_STARTED, GlicFreOverride::UNSPECIFIED,
  // and GlicFreWaitMode::DEFAULT.
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "FreStatusAtStart"), 0);
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "FreOverride"), 0);
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "FreWaitMode"), 0);
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "RequiresClientInvoke"), 1);
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "WaitsForFre"), 1);
  EXPECT_FALSE(success_future.IsReady());

  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);
  EXPECT_TRUE(success_future.Wait());
  EXPECT_EQ(GetInvokeTerminatedMetric(recorder, "FreStatusAtStart"), 0);
  EXPECT_EQ(GetInvokeTerminatedMetric(recorder, "WaitsForFre"), 1);
}

// The same invocation from a consented profile does not wait.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeStartedRecordsFreStateWhenConsented) {
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.prompts = {"Hello"};
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));
  EXPECT_TRUE(success_future.Wait());

  // structured.xml GlicFreStatus::COMPLETED.
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "FreStatusAtStart"), 1);
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "RequiresClientInvoke"), 1);
  EXPECT_EQ(GetInvokeStartedMetric(recorder, "WaitsForFre"), 0);
}
#endif  // BUILDFLAG(STRUCTURED_METRICS_ENABLED)

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    InvokeWaitsForFreCompletion_NativeFreDefaultWaitModeWithClientInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  // kNativeFre blocks a client invoke on FRE completion, like kUnspecified.
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kCaptureRegionHotkey);
  options.fre_override = mojom::FreOverride::kNativeFre;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  ASSERT_OK(WaitForClientLoadState(instance, ClientLoadState::kReady));

  EXPECT_FALSE(success_future.IsReady());

  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    InvokeDoesNotWaitForFreCompletion_NativeFreNoClientInvoke) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  // Without a client invoke, opening the panel in kNativeFre mode does not
  // wait; the native FRE card is shown instead.
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.fre_override = mojom::FreOverride::kNativeFre;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWaitingForFreCompletionEndsWithPanelClosed) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kCaptureRegionHotkey);
  options.fre_override = mojom::FreOverride::kTrustFirstClick;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  // Wait for the client to finish loading so the invocation is blocked in
  // WaitForFreCompletionTask.
  ASSERT_OK(WaitForClientLoadState(instance, ClientLoadState::kReady));
  EXPECT_FALSE(error_future.IsReady());

  instance->CloseAllEmbedders({});

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kPanelClosed);
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    InvokeWaitingForFreCompletionEndsWithPanelClosed_NativeFre) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kCaptureRegionHotkey);
  options.fre_override = mojom::FreOverride::kNativeFre;
  options.fre_completion_wait_mode = FreCompletionWaitMode::kDefault;
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  base::WeakPtr<GlicInstanceImpl> weak_instance = instance->GetWeakPtr();

  // Wait for the client to finish loading so the invocation is blocked in
  // WaitForFreCompletionTask.
  ASSERT_OK(WaitForClientLoadState(instance, ClientLoadState::kReady));
  EXPECT_FALSE(error_future.IsReady());

  instance->CloseAllEmbedders({});

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kPanelClosed);
  ASSERT_OK(WaitForInstanceDeletion(weak_instance));
}

#if BUILDFLAG(IS_ANDROID)
class GlicInvokeNativeFreAndroidBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeNativeFreAndroidBrowserTest() {
    SetGlicPagePath("/glic/test_client/index.html");
    feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kGlicNativeFreAndroid, {}}},
        /*disabled_features=*/{features::kGlicMessageFirstFre,
                               features::kGlicActionFirstFRE});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInvokeNativeFreAndroidBrowserTest,
                       EligibleUnconsentedInvokeResolvesToNativeFre) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);
  ASSERT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(GetProfile()));

  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  histogram_tester.ExpectUniqueSample("Glic.Fre.Android.SelectionOutcome2",
                                      NativeFreSelectionOutcome::kNative, 1);
  histogram_tester.ExpectUniqueSample(
      "Glic.Consumer.Fre.Android.SelectionOutcome2",
      NativeFreSelectionOutcome::kNative, 1);
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  std::string invocation_log =
      content::EvalJs(instance->host().web_client_contents(),
                      "document.getElementById('invocationLog').textContent")
          .ExtractString();
  EXPECT_NE(invocation_log.find("\"freOverride\": 4"), std::string::npos)
      << invocation_log;
}

// A consented profile gets no FRE, so no outcome is recorded.
IN_PROC_BROWSER_TEST_F(GlicInvokeNativeFreAndroidBrowserTest,
                       ConsentedInvokeDoesNotLogSelectionOutcome) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kCompleted);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  histogram_tester.ExpectTotalCount("Glic.Fre.Android.SelectionOutcome2", 0);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeNativeFreAndroidBrowserTest,
                       ExplicitFreOverrideIsPreserved) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);
  ASSERT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(GetProfile()));

  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kAnchoredContextualCue);
  options.fre_override = mojom::FreOverride::kTrustFirstInline;
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  histogram_tester.ExpectUniqueSample(
      "Glic.Fre.Android.SelectionOutcome2",
      NativeFreSelectionOutcome::kWebFreOverride, 1);
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  std::string invocation_log =
      content::EvalJs(instance->host().web_client_contents(),
                      "document.getElementById('invocationLog').textContent")
          .ExtractString();
  EXPECT_NE(invocation_log.find("\"freOverride\": 3"), std::string::npos)
      << invocation_log;
}

IN_PROC_BROWSER_TEST_F(GlicInvokeNativeFreAndroidBrowserTest,
                       SpecialCaseWebFreSourceStaysUnspecified) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);
  ASSERT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(GetProfile()));

  base::HistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(Target(*tab),
                            mojom::InvocationSource::kNavigationCapture);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  histogram_tester.ExpectUniqueSample(
      "Glic.Fre.Android.SelectionOutcome2",
      NativeFreSelectionOutcome::kWebSpecialCase, 1);
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  std::string invocation_log =
      content::EvalJs(instance->host().web_client_contents(),
                      "document.getElementById('invocationLog').textContent")
          .ExtractString();
  EXPECT_NE(invocation_log.find("\"freOverride\": 0"), std::string::npos)
      << invocation_log;
}

// Rejected second invocation neither logs SelectionOutcome nor activates study.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeNativeFreAndroidBrowserTest,
    RejectedInvokeDoesNotLogSelectionOutcomeOrActivateStudy) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::FieldTrial* trial =
      base::FeatureList::GetFieldTrial(features::kGlicNativeFreAndroid);
  ASSERT_TRUE(trial);
  ASSERT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  base::HistogramTester histogram_tester;
  GlicInvokeOptions options1(Target(*tab),
                             mojom::InvocationSource::kNavigationCapture);
  options1.prompts = {"first prompt"};
  coordinator().Invoke(std::move(options1));

  histogram_tester.ExpectUniqueSample(
      "Glic.Fre.Android.SelectionOutcome2",
      NativeFreSelectionOutcome::kWebSpecialCase, 1);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  base::test::TestFuture<GlicInvokeError> error_future2;
  GlicInvokeOptions options2(Target(*tab), mojom::InvocationSource::kOsButton);
  options2.prompts = {"second prompt"};
  options2.on_error = error_future2.GetCallback();
  coordinator().Invoke(std::move(options2));

  EXPECT_EQ(error_future2.Get(), GlicInvokeError::kInvokeInProgress);
  histogram_tester.ExpectUniqueSample(
      "Glic.Fre.Android.SelectionOutcome2",
      NativeFreSelectionOutcome::kWebSpecialCase, 1);
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(trial->trial_name()));

  EXPECT_TRUE(GlicEnabling::IsProfileEligibleForNativeFre(GetProfile()));
  EXPECT_TRUE(base::FieldTrialList::IsTrialActive(trial->trial_name()));
}
#endif  // BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeDoesNotWaitForFreCompletion_TrustFirstInline) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.fre_override = mojom::FreOverride::kTrustFirstInline;
  options.on_success = success_future.GetCallback();
  options.target = Target(*tab);

  coordinator().Invoke(std::move(options));

  // The invocation should complete successfully without waiting for FRE
  // completion (which remains not started). We still need to Wait() for the
  // async Mojo operations to complete.
  EXPECT_TRUE(success_future.Wait());
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeDoesNotWaitForFreCompletion_ModeNever) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  SetFRECompletion(GetProfile(), prefs::FreStatus::kNotStarted);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  // Setting kTrustFirstClick which normally forces it to block...
  options.fre_override = mojom::FreOverride::kTrustFirstClick;
  // ... but kNever should override this and ensure it proceeds immediately.
  options.fre_completion_wait_mode = FreCompletionWaitMode::kNever;
  options.on_success = success_future.GetCallback();
  options.target = Target(*tab);

  coordinator().Invoke(std::move(options));

  // The invocation should complete successfully right away without waiting for
  // FRE.
  EXPECT_TRUE(success_future.Wait());
}

class GlicInvokeActuationBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeActuationBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInvokeActuationBrowserTest,
                       InvokeWithActuationFeatureMode) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  auto* tab_controller = actor::ui::ActorUiTabControllerInterface::From(tab);
  if (tab_controller) {
    EXPECT_EQ(tab_controller->GetCurrentUiTabState().tab_indicator,
              actor::ui::TabIndicatorStatus::kNone);
  }

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.feature_mode = mojom::FeatureMode::kActuation;
  options.on_success = success_future.GetCallback();
  options.target = Target(*tab);

  // 1. Trigger invocation in actuation mode.
  coordinator().Invoke(std::move(options));
  if (tab_controller) {
    EXPECT_EQ(tab_controller->GetCurrentUiTabState().tab_indicator,
              actor::ui::TabIndicatorStatus::kDynamic);
  }

  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);

  // Wait until the web client is connected to ensure that setup has completed
  // and we have transitioned to waiting for actuation.
  ASSERT_OK(WaitForGlicClient(instance));

  // The invocation should NOT complete yet because it is waiting for actuation.
  EXPECT_FALSE(success_future.IsReady());

  // 2. Simulate actuation starting by creating an actor task.
  auto task_id_result = CreateActorTask(instance);
  ASSERT_TRUE(task_id_result.has_value()) << task_id_result.error();
  auto task_id = task_id_result.value();

  // Verify the instance transitioned to actuating.
  EXPECT_TRUE(instance->IsActuating());

  // Flush the message loop to ensure no incorrect async completion tasks run.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // The invocation should STILL not be complete because actuation is ongoing.
  EXPECT_FALSE(success_future.IsReady());

  // 3. Simulate actuation finishing by stopping the task.
  instance->GetActorTaskManager()->GetClientSessionForTesting()->StopActorTask(
      static_cast<int32_t>(task_id), mojom::ActorTaskStopReason::kTaskComplete);

  // Verify the instance is no longer actuating.
  EXPECT_FALSE(instance->IsActuating());

  // Now the invocation should finally complete.
  EXPECT_TRUE(success_future.Wait());
  if (tab_controller) {
    EXPECT_EQ(tab_controller->GetCurrentUiTabState().tab_indicator,
              actor::ui::TabIndicatorStatus::kNone);
  }
}

// Verifies that targeting a headless surface does not mark the invoked
// tab as pending actuation.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeActuationBrowserTest,
    InvokeWithActuationSurfaceDoesNotSetTabPendingActuation) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::ui::ActorUiStateManager* ui_state_manager =
      actor::ui::ActorUiStateManager::Get(GetProfile());
  ASSERT_TRUE(ui_state_manager);
  actor::ScopedHeadlessActorSurface headless_surface =
      actor_service->CreateHeadlessActorSurface();

  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.feature_mode = mojom::FeatureMode::kActuation;
  options.target.actuation_target = headless_surface.actor_surface_handle();
  coordinator().Invoke(std::move(options));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForGlicClient(instance));

  EXPECT_FALSE(ui_state_manager->ClearTabPendingActuation(tab->GetHandle()));
}

// Verifies that explicitly targeting the invoked tab's surface preserves
// its pending-actuation indicator.
IN_PROC_BROWSER_TEST_F(GlicInvokeActuationBrowserTest,
                       InvokeWithInvokedTabSurfaceSetsTabPendingActuation) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  actor::ui::ActorUiStateManager* ui_state_manager =
      actor::ui::ActorUiStateManager::Get(GetProfile());
  ASSERT_TRUE(ui_state_manager);
  const actor::ActorSurfaceHandle tab_surface =
      actor::ActorSurfaceHandle::From(tab->GetHandle());
  ASSERT_FALSE(tab_surface.is_null());

  GlicInvokeOptions options(Target(*tab), mojom::InvocationSource::kOsButton);
  options.feature_mode = mojom::FeatureMode::kActuation;
  options.target.actuation_target = tab_surface;
  coordinator().Invoke(std::move(options));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_OK(WaitForGlicClient(instance));

  EXPECT_TRUE(ui_state_manager->ClearTabPendingActuation(tab->GetHandle()));
}

// TODO(b/477918640): Tests habe been failing consistently on ChromeOS, Linux
// and Android.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeActuationBrowserTest,
    DISABLED_InvokeDoesNotFailOnTabClosedAfterActuationStarts) {
  // Add a new tab so we don't close the browser when we close the active tab.
  tabs::TabInterface* tab2 = CreateAndActivateTab(GURL("about:blank"));

  // Go back to the original tab and open Glic.
  tabs::TabInterface* tab = GetTabListInterface()->GetTab(0);
  ActivateTab(tab);

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);
  options.feature_mode = mojom::FeatureMode::kActuation;
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();
  options.target = Target(*tab);

  // 1. Trigger invocation in actuation mode.
  coordinator().Invoke(std::move(options));

  auto* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  auto weak_instance = static_cast<GlicInstanceImpl*>(instance)->GetWeakPtr();

  // Pin tab2 to the same instance to keep it alive when tab is closed.
  weak_instance->GetSharingManagerInternal().PinTabs({tab2->GetHandle()},
                                                     GlicPinTrigger::kUnknown);

  // Wait until the web client is connected.
  ASSERT_OK(WaitForGlicClient(weak_instance.get()));

  // 2. Simulate actuation starting by creating an actor task.
  auto task_id_result = CreateActorTask(weak_instance.get());
  ASSERT_TRUE(task_id_result.has_value()) << task_id_result.error();
  auto task_id = task_id_result.value();

  EXPECT_TRUE(weak_instance->IsActuating());

  // Spin the message loop to ensure that GlicInvokeHandler processes the
  // actuation state change.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  // Ensure the renderer has processed the invoke mojo IPC before we freeze it
  // by closing the tab.
  EXPECT_EQ(true, content::EvalJs(weak_instance->host().active_web_contents(),
                                  "true"));

  // 3. Close the tab. This should NOT fail the invocation because actuation
  // started.
  tab->Close();

  // Flush the message loop to ensure that no asynchronous error tasks were
  // posted as a result of closing the tab.
  base::RunLoop run_loop_close;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop_close.QuitClosure());
  run_loop_close.Run();

  // The invocation should STILL not be complete (nor failed) because actuation
  // is ongoing.
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_FALSE(error_future.IsReady());

  if (!weak_instance) {
    return;
  }

  // 4. Simulate actuation finishing.
  if (auto* session =
          weak_instance->GetActorTaskManager()->GetClientSessionForTesting()) {
    session->StopActorTask(static_cast<int32_t>(task_id),
                           mojom::ActorTaskStopReason::kTaskComplete);
    EXPECT_TRUE(success_future.Wait());
  }
}

// TODO(b/565538504): Re-enable once failure on Android is resolved.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_InvokeTargetLastActiveOrNew_FallbackToNewTab \
  DISABLED_InvokeTargetLastActiveOrNew_FallbackToNewTab
#else
#define MAYBE_InvokeTargetLastActiveOrNew_FallbackToNewTab \
  InvokeTargetLastActiveOrNew_FallbackToNewTab
#endif
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       MAYBE_InvokeTargetLastActiveOrNew_FallbackToNewTab) {
  auto* tab_list = GetTabListInterface();
  int initial_tab_count = tab_list->GetTabCount();
  BrowserWindowInterface* browser =
      tab_list->GetActiveTab()->GetBrowserWindowInterface();

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);

  // Default to NewConversation which causes getting the last active surface to
  // fail since the instance is new.
  options.target.conversation = glic::NewConversation{};
  options.target.surface =
      glic::LastActiveOrNew{browser, /*open_in_foreground=*/true};
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  // A new tab should have been created.
  EXPECT_EQ(tab_list->GetTabCount(), initial_tab_count + 1);

  // The active tab should be a new tab page.
  tabs::TabInterface* active_tab = tab_list->GetActiveTab();
  EXPECT_EQ(active_tab->GetContents()->GetVisibleURL(),
            chrome::ChromeUINewTabURLAsGURL());

  // Glic should be bound to this new tab.
  EXPECT_TRUE(GetInstanceForTab(active_tab));
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeTargetLastActiveOrNew_UsesLastActiveSurface) {
  tabs::TabInterface* tab1 = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());

  auto* tab_list = GetTabListInterface();
  int initial_tab_count = tab_list->GetTabCount();
  BrowserWindowInterface* browser = tab1->GetBrowserWindowInterface();

  PreventDeletionOnClose(instance);
  instance->CloseAllEmbedders({});
  ASSERT_TRUE(WaitForGlicClose(instance));

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(mojom::InvocationSource::kOsButton);

  options.target.conversation = glic::InstanceId(instance->id());
  options.target.surface =
      glic::LastActiveOrNew{browser, /*open_in_foreground=*/true};
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());

  // No new tab should have been created.
  EXPECT_EQ(tab_list->GetTabCount(), initial_tab_count);
  EXPECT_EQ(tab_list->GetActiveTab(), tab1);

  // Glic should be bound to tab1 again.
  EXPECT_EQ(GetInstanceForTab(tab1), instance);
}

// The panel is still showing the failure when the invocation arrives. There is
// nothing to re-show, but the page is still asked to, which makes it retry the
// load; the invocation waits for that retry instead of failing on the failure
// that is on screen.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWaitsForRetryAfterClientLoadErrorInOpenPanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndWaitIdle());
  ASSERT_OK(DisconnectWebClient(instance));
  ASSERT_TRUE(instance->HasActiveEmbedder());

  // Focusing the browser window while the panel is already open does not retry
  // the failed load.
  instance->OnBrowserActivated(tab->GetBrowserWindowInterface());
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeResult::kSuccess, 1);
}

// The client failed while the panel was last open, and the panel has since
// been closed with the instance kept alive. Re-opening it makes the page retry
// the load, so the invocation that re-opens it must wait for that retry rather
// than fail on the failure left over from the previous show.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWaitsForRetryAfterClientLoadErrorInClosedPanel) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndWaitIdle());
  // Closing a blank instance's panel would delete it, and with it the failed
  // host this test is about.
  PreventDeletionOnClose(instance);
  ASSERT_OK(DisconnectWebClient(instance));
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));
  // Closing the panel neither hibernates the host nor clears its failure, so
  // the next show starts out looking at a failed client.
  ASSERT_FALSE(instance->IsHibernated());
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  ASSERT_EQ(instance->host().client_load_error_reason(),
            kDisconnectedClientErrorReason);

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab, instance->id()),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
  EXPECT_EQ(instance->host().client_load_error_reason(), std::nullopt);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ShutdownWhileWaitingForLoadCancelsCleanly) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));
  coordinator().Shutdown();

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInstanceDestroyedShutdown);
}

IN_PROC_BROWSER_TEST_F(
    GlicInvokeBrowserTest,
    InvokeSucceedsWhenHiddenClientReloadsAfterHiddenLoadError) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndWaitIdle());

  PreventDeletionOnClose(instance);
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_OK(DisconnectWebClient(instance));
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            kDisconnectedClientErrorReason);

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<std::optional<GlicInvokeError>> outcome;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = base::BindOnce(outcome.GetCallback(), std::nullopt);
  options.on_error = outcome.GetCallback<GlicInvokeError>();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.show_panel = false;

  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  EXPECT_EQ(outcome.Get(), std::nullopt);
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
  EXPECT_EQ(instance->host().client_load_error_reason(), std::nullopt);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeNeverReadyClientBrowserTest,
                       InvokeFailsWhenClientLoadErrorsWhileWaiting) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;
  base::test::TestFuture<GlicInvokeError, std::string> diagnostics_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  SetOnErrorWithDiagnostics(options, diagnostics_future.GetCallback());

  coordinator().Invoke(std::move(options));
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, WaitForGlicOpen(tab));
  ASSERT_TRUE(base::test::RunUntil([instance]() {
    content::RenderProcessHost* process =
        instance->host().GetWebClientRenderProcessHost();
    return process && process->IsReady();
  }));

  ASSERT_OK(DisconnectWebClient(instance));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_EQ(diagnostics_future.Get<GlicInvokeError>(),
            GlicInvokeError::kClientLoadError);
  EXPECT_EQ(diagnostics_future.Get<std::string>(),
            kDisconnectedClientDiagnostic);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kClientLoadError, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kClientLoadError, 1);
}

// When the panel is hidden (`!instance->IsShowing()`), no sign-in UI is shown
// to the user, so `ClientLoadErrorReason::kSignIn` must fail immediately with
// `GlicInvokeError::kClientLoadError` instead of stalling for `timeout` via
// `ClientReadyRequirement::kClientRequired`.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       HiddenInvokeFailsImmediatelyWhenClientNeedsSignIn) {
  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kExperimentalTriggering);
  options.prompts = {"a prompt"};
  options.timeout = base::Minutes(5);
  options.on_error = error_future.GetCallback();

  GlicInvokeWithAutoSubmitOptions auto_submit_options;
  auto_submit_options.show_panel = false;

  coordinator().InvokeWithAutoSubmit(GetPassKey(), std::move(options),
                                     std::move(auto_submit_options));

  GlicInstanceImpl* instance = coordinator().GetInstanceImplForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_FALSE(instance->IsShowing());

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kClientLoadError, 1);
}

// Show-only invocations (`ClientReadyRequirement::kShowOnly`) targeting an
// inactive background tab leave the side panel hidden
// (`!instance->IsShowing()`), so `ClientLoadErrorReason::kSignIn` must fail
// with `kClientLoadError` rather than falsely completing without either a
// loaded client or a visible sign-in panel.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InactiveTabShowOnlyInvokeFailsWhenClientNeedsSignIn) {
  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  tabs::TabInterface* inactive_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(CreateAndActivateTab(GetSimpleTestUrl()));
  ASSERT_FALSE(inactive_tab->IsActivated());

  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(glic::Target(*inactive_tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  GlicInstanceImpl* instance =
      coordinator().GetInstanceImplForTab(inactive_tab);
  ASSERT_TRUE(instance);
  EXPECT_FALSE(instance->IsShowing());

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_FALSE(success_future.IsReady());
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);
}

// A client that stops on the sign-in panel has not failed; it is waiting for
// the user. An invocation that only shows the panel is done at that point:
// the panel is up and shows what it should.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       ShowOnlyInvokeSucceedsWhenClientNeedsSignIn) {
  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  GlicHistogramTester histogram_tester;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();
#endif
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_TRUE(instance->IsShowing());
  // It succeeded on the sign-in panel, not because the client came back.
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  EXPECT_EQ(GetInvokeTerminatedMetric(recorder, "ClientLoadErrorReason"),
            static_cast<int>(metrics::structured::events::v2::glic::
                                 GlicClientLoadErrorReason::SIGN_IN));
#endif
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeResult::kSuccess, 1);
}

// An invocation that needs the client cannot do anything until the user signs
// in, so it waits through the sign-in panel instead of failing on it. If the
// user has not signed in when it times out, that is kSignInRequired (which
// CUI 1 maps to ABANDONED), not a kTimeout.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithPromptWaitsForSignInUntilTimeout) {
  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  {
    base::test::TestFuture<void> open_future;
    GlicInvokeOptions open_options(glic::Target(*tab),
                                   mojom::InvocationSource::kTopChromeButton);
    open_options.on_success = open_future.GetCallback();
    coordinator().Invoke(std::move(open_options));
    ASSERT_TRUE(open_future.Wait());
  }
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->IsShowing());
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  ASSERT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);

  GlicHistogramTester histogram_tester;
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.timeout = base::Milliseconds(500);
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // Still waiting: the sign-in panel does not end the invocation.
  WaitForDuration(base::Milliseconds(100));
  EXPECT_FALSE(error_future.IsReady());
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kSignInRequired);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kSignInRequired, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.ReshowInactive",
                                      GlicInvokeError::kSignInRequired, 1);
}

// The `Host` state-transition tests below exercise `SetClientLoadFailed()` and
// `ClearClientLoadFailed()` directly on top of the failure
// `DisconnectWebClient()` leaves behind, using `kReshowInactive` so showing an
// already-open panel does not trigger `ReloadIfNeeded` reload.

// Withdrawing the failure (a reload, or the retry on show) also forgets its
// cause: a later `kUnknown` failure is a plain load error, not a stale
// sign-in.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       SignInReasonDoesNotOutliveItsFailure) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndWaitIdle());
  ASSERT_OK(DisconnectWebClient(instance));
  instance->host().ClientLoadErrorOccurred(
      {.reason = ClientLoadErrorReason::kSignIn});
  instance->host().SetClientLoadFailed(ClientLoadErrorReason::kSignIn);
  ASSERT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);

  instance->host().ClearClientLoadFailed();
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kLoading);
  EXPECT_EQ(instance->host().client_load_error_reason(), std::nullopt);

  // Fail again, this time without a specific cause.
  instance->host().SetClientLoadFailed(ClientLoadErrorReason::kUnknown);
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  ASSERT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kUnknown);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
}

// Transitioning directly from `kSignIn` to `kUnknown` overwrites the prior
// reason rather than misclassifying the failure as `kSignInRequired`, and
// `ClearClientLoadFailed()` withdraws the failure.
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       UnknownFailureOverwritesPriorSignInReason) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTabAndWaitIdle());
  ASSERT_OK(DisconnectWebClient(instance));
  instance->host().SetClientLoadFailed(ClientLoadErrorReason::kSignIn);
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  ASSERT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kSignIn);

  instance->host().ClearClientLoadFailed();
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kLoading);
  EXPECT_EQ(instance->host().client_load_error_reason(), std::nullopt);

  instance->host().SetClientLoadFailed(ClientLoadErrorReason::kSignIn);
  instance->host().SetClientLoadFailed(ClientLoadErrorReason::kUnknown);
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kUnknown);

  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kReshowInactive);
  options.prompts = {"a prompt"};
  options.timeout = base::Seconds(10);
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
}

class GlicInvokeInitFailureBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeInitFailureBrowserTest() {
    SetGlicPagePath("/glic/browser_tests/test.html");
    AddMockGlicQueryParam("testsrc", "./failing_init_client.js");
  }
};

IN_PROC_BROWSER_TEST_F(GlicInvokeInitFailureBrowserTest,
                       InvokeFailsWhenWebClientInitializeFailed) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  GlicHistogramTester histogram_tester;
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();
#endif
  base::test::TestFuture<GlicInvokeError> error_future;
  base::test::TestFuture<GlicInvokeError, std::string> diagnostics_future;

  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_error = error_future.GetCallback();
  SetOnErrorWithDiagnostics(options, diagnostics_future.GetCallback());

  coordinator().Invoke(std::move(options));

  EXPECT_EQ(error_future.Get(), GlicInvokeError::kClientLoadError);
  EXPECT_EQ(diagnostics_future.Get(),
            std::make_tuple(
                GlicInvokeError::kClientLoadError,
                std::string("stage=WAIT_FOR_CLIENT_READY;load_state_at_start="
                            "LOADING;load_error=CLIENT_ERROR")));
#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
  EXPECT_EQ(GetInvokeTerminatedMetric(recorder, "WebClientState"),
            static_cast<int>(metrics::structured::events::v2::glic::
                                 GlicWebClientState::CLIENT_ERROR));
  EXPECT_EQ(
      GetInvokeTerminatedMetric(recorder, "GuestState"),
      static_cast<int>(
          metrics::structured::events::v2::glic::GlicGuestState::LOADING));
  std::optional<int64_t> invocation_id =
      GetInvokeStartedMetric(recorder, "InvocationId");
  ASSERT_TRUE(invocation_id.has_value());
  EXPECT_EQ(
      GetSingleEventIntMetric(
          recorder.GetEvents(),
          metrics::structured::events::v2::glic::ClientLoadError().event_name(),
          "InvocationId"),
      invocation_id);
#endif
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2",
                                      GlicInvokeError::kClientLoadError, 1);
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.OsButton",
                                      GlicInvokeError::kClientLoadError, 1);
}

IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeSucceedsWhenClientAlreadyReady) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK(OpenGlicForActiveTabAndWaitIdle());

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  EXPECT_TRUE(success_future.Wait());
}

// Delays the mock client's registration so that an invocation is guaranteed to
// start while the client is still loading.
class GlicInvokeSlowClientBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeSlowClientBrowserTest() {
    AddMockGlicQueryParam("delay_ms", "2000");
  }
};

IN_PROC_BROWSER_TEST_F(GlicInvokeSlowClientBrowserTest,
                       InvokeSucceedsWhenClientTransitionsToReady) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_EQ(instance->host().client_load_state(), ClientLoadState::kLoading);

  base::test::TestFuture<void> success_future;
  GlicInvokeOptions options(glic::Target(*tab),
                            mojom::InvocationSource::kOsButton);
  options.on_success = success_future.GetCallback();

  coordinator().Invoke(std::move(options));

  // The invocation waits for the client to finish loading before succeeding.
  EXPECT_TRUE(success_future.Wait());
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kReady);
}

#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithPreferPeekOpensExpandedWhenPeekUnsupported) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  GlicSidePanelCoordinator* side_panel_coordinator =
      GlicSidePanelCoordinator::GetForTab(tab);
  ASSERT_TRUE(side_panel_coordinator);
  ASSERT_FALSE(side_panel_coordinator->SupportsPeek());

  base::test::TestFuture<void> panel_opened_future;
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(
      glic::Target(*tab, glic::ConversationId("desktop-conv")),
      mojom::InvocationSource::kTopChromeButton);
  options.prefer_peek = true;
  options.on_panel_opened = panel_opened_future.GetCallback();
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_TRUE(panel_opened_future.Wait());
  EXPECT_EQ(side_panel_coordinator->state(),
            GlicSidePanelCoordinator::State::kShown);
  EXPECT_TRUE(GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->conversation_id(), "desktop-conv");
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_TRUE(instance->HasActiveEmbedder());
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.TopChromeButton",
                                      GlicInvokeResult::kSuccess, 1);
}
#endif  // !BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_DESKTOP_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(GlicInvokeBrowserTest,
                       InvokeWithPreferPeekOpensPeekedWhenPeekSupported) {
  GlicHistogramTester histogram_tester;
  ui::UserDataFactory::ScopedOverride coordinator_override =
      tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
          base::BindRepeating([](tabs::TabInterface& tab) {
            return std::make_unique<FakeGlicSidePanelCoordinator>(
                &tab, /*showing=*/false, /*supports_peek=*/true);
          }));

  tabs::TabInterface* tab = CreateAndActivateTab(GetSimpleTestUrl());
  GlicSidePanelCoordinator* side_panel_coordinator =
      GlicSidePanelCoordinator::GetForTab(tab);
  ASSERT_TRUE(side_panel_coordinator);
  ASSERT_TRUE(side_panel_coordinator->SupportsPeek());

  base::test::TestFuture<void> panel_opened_future;
  base::test::TestFuture<void> success_future;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvokeOptions options(
      glic::Target(*tab, glic::ConversationId("peek-conv")),
      mojom::InvocationSource::kTopChromeButton);
  options.prefer_peek = true;
  options.on_panel_opened = panel_opened_future.GetCallback();
  options.on_success = success_future.GetCallback();
  options.on_error = error_future.GetCallback();

  coordinator().Invoke(std::move(options));

  ASSERT_TRUE(success_future.Wait());
  EXPECT_FALSE(error_future.IsReady());
  EXPECT_TRUE(panel_opened_future.Wait());
  EXPECT_EQ(side_panel_coordinator->state(),
            GlicSidePanelCoordinator::State::kPeek);
  EXPECT_TRUE(GlicSidePanelCoordinator::IsGlicSidePanelActive(tab));

  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  EXPECT_EQ(instance->conversation_id(), "peek-conv");
  EXPECT_EQ(coordinator().GetInstanceForConversationId("peek-conv"), instance);
  EXPECT_TRUE(instance->IsShowing());
  EXPECT_FALSE(instance->HasActiveEmbedder());
  histogram_tester.ExpectUniqueSample("Glic.InvokeResult2.TopChromeButton",
                                      GlicInvokeResult::kSuccess, 1);

  base::test::TestFuture<void> expand_success_future;
  GlicInvokeOptions expand_options(
      glic::Target(*tab, glic::ConversationId("peek-conv")),
      mojom::InvocationSource::kTopChromeButton);
  expand_options.prefer_peek = false;
  expand_options.on_success = expand_success_future.GetCallback();

  coordinator().Invoke(std::move(expand_options));

  ASSERT_TRUE(expand_success_future.Wait());
  EXPECT_EQ(side_panel_coordinator->state(),
            GlicSidePanelCoordinator::State::kShown);
  EXPECT_TRUE(instance->HasActiveEmbedder());

  base::test::TestFuture<void> repeat_peek_success_future;
  GlicInvokeOptions repeat_peek_options(
      glic::Target(*tab, glic::ConversationId("peek-conv")),
      mojom::InvocationSource::kTopChromeButton);
  repeat_peek_options.prefer_peek = true;
  repeat_peek_options.on_success = repeat_peek_success_future.GetCallback();

  coordinator().Invoke(std::move(repeat_peek_options));

  ASSERT_TRUE(repeat_peek_success_future.Wait());
  EXPECT_EQ(side_panel_coordinator->state(),
            GlicSidePanelCoordinator::State::kShown);
  EXPECT_TRUE(instance->HasActiveEmbedder());
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Tests delivering the conversation turn to the web client when a conversation
// is invoked with a ConversationId target. Uses the default state of
// kGlicClearTurnIdOnPanelWillOpen; see the parameterized subclass below.
class GlicInvokeConversationTurnBrowserTest : public GlicInvokeBrowserTest {
 public:
  GlicInvokeConversationTurnBrowserTest() {
    SetGlicPagePath("/glic/test_client/index.html");
  }

 protected:
  [[nodiscard]] bool InvokeAndWaitForSuccess(Target target,
                                             mojom::InvocationSource source) {
    base::test::TestFuture<void> success_future;
    GlicInvokeOptions options(std::move(target), source);
    options.on_success = success_future.GetCallback();
    coordinator().Invoke(std::move(options));
    return success_future.Wait();
  }

  // Returns the number of notifyPanelWillOpen() entries in the test client's
  // invocation log.
  [[nodiscard]] static TestResult<int> GetPanelWillOpenCount(
      GlicInstanceImpl* instance) {
    return GetTestClientPanelWillOpenCount(
        instance->host().GetGuestMainFrame());
  }

  // Returns the number of invoke() entries in the test client's invocation
  // log.
  [[nodiscard]] static TestResult<int> GetInvokeCount(
      GlicInstanceImpl* instance) {
    return GetTestClientInvokeCount(instance->host().GetGuestMainFrame());
  }

  // Waits until the test client has logged at least `min_count`
  // notifyPanelWillOpen() calls, and returns the panel opening data of the
  // latest one.
  [[nodiscard]] static TestResult<base::DictValue> WaitForPanelOpeningData(
      GlicInstanceImpl* instance,
      int min_count) {
    TestResult<int> last_count = base::unexpected("Never polled.");
    if (!base::test::RunUntil([&]() {
          last_count = GetPanelWillOpenCount(instance);
          return last_count.has_value() && *last_count >= min_count;
        })) {
      if (!last_count.has_value()) {
        return base::unexpected(base::StringPrintf(
            "Timed out waiting for %d notifyPanelWillOpen() entries; last "
            "error: %s",
            min_count, last_count.error().c_str()));
      }
      return base::unexpected(
          base::StringPrintf("Timed out waiting for %d notifyPanelWillOpen() "
                             "entries, got %d.",
                             min_count, *last_count));
    }
    return GetTestClientLatestPanelOpeningData(
        instance->host().GetGuestMainFrame());
  }

  // Waits until the test client has logged at least `min_count` invoke()
  // calls, and returns the InvokeOptions of the latest one.
  [[nodiscard]] static TestResult<base::DictValue> WaitForInvokeOptions(
      GlicInstanceImpl* instance,
      int min_count) {
    TestResult<int> last_count = base::unexpected("Never polled.");
    if (!base::test::RunUntil([&]() {
          last_count = GetInvokeCount(instance);
          return last_count.has_value() && *last_count >= min_count;
        })) {
      if (!last_count.has_value()) {
        return base::unexpected(base::StringPrintf(
            "Timed out waiting for %d invoke() entries; last error: %s",
            min_count, last_count.error().c_str()));
      }
      return base::unexpected(
          base::StringPrintf("Timed out waiting for %d invoke() "
                             "entries, got %d.",
                             min_count, *last_count));
    }
    return GetTestClientLatestInvokeOptions(
        instance->host().GetGuestMainFrame());
  }

  static std::optional<std::string> GetConversationId(
      const base::DictValue& opening_data) {
    std::optional<std::string_view> id =
        opening_data.FindStrByDottedPath("conversationInfo.conversationId");
    return id ? std::make_optional(std::string(*id)) : std::nullopt;
  }

  static std::optional<std::string> GetPanelOpenTurnId(
      const base::DictValue& opening_data) {
    std::optional<std::string_view> id =
        opening_data.FindStrByDottedPath("conversationInfo.turnId");
    return id ? std::make_optional(std::string(*id)) : std::nullopt;
  }

  static std::optional<std::string> GetInvokeTurnId(
      const base::DictValue& invoke_options) {
    std::optional<std::string_view> id =
        invoke_options.FindStrByDottedPath("navigateToTurn.turnId");
    return id ? std::make_optional(std::string(*id)) : std::nullopt;
  }

  // Re-invoking an already-open panel must not re-show the embedder, which
  // would record an "opened while already open" error.
  static void ExpectNoOpenedWhileAlreadyOpenErrors(
      const GlicHistogramTester& histogram_tester) {
    histogram_tester.ExpectBucketCount(
        "Glic.Instance.Metrics.Error",
        GlicInstanceMetricsError::kSidePanelOpenedWhileAlreadyOpen, 0);
    histogram_tester.ExpectBucketCount(
        "Glic.Instance.Metrics.Error",
        GlicInstanceMetricsError::kFloatyOpenedWhileAlreadyOpen, 0);
  }
};

// Runs the tests with kGlicClearTurnIdOnPanelWillOpen both enabled and
// disabled.
class GlicInvokeConversationTurnClearTurnIdBrowserTest
    : public GlicInvokeConversationTurnBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  GlicInvokeConversationTurnClearTurnIdBrowserTest() {
    feature_list_.InitWithFeatureState(
        features::kGlicClearTurnIdOnPanelWillOpen, GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(
    GlicInvokeConversationTurnClearTurnIdBrowserTest,
    ReinvokeAlreadyOpenSidePanel_DeliversTurnViaInvokeWithoutReopening) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  // 1. Initial open at ("conv-1", "turn-1"): PanelWillOpen receives the turn
  // for initial load, no duplicate invoke() is sent, and persistent
  // conversation_info_->turn_id is not mutated.
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_TRUE(instance->IsShowing());

  ASSERT_OK_AND_ASSIGN(base::DictValue open_1,
                       WaitForPanelOpeningData(instance, 1));
  EXPECT_EQ(GetConversationId(open_1), "conv-1");
  EXPECT_EQ(GetPanelOpenTurnId(open_1), "turn-1");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));
  ASSERT_TRUE(instance->GetConversationInfo());
  EXPECT_EQ(instance->GetConversationInfo()->turn_id, std::nullopt);

  ASSERT_OK_AND_ASSIGN(const int panel_open_count_after_open_1,
                       GetPanelWillOpenCount(instance));
  const int client_ready_after_open = histogram_tester.GetBucketCount(
      "Glic.Instance.EventCounts", GlicInstanceEvent::kClientReady);

  // 2. Panel already open on same conversation: invoke with a different turn
  // ("turn-2") delivers it via invoke({navigateToTurn: {turnId}}) without
  // re-sending PanelWillOpen or double-counting kClientReady.
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-2")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_EQ(GetInstanceForTab(tab), instance);

  ASSERT_OK_AND_ASSIGN(base::DictValue invoke_1,
                       WaitForInvokeOptions(instance, 1));
  EXPECT_EQ(GetInvokeTurnId(invoke_1), "turn-2");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(1));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(panel_open_count_after_open_1));
  EXPECT_TRUE(instance->host().IsPrimaryClientOpen());
  EXPECT_EQ(histogram_tester.GetBucketCount("Glic.Instance.EventCounts",
                                            GlicInstanceEvent::kClientReady),
            client_ready_after_open);
  EXPECT_EQ(instance->GetConversationInfo()->turn_id, std::nullopt);

  // 3. Repeat invoke on the exact same turn ("turn-2") while still open
  // delivers "turn-2" again via invoke().
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-2")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  ASSERT_OK_AND_ASSIGN(base::DictValue invoke_2,
                       WaitForInvokeOptions(instance, 2));
  EXPECT_EQ(GetInvokeTurnId(invoke_2), "turn-2");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(2));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(panel_open_count_after_open_1));

  // 4. Subsequent invoke without a turn_id on an already-open panel is a
  // no-op (no PanelWillOpen and no client->Invoke). Verify with a fence
  // invoke.
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-fence")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  ASSERT_OK_AND_ASSIGN(base::DictValue fence,
                       WaitForInvokeOptions(instance, 3));
  EXPECT_EQ(GetInvokeTurnId(fence), "turn-fence");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(3));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(panel_open_count_after_open_1));
  EXPECT_EQ(histogram_tester.GetBucketCount("Glic.Instance.EventCounts",
                                            GlicInstanceEvent::kClientReady),
            client_ready_after_open);
  ExpectNoOpenedWhileAlreadyOpenErrors(histogram_tester);
}

// ConversationId / turn_id delivery behaves consistently regardless of
// InvocationSource.
IN_PROC_BROWSER_TEST_P(
    GlicInvokeConversationTurnClearTurnIdBrowserTest,
    ReinvokeAlreadyOpenSidePanel_ConsistentAcrossInvocationSources) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_TRUE(instance->IsShowing());
  ASSERT_OK(WaitForPanelOpeningData(instance, 1));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));
  ASSERT_OK_AND_ASSIGN(const int panel_open_count_after_open,
                       GetPanelWillOpenCount(instance));
  const int client_ready_after_open = histogram_tester.GetBucketCount(
      "Glic.Instance.EventCounts", GlicInstanceEvent::kClientReady);

  // Another source with a turn_id delivers the turn via invoke() without
  // re-sending PanelWillOpen.
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-3")),
      mojom::InvocationSource::kHistoryPageChatLinkout));
  ASSERT_OK_AND_ASSIGN(base::DictValue invoke_1,
                       WaitForInvokeOptions(instance, 1));
  EXPECT_EQ(GetInvokeTurnId(invoke_1), "turn-3");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(1));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(panel_open_count_after_open));
  EXPECT_EQ(instance->GetConversationInfo()->turn_id, std::nullopt);

  // Conversation-level invokes (nullopt or empty turn_id) are no-ops on an
  // already-open panel. Verify with a fence invoke.
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1")),
      mojom::InvocationSource::kHistoryPageChatLinkout));
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "")),
      mojom::InvocationSource::kOsButton));

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-fence")),
      mojom::InvocationSource::kOsButton));
  ASSERT_OK_AND_ASSIGN(base::DictValue fence,
                       WaitForInvokeOptions(instance, 2));
  EXPECT_EQ(GetInvokeTurnId(fence), "turn-fence");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(2));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(panel_open_count_after_open));
  EXPECT_EQ(histogram_tester.GetBucketCount("Glic.Instance.EventCounts",
                                            GlicInstanceEvent::kClientReady),
            client_ready_after_open);

  ExpectNoOpenedWhileAlreadyOpenErrors(histogram_tester);
}

// Reopening a closed panel delivers the requested turn via PanelWillOpen each
// time without sending a duplicate invoke(), and a reopen without a turn does
// not replay a previous turn, even when kGlicClearTurnIdOnPanelWillOpen is
// disabled.
IN_PROC_BROWSER_TEST_P(GlicInvokeConversationTurnClearTurnIdBrowserTest,
                       ReopenClosedPanel_SameTurnRepeatedThenNoTurnClears) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_OK_AND_ASSIGN(base::DictValue open_1,
                       WaitForPanelOpeningData(instance, 1));
  EXPECT_EQ(GetPanelOpenTurnId(open_1), "turn-1");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));

  // Close and reopen at the same turn: "turn-1" is delivered via PanelWillOpen.
  PreventDeletionOnClose(instance, "conv-1");
  ASSERT_OK_AND_ASSIGN(int open_count_before_reopen,
                       GetPanelWillOpenCount(instance));
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  ASSERT_OK_AND_ASSIGN(
      base::DictValue open_2,
      WaitForPanelOpeningData(instance, open_count_before_reopen + 1));
  EXPECT_EQ(GetPanelOpenTurnId(open_2), "turn-1");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));

  // Close and reopen without a turn: no stale "turn-1" is replayed and no
  // client->Invoke() is sent.
  ASSERT_OK_AND_ASSIGN(open_count_before_reopen,
                       GetPanelWillOpenCount(instance));
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  ASSERT_OK_AND_ASSIGN(
      base::DictValue open_3,
      WaitForPanelOpeningData(instance, open_count_before_reopen + 1));
  EXPECT_EQ(GetConversationId(open_3), "conv-1");
  EXPECT_EQ(GetPanelOpenTurnId(open_3), std::nullopt);
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(GlicInvokeConversationTurnClearTurnIdBrowserTest,
                       ReinvokeAlreadyOpenFloatingPanel_DeliversUpdatedTurnId) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-float", "turn-a")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);

  ASSERT_OK_AND_ASSIGN(base::DictValue open_1,
                       WaitForPanelOpeningData(instance, 1));
  EXPECT_EQ(GetPanelOpenTurnId(open_1), "turn-a");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));

  instance->Detach(*tab);
  ASSERT_TRUE(base::test::RunUntil([&]() { return instance->IsDetached(); }));
  ASSERT_TRUE(instance->IsActiveEmbedder(FloatingEmbedderKey{}));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  // Re-invoking the already-active floating panel with a new turn delivers
  // "turn-b" via invoke({navigateToTurn: {turnId}}) without re-sending
  // PanelWillOpen and keeps the panel detached.
  ASSERT_OK_AND_ASSIGN(const int open_count_before_floating_reinvoke,
                       GetPanelWillOpenCount(instance));
  Target floating_target = instance->GetInvokeTarget(Target::Surface());
  floating_target.conversation = glic::ConversationId("conv-float", "turn-b");
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      std::move(floating_target),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_TRUE(instance->IsDetached());

  ASSERT_OK_AND_ASSIGN(base::DictValue invoke_1,
                       WaitForInvokeOptions(instance, 1));
  EXPECT_EQ(GetInvokeTurnId(invoke_1), "turn-b");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(1));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(open_count_before_floating_reinvoke));

  ExpectNoOpenedWhileAlreadyOpenErrors(histogram_tester);
}
#endif  // !BUILDFLAG(IS_ANDROID)

INSTANTIATE_TEST_SUITE_P(All,
                         GlicInvokeConversationTurnClearTurnIdBrowserTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "ClearTurnIdOnOpenEnabled"
                                             : "ClearTurnIdOnOpenDisabled";
                         });

// An invocation carrying both a turn_id and client invoke options (e.g.
// prompts) delivers both in a single ordered invoke() when the panel is already
// open, and avoids duplicating navigateToTurn on invoke() when the panel was
// closed and already delivered the turn via PanelWillOpen.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeConversationTurnBrowserTest,
    InvokeWithTurnIdAndPrompts_CombinesWhenOpenAndDeduplicatesWhenClosed) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  // Open panel at ("conv-1", "turn-1").
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_OK(WaitForPanelOpeningData(instance, 1));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  ASSERT_OK_AND_ASSIGN(const int open_count_after_open,
                       GetPanelWillOpenCount(instance));

  // Re-invoke while already open with both a new turn_id and prompts: both are
  // sent together in one invoke() call.
  base::test::TestFuture<void> open_invoke_future;
  GlicInvokeOptions open_options(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-2")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout);
  open_options.prompts = {"Explain this turn"};
  open_options.on_success = open_invoke_future.GetCallback();
  coordinator().Invoke(std::move(open_options));
  ASSERT_TRUE(open_invoke_future.Wait());

  ASSERT_OK_AND_ASSIGN(base::DictValue combined_invoke,
                       WaitForInvokeOptions(instance, 1));
  EXPECT_EQ(GetInvokeTurnId(combined_invoke), "turn-2");
  const base::ListValue* prompts = combined_invoke.FindList("prompts");
  ASSERT_NE(prompts, nullptr);
  ASSERT_EQ(prompts->size(), 1u);
  EXPECT_EQ((*prompts)[0].GetIfStr(), "Explain this turn");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(1));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(open_count_after_open));

  // Open a different (closed) conversation with both a turn_id and prompts:
  // PanelWillOpen delivers the turn_id, and invoke() carries prompts without
  // duplicating navigateToTurn.
  base::test::TestFuture<void> closed_invoke_future;
  GlicInvokeOptions closed_options(
      glic::Target(*tab, glic::ConversationId("conv-2", "turn-3")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout);
  closed_options.prompts = {"Summarize"};
  closed_options.on_success = closed_invoke_future.GetCallback();
  coordinator().Invoke(std::move(closed_options));
  ASSERT_TRUE(closed_invoke_future.Wait());

  GlicInstanceImpl* instance_2 = GetInstanceForTab(tab);
  ASSERT_NE(instance_2, nullptr);
  EXPECT_NE(instance_2, instance);
  ASSERT_OK_AND_ASSIGN(base::DictValue open_2,
                       WaitForPanelOpeningData(instance_2, 1));
  EXPECT_EQ(GetConversationId(open_2), "conv-2");
  EXPECT_EQ(GetPanelOpenTurnId(open_2), "turn-3");
  ASSERT_OK_AND_ASSIGN(base::DictValue closed_invoke,
                       WaitForInvokeOptions(instance_2, 1));
  EXPECT_EQ(GetInvokeTurnId(closed_invoke), std::nullopt);
  const base::ListValue* closed_prompts = closed_invoke.FindList("prompts");
  ASSERT_NE(closed_prompts, nullptr);
  ASSERT_EQ(closed_prompts->size(), 1u);
  EXPECT_EQ((*closed_prompts)[0].GetIfStr(), "Summarize");
  EXPECT_THAT(GetInvokeCount(instance_2), base::test::ValueIs(1));
}

// A conversation open in tab A's side panel and then invoked with a turn from
// tab B moves to tab B and delivers the turn via PanelWillOpen only.
IN_PROC_BROWSER_TEST_F(GlicInvokeConversationTurnBrowserTest,
                       InvokeOpenConversationFromOtherTab_DeliversTurnId) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab_a = GetTabListInterface()->GetActiveTab();

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab_a, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab_a);
  ASSERT_NE(instance, nullptr);
  ASSERT_TRUE(instance->IsShowing());
  ASSERT_OK(WaitForPanelOpeningData(instance, 1));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  ASSERT_OK_AND_ASSIGN(const int open_count_after_open,
                       GetPanelWillOpenCount(instance));

  tabs::TabInterface* tab_b = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab_b, glic::ConversationId("conv-1", "turn-2")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_EQ(GetInstanceForTab(tab_b), instance);
  EXPECT_TRUE(instance->IsShowing());

  ASSERT_OK_AND_ASSIGN(
      base::DictValue open_b,
      WaitForPanelOpeningData(instance, open_count_after_open + 1));
  EXPECT_EQ(GetConversationId(open_b), "conv-1");
  EXPECT_EQ(GetPanelOpenTurnId(open_b), "turn-2");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));

  ExpectNoOpenedWhileAlreadyOpenErrors(histogram_tester);
}

// While one conversation is open on a tab, invoking another conversation with
// a turn switches the tab to the other conversation's instance and delivers
// that turn via PanelWillOpen only.
IN_PROC_BROWSER_TEST_F(GlicInvokeConversationTurnBrowserTest,
                       SwitchConversationWhileOpen_DeliversNewTurn) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance_1 = GetInstanceForTab(tab);
  ASSERT_NE(instance_1, nullptr);
  ASSERT_OK(WaitForPanelOpeningData(instance_1, 1));

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-2", "turn-99")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance_2 = GetInstanceForTab(tab);
  ASSERT_NE(instance_2, nullptr);
  EXPECT_NE(instance_2, instance_1);

  ASSERT_OK_AND_ASSIGN(base::DictValue open_conv_2,
                       WaitForPanelOpeningData(instance_2, 1));
  EXPECT_EQ(GetConversationId(open_conv_2), "conv-2");
  EXPECT_EQ(GetPanelOpenTurnId(open_conv_2), "turn-99");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance_2));
  EXPECT_THAT(GetInvokeCount(instance_2), base::test::ValueIs(0));
}

// Invoking a conversation with a turn_id on an inactive background tab
// initializes the hidden client via MaybeInitializeHiddenClient() and delivers
// the turn_id in PanelWillOpen without mutating persistent ConversationInfo or
// sending a duplicate invoke().
IN_PROC_BROWSER_TEST_F(GlicInvokeConversationTurnBrowserTest,
                       InvokeOnBackgroundTab_DeliversTurnIdToHiddenClient) {
  tabs::TabInterface* bg_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_NE(bg_tab, nullptr);
  tabs::TabInterface* fg_tab = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_NE(fg_tab, bg_tab);
  ASSERT_FALSE(bg_tab->IsActivated());

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*bg_tab, glic::ConversationId("conv-bg", "turn-bg")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));

  GlicInstanceImpl* instance = GetInstanceForTab(bg_tab);
  ASSERT_NE(instance, nullptr);
  EXPECT_FALSE(instance->HasActiveEmbedder());

  ASSERT_OK_AND_ASSIGN(base::DictValue open_bg,
                       WaitForPanelOpeningData(instance, 1));
  EXPECT_EQ(GetConversationId(open_bg), "conv-bg");
  EXPECT_EQ(GetPanelOpenTurnId(open_bg), "turn-bg");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));
  ASSERT_TRUE(instance->GetConversationInfo());
  EXPECT_EQ(instance->GetConversationInfo()->turn_id, std::nullopt);
}

// In live mode with LiveModeBehavior::kFail, re-invoking with a turn_id is
// rejected without sending PanelWillOpen/Invoke and without leaking the
// rejected turn_id onto persistent ConversationInfo.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeConversationTurnBrowserTest,
    ReinvokeAlreadyOpenInLiveMode_FailRejectsWithoutLeakingTurnId) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_OK(WaitForPanelOpeningData(instance, 1));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
  ASSERT_OK(EnterLiveMode(instance));

  ASSERT_OK_AND_ASSIGN(const int open_count_before,
                       GetPanelWillOpenCount(instance));

  base::test::TestFuture<GlicInvokeError> error_future;
  Target target(*tab, glic::ConversationId("conv-1", "turn-2"));
  target.live_mode_behavior = LiveModeBehavior::kFail;
  GlicInvokeOptions options(
      std::move(target),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout);
  options.on_error = error_future.GetCallback();
  coordinator().Invoke(std::move(options));
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kLiveModeActive);

  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(open_count_before));
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));
  ASSERT_TRUE(instance->GetConversationInfo());
  EXPECT_EQ(instance->GetConversationInfo()->turn_id, std::nullopt);

  // Leave live mode, close, and reopen without a turn: "turn-2" must not leak.
  instance->OnInteractionModeChange(mojom::WebClientMode::kText);
  ASSERT_FALSE(instance->IsLiveMode());
  PreventDeletionOnClose(instance, "conv-1");
  instance->CloseAllEmbedders({});
  ASSERT_OK(WaitForGlicClose(instance));

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  ASSERT_OK_AND_ASSIGN(
      base::DictValue reopened,
      WaitForPanelOpeningData(instance, open_count_before + 1));
  EXPECT_EQ(GetConversationId(reopened), "conv-1");
  EXPECT_EQ(GetPanelOpenTurnId(reopened), std::nullopt);
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(0));
}

// In live mode with default LiveModeBehavior::kProceedInLiveMode, re-invoking
// with a turn_id leaves the panel on its current surface, delivers the turn
// via invoke({navigateToTurn: {turnId}}) without re-sending PanelWillOpen, and
// does not leave a stale turn_id on persistent ConversationInfo.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeConversationTurnBrowserTest,
    ReinvokeAlreadyOpenInLiveMode_ProceedDeliversTurnViaInvokeWithoutPanelWillOpen) {
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_OK(WaitForPanelOpeningData(instance, 1));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  ASSERT_OK(WaitForActiveEmbedderToMatchTab(instance, tab));
  ASSERT_OK(EnterLiveMode(instance));

  ASSERT_OK_AND_ASSIGN(const int open_count_before,
                       GetPanelWillOpenCount(instance));

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-2")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  EXPECT_TRUE(instance->IsActiveEmbedder(SidePanelEmbedderKey(tab)));

  ASSERT_OK_AND_ASSIGN(base::DictValue invoke_1,
                       WaitForInvokeOptions(instance, 1));
  EXPECT_EQ(GetInvokeTurnId(invoke_1), "turn-2");
  EXPECT_THAT(GetInvokeCount(instance), base::test::ValueIs(1));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(open_count_before));
  ASSERT_TRUE(instance->GetConversationInfo());
  EXPECT_EQ(instance->GetConversationInfo()->turn_id, std::nullopt);
}

class GlicInvokeConversationTurnActuationBrowserTest
    : public GlicInvokeConversationTurnBrowserTest {
 public:
  GlicInvokeConversationTurnActuationBrowserTest() {
    feature_list_.InitWithFeatures(
        {features::kGlicActor, features::kGlicActorPolicyControlExemption}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Re-invoking an already-open panel with a new turn_id while an actuation
// invocation and actor task are actively running delivers the turn via
// invoke({navigateToTurn: {turnId}}) without re-sending PanelWillOpen, without
// cancelling the ongoing task, and without superseding the in-progress
// actuation GlicInvokeHandler even when `supersede_if_in_progress` is true.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeConversationTurnActuationBrowserTest,
    ReinvokeAlreadyOpenSidePanelWhileActuating_DeliversTurnAndKeepsTask) {
  GlicHistogramTester histogram_tester;
  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_NE(instance, nullptr);
  ASSERT_OK(WaitForPanelOpeningData(instance, 1));
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));
  ASSERT_OK(WaitForGlicClient(instance));

  // Start an actuation invocation that stays in-progress in
  // WaitForActuationTask while the actor task runs.
  base::test::TestFuture<void> actuation_success_future;
  base::test::TestFuture<GlicInvokeError> actuation_error_future;
  GlicInvokeOptions actuation_options(
      glic::Target(*tab, glic::ConversationId("conv-1")),
      mojom::InvocationSource::kOsButton);
  actuation_options.feature_mode = mojom::FeatureMode::kActuation;
  actuation_options.on_success = actuation_success_future.GetCallback();
  actuation_options.on_error = actuation_error_future.GetCallback();
  coordinator().Invoke(std::move(actuation_options));
  ASSERT_OK(WaitForInvokeOptions(instance, 1));

  ASSERT_OK_AND_ASSIGN(actor::TaskId task_id, CreateActorTask(instance));
  ASSERT_TRUE(instance->IsActuating());

  ASSERT_OK_AND_ASSIGN(const int open_count_before_reinvoke,
                       GetPanelWillOpenCount(instance));
  ASSERT_OK_AND_ASSIGN(const int invoke_count_before_reinvoke,
                       GetInvokeCount(instance));
  base::test::TestFuture<void> turn_nav_success_future;
  GlicInvokeOptions turn_nav_options(
      glic::Target(*tab, glic::ConversationId("conv-1", "turn-2")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout);
  turn_nav_options.supersede_if_in_progress = true;
  turn_nav_options.on_success = turn_nav_success_future.GetCallback();
  coordinator().Invoke(std::move(turn_nav_options));
  ASSERT_TRUE(turn_nav_success_future.Wait());
  EXPECT_EQ(GetInstanceForTab(tab), instance);
  EXPECT_TRUE(instance->IsActuating());
  EXPECT_FALSE(actuation_error_future.IsReady());
  EXPECT_FALSE(actuation_success_future.IsReady());

  ASSERT_OK_AND_ASSIGN(
      base::DictValue turn_invoke,
      WaitForInvokeOptions(instance, invoke_count_before_reinvoke + 1));
  EXPECT_EQ(GetInvokeTurnId(turn_invoke), "turn-2");
  EXPECT_THAT(GetInvokeCount(instance),
              base::test::ValueIs(invoke_count_before_reinvoke + 1));
  EXPECT_THAT(GetPanelWillOpenCount(instance),
              base::test::ValueIs(open_count_before_reinvoke));
  EXPECT_TRUE(instance->IsActuating());
  EXPECT_FALSE(actuation_error_future.IsReady());
  ExpectNoOpenedWhileAlreadyOpenErrors(histogram_tester);

  instance->GetActorTaskManager()->GetClientSessionForTesting()->StopActorTask(
      static_cast<int32_t>(task_id), mojom::ActorTaskStopReason::kTaskComplete);
  EXPECT_FALSE(instance->IsActuating());
  EXPECT_TRUE(actuation_success_future.Wait());
  EXPECT_FALSE(actuation_error_future.IsReady());
}

// Invoking a different conversation from another tab (e.g., chrome://history)
// while an actor task is running in the first conversation opens the requested
// conversation at its turn via PanelWillOpen without disrupting the ongoing
// task.
IN_PROC_BROWSER_TEST_F(
    GlicInvokeConversationTurnActuationBrowserTest,
    SwitchConversationOnOtherTabWhileActuating_KeepsOriginalTaskRunning) {
  tabs::TabInterface* tab_a = GetTabListInterface()->GetActiveTab();

  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab_a, glic::ConversationId("conv-1", "turn-1")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance_1 = GetInstanceForTab(tab_a);
  ASSERT_NE(instance_1, nullptr);
  base::WeakPtr<GlicInstanceImpl> weak_instance_1 = instance_1->GetWeakPtr();
  ASSERT_OK(WaitForPanelOpeningData(instance_1, 1));
  ASSERT_OK(WaitForGlicClient(instance_1));

  ASSERT_OK_AND_ASSIGN(actor::TaskId task_id, CreateActorTask(instance_1));
  ASSERT_TRUE(instance_1->IsActuating());

  tabs::TabInterface* tab_b = CreateAndActivateTab(GURL("about:blank"));
  ASSERT_TRUE(InvokeAndWaitForSuccess(
      glic::Target(*tab_b, glic::ConversationId("conv-2", "turn-99")),
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout));
  GlicInstanceImpl* instance_2 = GetInstanceForTab(tab_b);
  ASSERT_NE(instance_2, nullptr);
  EXPECT_NE(instance_2, instance_1);

  ASSERT_OK_AND_ASSIGN(base::DictValue open_conv_2,
                       WaitForPanelOpeningData(instance_2, 1));
  EXPECT_EQ(GetConversationId(open_conv_2), "conv-2");
  EXPECT_EQ(GetPanelOpenTurnId(open_conv_2), "turn-99");
  ASSERT_OK(WaitForPanelWillOpenComplete(instance_2));
  EXPECT_THAT(GetInvokeCount(instance_2), base::test::ValueIs(0));

  ASSERT_TRUE(weak_instance_1);
  EXPECT_TRUE(weak_instance_1->IsActuating());

  weak_instance_1->GetActorTaskManager()
      ->GetClientSessionForTesting()
      ->StopActorTask(static_cast<int32_t>(task_id),
                      mojom::ActorTaskStopReason::kTaskComplete);
  EXPECT_FALSE(weak_instance_1->IsActuating());
}

}  // namespace glic
