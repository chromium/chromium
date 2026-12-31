// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/execution_engine.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/task/task_observer.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_metrics.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/autofill_selection_dialog_event_handler.h"
#include "chrome/browser/actor/enterprise_policy_checker.h"
#include "chrome/browser/actor/javascript_dialog_interceptor.h"
#include "chrome/browser/actor/site_policy.h"
#include "chrome/browser/actor/tools/click_tool_request.h"
#include "chrome/browser/actor/tools/dry_run_tool_request_adapter.h"
#include "chrome/browser/actor/tools/execute_js_tool_request.h"
#include "chrome/browser/actor/tools/fake_tool_request.h"
#include "chrome/browser/actor/tools/history_tool_request.h"
#include "chrome/browser/actor/tools/one_time_token/attempt_otp_filling_tool_request.h"
#include "chrome/browser/actor/tools/script_tool_request.h"
#include "chrome/browser/actor/tools/select_tool_request.h"
#include "chrome/browser/actor/tools/sensitive_data_taint.h"
#include "chrome/browser/actor/tools/tool_controller.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/actor/tools/type_tool_request.h"
#include "chrome/browser/actor/tools/wait_tool.h"
#include "chrome/browser/actor/tools/wait_tool_request.h"
#include "chrome/browser/actor/ui/event_dispatcher.h"
#include "chrome/browser/actor/ui/test_support/mock_event_dispatcher.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/optimization_guide/mock_optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/preloading/preloading_prefs.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor/actor_constants.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_render_frame.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/actor_switches.h"
#include "components/actor/core/shared_types.h"
#include "components/actor/core/task_source_info.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/autofill/core/browser/integrators/actor/actor_form_filling_types.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/history/core/browser/history_types.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager_delegate.h"
#include "components/javascript_dialogs/tab_modal_dialog_view.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/core/filters/optimization_hints_component_update_listener.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/optimization_guide/proto/hints.pb.h"
#include "components/origin_gating/core/client_tool.h"
#include "components/origin_gating/core/task_policy_config.h"
#include "components/page_content_annotations/content/mojom/page_stability.mojom.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/net_errors.h"
#include "net/base/schemeful_site.h"
#include "net/http/http_response_headers.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace actor {

using ::optimization_guide::proto::Actions;
using testing::_;
using testing::Conditional;
using testing::Eq;
using testing::Field;
using testing::Not;
using testing::Property;
using testing::VariantWith;
using ChangeTaskState = ui::UiEventDispatcher::ChangeTaskState;
using StopTask = ui::UiEventDispatcher::StopTask;
using AddTab = ui::UiEventDispatcher::AddTab;
using enum ActorTask::StoppedReason;

namespace {
constexpr int kFakeContentNodeId = 123;
constexpr char kActionResultHistogram[] =
    "Actor.ExecutionEngine.Action.ResultCode";
constexpr char kActorTaskDurationCompletedHistogram[] =
    "Actor.Task.Duration.Completed";
constexpr char kActorTaskCountCompletedHistogram[] =
    "Actor.Task.Count.Completed";
constexpr char kActorClickToolDurationSuccessHistogram[] =
    "Actor.Tools.ExecutionDuration.Click";
constexpr char kActorFakeToolDurationHistogram[] =
    "Actor.Tools.ExecutionDuration.FakeTool";
constexpr char kActorTaskInterruptionCompletedHistogram[] =
    "Actor.Task.Interruptions.Completed";
constexpr char kActorTaskDurationWallClockCompletedHistogram[] =
    "Actor.Task.Duration.WallClock.Completed";
constexpr char kActorTaskDurationVisibleCompletedHistogram[] =
    "Actor.Task.Duration.Visible.Completed";
constexpr char kActorTaskDurationNotVisibleCompletedHistogram[] =
    "Actor.Task.Duration.NotVisible.Completed";

actor::mojom::ActionResultPtr MakeNotImplementedResult() {
  return MakeResult(::actor::mojom::ActionResultCode::kNotImplemented);
}

class FakeTabModalDialogView : public javascript_dialogs::TabModalDialogView {
 public:
  // javascript_dialogs::TabModalDialogView:
  void CloseDialogWithoutCallback() override {}
  std::u16string GetUserInput() override { return std::u16string(); }

  base::WeakPtr<javascript_dialogs::TabModalDialogView> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<FakeTabModalDialogView> weak_ptr_factory_{this};
};

class FakeTabModalDialogManagerDelegate
    : public javascript_dialogs::TabModalDialogManagerDelegate {
 public:
  // javascript_dialogs::TabModalDialogManagerDelegate:
  base::WeakPtr<javascript_dialogs::TabModalDialogView> CreateNewDialog(
      content::WebContents* alerting_web_contents,
      const std::u16string& title,
      content::JavaScriptDialogType dialog_type,
      const std::u16string& message_text,
      const std::u16string& default_prompt_text,
      content::JavaScriptDialogManager::DialogClosedCallback dialog_callback,
      base::OnceClosure dialog_closed_callback) override {
    // Return a live view so a pending dialog promoted when
    // `IncrementCapturerCount()` changes visibility stays tracked by
    // `TabModalDialogManager::HasDialogOrPendingDialog()`.
    return dialog_view_.GetWeakPtr();
  }
  void WillRunDialog() override {}
  void DidCloseDialog() override {
    if (on_did_close_) {
      // Move to a local in case the callback destroys the owning WebContents
      // and `this`.
      std::move(on_did_close_).Run();
    }
  }
  void SetTabNeedsAttention(bool attention) override {}
  bool IsWebContentsForemost() override { return false; }
  bool IsApp() override { return false; }
  bool CanShowModalUI() override { return true; }

  void set_on_did_close(base::OnceClosure callback) {
    on_did_close_ = std::move(callback);
  }

 private:
  FakeTabModalDialogView dialog_view_;
  base::OnceClosure on_did_close_;
};

// Runs tasks on the current thread and quits immediately after the first task
// for which `predicate` becomes true, without draining subsequently queued
// tasks (unlike `base::test::RunUntil`, which waits for idle).
class QuitOnPredicateTaskObserver : public base::TaskObserver {
 public:
  QuitOnPredicateTaskObserver(base::RepeatingCallback<bool()> predicate,
                              base::OnceClosure quit_closure)
      : predicate_(std::move(predicate)),
        quit_closure_(std::move(quit_closure)) {
    base::CurrentThread::Get().AddTaskObserver(this);
  }
  ~QuitOnPredicateTaskObserver() override {
    base::CurrentThread::Get().RemoveTaskObserver(this);
  }

  // base::TaskObserver:
  void WillProcessTask(const base::PendingTask& /*pending_task*/,
                       bool /*was_blocked_or_low_priority*/) override {}
  void DidProcessTask(const base::PendingTask& /*pending_task*/) override {
    if (quit_closure_ && predicate_.Run()) {
      std::move(quit_closure_).Run();
    }
  }

 private:
  base::RepeatingCallback<bool()> predicate_;
  base::OnceClosure quit_closure_;
};

void RunUntilAfterTask(base::RepeatingCallback<bool()> predicate) {
  if (predicate.Run()) {
    return;
  }
  base::RunLoop run_loop;
  QuitOnPredicateTaskObserver observer(std::move(predicate),
                                       run_loop.QuitClosure());
  run_loop.Run();
}

std::unique_ptr<ToolRequest> MakeExecuteJsRequest(
    ActorSurfaceHandle surface,
    const base::UnguessableToken& document_id,
    const std::string& script_code) {
  return std::make_unique<ExecuteJsToolRequest>(surface, document_id,
                                                script_code);
}

class MockAutofillSelectionDialogEventHandler
    : public AutofillSelectionDialogEventHandler {
 public:
  MockAutofillSelectionDialogEventHandler() = default;
  ~MockAutofillSelectionDialogEventHandler() override = default;

  MOCK_METHOD(
      bool,
      OnFormPresented,
      (webui::mojom::AutofillSuggestionDialogOnFormPresentedParamsPtr params),
      (override));
  MOCK_METHOD(
      void,
      OnFormPreviewChanged,
      (webui::mojom::AutofillSuggestionDialogOnFormPreviewChangedParamsPtr
           params),
      (override));
  MOCK_METHOD(
      bool,
      OnFormConfirmed,
      (webui::mojom::AutofillSuggestionDialogOnFormConfirmedParamsPtr params),
      (override));

  base::WeakPtr<MockAutofillSelectionDialogEventHandler> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  base::WeakPtrFactory<MockAutofillSelectionDialogEventHandler> weak_factory_{
      this};
};

// Reports the page as stable right away and records each wait.
class FakePageStabilityMonitor
    : public page_content_annotations::mojom::PageStabilityMonitor {
 public:
  void NotifyWhenStable(base::TimeDelta observation_delay,
                        NotifyWhenStableCallback callback) override {
    observation_delays_.push_back(observation_delay);
    if (on_next_wait_held_) {
      held_callback_ = std::move(callback);
      std::move(on_next_wait_held_).Run();
      return;
    }
    std::move(callback).Run();
  }

  // Holds the next wait instead of reporting the page as stable, and runs
  // `on_held` from the task that receives it.
  void HoldNextWait(base::OnceClosure on_held) {
    on_next_wait_held_ = std::move(on_held);
  }

  // Reports the page as stable for a wait held by HoldNextWait().
  void ReleaseHeldWait() {
    CHECK(held_callback_);
    std::move(held_callback_).Run();
  }

  const std::vector<base::TimeDelta>& observation_delays() const {
    return observation_delays_;
  }

 private:
  base::OnceClosure on_next_wait_held_;
  NotifyWhenStableCallback held_callback_;
  std::vector<base::TimeDelta> observation_delays_;
};

class FakeChromeRenderFrame : public chrome::mojom::ChromeRenderFrame {
 public:
  FakeChromeRenderFrame() = default;
  ~FakeChromeRenderFrame() override = default;

  void OverrideBinder(content::RenderFrameHost* rfh) {
    blink::AssociatedInterfaceProvider* remote_interfaces =
        rfh->GetRemoteAssociatedInterfaces();
    remote_interfaces->OverrideBinderForTesting(
        chrome::mojom::ChromeRenderFrame::Name_,
        base::BindRepeating(&FakeChromeRenderFrame::Bind,
                            base::Unretained(this)));
  }

  // chrome::mojom::ChromeRenderFrame:
  void SetWindowFeatures(
      blink::mojom::WindowFeaturesPtr window_features) override {}
  void RequestReloadImageForContextNode() override {}
  void RequestBitmapForContextNode(
      RequestBitmapForContextNodeCallback callback) override {}
  void RequestBitmapForContextNodeWithBoundsHint(
      RequestBitmapForContextNodeWithBoundsHintCallback callback) override {}
  void RequestBoundsHintForAllImages(
      RequestBoundsHintForAllImagesCallback callback) override {}
  void RequestImageForContextNode(
      int32_t image_min_area_pixels,
      const gfx::Size& image_max_size_pixels,
      chrome::mojom::ImageFormat image_format,
      int32_t quality,
      RequestImageForContextNodeCallback callback) override {}
  void ExecuteWebUIJavaScript(const std::u16string& javascript) override {}
  void GetMediaFeedURL(GetMediaFeedURLCallback callback) override {}
  void LoadBlockedPlugins(const std::string& identifier) override {}
  void SetShouldDeferMediaLoad(bool should_defer) override {}

  void InitializeTool(actor::mojom::ToolInvocationPtr request,
                      InitializeToolCallback callback) override {
    ++initialize_tool_calls_;
    if (hold_initialize_tool_) {
      hold_initialize_tool_ = false;
      held_initialize_callback_ = std::move(callback);
      if (on_initialize_tool_held_) {
        std::move(on_initialize_tool_held_).Run();
      }
      return;
    }
    if (next_initialize_tool_result_) {
      std::move(callback).Run(std::move(next_initialize_tool_result_));
      return;
    }
    std::move(callback).Run(
        mojom::InitializeToolResult::NewSuccessPoint(gfx::Point(100, 100)));
  }
  void ExecuteTool(const actor::TaskId& task_id,
                   ExecuteToolCallback callback) override {
    ++executed_tool_count_;
    RunNextToolHook();
    std::move(callback).Run(TakeToolResult());
  }
  void set_on_invoke_tool(
      base::RepeatingCallback<void(actor::mojom::ToolInvocationPtr,
                                   InvokeToolCallback)> callback) {
    on_invoke_tool_ = std::move(callback);
  }

  void InvokeTool(actor::mojom::ToolInvocationPtr request,
                  InvokeToolCallback callback) override {
    ++executed_tool_count_;
    if (on_invoke_tool_) {
      on_invoke_tool_.Run(std::move(request), std::move(callback));
      return;
    }
    RunNextToolHook();
    std::move(callback).Run(TakeToolResult());
  }
  void StartActorJournal(
      mojo::PendingAssociatedRemote<actor::mojom::JournalClient> client)
      override {}
  void CreatePageStabilityMonitor(
      mojo::PendingReceiver<
          page_content_annotations::mojom::PageStabilityMonitor> monitor,
      const TaskId& task_id,
      bool supports_paint_stability) override {
    ++page_stability_monitor_count_;
    monitor_paint_stability_flags_.push_back(supports_paint_stability);
    if (bind_page_stability_monitors_) {
      page_stability_monitor_receivers_.Add(&page_stability_monitor_,
                                            std::move(monitor));
    }
  }
  void CancelTool(const TaskId& task_id) override { ++cancel_tool_calls_; }
  void GetCrossDocumentScriptToolResult(
      const blink::ToolInvocationToken& execution_id,
      GetCrossDocumentScriptToolResultCallback callback) override {
    std::move(callback).Run("");
  }
#if BUILDFLAG(IS_ANDROID)
  void SetCCTClientHeader(const std::string& header) override {}
#endif
#if BUILDFLAG(ENABLE_PDF)
  void PdfPageCaptured(const std::u16string& contents,
                       const std::string& pdf_lang,
                       const GURL& page_url) override {}
#endif

  void HoldNextInitializeTool(base::OnceClosure on_held) {
    hold_initialize_tool_ = true;
    on_initialize_tool_held_ = std::move(on_held);
  }

  void SetNextInitializeToolResult(mojom::InitializeToolResultPtr result) {
    next_initialize_tool_result_ = std::move(result);
  }

  int initialize_tool_calls() const { return initialize_tool_calls_; }
  int cancel_tool_calls() const { return cancel_tool_calls_; }

  // Makes the next tool executed in the renderer fail with `code`.
  void FailNextTool(mojom::ActionResultCode code) {
    SetNextToolResult(MakeResult(code));
  }

  void SetNextToolResult(mojom::ActionResultPtr result) {
    next_tool_result_ = std::move(result);
  }

  void SetNextToolHook(base::OnceClosure hook) {
    next_tool_hook_ = std::move(hook);
  }

  // The number of PageStabilityMonitors created, i.e. of observation delayers
  // armed.
  int page_stability_monitor_count() const {
    return page_stability_monitor_count_;
  }

  int executed_tool_count() const { return executed_tool_count_; }

  const std::vector<bool>& monitor_paint_stability_flags() const {
    return monitor_paint_stability_flags_;
  }

  // If set, created PageStabilityMonitors are bound to
  // `page_stability_monitor()`. Otherwise they're dropped, which makes
  // observation delayers skip waiting for page stability.
  void set_bind_page_stability_monitors(bool bind) {
    bind_page_stability_monitors_ = bind;
  }

  FakePageStabilityMonitor& page_stability_monitor() {
    return page_stability_monitor_;
  }
  const FakePageStabilityMonitor& page_stability_monitor() const {
    return page_stability_monitor_;
  }

 private:
  void Bind(mojo::ScopedInterfaceEndpointHandle handle) {
    receivers_.Add(
        this, mojo::PendingAssociatedReceiver<chrome::mojom::ChromeRenderFrame>(
                  std::move(handle)));
  }

  void RunNextToolHook() {
    if (next_tool_hook_) {
      std::move(next_tool_hook_).Run();
    }
  }

  mojom::ActionResultPtr TakeToolResult() {
    if (next_tool_result_) {
      return std::move(next_tool_result_);
    }
    return MakeOkResult();
  }

  // Declare `held_initialize_callback_` before `receivers_` so the mojo
  // receiver set closes before the un-invoked callback is destroyed.
  InitializeToolCallback held_initialize_callback_;
  bool hold_initialize_tool_ = false;
  base::OnceClosure on_initialize_tool_held_;
  mojom::InitializeToolResultPtr next_initialize_tool_result_;
  int initialize_tool_calls_ = 0;
  int cancel_tool_calls_ = 0;
  mojo::AssociatedReceiverSet<chrome::mojom::ChromeRenderFrame> receivers_;
  base::RepeatingCallback<void(actor::mojom::ToolInvocationPtr,
                               InvokeToolCallback)>
      on_invoke_tool_;
  mojom::ActionResultPtr next_tool_result_;
  base::OnceClosure next_tool_hook_;
  int executed_tool_count_ = 0;
  int page_stability_monitor_count_ = 0;
  std::vector<bool> monitor_paint_stability_flags_;
  bool bind_page_stability_monitors_ = false;
  FakePageStabilityMonitor page_stability_monitor_;
  mojo::ReceiverSet<page_content_annotations::mojom::PageStabilityMonitor>
      page_stability_monitor_receivers_;
};

class ExecutionEngineTest : public ChromeRenderViewHostTestHarness {
 public:
  ExecutionEngineTest()
      : ChromeRenderViewHostTestHarness(
            content::BrowserTaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicActor);
  }
  ~ExecutionEngineTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    // TODO(crbug.com/596326650): Android unexpectedly does navigation
    // preconnect in tests which crashes because unit tests, by default, don't
    // include an IO thread and run the network service on the main thread. A
    // preconnect to localhost passes DNS resolution and so tries to open a
    // socket on the main thread which DCHECKs.
    prefetch::SetPreloadPagesState(profile()->GetPrefs(),
                                   prefetch::PreloadPagesState::kNoPreloading);
    AssociateTabInterface();

    std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher =
        ui::NewMockUiEventDispatcher();
    mock_ui_event_dispatcher_ =
        static_cast<ui::MockUiEventDispatcher*>(ui_event_dispatcher.get());

    ActorTaskOptions options;
    options.delegate = mock_actor_task_delegate_.GetWeakPtr();
    task_ = ActorTask::CreateForTesting(
        *ActorKeyedService::Get(profile()), TaskId(1),
        std::move(ui_event_dispatcher), GetTaskSourceInfo(),
        &no_enterprise_checker_, options);

    ON_CALL(*mock_ui_event_dispatcher_, OnPreTool)
        .WillByDefault(
            UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
                MakeOkResult, /*requires_page_stabilization=*/true)));
    ON_CALL(*mock_ui_event_dispatcher_, OnPostTool)
        .WillByDefault(
            UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
                MakeOkResult, /*requires_page_stabilization=*/true)));
    ON_CALL(*mock_ui_event_dispatcher_, OnActorTaskAsyncChange)
        .WillByDefault(UiEventDispatcherCallback<
                       ui::UiEventDispatcher::ActorTaskAsyncChange>(
            base::BindRepeating(MakeOkResult,
                                /*requires_page_stabilization=*/true)));

    ON_CALL(mock_actor_task_delegate_, RequestToShowUserConfirmationDialog)
        .WillByDefault([](TaskId, const url::Origin&, bool,
                          ActorTaskDelegate::UserConfirmationDialogCallback
                              callback) {
          std::move(callback).Run(
              webui::mojom::UserConfirmationDialogResponse::New(
                  webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                      true)));
        });
  }

  void TearDown() override {
    testing::Mock::VerifyAndClearExpectations(mock_ui_event_dispatcher_);
    mock_ui_event_dispatcher_ = nullptr;
    if (!task_->IsCompleted()) {
      task_->Stop(kTabDetached);
    }
    task_.reset();
    ClearTabInterface();

    ChromeRenderViewHostTestHarness::TearDown();
  }

  base::OnceCallback<std::unique_ptr<ToolRequest>()> MakeClickCallback(
      int content_node_id) {
    return base::BindLambdaForTesting([this, content_node_id]() {
      std::string document_identifier =
          *optimization_guide::DocumentIdentifierUserData::
              GetDocumentIdentifier(main_rfh()->GetGlobalFrameToken());
      actor::PageTarget target(
          actor::DomNode{.node_id = content_node_id,
                         .document_identifier = document_identifier});
      std::unique_ptr<ToolRequest> request =
          std::make_unique<actor::ClickToolRequest>(
              ActorSurfaceHandle::From(GetTab()->GetHandle()), target,
              mojom::ClickType::kLeft, mojom::ClickCount::kSingle);
      return request;
    });
  }

 protected:
  virtual const TaskSourceInfo& GetTaskSourceInfo() const {
    return TestTaskSourceInfo();
  }

  // Note: action must be generated from a callback because this method
  // navigates the render frame and the generated action must include a
  // document identifier token which is only available after the navigation.
  bool Act(const GURL& url,
           base::OnceCallback<std::unique_ptr<ToolRequest>()> make_action) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               url);
    fake_chrome_render_frame_.OverrideBinder(main_rfh());

    ActResultFuture success;
    std::unique_ptr<ToolRequest> action = std::move(make_action).Run();
    task_->Act(ToRequestList(std::move(action)), success.GetCallback());
    const auto& action_results = success.Get();
    for (const auto& action_result : action_results) {
      if (!IsOk(*action_result.tool_result.deprecated_action_result())) {
        return false;
      }
    }
    return true;
  }

  std::unique_ptr<ActorTask> CreateTaskWithPolicyChecker(
      TaskId task_id,
      const EnterprisePolicyChecker* checker) {
    std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher =
        ui::NewMockUiEventDispatcher();
    auto* dispatcher =
        static_cast<ui::MockUiEventDispatcher*>(ui_event_dispatcher.get());
    ON_CALL(*dispatcher, OnPreTool)
        .WillByDefault(
            UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
                MakeOkResult, /*requires_page_stabilization=*/true)));
    ON_CALL(*dispatcher, OnPostTool)
        .WillByDefault(
            UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
                MakeOkResult, /*requires_page_stabilization=*/true)));
    ON_CALL(*dispatcher, OnActorTaskAsyncChange)
        .WillByDefault(UiEventDispatcherCallback<
                       ui::UiEventDispatcher::ActorTaskAsyncChange>(
            base::BindRepeating(MakeOkResult,
                                /*requires_page_stabilization=*/true)));
    ActorTaskOptions options;
    options.delegate = mock_actor_task_delegate_.GetWeakPtr();
    return ActorTask::CreateForTesting(*ActorKeyedService::Get(profile()),
                                       task_id, std::move(ui_event_dispatcher),
                                       TestTaskSourceInfo(), checker, options);
  }

  tabs::MockTabInterface* GetTab() {
    return tab_state_ ? &tab_state_->tab : nullptr;
  }

  void AssociateTabInterface() { tab_state_.emplace(web_contents()); }
  void ClearTabInterface() { tab_state_.reset(); }

  void EmitJavaScriptDialog(std::string_view message) {
    JavaScriptDialogInterceptor::CreateForWebContents(web_contents());
    auto* interceptor =
        JavaScriptDialogInterceptor::FromWebContents(web_contents());
    ASSERT_NE(interceptor, nullptr);
    bool suppressed = true;
    interceptor->RunJavaScriptDialog(
        web_contents(), main_rfh(), content::JAVASCRIPT_DIALOG_TYPE_ALERT,
        base::UTF8ToUTF16(message), u"",
        base::BindLambdaForTesting([](bool, const std::u16string&) {}),
        &suppressed);
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  base::HistogramTester histograms_;
  FakeChromeRenderFrame fake_chrome_render_frame_;
  std::unique_ptr<ActorTask> task_;
  raw_ptr<ui::MockUiEventDispatcher> mock_ui_event_dispatcher_;
  testing::NiceMock<MockActorTaskDelegate> mock_actor_task_delegate_;

 private:
  std::optional<TestTabState> tab_state_;

  MockPolicyChecker no_enterprise_checker_{
      EnterprisePolicyChecker::UrlBlockReason::kNotBlocked};
};

TEST_F(ExecutionEngineTest, ActSucceedsOnSupportedUrl) {
  EXPECT_CALL(*mock_ui_event_dispatcher_,
              OnPreTool(Property(&ToolRequest::JournalEvent, Eq("Click")), _))
      .Times(1);
  EXPECT_CALL(*mock_ui_event_dispatcher_,
              OnPostTool(Property(&ToolRequest::JournalEvent, Eq("Click")), _))
      .Times(1);
  EXPECT_CALL(
      *mock_ui_event_dispatcher_,
      OnActorTaskSyncChange(VariantWith<ChangeTaskState>(AllOf(
          Field(&ChangeTaskState::old_state, ActorTask::State::kCreated),
          Field(&ChangeTaskState::new_state, ActorTask::State::kActing)))))
      .Times(1);
  EXPECT_CALL(
      *mock_ui_event_dispatcher_,
      OnActorTaskSyncChange(VariantWith<ChangeTaskState>(AllOf(
          Field(&ChangeTaskState::old_state, ActorTask::State::kActing),
          Field(&ChangeTaskState::new_state, ActorTask::State::kReflecting)))));
  EXPECT_CALL(*mock_ui_event_dispatcher_,
              OnActorTaskAsyncChange(VariantWith<AddTab>(_), _))
      .Times(1);
  EXPECT_TRUE(
      Act(GURL("http://localhost/"), MakeClickCallback(kFakeContentNodeId)));
  histograms_.ExpectUniqueSample(kActionResultHistogram,
                                 mojom::ActionResultCode::kOk, 1);
  histograms_.ExpectTotalCount(kActorClickToolDurationSuccessHistogram, 1);
}

TEST_F(ExecutionEngineTest, ActFailsOnUnsupportedUrl) {
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool).Times(0);
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPostTool).Times(0);
  EXPECT_FALSE(Act(GURL(chrome::kChromeUIVersionURL),
                   MakeClickCallback(kFakeContentNodeId)));
}

TEST_F(ExecutionEngineTest, UiOnPreToolFails) {
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool)
      .WillOnce(UiEventDispatcherCallback<ToolRequest>(
          base::BindRepeating(MakeNotImplementedResult)));
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPostTool).Times(0);
  EXPECT_FALSE(
      Act(GURL("http://localhost/"), MakeClickCallback(kFakeContentNodeId)));
  histograms_.ExpectUniqueSample(kActionResultHistogram,
                                 mojom::ActionResultCode::kNotImplemented, 1);
}

TEST_F(ExecutionEngineTest, UiOnPostToolFails) {
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool).Times(1);
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPostTool)
      .WillOnce(UiEventDispatcherCallback<ToolRequest>(
          base::BindRepeating(MakeNotImplementedResult)));
  EXPECT_FALSE(
      Act(GURL("http://localhost/"), MakeClickCallback(kFakeContentNodeId)));
  histograms_.ExpectUniqueSample(kActionResultHistogram,
                                 mojom::ActionResultCode::kNotImplemented, 1);
}

TEST_F(ExecutionEngineTest, ActFailsWhenAddTabFails) {
  EXPECT_CALL(*mock_ui_event_dispatcher_,
              OnActorTaskAsyncChange(VariantWith<AddTab>(_), _))
      .WillOnce(UiEventDispatcherCallback<
                ui::UiEventDispatcher::ActorTaskAsyncChange>(
          base::BindRepeating(MakeNotImplementedResult)));
  EXPECT_FALSE(
      Act(GURL("http://localhost/"), MakeClickCallback(kFakeContentNodeId)));

  // Because AddTab occurs before entering ExecutionEngine, we don't expect a
  // result to be recorded.
  histograms_.ExpectTotalCount(kActionResultHistogram, 0);
}

TEST_F(ExecutionEngineTest, ActFailsWhenTabDestroyed) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ActResultFuture result;

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());

  ClearTabInterface();
  DeleteContents();

  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);
  histograms_.ExpectUniqueSample(kActionResultHistogram,
                                 mojom::ActionResultCode::kTabWentAway, 1);
}

TEST_F(ExecutionEngineTest,
       ActFailsWithRendererCrashedWhenToolActsOnWebContents) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  process()->SimulateCrash();
  ASSERT_TRUE(web_contents()->IsCrashed());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kRendererCrashed);
}

TEST_F(ExecutionEngineTest,
       ActDoesNotFailWithRendererCrashedWhenToolDoesNotActOnWebContents) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  process()->SimulateCrash();
  ASSERT_TRUE(web_contents()->IsCrashed());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action = std::make_unique<ReloadPageToolRequest>(
      ActorSurfaceHandle::From(GetTab()->GetHandle()));
  task_->Act(ToRequestList(action), result.GetCallback());
  const auto& action_results = result.Get();
  ASSERT_FALSE(action_results.empty());
  for (const auto& action_result : action_results) {
    EXPECT_NE(action_result.tool_result.deprecated_action_result()->code,
              mojom::ActionResultCode::kRendererCrashed);
  }
}

TEST_F(ExecutionEngineTest, CrossOriginNavigationBeforeAction) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  ActResultFuture result;
  base::test::TestFuture<void> start_future;
  ExecutionEngineStateWaiter state_waiter(start_future.GetCallback(),
                                          task_->GetExecutionEngine(),
                                          ExecutionEngine::State::kStartAction);
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(std::move(action)), result.GetCallback());
  ASSERT_TRUE(start_future.Wait());

  // Before the action happens, commit a cross-origin navigation.
  ASSERT_FALSE(result.IsReady());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost:8000/"));

  // TODO(mcnee): We currently just fail, but this should do something more
  // graceful.
  ExpectErrorResult(result, mojom::ActionResultCode::kCrossOriginNavigation);
  histograms_.ExpectUniqueSample(
      kActionResultHistogram, mojom::ActionResultCode::kCrossOriginNavigation,
      1);
}

TEST_F(ExecutionEngineTest, CancelOngoingAction) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  base::test::TestFuture<DeprecatedToolCallback> on_invoke_future;
  base::test::TestFuture<void> on_destroy_future;
  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      on_invoke_future.GetCallback(), on_destroy_future.GetCallback());

  ActResultFuture result;
  task_->Act(ToRequestList(request), result.GetCallback());

  // Wait for the tool to be invoked, but don't complete it.
  EXPECT_TRUE(on_invoke_future.Wait());

  task_->GetExecutionEngine().CancelOngoingAct(
      mojom::ActionResultCode::kTaskWentAway);

  // The cancellation should destroy the tool.
  EXPECT_TRUE(on_destroy_future.Wait());

  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);
}

TEST_F(ExecutionEngineTest, FollowupActionPreservesParentMessageWhenEmpty) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([this](DeprecatedToolCallback callback) {
        task_->GetExecutionEngine().EnqueueFollowupAction(
            std::make_unique<FakeToolRequest>(
                base::BindOnce([](DeprecatedToolCallback followup_callback) {
                  std::move(followup_callback)
                      .Run(MakeOkResult(/*requires_page_stabilization=*/false));
                }),
                base::DoNothing()));
        std::move(callback).Run(MakeOkResultWithMessage(
            /*requires_page_stabilization=*/false, "Parent message."));
      }),
      base::DoNothing());

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Parent message.");
}

TEST_F(ExecutionEngineTest, FollowupActionSetsMessageWhenParentEmpty) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([this](DeprecatedToolCallback callback) {
        task_->GetExecutionEngine().EnqueueFollowupAction(
            std::make_unique<FakeToolRequest>(
                base::BindOnce([](DeprecatedToolCallback followup_callback) {
                  std::move(followup_callback)
                      .Run(MakeOkResultWithMessage(
                          /*requires_page_stabilization=*/false,
                          "Followup message."));
                }),
                base::DoNothing()));
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing());

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Followup message.");
}

TEST_F(ExecutionEngineTest, FollowupActionOverwritesParentMessageWhenNonEmpty) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([this](DeprecatedToolCallback callback) {
        task_->GetExecutionEngine().EnqueueFollowupAction(
            std::make_unique<FakeToolRequest>(
                base::BindOnce([](DeprecatedToolCallback followup_callback) {
                  std::move(followup_callback)
                      .Run(MakeOkResultWithMessage(
                          /*requires_page_stabilization=*/false,
                          "Followup message."));
                }),
                base::DoNothing()));
        std::move(callback).Run(MakeOkResultWithMessage(
            /*requires_page_stabilization=*/false, "Parent message."));
      }),
      base::DoNothing());

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Followup message.");
}

TEST_F(ExecutionEngineTest, FollowupActionFailureUsesFollowupErrorMessage) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([this](DeprecatedToolCallback callback) {
        task_->GetExecutionEngine().EnqueueFollowupAction(
            std::make_unique<FakeToolRequest>(
                base::BindOnce([](DeprecatedToolCallback followup_callback) {
                  std::move(followup_callback)
                      .Run(MakeResult(mojom::ActionResultCode::kElementDisabled,
                                      /*requires_page_stabilization=*/false,
                                      "Followup failed."));
                }),
                base::DoNothing()));
        std::move(callback).Run(MakeOkResultWithMessage(
            /*requires_page_stabilization=*/false, "Parent message."));
      }),
      base::DoNothing());

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementDisabled);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "Followup failed.");
}

TEST_F(ExecutionEngineTest,
       FollowupActionFailureClearsParentMessageWhenErrorMessageEmpty) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([this](DeprecatedToolCallback callback) {
        task_->GetExecutionEngine().EnqueueFollowupAction(
            std::make_unique<FakeToolRequest>(
                base::BindOnce([](DeprecatedToolCallback followup_callback) {
                  std::move(followup_callback)
                      .Run(MakeResult(
                          mojom::ActionResultCode::kElementDisabled));
                }),
                base::DoNothing()));
        std::move(callback).Run(MakeOkResultWithMessage(
            /*requires_page_stabilization=*/false, "Parent message."));
      }),
      base::DoNothing());

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementDisabled);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->message,
            "");
}

TEST_F(ExecutionEngineTest, FollowupActionPreservesParentMetadata) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([this](DeprecatedToolCallback callback) {
        task_->GetExecutionEngine().EnqueueFollowupAction(
            std::make_unique<FakeToolRequest>(
                base::BindOnce([](DeprecatedToolCallback followup_callback) {
                  std::move(followup_callback)
                      .Run(MakeOkResult(/*requires_page_stabilization=*/false));
                }),
                base::DoNothing()));
        mojom::ActionResultPtr parent_result =
            MakeOkResult(/*requires_page_stabilization=*/true);
        parent_result->attempt_login_status =
            mojom::AttemptLoginStatus::kPasswordManager;
        parent_result->screenshot_policy = mojom::ScreenshotPolicy::kRequired;
        parent_result->page_content_policy =
            mojom::PageContentExtractionPolicy::kRequired;
        std::move(callback).Run(std::move(parent_result));
      }),
      base::DoNothing());

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  const mojom::ActionResult& final_result =
      *result.Get()[0].tool_result.deprecated_action_result();
  EXPECT_TRUE(final_result.requires_page_stabilization);
  EXPECT_EQ(final_result.attempt_login_status,
            mojom::AttemptLoginStatus::kPasswordManager);
  EXPECT_EQ(final_result.screenshot_policy, mojom::ScreenshotPolicy::kRequired);
  EXPECT_EQ(final_result.page_content_policy,
            mojom::PageContentExtractionPolicy::kRequired);
}

TEST_F(ExecutionEngineTest, FollowupActionMergesAndCapsJavaScriptDialogs) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());

  auto emit_dialogs = [this](std::string_view prefix, size_t count) {
    JavaScriptDialogInterceptor::CreateForWebContents(web_contents());
    auto* interceptor =
        JavaScriptDialogInterceptor::FromWebContents(web_contents());
    ASSERT_NE(interceptor, nullptr);
    for (size_t i = 0; i < count; ++i) {
      bool suppressed = true;
      interceptor->RunJavaScriptDialog(
          web_contents(), main_rfh(), content::JAVASCRIPT_DIALOG_TYPE_ALERT,
          base::UTF8ToUTF16(base::StrCat({prefix, base::NumberToString(i)})),
          u"", base::BindLambdaForTesting([](bool, const std::u16string&) {}),
          &suppressed);
    }
  };

  constexpr size_t kParentDialogs = 35;
  constexpr size_t kFollowupDialogs = 25;
  auto request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        auto followup = std::make_unique<FakeToolRequest>(
            base::BindLambdaForTesting(
                [&](DeprecatedToolCallback followup_callback) {
                  emit_dialogs("followup-", kFollowupDialogs);
                  std::move(followup_callback)
                      .Run(MakeOkResult(
                          /*requires_page_stabilization=*/false));
                }),
            base::DoNothing(), surface);
        followup->set_intercepts_javascript_dialogs(true);
        task_->GetExecutionEngine().EnqueueFollowupAction(std::move(followup));
        emit_dialogs("parent-", kParentDialogs);
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing(), surface);
  request->set_intercepts_javascript_dialogs(true);

  ActResultFuture result;
  task_->Act(ToRequestList(std::unique_ptr<ToolRequest>(std::move(request))),
             result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(),
            JavaScriptDialogInterceptor::kMaxInterceptedDialogs);
  for (size_t i = 0; i < kParentDialogs; ++i) {
    EXPECT_EQ(dialogs[i].dialog_message,
              base::StrCat({"parent-", base::NumberToString(i)}));
  }
  const size_t expected_followup =
      JavaScriptDialogInterceptor::kMaxInterceptedDialogs - kParentDialogs;
  for (size_t i = 0; i < expected_followup; ++i) {
    EXPECT_EQ(dialogs[kParentDialogs + i].dialog_message,
              base::StrCat({"followup-", base::NumberToString(i)}));
  }
}

TEST_F(ExecutionEngineTest,
       DeferredToolInvokeDrainsDialogsBeforeWaitingOnUser) {
  base::test::ScopedFeatureList features(kGlicDeferActUntilUninterrupted);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());

  auto emit_dialog = [this](std::u16string_view message) {
    JavaScriptDialogInterceptor::CreateForWebContents(web_contents());
    auto* interceptor =
        JavaScriptDialogInterceptor::FromWebContents(web_contents());
    ASSERT_NE(interceptor, nullptr);
    bool suppressed = true;
    interceptor->RunJavaScriptDialog(
        web_contents(), main_rfh(), content::JAVASCRIPT_DIALOG_TYPE_ALERT,
        std::u16string(message), u"",
        base::BindLambdaForTesting([](bool, const std::u16string&) {}),
        &suppressed);
  };

  auto request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        emit_dialog(u"during-tool");
        task_->Interrupt(/*retain_user_control=*/false,
                         ActorTask::InterruptReason::kWaitingUserConfirmation);
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing(), surface);
  request->set_intercepts_javascript_dialogs(true);

  base::RunLoop tool_invoke_complete_loop;
  task_->GetExecutionEngine().set_tool_invoke_complete_callback_for_testing(
      tool_invoke_complete_loop.QuitClosure());

  ActResultFuture result;
  task_->Act(ToRequestList(std::unique_ptr<ToolRequest>(std::move(request))),
             result.GetCallback());
  tool_invoke_complete_loop.Run();
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(task_->GetState(), ActorTask::State::kWaitingOnUser);

  // Dialogs fired while waiting on the user must not be attributed to the
  // already-finished tool invocation once uninterrupted.
  emit_dialog(u"while-waiting");

  task_->Uninterrupt(ActorTask::State::kActing);
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].dialog_message, "during-tool");

  // Confirm the post-tool dialog remained in the interceptor rather than being
  // silently dropped.
  const auto remaining_dialogs =
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents());
  ASSERT_EQ(remaining_dialogs.size(), 1u);
  EXPECT_EQ(remaining_dialogs[0].dialog_message, "while-waiting");
}

TEST_F(ExecutionEngineTest, FailingFollowupActionMergesInterceptedDialogs) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());

  auto request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        auto followup = std::make_unique<FakeToolRequest>(
            base::BindLambdaForTesting(
                [&](DeprecatedToolCallback followup_callback) {
                  EmitJavaScriptDialog("followup-failure");
                  std::move(followup_callback).Run(MakeNotImplementedResult());
                }),
            base::DoNothing(), surface);
        followup->set_intercepts_javascript_dialogs(true);
        task_->GetExecutionEngine().EnqueueFollowupAction(std::move(followup));
        EmitJavaScriptDialog("parent-ok");
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing(), surface);
  request->set_intercepts_javascript_dialogs(true);

  ActResultFuture result;
  task_->Act(ToRequestList(std::unique_ptr<ToolRequest>(std::move(request))),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kNotImplemented);
  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 2u);
  EXPECT_EQ(dialogs[0].dialog_message, "parent-ok");
  EXPECT_EQ(dialogs[1].dialog_message, "followup-failure");
}

TEST_F(ExecutionEngineTest, ExternalToolFailurePreservesInterceptedDialogs) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());

  auto request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        EmitJavaScriptDialog("before-external-failure");
        task_->GetExecutionEngine().FailCurrentTool(
            mojom::ActionResultCode::kUrlBlocked);
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing(), surface);
  request->set_intercepts_javascript_dialogs(true);

  ActResultFuture result;
  task_->Act(ToRequestList(std::unique_ptr<ToolRequest>(std::move(request))),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kUrlBlocked);
  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].dialog_message, "before-external-failure");
}

TEST_F(ExecutionEngineTest,
       NullValidationSurfaceFallsBackToLastActuatedSurfaceForDialogs) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());

  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  task_->AddActorSurface(surface, /*stop_task_on_detach=*/false,
                         add_result.GetCallback());
  ExpectOkResult(*add_result.Get());
  ASSERT_EQ(task_->GetLastActuatedActorSurface(), surface);

  auto request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        EmitJavaScriptDialog("fallback-surface");
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing(), ActorSurfaceHandle::Null());
  request->set_intercepts_javascript_dialogs(true);
  ASSERT_TRUE(request->GetActorSurfaceForValidation().is_null());

  ActResultFuture result;
  task_->Act(ToRequestList(std::unique_ptr<ToolRequest>(std::move(request))),
             result.GetCallback());
  ExpectOkResult(result);
  ASSERT_EQ(result.Get().size(), 1u);
  const auto& dialogs = result.Get()[0].javascript_dialogs;
  ASSERT_EQ(dialogs.size(), 1u);
  EXPECT_EQ(dialogs[0].dialog_message, "fallback-surface");
}

TEST_F(ExecutionEngineTest, ExecuteJsTimeoutPreservesInterceptedDialogs) {
  using ProtoDialog =
      optimization_guide::proto::ExecuteJsResult::JavaScriptDialog;
  ScopedUnmanagedForTesting unmanaged_override(profile());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());

  // Declare `held_invoke_callback` before `fake_chrome_render_frame` so the
  // mojo receiver set closes before the un-invoked callback is destroyed.
  FakeChromeRenderFrame::InvokeToolCallback held_invoke_callback;
  FakeChromeRenderFrame fake_chrome_render_frame;
  base::RunLoop invoke_loop;
  fake_chrome_render_frame.set_on_invoke_tool(base::BindLambdaForTesting(
      [&](actor::mojom::ToolInvocationPtr,
          FakeChromeRenderFrame::InvokeToolCallback callback) {
        EmitJavaScriptDialog("before timeout");
        held_invoke_callback = std::move(callback);
        invoke_loop.Quit();
      }));
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  const base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_rfh())
              ->token();
  std::unique_ptr<ToolRequest> request = std::make_unique<ExecuteJsToolRequest>(
      surface, document_id,
      "window.alert('before timeout'); new Promise(() => {});",
      /*timeout_ms=*/1000);

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(request)), result.GetCallback());
  invoke_loop.Run();
  EXPECT_FALSE(result.IsReady());
  EXPECT_TRUE(task_->GetExecutionEngine().IsInterceptingJavaScriptDialogs(
      *web_contents()));

  // Advance mock time past the 1000ms script timeout plus renderer slack so
  // ExecuteJsToolHost deterministically triggers kExecuteJsTimeout.
  task_environment()->FastForwardBy(base::Seconds(3));
  ExpectErrorResult(result, mojom::ActionResultCode::kExecuteJsTimeout);
  EXPECT_FALSE(task_->GetExecutionEngine().IsInterceptingJavaScriptDialogs(
      *web_contents()));

  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_name, ExecuteJsToolRequest::kName);
  EXPECT_FALSE(result.Get()[0]
                   .tool_result.deprecated_action_result()
                   ->execute_js_response);
  ASSERT_EQ(result.Get()[0].javascript_dialogs.size(), 1u);
  EXPECT_EQ(result.Get()[0].javascript_dialogs[0].type,
            JavaScriptDialogType::kAlert);
  EXPECT_EQ(result.Get()[0].javascript_dialogs[0].dialog_message,
            "before timeout");

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, result.Get());
  ASSERT_EQ(actions_result.execute_js_results_size(), 1);
  const auto& execute_js_result = actions_result.execute_js_results(0);
  EXPECT_EQ(execute_js_result.index_of_execute_js_action(), 0);
  ASSERT_EQ(execute_js_result.javascript_dialogs_size(), 1);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).type(),
            ProtoDialog::TYPE_ALERT);
  EXPECT_EQ(execute_js_result.javascript_dialogs(0).dialog_message(),
            "before timeout");
}

TEST_F(ExecutionEngineTest,
       InterceptsJavaScriptDialogsOnlyWhileExecuteJsIsInvoked) {
  base::test::ScopedFeatureList features(kGlicDeferActUntilUninterrupted);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  std::unique_ptr<content::WebContents> replacement_contents =
      CreateTestWebContents();
  ExecutionEngine& engine = task_->GetExecutionEngine();

  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));

  bool saw_pre_tool = false;
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool)
      .WillOnce([&](const ToolRequest&,
                    ui::UiEventDispatcher::UiCompleteCallback callback) {
        saw_pre_tool = true;
        EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
        std::move(callback).Run(MakeOkResult());
      });

  FakeChromeRenderFrame::InvokeToolCallback held_invoke_callback;
  FakeChromeRenderFrame fake_chrome_render_frame;
  base::RunLoop invoke_loop;
  fake_chrome_render_frame.set_on_invoke_tool(base::BindLambdaForTesting(
      [&](actor::mojom::ToolInvocationPtr,
          FakeChromeRenderFrame::InvokeToolCallback callback) {
        held_invoke_callback = std::move(callback);
        invoke_loop.Quit();
      }));
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  const base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_rfh())
              ->token();
  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(surface, document_id, "1 + 1")),
             result.GetCallback());
  invoke_loop.Run();
  EXPECT_TRUE(saw_pre_tool);

  EXPECT_TRUE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*other_contents));

  // If the tab's WebContents is swapped (e.g. discard/replacement), the pinned
  // WeakPtr must not match the replacement WebContents.
  ON_CALL(*GetTab(), GetContents)
      .WillByDefault(testing::Return(replacement_contents.get()));
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*replacement_contents));
  EXPECT_TRUE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
  ON_CALL(*GetTab(), GetContents)
      .WillByDefault(testing::Return(web_contents()));

  // Interrupt without user control so FinishedToolInvoke defers in
  // kWaitingOnUser under kGlicDeferActUntilUninterrupted.
  task_->Interrupt(/*retain_user_control=*/false,
                   ActorTask::InterruptReason::kWaitingUserConfirmation);

  bool tool_invoke_complete_ran = false;
  base::RunLoop complete_loop;
  engine.set_tool_invoke_complete_callback_for_testing(
      base::BindLambdaForTesting([&]() {
        tool_invoke_complete_ran = true;
        EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
        complete_loop.Quit();
      }));

  std::move(held_invoke_callback)
      .Run(MakeOkResult(/*requires_page_stabilization=*/false));

  // The window closes synchronously inside OnToolInvoked / CompleteToolRequest,
  // before the posted FinishedToolInvoke task executes.
  RunUntilAfterTask(base::BindLambdaForTesting([&]() {
    return !engine.IsInterceptingJavaScriptDialogs(*web_contents());
  }));
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
  EXPECT_FALSE(tool_invoke_complete_ran);
  EXPECT_EQ(engine.state(), ExecutionEngine::State::kToolInvoke);

  complete_loop.Run();
  EXPECT_TRUE(tool_invoke_complete_ran);
  EXPECT_FALSE(result.IsReady());
  EXPECT_EQ(task_->GetState(), ActorTask::State::kWaitingOnUser);
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));

  task_->Uninterrupt(ActorTask::State::kActing);
  ExpectOkResult(result);
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
}

TEST_F(ExecutionEngineTest,
       ExecuteJsThenNonExecuteJsClosesWindowBetweenActions) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());
  ExecutionEngine& engine = task_->GetExecutionEngine();

  bool first_intercepting = false;
  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.set_on_invoke_tool(base::BindLambdaForTesting(
      [&](actor::mojom::ToolInvocationPtr,
          FakeChromeRenderFrame::InvokeToolCallback callback) {
        first_intercepting =
            engine.IsInterceptingJavaScriptDialogs(*web_contents());
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }));
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  const base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_rfh())
              ->token();
  bool second_ran = false;
  bool second_intercepting = true;
  auto second_request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
        second_ran = true;
        second_intercepting =
            engine.IsInterceptingJavaScriptDialogs(*web_contents());
        std::move(callback).Run(
            MakeOkResult(/*requires_page_stabilization=*/false));
      }),
      base::DoNothing(), surface);

  ActResultFuture result;
  task_->Act(
      ToRequestList(MakeExecuteJsRequest(surface, document_id, "1 + 1"),
                    std::unique_ptr<ToolRequest>(std::move(second_request))),
      result.GetCallback());
  ExpectOkResult(result);
  EXPECT_TRUE(first_intercepting);
  EXPECT_TRUE(second_ran);
  EXPECT_FALSE(second_intercepting);
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
}

TEST_F(ExecutionEngineTest,
       NonExecuteJsActionDoesNotClearOrDrainInterceptedDialogs) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());
  ExecutionEngine& engine = task_->GetExecutionEngine();

  EmitJavaScriptDialog("pre-buffered");

  // Default (non-intercepting) FakeToolRequest leaves the buffer untouched.
  {
    std::unique_ptr<ToolRequest> request = std::make_unique<FakeToolRequest>(
        base::BindLambdaForTesting([&](DeprecatedToolCallback callback) {
          EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
          std::move(callback).Run(
              MakeOkResult(/*requires_page_stabilization=*/false));
        }),
        base::DoNothing(), surface);
    ActResultFuture result;
    task_->Act(ToRequestList(std::move(request)), result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(result.Get().size(), 1u);
    EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  }

  // DryRunToolRequestAdapter wrapping ExecuteJsToolRequest also does not clear
  // or drain the buffer.
  {
    const base::UnguessableToken document_id =
        optimization_guide::DocumentIdentifierUserData::
            GetOrCreateForCurrentDocument(main_rfh())
                ->token();
    std::unique_ptr<ToolRequest> dry_run =
        std::make_unique<DryRunToolRequestAdapter>(
            std::make_unique<ExecuteJsToolRequest>(surface, document_id,
                                                   "1 + 1"),
            "DryRunExecuteJs");
    ActResultFuture result;
    task_->Act(ToRequestList(std::move(dry_run)), result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(result.Get().size(), 1u);
    EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  }

  // A second task running an observe-only WaitToolRequest on the same surface
  // must not clear or steal the buffered dialog.
  {
    std::unique_ptr<ActorTask> other_task =
        CreateTaskWithPolicyChecker(TaskId(2), NoEnterprisePolicyChecker());
    ActResultFuture result;
    std::unique_ptr<ToolRequest> wait_request =
        std::make_unique<WaitToolRequest>(base::Milliseconds(0), surface);
    other_task->Act(ToRequestList(std::move(wait_request)),
                    result.GetCallback());
    ExpectOkResult(result);
    ASSERT_EQ(result.Get().size(), 1u);
    EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
    other_task->Stop(kTaskComplete);
  }

  const std::vector<InterceptedJavaScriptDialog> remaining =
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents());
  ASSERT_EQ(remaining.size(), 1u);
  EXPECT_EQ(remaining[0].dialog_message, "pre-buffered");
}

TEST_F(ExecutionEngineTest, CancelOngoingActClosesWindowAndClearsBuffer) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());
  const base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_rfh())
              ->token();
  ExecutionEngine& engine = task_->GetExecutionEngine();

  // Case 1: Cancel mid-invoke.
  {
    FakeChromeRenderFrame::InvokeToolCallback held_callback;
    FakeChromeRenderFrame fake_frame;
    base::RunLoop invoke_loop;
    fake_frame.set_on_invoke_tool(base::BindLambdaForTesting(
        [&](actor::mojom::ToolInvocationPtr,
            FakeChromeRenderFrame::InvokeToolCallback callback) {
          EmitJavaScriptDialog("mid-invoke");
          held_callback = std::move(callback);
          invoke_loop.Quit();
        }));
    fake_frame.OverrideBinder(main_rfh());

    ActResultFuture result;
    task_->Act(ToRequestList(MakeExecuteJsRequest(surface, document_id,
                                                  "new Promise(() => {})")),
               result.GetCallback());
    invoke_loop.Run();
    ASSERT_TRUE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));

    task_->CancelOngoingActions(mojom::ActionResultCode::kActionsCancelled);
    EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
    EXPECT_TRUE(
        JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
            .empty());
    ExpectErrorResult(result, mojom::ActionResultCode::kActionsCancelled);
  }

  // Case 2: Cancel in the post-OnToolInvoked PostResponseTask gap before
  // FinishedToolInvoke runs.
  {
    FakeChromeRenderFrame::InvokeToolCallback held_callback;
    FakeChromeRenderFrame fake_frame;
    base::RunLoop invoke_loop;
    fake_frame.set_on_invoke_tool(base::BindLambdaForTesting(
        [&](actor::mojom::ToolInvocationPtr,
            FakeChromeRenderFrame::InvokeToolCallback callback) {
          EmitJavaScriptDialog("in-gap");
          held_callback = std::move(callback);
          invoke_loop.Quit();
        }));
    fake_frame.OverrideBinder(main_rfh());

    bool tool_invoke_complete_ran = false;
    engine.set_tool_invoke_complete_callback_for_testing(
        base::BindLambdaForTesting([&]() { tool_invoke_complete_ran = true; }));
    base::ScopedClosureRunner clear_callback(base::BindOnce(
        &ExecutionEngine::set_tool_invoke_complete_callback_for_testing,
        base::Unretained(&engine), base::NullCallback()));

    ActResultFuture result;
    task_->Act(
        ToRequestList(MakeExecuteJsRequest(surface, document_id, "1 + 1")),
        result.GetCallback());
    invoke_loop.Run();

    std::move(held_callback)
        .Run(MakeOkResult(/*requires_page_stabilization=*/false));
    RunUntilAfterTask(base::BindLambdaForTesting([&]() {
      return !engine.IsInterceptingJavaScriptDialogs(*web_contents());
    }));
    ASSERT_FALSE(tool_invoke_complete_ran);

    task_->CancelOngoingActions(mojom::ActionResultCode::kActionsCancelled);
    EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
    EXPECT_TRUE(
        JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
            .empty());
    ExpectErrorResult(result, mojom::ActionResultCode::kActionsCancelled);
    EXPECT_FALSE(tool_invoke_complete_ran);
  }

  // Case 3: Pause() mid-invoke.
  {
    FakeChromeRenderFrame::InvokeToolCallback held_callback;
    FakeChromeRenderFrame fake_frame;
    base::RunLoop invoke_loop;
    fake_frame.set_on_invoke_tool(base::BindLambdaForTesting(
        [&](actor::mojom::ToolInvocationPtr,
            FakeChromeRenderFrame::InvokeToolCallback callback) {
          EmitJavaScriptDialog("before-pause");
          held_callback = std::move(callback);
          invoke_loop.Quit();
        }));
    fake_frame.OverrideBinder(main_rfh());

    ActResultFuture result;
    task_->Act(ToRequestList(MakeExecuteJsRequest(surface, document_id,
                                                  "new Promise(() => {})")),
               result.GetCallback());
    invoke_loop.Run();
    ASSERT_TRUE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));

    task_->Pause(/*from_actor=*/false);
    EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
    EXPECT_TRUE(
        JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
            .empty());
    ExpectErrorResult(result, mojom::ActionResultCode::kTaskPaused);
  }
}

TEST_F(ExecutionEngineTest, ExecuteJsDismissesExistingDialogOnlyOnInvoke) {
  base::test::ScopedFeatureList enabled(kActorInterceptJavaScriptDialogs);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());
  const base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_rfh())
              ->token();

  FakeChromeRenderFrame fake_frame;
  fake_frame.OverrideBinder(main_rfh());

  javascript_dialogs::TabModalDialogManager::CreateForWebContents(
      web_contents(), std::make_unique<FakeTabModalDialogManagerDelegate>());
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  ASSERT_TRUE(tab_modal_manager);

  bool suppressed = true;
  tab_modal_manager->RunJavaScriptDialog(
      web_contents(), main_rfh(), content::JAVASCRIPT_DIALOG_TYPE_ALERT,
      u"pending alert", u"", base::DoNothing(), &suppressed);
  ASSERT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());

  // Rejected TOCTOU (stale document ID) leaves the pending dialog open.
  {
    ActResultFuture result;
    task_->Act(ToRequestList(MakeExecuteJsRequest(
                   surface, base::UnguessableToken::Create(), "1 + 1")),
               result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
    EXPECT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());
  }

  // Dry-run ExecuteJs leaves the pending dialog open.
  {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> dry_run =
        std::make_unique<DryRunToolRequestAdapter>(
            std::make_unique<ExecuteJsToolRequest>(surface, document_id,
                                                   "1 + 1"),
            "DryRunExecuteJs");
    task_->Act(ToRequestList(std::move(dry_run)), result.GetCallback());
    ExpectOkResult(result);
    EXPECT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());
  }

  // Feature disabled: valid ExecuteJs leaves the pending dialog open.
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(kActorInterceptJavaScriptDialogs);
    ActResultFuture result;
    task_->Act(
        ToRequestList(MakeExecuteJsRequest(surface, document_id, "1 + 1")),
        result.GetCallback());
    ExpectOkResult(result);
    EXPECT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());
  }

  // Feature enabled: still open during OnPreTool, dismissed on valid Invoke.
  bool saw_pre_tool = false;
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool)
      .WillOnce([&](const ToolRequest&,
                    ui::UiEventDispatcher::UiCompleteCallback callback) {
        saw_pre_tool = true;
        EXPECT_TRUE(tab_modal_manager->HasDialogOrPendingDialog());
        std::move(callback).Run(MakeOkResult());
      });

  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(surface, document_id, "1 + 1")),
             result.GetCallback());
  ExpectOkResult(result);
  EXPECT_TRUE(saw_pre_tool);
  EXPECT_FALSE(tab_modal_manager->HasDialogOrPendingDialog());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
}

// Fixture for testing synchronous re-entrancy while `execute_js` dismisses a
// pre-existing tab-modal JavaScript dialog.
class ExecutionEngineExecuteJsDialogReentrancyTest
    : public ExecutionEngineTest {
 public:
  ExecutionEngineExecuteJsDialogReentrancyTest() {
    dialog_feature_list_.InitAndEnableFeature(kActorInterceptJavaScriptDialogs);
  }

  // ExecutionEngineTest:
  void SetUp() override {
    ExecutionEngineTest::SetUp();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("http://localhost/"));
    fake_chrome_render_frame_.OverrideBinder(main_rfh());
  }

  void TearDown() override {
    // Clear any unconsumed dismiss callback before `ExecutionEngineTest` resets
    // `task_` and destroys `web_contents()` (which runs `CloseDialog()`).
    if (auto* manager =
            javascript_dialogs::TabModalDialogManager::FromWebContents(
                web_contents())) {
      manager->SetDialogDismissedCallbackForTesting(base::NullCallback());
    }
    ExecutionEngineTest::TearDown();
  }

 protected:
  static FakeTabModalDialogManagerDelegate* AttachFakeTabModalDialogManager(
      content::WebContents* contents) {
    auto delegate_owner = std::make_unique<FakeTabModalDialogManagerDelegate>();
    FakeTabModalDialogManagerDelegate* delegate = delegate_owner.get();
    javascript_dialogs::TabModalDialogManager::CreateForWebContents(
        contents, std::move(delegate_owner));
    return delegate;
  }

  static void QueuePendingAlert(content::WebContents* contents) {
    javascript_dialogs::TabModalDialogManager* manager =
        javascript_dialogs::TabModalDialogManager::FromWebContents(contents);
    ASSERT_TRUE(manager);
    bool suppressed = true;
    manager->RunJavaScriptDialog(contents, contents->GetPrimaryMainFrame(),
                                 content::JAVASCRIPT_DIALOG_TYPE_ALERT,
                                 u"pending", u"", base::DoNothing(),
                                 &suppressed);
    ASSERT_TRUE(manager->HasDialogOrPendingDialog());
  }

  static base::UnguessableToken GetDocumentId(content::RenderFrameHost* rfh) {
    return optimization_guide::DocumentIdentifierUserData::
        GetOrCreateForCurrentDocument(rfh)
            ->token();
  }

  ActorSurfaceHandle surface() {
    return ActorSurfaceHandle::From(GetTab()->GetHandle());
  }

  [[nodiscard]] base::ScopedClosureRunner SetToolInvokeCallback(
      base::OnceClosure callback) {
    ExecutionEngine& engine = task_->GetExecutionEngine();
    engine.set_tool_invoke_callback_for_testing(std::move(callback));
    return base::ScopedClosureRunner(
        base::BindOnce(&ExecutionEngine::set_tool_invoke_callback_for_testing,
                       base::Unretained(&engine), base::NullCallback()));
  }

 private:
  base::test::ScopedFeatureList dialog_feature_list_;
};

// Synchronously cancelling the act during dismissal destroys the tool host,
// skips InvokeTool, and skips tool_invoke_callback_for_testing_.
TEST_F(ExecutionEngineExecuteJsDialogReentrancyTest, CancelActDuringDismiss) {
  ExecutionEngine& engine = task_->GetExecutionEngine();
  AttachFakeTabModalDialogManager(web_contents());
  ASSERT_NO_FATAL_FAILURE(QueuePendingAlert(web_contents()));
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  tab_modal_manager->SetDialogDismissedCallbackForTesting(
      base::BindLambdaForTesting(
          [&](javascript_dialogs::TabModalDialogManager::DismissalCause) {
            EmitJavaScriptDialog("before-cancel");
            task_->CancelOngoingActions(
                mojom::ActionResultCode::kActionsCancelled);
            EXPECT_FALSE(
                engine.IsInterceptingJavaScriptDialogs(*web_contents()));
          }));
  bool invoke_callback_ran = false;
  base::ScopedClosureRunner clear_invoke_callback = SetToolInvokeCallback(
      base::BindLambdaForTesting([&]() { invoke_callback_ran = true; }));

  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(
                 surface(), GetDocumentId(main_rfh()), "1 + 1")),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kActionsCancelled);
  EXPECT_FALSE(invoke_callback_ran);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 0);
  EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
  EXPECT_TRUE(
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
          .empty());
}

// Tainting the document during dismissal aborts synchronously, closes the
// interception window immediately, clears any continuation dialog, and does not
// send InvokeTool.
TEST_F(ExecutionEngineExecuteJsDialogReentrancyTest,
       TaintDocumentDuringDismiss) {
  ExecutionEngine& engine = task_->GetExecutionEngine();
  AttachFakeTabModalDialogManager(web_contents());
  ASSERT_NO_FATAL_FAILURE(QueuePendingAlert(web_contents()));
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  tab_modal_manager->SetDialogDismissedCallbackForTesting(
      base::BindLambdaForTesting(
          [&](javascript_dialogs::TabModalDialogManager::DismissalCause) {
            EmitJavaScriptDialog("continuation-taint");
            TaintDocument(*main_rfh());
          }));
  bool checked_after_invoke = false;
  base::ScopedClosureRunner clear_invoke_callback =
      SetToolInvokeCallback(base::BindLambdaForTesting([&]() {
        checked_after_invoke = true;
        EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
      }));

  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(
                 surface(), GetDocumentId(main_rfh()), "1 + 1")),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kExecuteJsDocumentTainted);
  EXPECT_TRUE(checked_after_invoke);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 0);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  EXPECT_TRUE(
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
          .empty());
}

// Navigating (invalidating the target document) during dismissal aborts
// synchronously with kFrameWentAway.
TEST_F(ExecutionEngineExecuteJsDialogReentrancyTest, NavigateDuringDismiss) {
  ExecutionEngine& engine = task_->GetExecutionEngine();
  FakeTabModalDialogManagerDelegate* delegate =
      AttachFakeTabModalDialogManager(web_contents());
  ASSERT_NO_FATAL_FAILURE(QueuePendingAlert(web_contents()));
  delegate->set_on_did_close(base::BindLambdaForTesting([&]() {
    EmitJavaScriptDialog("continuation-nav");
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("http://localhost/navigated"));
  }));
  base::ScopedClosureRunner clear_on_did_close(
      base::BindOnce(&FakeTabModalDialogManagerDelegate::set_on_did_close,
                     base::Unretained(delegate), base::NullCallback()));
  bool checked_after_invoke = false;
  base::ScopedClosureRunner clear_invoke_callback =
      SetToolInvokeCallback(base::BindLambdaForTesting([&]() {
        checked_after_invoke = true;
        EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
      }));

  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(
                 surface(), GetDocumentId(main_rfh()), "1 + 1")),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_TRUE(checked_after_invoke);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 0);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  EXPECT_TRUE(
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
          .empty());
}

// Swapping the surface's WebContents during dismissal aborts synchronously with
// kTabWentAway.
TEST_F(ExecutionEngineExecuteJsDialogReentrancyTest,
       SwapWebContentsDuringDismiss) {
  ExecutionEngine& engine = task_->GetExecutionEngine();
  AttachFakeTabModalDialogManager(web_contents());
  std::unique_ptr<content::WebContents> replacement_contents =
      CreateTestWebContents();
  ASSERT_NO_FATAL_FAILURE(QueuePendingAlert(web_contents()));
  auto* tab_modal_manager =
      javascript_dialogs::TabModalDialogManager::FromWebContents(
          web_contents());
  tab_modal_manager->SetDialogDismissedCallbackForTesting(
      base::BindLambdaForTesting(
          [&](javascript_dialogs::TabModalDialogManager::DismissalCause) {
            EmitJavaScriptDialog("continuation-swap");
            ON_CALL(*GetTab(), GetContents)
                .WillByDefault(testing::Return(replacement_contents.get()));
          }));
  base::ScopedClosureRunner restore_contents(base::BindLambdaForTesting([&]() {
    ON_CALL(*GetTab(), GetContents)
        .WillByDefault(testing::Return(web_contents()));
  }));
  bool checked_after_invoke = false;
  base::ScopedClosureRunner clear_invoke_callback =
      SetToolInvokeCallback(base::BindLambdaForTesting([&]() {
        checked_after_invoke = true;
        EXPECT_FALSE(engine.IsInterceptingJavaScriptDialogs(*web_contents()));
        EXPECT_FALSE(
            engine.IsInterceptingJavaScriptDialogs(*replacement_contents));
      }));

  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(
                 surface(), GetDocumentId(main_rfh()), "1 + 1")),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);
  EXPECT_TRUE(checked_after_invoke);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 0);
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].javascript_dialogs.empty());
  EXPECT_TRUE(
      JavaScriptDialogInterceptor::TakeInterceptedDialogs(*web_contents())
          .empty());
}

// Destroying both the surface and its WebContents during dismissal (from
// DidCloseDialog, the tail of CloseDialog) returns kTabWentAway rather than
// treating nullptr == nullptr as a match and falling through to kFrameWentAway.
TEST_F(ExecutionEngineExecuteJsDialogReentrancyTest,
       DestroySurfaceAndWebContentsDuringDismiss) {
  std::unique_ptr<content::WebContents> secondary_contents =
      CreateTestWebContents();
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      secondary_contents.get(), GURL("http://localhost/secondary"));
  auto secondary_tab = std::make_unique<TestTabState>(secondary_contents.get());
  const ActorSurfaceHandle secondary_surface =
      ActorSurfaceHandle::From(secondary_tab->tab.GetHandle());
  base::test::TestFuture<mojom::ActionResultPtr> add_result;
  task_->AddActorSurface(secondary_surface, /*stop_task_on_detach=*/false,
                         add_result.GetCallback());
  ExpectOkResult(*add_result.Get());

  FakeTabModalDialogManagerDelegate* secondary_delegate =
      AttachFakeTabModalDialogManager(secondary_contents.get());
  ASSERT_NO_FATAL_FAILURE(QueuePendingAlert(secondary_contents.get()));

  const base::UnguessableToken secondary_doc_id =
      GetDocumentId(secondary_contents->GetPrimaryMainFrame());
  fake_chrome_render_frame_.OverrideBinder(
      secondary_contents->GetPrimaryMainFrame());
  secondary_delegate->set_on_did_close(base::BindLambdaForTesting([&]() {
    secondary_tab.reset();
    secondary_contents.reset();
  }));

  ActResultFuture result;
  task_->Act(ToRequestList(MakeExecuteJsRequest(secondary_surface,
                                                secondary_doc_id, "1 + 1")),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(secondary_contents, nullptr);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 0);
}

TEST_F(ExecutionEngineTest, ActorTaskCompletedHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  for (size_t i = 0; i < 2; ++i) {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeClickCallback(kFakeContentNodeId).Run();
    std::unique_ptr<ToolRequest> action2 =
        MakeClickCallback(kFakeContentNodeId).Run();

    base::test::TestFuture<void> future;
    ActorTaskStateWaiter wait_to_act(future.GetCallback(),
                                     *ActorKeyedService::Get(profile()), *task_,
                                     ActorTask::State::kActing);
    task_->Act(ToRequestList(action, action2), result.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // Simulate time passing before the task stops
  const base::TimeDelta task_duration = base::Milliseconds(123);
  task_environment()->FastForwardBy(task_duration);

  EXPECT_CALL(*mock_ui_event_dispatcher_,
              OnActorTaskSyncChange(
                  VariantWith<ui::MockUiEventDispatcher::RemoveTab>(_)))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *mock_ui_event_dispatcher_,
      OnActorTaskSyncChange(VariantWith<StopTask>(AllOf(
          Field(&StopTask::task_id, task_->id()),
          Field(&StopTask::final_state, ActorTask::State::kFinished),
          Field(&StopTask::title, task_->title()),
          Field(&StopTask::last_acted_on_tab_handle, GetTab()->GetHandle())))))
      .Times(1);

  task_->Stop(kTaskComplete);
  histograms_.ExpectTimeBucketCount(kActorTaskDurationCompletedHistogram,
                                    task_duration, 1);
  histograms_.ExpectBucketCount(kActorTaskCountCompletedHistogram, 4, 1);
  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationWallClockCompletedHistogram, task_duration, 1);
}

TEST_F(ExecutionEngineTest, ActorTaskCompletedWithPauseHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ActResultFuture result;

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());

  // Simulate the first active period
  const base::TimeDelta active_duration1 = base::Milliseconds(100);
  task_environment()->FastForwardBy(active_duration1);

  task_->Pause(/*from_actor=*/true);

  // Time that passes while paused should not be counted.
  task_environment()->FastForwardBy(base::Milliseconds(500));

  task_->Resume();

  // Simulate the second active period
  const base::TimeDelta active_duration2 = base::Milliseconds(50);
  task_environment()->FastForwardBy(active_duration2);

  task_->Stop(kTaskComplete);
  histograms_.ExpectTimeBucketCount(kActorTaskDurationCompletedHistogram,
                                    active_duration1 + active_duration2, 1);
  histograms_.ExpectBucketCount(kActorTaskCountCompletedHistogram, 1, 1);
  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationWallClockCompletedHistogram, base::Milliseconds(650),
      1);
}

class ExecutionEngineStopReasonParamTest
    : public ExecutionEngineTest,
      public testing::WithParamInterface<
          std::tuple<ActorTask::StoppedReason, const char*>> {
 public:
  ExecutionEngineStopReasonParamTest() = default;
};

TEST_P(ExecutionEngineStopReasonParamTest, ActorTaskStoppedHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  for (size_t i = 0; i < 2; ++i) {
    ActResultFuture result;
    std::unique_ptr<ToolRequest> action =
        MakeClickCallback(kFakeContentNodeId).Run();

    base::test::TestFuture<void> future;
    ActorTaskStateWaiter wait_to_act(future.GetCallback(),
                                     *ActorKeyedService::Get(profile()), *task_,
                                     ActorTask::State::kActing);
    task_->Act(ToRequestList(action), result.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // Simulate time passing before the task is cancelled
  const base::TimeDelta task_duration = base::Milliseconds(456);
  task_environment()->FastForwardBy(task_duration);

  auto [stopped_reason, histogram_suffix] = GetParam();
  task_->Stop(stopped_reason);

  histograms_.ExpectTimeBucketCount(
      base::StrCat({"Actor.Task.Duration.", histogram_suffix}), task_duration,
      1);
  histograms_.ExpectBucketCount(
      base::StrCat({"Actor.Task.Count.", histogram_suffix}), 2, 1);
  histograms_.ExpectTimeBucketCount(
      base::StrCat({"Actor.Task.Duration.WallClock.", histogram_suffix}),
      task_duration, 1);
}

TEST_F(ExecutionEngineTest, ActorTaskCountAndDurationHistograms) {
  // Task in Created state followed by Acting then Reflecting states.
  const base::TimeDelta created_duration = base::Seconds(5);

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action1 =
      MakeClickCallback(kFakeContentNodeId).Run();
  std::unique_ptr<ToolRequest> action2 =
      MakeClickCallback(kFakeContentNodeId).Run();
  std::unique_ptr<ToolRequest> action3 =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_environment()->FastForwardBy(created_duration);

  base::test::TestFuture<void> future;
  ActorTaskStateWaiter wait_to_act(future.GetCallback(),
                                   *ActorKeyedService::Get(profile()), *task_,
                                   ActorTask::State::kActing);
  task_->Act(ToRequestList(action1, action2, action3), result.GetCallback());
  ASSERT_TRUE(future.Wait());

  histograms_.ExpectTimeBucketCount(
      "Actor.Task.StateTransition.Duration.Created", created_duration, 1);
  histograms_.ExpectBucketCount(
      "Actor.Task.StateTransition.ActionCount.Created_Acting", 0, 1);

  // Task in PausedByUser state
  task_->Pause(/*from_actor=*/false);
  histograms_.ExpectBucketCount(
      "Actor.Task.StateTransition.ActionCount.Acting_PausedByUser", 3, 1);

  const base::TimeDelta pause_duration = base::Seconds(7);
  task_environment()->FastForwardBy(pause_duration);

  // Task in Resumed state.
  task_->Resume();
  histograms_.ExpectTimeBucketCount(
      "Actor.Task.StateTransition.Duration.PausedByUser", pause_duration, 1);
  histograms_.ExpectBucketCount(
      "Actor.Task.StateTransition.ActionCount.PausedByUser_Reflecting", 0, 1);

  const base::TimeDelta reflecting_duration = base::Seconds(8);
  task_environment()->FastForwardBy(reflecting_duration);

  // Task in PausedByActor state.
  task_->Pause(/*from_actor=*/true);
  histograms_.ExpectTimeBucketCount(
      "Actor.Task.StateTransition.Duration.Reflecting", reflecting_duration, 1);
  histograms_.ExpectBucketCount(
      "Actor.Task.StateTransition.ActionCount.Reflecting_PausedByActor", 0, 1);

  task_environment()->FastForwardBy(pause_duration);
  // Task in Resumed state.
  task_->Resume();
  histograms_.ExpectTimeBucketCount(
      "Actor.Task.StateTransition.Duration.PausedByActor", pause_duration, 1);
  histograms_.ExpectBucketCount(
      "Actor.Task.StateTransition.ActionCount.PausedByActor_Reflecting", 0, 1);

  // Task in Finished state.
  task_environment()->FastForwardBy(reflecting_duration);
  task_->Stop(kTaskComplete);
  histograms_.ExpectTimeBucketCount(
      "Actor.Task.StateTransition.Duration.Reflecting", reflecting_duration, 2);
  histograms_.ExpectBucketCount(
      "Actor.Task.StateTransition.ActionCount.Reflecting_Finished", 0, 1);
  histograms_.ExpectBucketCount(kActorTaskInterruptionCompletedHistogram, 2, 1);
}

TEST_F(ExecutionEngineTest, LatencyInfoAndActionDurationHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ActResultFuture result;

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  const base::TimeDelta simulated_duration = base::Milliseconds(150);
  const base::TimeTicks action_start_time = base::TimeTicks::Now();

  base::test::TestFuture<DeprecatedToolCallback> on_invoke_future;

  std::unique_ptr<ToolRequest> action = std::make_unique<FakeToolRequest>(
      on_invoke_future.GetCallback(), base::OnceClosure());

  task_->Act(ToRequestList(action), result.GetCallback());

  ASSERT_TRUE(on_invoke_future.Wait());
  ASSERT_FALSE(result.IsReady()) << "Act should not be finished yet.";

  // Fast forward time by the simulated duration before running callback to
  // complete tool invocation.
  task_environment()->FastForwardBy(simulated_duration);
  std::move(on_invoke_future.Take()).Run(MakeOkResult());

  ASSERT_TRUE(result.Wait());
  const auto& action_results = result.Get();
  for (const auto& action_result : action_results) {
    EXPECT_TRUE(IsOk(*action_result.tool_result.deprecated_action_result()));
  }

  const auto& actions_result = action_results;
  EXPECT_EQ(actions_result.size(), 1u);
  EXPECT_EQ(actions_result[0].start_time, action_start_time);
  EXPECT_EQ(actions_result[0].end_time, action_start_time + simulated_duration);

  EXPECT_EQ(actions_result[0].end_time - actions_result[0].start_time,
            simulated_duration);
  histograms_.ExpectTimeBucketCount(kActorFakeToolDurationHistogram,
                                    simulated_duration, 1);
}

// A FakeToolRequest that can opt out of side effects and report a custom name.
class SkipsSideEffectsFakeToolRequest : public FakeToolRequest {
 public:
  explicit SkipsSideEffectsFakeToolRequest(
      bool skips_side_effects,
      std::string name = "FakeTool",
      ActorSurfaceHandle actor_surface_handle = ActorSurfaceHandle::Null())
      : FakeToolRequest(ToolResult::FromDeprecatedActionResult(MakeOkResult()),
                        base::OnceClosure(),
                        actor_surface_handle),
        skips_side_effects_(skips_side_effects),
        name_(std::move(name)) {}

  std::string_view Name() const override { return name_; }
  bool SkipsSideEffects() const override { return skips_side_effects_; }

 private:
  const bool skips_side_effects_;
  const std::string name_;
};

TEST_F(ExecutionEngineTest, SkipsSideEffectsSkipsMetricsAndUiEvents) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool).Times(0);
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPostTool).Times(0);

  std::unique_ptr<ToolRequest> action =
      std::make_unique<SkipsSideEffectsFakeToolRequest>(
          /*skips_side_effects=*/true);

  ActResultFuture result;
  task_->Act(ToRequestList(action), result.GetCallback());
  ExpectOkResult(result);

  histograms_.ExpectTotalCount(kActorFakeToolDurationHistogram, 0);
  histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.FakeTool", 0);
}

TEST_F(ExecutionEngineTest, SkipsSideEffectsSkipsTargetFrameResolvedHandling) {
  base::test::ScopedFeatureList subframe_gating_dry_run(
      kGlicActorSubframeGatingDryRun);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  fake_chrome_render_frame_.OverrideBinder(main_rfh());

  {
    std::unique_ptr<ToolRequest> dry_run =
        std::make_unique<DryRunToolRequestAdapter>(
            MakeClickCallback(kFakeContentNodeId).Run(), "DryRunClick");
    ActResultFuture result;
    task_->Act(ToRequestList(std::move(dry_run)), result.GetCallback());
    ExpectOkResult(result);
  }
  histograms_.ExpectTotalCount("Actor.OriginGating.TargetFrameType", 0);

  {
    ActResultFuture result;
    task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
               result.GetCallback());
    ExpectOkResult(result);
  }
  histograms_.ExpectUniqueSample("Actor.OriginGating.TargetFrameType",
                                 PageActionTargetFrameType::kMainFrame, 1);
}

class ExecutionEngineCriticalActionTest : public ExecutionEngineTest {
 public:
  ExecutionEngineCriticalActionTest() {
    critical_action_feature_list_.InitAndEnableFeature(
        critical_actions::features::kCriticalActionHistory);
  }

 protected:
  const TaskSourceInfo& GetTaskSourceInfo() const override {
    // Critical actions are only logged for tasks created by Glic.
    static base::NoDestructor<TaskSourceInfo> glic_source_info(
        TaskSourceInfo::Client::kGlic,
        TaskSourceInfo::Conversation{
            TaskSourceInfo::Conversation::Provider::kGemini, "conversation"});
    return *glic_source_info;
  }

  // Resolves actions logged against `navigation_id` to a history visit.
  void FlushPendingActions(int64_t navigation_id) {
    critical_actions::CriticalActionService* critical_service =
        critical_actions::CriticalActionFactory::GetForProfile(profile());
    ASSERT_TRUE(critical_service);
    history::URLRow url_row;
    history::VisitRow visit_row;
    visit_row.visit_id = 42;
    history::VisitedURLInfo visited_info(
        url_row, visit_row, history::VisitResponseCodeCategory::kNot404,
        navigation_id);
    critical_service->OnURLVisitedWithNavigationId(nullptr, visited_info);
  }

  std::vector<critical_actions::CriticalActionEntry> GetLoggedActions() {
    critical_actions::CriticalActionService* critical_service =
        critical_actions::CriticalActionFactory::GetForProfile(profile());
    if (!critical_service) {
      return {};
    }
    base::test::TestFuture<std::vector<critical_actions::CriticalActionEntry>>
        future;
    critical_service->GetCriticalActions(
        critical_actions::CriticalActionQueryOptions(), future.GetCallback());
    return future.Get();
  }

 private:
  base::test::ScopedFeatureList critical_action_feature_list_;
};

TEST_F(ExecutionEngineCriticalActionTest,
       SkipsSideEffectsSkipsCriticalActionLogging) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  const ActorSurfaceHandle surface =
      ActorSurfaceHandle::From(GetTab()->GetHandle());
  const int64_t navigation_id = main_rfh()->GetNavigationId();

  {
    // CriticalActionLogging is determined by tool name, use one that opts-in
    // to CriticalActionLogging.
    std::unique_ptr<ToolRequest> action =
        std::make_unique<SkipsSideEffectsFakeToolRequest>(
            /*skips_side_effects=*/true, AttemptOtpFillingToolRequest::kName,
            surface);
    ActResultFuture result;
    task_->Act(ToRequestList(std::move(action)), result.GetCallback());
    ExpectOkResult(result);
  }
  FlushPendingActions(navigation_id);
  EXPECT_TRUE(GetLoggedActions().empty());

  {
    std::unique_ptr<ToolRequest> action =
        std::make_unique<SkipsSideEffectsFakeToolRequest>(
            /*skips_side_effects=*/false, AttemptOtpFillingToolRequest::kName,
            surface);
    ActResultFuture result;
    task_->Act(ToRequestList(std::move(action)), result.GetCallback());
    ExpectOkResult(result);
  }
  std::vector<critical_actions::CriticalActionEntry> logged_actions =
      GetLoggedActions();
  ASSERT_EQ(logged_actions.size(), 1u);
  EXPECT_EQ(logged_actions[0].action_type,
            critical_actions::ActionType::kCredentialsOtp);
}

TEST_F(ExecutionEngineTest, ActionResultCodeIsRecordedPerActionAndPerTurn) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  // Two actions that succeed, then one that fails: three per-action samples,
  // one per-turn sample with the failing code. The action after the failure
  // never runs, so it isn't recorded.
  auto ok_action = []() -> std::unique_ptr<ToolRequest> {
    return std::make_unique<FakeToolRequest>(
        base::BindOnce([](DeprecatedToolCallback callback) {
          std::move(callback).Run(MakeOkResult());
        }),
        base::OnceClosure());
  };
  std::unique_ptr<ToolRequest> failing_action =
      std::make_unique<FakeToolRequest>(
          base::BindOnce([](DeprecatedToolCallback callback) {
            std::move(callback).Run(
                MakeResult(mojom::ActionResultCode::kElementDisabled));
          }),
          base::OnceClosure());

  ActResultFuture result;
  task_->Act(ToRequestList(ok_action(), ok_action(), std::move(failing_action),
                           ok_action()),
             result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kElementDisabled);

  histograms_.ExpectBucketCount(
      "Actor.ExecutionEngine.Action.ResultCode.PerAction",
      std::to_underlying(mojom::ActionResultCode::kOk), 2);
  histograms_.ExpectBucketCount(
      "Actor.ExecutionEngine.Action.ResultCode.PerAction",
      std::to_underlying(mojom::ActionResultCode::kElementDisabled), 1);
  histograms_.ExpectTotalCount(
      "Actor.ExecutionEngine.Action.ResultCode.PerAction", 3);
  histograms_.ExpectUniqueSample(
      kActionResultHistogram,
      std::to_underlying(mojom::ActionResultCode::kElementDisabled), 1);
}

TEST_F(ExecutionEngineTest, CompletedWithInterruptHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ActResultFuture result;

  FakeChromeRenderFrame fake_chrome_render_frame;
  fake_chrome_render_frame.OverrideBinder(main_rfh());

  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());

  // Simulate the first active period
  const base::TimeDelta active_duration1 = base::Milliseconds(100);
  task_environment()->FastForwardBy(active_duration1);

  task_->Interrupt();

  // Time that passes while paused should not be counted.
  task_environment()->FastForwardBy(base::Milliseconds(500));

  task_->Uninterrupt(ActorTask::State::kReflecting);

  // Simulate the second active period
  const base::TimeDelta active_duration2 = base::Milliseconds(50);
  task_environment()->FastForwardBy(active_duration2);

  task_->Stop(kTaskComplete);
  histograms_.ExpectTimeBucketCount(kActorTaskDurationCompletedHistogram,
                                    active_duration1 + active_duration2, 1);
  histograms_.ExpectBucketCount(kActorTaskCountCompletedHistogram, 1, 1);
  histograms_.ExpectBucketCount(kActorTaskInterruptionCompletedHistogram, 1, 1);
  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationWallClockCompletedHistogram, base::Milliseconds(650),
      1);
}

TEST_F(ExecutionEngineTest, VisibleNotVisibleActuationCompletedHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  web_contents()->WasShown();

  // Simulate visible actuation.
  const base::TimeDelta visible_duration = base::Milliseconds(100);
  task_environment()->FastForwardBy(visible_duration);

  // Deactivate the tab to simulate not-visible actuation.
  web_contents()->WasHidden();

  // Simulate not-visible actuation.
  const base::TimeDelta not_visible_duration = base::Milliseconds(50);
  task_environment()->FastForwardBy(not_visible_duration);

  task_->Stop(kTaskComplete);

  histograms_.ExpectTimeBucketCount(kActorTaskDurationVisibleCompletedHistogram,
                                    visible_duration, 1);

  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationNotVisibleCompletedHistogram, not_visible_duration, 1);
}

TEST_P(ExecutionEngineStopReasonParamTest,
       VisibleNotVisibleActuationStoppedHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  web_contents()->WasShown();

  // Simulate visible actuation.
  const base::TimeDelta visible_duration = base::Milliseconds(100);
  task_environment()->FastForwardBy(visible_duration);

  // Deactivate the tab to simulate not-visible actuation.
  web_contents()->WasHidden();

  // Simulate not-visible actuation.
  const base::TimeDelta not_visible_duration = base::Milliseconds(50);
  task_environment()->FastForwardBy(not_visible_duration);

  auto [stopped_reason, histogram_suffix] = GetParam();
  task_->Stop(stopped_reason);

  histograms_.ExpectTimeBucketCount(
      base::StrCat({"Actor.Task.Duration.Visible.", histogram_suffix}),
      visible_duration, 1);
  histograms_.ExpectTimeBucketCount(
      base::StrCat({"Actor.Task.Duration.NotVisible.", histogram_suffix}),
      not_visible_duration, 1);
}

TEST_F(ExecutionEngineTest, VisibleNotVisibleActuationWithPauseHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  web_contents()->WasShown();

  // Simulate visible actuation.
  const base::TimeDelta visible_duration1 = base::Milliseconds(100);
  task_environment()->FastForwardBy(visible_duration1);

  // Pause the task.
  task_->Pause(/*from_actor=*/true);

  // This time should not be counted.
  task_environment()->FastForwardBy(base::Milliseconds(500));

  // Resume the task.
  task_->Resume();

  // Simulate more visible actuation.
  const base::TimeDelta visible_duration2 = base::Milliseconds(50);
  task_environment()->FastForwardBy(visible_duration2);

  task_->Stop(kTaskComplete);

  histograms_.ExpectTimeBucketCount(kActorTaskDurationVisibleCompletedHistogram,
                                    visible_duration1 + visible_duration2, 1);
  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationNotVisibleCompletedHistogram, base::Milliseconds(0), 1);
}

TEST_F(ExecutionEngineTest, VisibleNotVisibleActuationWithWaitingHistogram) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  web_contents()->WasShown();
  task_->SetState(ActorTask::State::kReflecting);

  // Simulate visible actuation.
  const base::TimeDelta visible_duration1 = base::Milliseconds(100);
  task_environment()->FastForwardBy(visible_duration1);

  // Interrupt the task.
  task_->Interrupt();

  // This time should be counted.
  const base::TimeDelta waiting_duration = base::Milliseconds(500);
  task_environment()->FastForwardBy(waiting_duration);

  // Uninterrupt the task.
  task_->Uninterrupt(ActorTask::State::kReflecting);

  // Simulate more visible actuation.
  const base::TimeDelta visible_duration2 = base::Milliseconds(50);
  task_environment()->FastForwardBy(visible_duration2);

  task_->Stop(kTaskComplete);

  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationVisibleCompletedHistogram,
      visible_duration1 + waiting_duration + visible_duration2, 1);
  histograms_.ExpectTimeBucketCount(
      kActorTaskDurationNotVisibleCompletedHistogram, base::Milliseconds(0), 1);
}

TEST_F(ExecutionEngineTest,
       RequestToShowAutofillSuggestions_DelegatesToActorTaskDelegate) {
  // Get the real ActorKeyedService.
  auto* actor_service = ActorKeyedService::Get(profile());
  ASSERT_TRUE(actor_service);

  // Prepare the data to be sent.
  ExecutionEngine& execution_engine = task_->GetExecutionEngine();
  std::vector<autofill::ActorFormFillingRequest> test_requests;
  test_requests.emplace_back().requested_data =
      autofill::ActorFormFillingRequestedData::kAddress;

  // Hold the forwarded value in `received_requests`.
  std::vector<autofill::ActorFormFillingRequest> received_requests;
  base::WeakPtr<AutofillSelectionDialogEventHandler> received_handler;

  MockAutofillSelectionDialogEventHandler event_handler;

  // Expect the call to be forwarded to the task's ActorTaskDelegate.
  EXPECT_CALL(mock_actor_task_delegate_,
              RequestToShowAutofillSuggestionsDialog(task_->id(), _, _, _))
      .WillOnce(testing::DoAll(testing::SaveArg<1>(&received_requests),
                               testing::SaveArg<2>(&received_handler)));

  // Call the method under test on the ExecutionEngine.
  execution_engine.RequestToShowAutofillSuggestions(
      test_requests, event_handler.GetWeakPtr(), base::DoNothing());

  // The vector of requests broadcast by the service should match what we sent.
  ASSERT_EQ(received_requests.size(), 1u);
  EXPECT_EQ(received_requests[0].requested_data,
            autofill::ActorFormFillingRequestedData::kAddress);
  EXPECT_EQ(received_handler.get(), &event_handler);
}

struct TestToolData : public ToolResultData {
  explicit TestToolData(int value) : value(value) {}
  ~TestToolData() override = default;

  base::DictValue ToDict() const override {
    return base::DictValue().Set("value", value);
  }

  std::unique_ptr<ToolResultData> Clone() const override {
    return std::make_unique<TestToolData>(*this);
  }

  int value = 0;
};

TEST_F(ExecutionEngineTest, ToolResultSuccessWithData) {
  std::unique_ptr<ToolRequest> action =
      std::make_unique<FakeToolRequest>(ToolResult(TestToolData(42)));

  ActResultFuture result;
  task_->Act(ToRequestList(action), result.GetCallback());

  ASSERT_TRUE(result.Wait());
  const auto& action_results = result.Get();
  ASSERT_EQ(action_results.size(), 1u);
  EXPECT_TRUE(action_results[0].tool_result.Ok());
  ASSERT_TRUE(action_results[0].tool_result.deprecated_action_result());
  EXPECT_TRUE(IsOk(*action_results[0].tool_result.deprecated_action_result()));
  ASSERT_NE(action_results[0].tool_result.data(), nullptr);
  const TestToolData* data =
      action_results[0].tool_result.data()->As<TestToolData>();
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(data->value, 42);
}

TEST_F(ExecutionEngineTest, ToolResultError) {
  std::unique_ptr<ToolRequest> action =
      std::make_unique<FakeToolRequest>(ToolResult(
          ToolError(mojom::ActionResultCode::kTabWentAway, "No matching tab")));

  ActResultFuture result;
  task_->Act(ToRequestList(action), result.GetCallback());

  ASSERT_TRUE(result.Wait());
  const auto& action_results = result.Get();
  ASSERT_EQ(action_results.size(), 1u);
  EXPECT_FALSE(action_results[0].tool_result.Ok());
  ASSERT_TRUE(action_results[0].tool_result.deprecated_action_result());
  EXPECT_EQ(action_results[0].tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(action_results[0].tool_result.deprecated_action_result()->message,
            "No matching tab");
  ASSERT_TRUE(action_results[0].tool_result.error().has_value());
  EXPECT_EQ(action_results[0].tool_result.error()->code,
            mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(action_results[0].tool_result.error()->message, "No matching tab");
}

// `DidToolValidation` runs after browser-side validation and posts its
// continuation before pre-tool UI and invocation run.
TEST_F(ExecutionEngineTest, DidToolValidationRunsBeforeTool) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  fake_chrome_render_frame_.OverrideBinder(main_rfh());
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();

  int pre_tool_count = 0;
  ON_CALL(*mock_ui_event_dispatcher_, OnPreTool)
      .WillByDefault([&](const ToolRequest&,
                         ui::UiEventDispatcher::UiCompleteCallback callback) {
        ++pre_tool_count;
        std::move(callback).Run(MakeOkResult());
      });

  int invoke_count = 0;
  fake_chrome_render_frame_.SetNextToolHook(
      base::BindLambdaForTesting([&] { ++invoke_count; }));
  EXPECT_CALL(
      mock_actor_task_delegate_,
      DidToolValidation(task_->id(),
                        Property(&ToolRequest::JournalEvent, Eq("Click")), _))
      .WillOnce([&](TaskId, const ToolRequest&,
                    ActorTaskDelegate::ToolValidationCallback callback) {
        EXPECT_EQ(pre_tool_count, 0);
        EXPECT_EQ(invoke_count, 0);
        std::move(callback).Run(MakeOkResult());
        // The continuation is posted rather than run synchronously.
        EXPECT_EQ(pre_tool_count, 0);
        EXPECT_EQ(invoke_count, 0);
      });

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(action)), result.GetCallback());
  ASSERT_TRUE(result.Wait());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].tool_result.Ok());
  EXPECT_EQ(pre_tool_count, 1);
  EXPECT_EQ(invoke_count, 1);
}

// A non-OK result from `DidToolValidation` cancels the validated tool and fails
// the action without running pre-tool UI or invocation.
TEST_F(ExecutionEngineTest, RejectedToolValidationSkipsTool) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  fake_chrome_render_frame_.OverrideBinder(main_rfh());
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();

  int invoke_count = 0;
  fake_chrome_render_frame_.SetNextToolHook(
      base::BindLambdaForTesting([&] { ++invoke_count; }));
  EXPECT_CALL(*mock_ui_event_dispatcher_, OnPreTool).Times(0);
  EXPECT_CALL(mock_actor_task_delegate_, DidToolValidation)
      .WillOnce(base::test::RunOnceCallback<2>(
          MakeResult(mojom::ActionResultCode::kActionsCancelled)))
      .WillOnce(base::test::RunOnceCallback<2>(MakeOkResult()));

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(action)), result.GetCallback());
  ASSERT_TRUE(result.Wait());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kActionsCancelled);
  EXPECT_EQ(invoke_count, 0);

  // `Cancel()` released the active tool, so the next action on the task runs.
  testing::Mock::VerifyAndClearExpectations(mock_ui_event_dispatcher_);
  fake_chrome_render_frame_.SetNextToolHook(
      base::BindLambdaForTesting([&] { ++invoke_count; }));
  ActResultFuture next_result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             next_result.GetCallback());
  ASSERT_TRUE(next_result.Wait());
  ASSERT_EQ(next_result.Get().size(), 1u);
  EXPECT_TRUE(next_result.Get()[0].tool_result.Ok());
  EXPECT_EQ(invoke_count, 1);
}

// Stopping the task while `DidToolValidation` is pending fails the action, and
// a late answer does not invoke the tool.
TEST_F(ExecutionEngineTest, StopWhileToolValidationPendingDropsAnswer) {
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  fake_chrome_render_frame_.OverrideBinder(main_rfh());

  int invoke_count = 0;
  fake_chrome_render_frame_.SetNextToolHook(
      base::BindLambdaForTesting([&] { ++invoke_count; }));
  ActorTaskDelegate::ToolValidationCallback held_callback;
  EXPECT_CALL(mock_actor_task_delegate_, DidToolValidation)
      .WillOnce([&](TaskId, const ToolRequest&,
                    ActorTaskDelegate::ToolValidationCallback callback) {
        held_callback = std::move(callback);
      });

  ActResultFuture result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             result.GetCallback());
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(held_callback);
  EXPECT_FALSE(result.IsReady());

  task_->Stop(kStoppedByUser);
  ASSERT_TRUE(result.Wait());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_FALSE(result.Get()[0].tool_result.Ok());

  std::move(held_callback).Run(MakeOkResult());
  task_environment()->RunUntilIdle();
  EXPECT_EQ(invoke_count, 0);
}

// A task without an `ActorTaskDelegate` posts its validation continuation and
// invokes the tool.
TEST_F(ExecutionEngineTest, NoDelegateToolValidationRunsTool) {
  MockPolicyChecker no_enterprise_checker(
      EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
  std::unique_ptr<ui::UiEventDispatcher> ui_event_dispatcher =
      ui::NewMockUiEventDispatcher();
  auto* dispatcher =
      static_cast<ui::MockUiEventDispatcher*>(ui_event_dispatcher.get());
  int pre_tool_count = 0;
  ON_CALL(*dispatcher, OnPreTool)
      .WillByDefault([&](const ToolRequest&,
                         ui::UiEventDispatcher::UiCompleteCallback callback) {
        ++pre_tool_count;
        std::move(callback).Run(MakeOkResult());
      });
  ON_CALL(*dispatcher, OnPostTool)
      .WillByDefault(UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
          MakeOkResult, /*requires_page_stabilization=*/true)));
  ON_CALL(*dispatcher, OnActorTaskAsyncChange)
      .WillByDefault(UiEventDispatcherCallback<
                     ui::UiEventDispatcher::ActorTaskAsyncChange>(
          base::BindRepeating(MakeOkResult,
                              /*requires_page_stabilization=*/true)));

  std::unique_ptr<ActorTask> task_without_delegate =
      ActorTask::CreateForTesting(*ActorKeyedService::Get(profile()), TaskId(2),
                                  std::move(ui_event_dispatcher),
                                  TestTaskSourceInfo(), &no_enterprise_checker,
                                  ActorTaskOptions());

  std::unique_ptr<ToolRequest> action =
      std::make_unique<FakeToolRequest>(ToolResult(TestToolData(42)));
  ActResultFuture result;
  task_without_delegate->Act(ToRequestList(action), result.GetCallback());
  ASSERT_TRUE(result.Wait());
  ASSERT_EQ(result.Get().size(), 1u);
  EXPECT_TRUE(result.Get()[0].tool_result.Ok());
  EXPECT_EQ(pre_tool_count, 1);

  task_without_delegate->Stop(kTaskComplete);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ExecutionEngineStopReasonParamTest,
    testing::Values(std::make_tuple(kStoppedByUser, "Cancelled"),
                    std::make_tuple(kTaskComplete, "Completed"),
                    std::make_tuple(kModelError, "ModelError"),
                    std::make_tuple(kChromeFailure, "ChromeFailure"),
                    std::make_tuple(kTabDetached, "TabDetached"),
                    std::make_tuple(kShutdown, "Shutdown"),
                    std::make_tuple(kUserStartedNewChat, "NewChat"),
                    std::make_tuple(kUserLoadedPreviousChat, "PreviousChat")));

class ToolControllerDeferredObservationTest : public ExecutionEngineTest {
 public:
  void SetUp() override {
    ExecutionEngineTest::SetUp();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("http://localhost/"));
    fake_chrome_render_frame_.OverrideBinder(main_rfh());
    fake_chrome_render_frame_.set_bind_page_stability_monitors(true);

    // This suite drives ToolController directly without going through
    // ExecutionEngine::Act(), so its delegate forwards what tools need to the
    // task's engine.
    ExecutionEngine& engine = task_->GetExecutionEngine();
    ON_CALL(tool_delegate_, GetProfile())
        .WillByDefault(testing::ReturnRef(*profile()));
    ON_CALL(tool_delegate_, GetJournal())
        .WillByDefault(testing::ReturnRef(engine.GetJournal()));
    ON_CALL(tool_delegate_, GetEnterprisePolicyChecker())
        .WillByDefault(testing::ReturnRef(engine.GetEnterprisePolicyChecker()));
    tool_controller_ = std::make_unique<ToolController>(*task_, tool_delegate_);
  }

  void TearDown() override {
    tool_controller_.reset();
    ExecutionEngineTest::TearDown();
  }

 protected:
  std::unique_ptr<ClickToolRequest> MakeClickRequest(
      base::TimeDelta start_delay) {
    std::string doc_id =
        *optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
            main_rfh()->GetGlobalFrameToken());
    return std::make_unique<ClickToolRequest>(
        ActorSurfaceHandle::From(GetTab()->GetHandle()),
        PageTarget(DomNode{.node_id = kFakeContentNodeId,
                           .document_identifier = doc_id}),
        mojom::ClickType::kLeft, mojom::ClickCount::kSingle,
        /*requires_opening_web_contents=*/false,
        ObservationDelayController::PageStabilityConfig{.start_delay =
                                                            start_delay});
  }

  // Invokes `request`. If `should_defer` is set, `request` is invoked as part
  // of a bundle that the next request continues if `*should_defer` is true, or
  // otherwise ends with kNonPageTool.
  mojom::ActionResultPtr CreateAndInvoke(
      const ToolRequest& request,
      std::optional<bool> should_defer = std::nullopt) {
    base::test::TestFuture<mojom::ActionResultPtr> created;
    tool_controller_->CreateToolAndValidate(request, created.GetCallback());
    if (mojom::ActionResultPtr res = created.Take(); !IsOk(*res)) {
      return res;
    }
    base::test::TestFuture<ToolResult> invoked;
    std::optional<ToolController::DeferredObservation> deferred_observation;
    if (should_defer.has_value()) {
      deferred_observation.emplace(
          request.GetObservationPageStabilityConfig(),
          base::BindOnce(
              [](bool should_defer)
                  -> std::optional<ActorBundleBoundaryReason> {
                if (should_defer) {
                  return std::nullopt;
                }
                return ActorBundleBoundaryReason::kNonPageTool;
              },
              *should_defer));
    }
    tool_controller_->Invoke(invoked.GetCallback(),
                             std::move(deferred_observation));
    return std::move(invoked.Take().deprecated_action_result());
  }

  const std::vector<base::TimeDelta>& observation_delays() const {
    return fake_chrome_render_frame_.page_stability_monitor()
        .observation_delays();
  }

  testing::NiceMock<MockToolDelegate> tool_delegate_;
  std::unique_ptr<ToolController> tool_controller_;
};

TEST_F(ToolControllerDeferredObservationTest, NextToolReusesDeferredDelayer) {
  auto click1 = MakeClickRequest(base::Seconds(3));
  auto click2 = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  EXPECT_TRUE(tool_controller_->HasPendingObservation());
  EXPECT_THAT(observation_delays(), testing::IsEmpty());

  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click2)));
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 1);
  // Uses the max start_delay across the bundle rather than the final tool's.
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(3)));
}

TEST_F(ToolControllerDeferredObservationTest, SettlePendingObservation) {
  auto click1 = MakeClickRequest(base::Seconds(1));
  auto click2 = MakeClickRequest(base::Seconds(2));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click2, /*should_defer=*/true)));
  ASSERT_TRUE(tool_controller_->HasPendingObservation());

  base::test::TestFuture<void> settled;
  tool_controller_->SettlePendingObservation(settled.GetCallback());
  ASSERT_TRUE(settled.Wait());
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 1);
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(2)));
}

TEST_F(ToolControllerDeferredObservationTest, CancelDropsPendingObservation) {
  auto click = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click, /*should_defer=*/true)));
  tool_controller_->Cancel();
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  task_environment()->RunUntilIdle();
  EXPECT_THAT(observation_delays(), testing::IsEmpty());

  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click, /*should_defer=*/true)));
  bool settled = false;
  tool_controller_->SettlePendingObservation(
      base::BindLambdaForTesting([&]() { settled = true; }));
  tool_controller_->Cancel();
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(settled);
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
}

TEST_F(ToolControllerDeferredObservationTest, WaitsInsteadOfDeferring) {
  base::HistogramTester histograms;
  // A navigation while the tool runs ends the bundle, so the tool waits right
  // away instead of leaving its observation pending.
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    content::NavigationSimulator::CreateRendererInitiated(
        GURL("http://localhost/#foo"), main_rfh())
        ->CommitSameDocument();
  }));
  auto click1 = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(1)));

  histograms.ExpectUniqueSample(
      "Actor.ExecutionEngine.Bundle.BoundaryReason",
      ActorBundleBoundaryReason::kSameDocumentNavigation, 1);

  // So does the next request not continuing the bundle (e.g. a non-page tool,
  // a follow-up or a different document).
  auto click2 = MakeClickRequest(base::Seconds(2));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click2, /*should_defer=*/false)));
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(1), base::Seconds(2)));
  histograms.ExpectBucketCount("Actor.ExecutionEngine.Bundle.BoundaryReason",
                               ActorBundleBoundaryReason::kNonPageTool, 1);
}

TEST_F(ToolControllerDeferredObservationTest, FailedToolHandling) {
  base::HistogramTester histograms;
  auto click1 = MakeClickRequest(base::Seconds(1));
  auto click2 = MakeClickRequest(base::Seconds(2));
  fake_chrome_render_frame_.FailNextTool(
      mojom::ActionResultCode::kNotImplemented);
  EXPECT_EQ(CreateAndInvoke(*click1, /*should_defer=*/true)->code,
            mojom::ActionResultCode::kNotImplemented);
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_THAT(observation_delays(), testing::IsEmpty());

  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  fake_chrome_render_frame_.FailNextTool(
      mojom::ActionResultCode::kNotImplemented);
  EXPECT_EQ(CreateAndInvoke(*click2)->code,
            mojom::ActionResultCode::kNotImplemented);
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(2)));
  // ExecutionEngine records failures as kEarlyTermination.
  histograms.ExpectTotalCount("Actor.ExecutionEngine.Bundle.BoundaryReason", 0);
}

TEST_F(ToolControllerDeferredObservationTest,
       CreateToolFailurePreservesPendingObservation) {
  auto click1 = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  ASSERT_TRUE(tool_controller_->HasPendingObservation());

  // A request targeting a closed surface fails synchronously in CreateTool()
  // without consuming the deferred observation.
  ActorSurfaceHandle gone_surface;
  {
    std::unique_ptr<content::WebContents> closed_contents =
        CreateTestWebContents();
    TestTabState closed_tab(closed_contents.get());
    gone_surface = ActorSurfaceHandle::From(closed_tab.tab.GetHandle());
  }
  ASSERT_FALSE(gone_surface.is_null());
  ASSERT_EQ(gone_surface.Get(), nullptr);

  ClickToolRequest invalid_click(gone_surface, PageTarget(gfx::Point(10, 10)),
                                 mojom::ClickType::kLeft,
                                 mojom::ClickCount::kSingle);
  EXPECT_EQ(CreateAndInvoke(invalid_click)->code,
            mojom::ActionResultCode::kTabWentAway);
  EXPECT_TRUE(tool_controller_->HasPendingObservation());

  base::test::TestFuture<void> settled;
  tool_controller_->SettlePendingObservation(settled.GetCallback());
  ASSERT_TRUE(settled.Wait());
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(1)));
}

TEST_F(ToolControllerDeferredObservationTest,
       SettlePendingObservationRestartsOnNavigation) {
  auto click = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click, /*should_defer=*/true)));
  ASSERT_TRUE(tool_controller_->HasPendingObservation());

  // Quit from the task that holds the wait. Waiting for the thread to go idle
  // instead would let mock time fast-forward to the observation timeout.
  base::RunLoop wait_held;
  fake_chrome_render_frame_.page_stability_monitor().HoldNextWait(
      wait_held.QuitClosure());
  base::test::TestFuture<void> settled;
  tool_controller_->SettlePendingObservation(settled.GetCallback());
  wait_held.Run();
  EXPECT_FALSE(settled.IsReady());

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL("http://localhost/next"), main_rfh());
  navigation->ReadyToCommit();
  fake_chrome_render_frame_.OverrideBinder(
      navigation->GetFinalRenderFrameHost());
  navigation->Commit();

  ASSERT_TRUE(settled.Wait());
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 2);
  EXPECT_EQ(observation_delays().size(), 2u);
}

TEST_F(ToolControllerDeferredObservationTest,
       TargetTabClosedDuringToolInvokeClearsPendingObservation) {
  auto click1 = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  ASSERT_TRUE(tool_controller_->HasPendingObservation());

  auto click2 = MakeClickRequest(base::Seconds(2));
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    ClearTabInterface();
    DeleteContents();
  }));
  EXPECT_FALSE(IsOk(*CreateAndInvoke(*click2)));
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
}

TEST_F(ToolControllerDeferredObservationTest,
       ResetsStalePendingObservationOnInvokeAfterNavigation) {
  auto click1 = MakeClickRequest(base::Seconds(1));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click1, /*should_defer=*/true)));
  ASSERT_TRUE(tool_controller_->HasPendingObservation());

  // A cross-document navigation commits between Tool 1 finishing and Tool 2
  // starting `Invoke()`.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/next"));
  fake_chrome_render_frame_.OverrideBinder(main_rfh());

  auto click2 = MakeClickRequest(base::Seconds(2));
  ASSERT_TRUE(IsOk(*CreateAndInvoke(*click2)));
  EXPECT_FALSE(tool_controller_->HasPendingObservation());
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 2);
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(2)));
}

class ExecutionEngineStabilizeOncePerBundleTest : public ExecutionEngineTest {
 public:
  ExecutionEngineStabilizeOncePerBundleTest() {
    bundle_feature_list_.InitAndEnableFeature(kActorStabilizeOncePerBundle);
  }

  void SetUp() override {
    ExecutionEngineTest::SetUp();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("http://localhost/"));
    fake_chrome_render_frame_.OverrideBinder(main_rfh());
    fake_chrome_render_frame_.set_bind_page_stability_monitors(true);
  }

 protected:
  PageTarget MainFrameNodeTarget(int node_id = kFakeContentNodeId) {
    std::string doc_id =
        *optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
            main_rfh()->GetGlobalFrameToken());
    return PageTarget(
        DomNode{.node_id = node_id, .document_identifier = doc_id});
  }

  std::unique_ptr<ToolRequest> MakeBundleClickRequest(
      base::TimeDelta start_delay,
      bool supports_paint_stability = true,
      mojom::ClickType click_type = mojom::ClickType::kLeft,
      bool requires_opening_web_contents = false) {
    return std::make_unique<ClickToolRequest>(
        ActorSurfaceHandle::From(GetTab()->GetHandle()), MainFrameNodeTarget(),
        click_type, mojom::ClickCount::kSingle, requires_opening_web_contents,
        ObservationDelayController::PageStabilityConfig{
            .supports_paint_stability = supports_paint_stability,
            .start_delay = start_delay});
  }

  std::unique_ptr<ToolRequest> MakeBundleSelectRequest(
      std::string_view value = "opt") {
    return std::make_unique<SelectToolRequest>(
        ActorSurfaceHandle::From(GetTab()->GetHandle()), MainFrameNodeTarget(),
        value);
  }

  const std::vector<base::TimeDelta>& observation_delays() const {
    return fake_chrome_render_frame_.page_stability_monitor()
        .observation_delays();
  }

 private:
  base::test::ScopedFeatureList bundle_feature_list_;
};

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       TotalStabilizationWaitIsRecordedPerTurn) {
  constexpr char kTotalWaitHistogram[] =
      "Actor.ExecutionEngine.Act.TotalStabilizationWait";

  // A turn whose actions don't wait for page stabilization records 0.
  {
    std::unique_ptr<ToolRequest> non_page = std::make_unique<FakeToolRequest>(
        base::BindOnce([](DeprecatedToolCallback callback) {
          std::move(callback).Run(MakeOkResult());
        }),
        base::OnceClosure());
    ActResultFuture result;
    task_->Act(ToRequestList(std::move(non_page)), result.GetCallback());
    ExpectOkResult(result);
    histograms_.ExpectUniqueTimeSample(kTotalWaitHistogram, base::TimeDelta(),
                                       1);
  }

  // A bundle's single combined wait is counted for the whole time it is held.
  base::RunLoop held_loop;
  fake_chrome_render_frame_.page_stability_monitor().HoldNextWait(
      held_loop.QuitClosure());
  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             result.GetCallback());
  held_loop.Run();
  task_environment()->FastForwardBy(base::Seconds(3));
  fake_chrome_render_frame_.page_stability_monitor().ReleaseHeldWait();
  ExpectOkResult(result);
  histograms_.ExpectTotalCount(kTotalWaitHistogram, 2);
  EXPECT_GE(histograms_.GetTotalSum(kTotalWaitHistogram),
            base::Seconds(3).InMilliseconds());
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       WaitsOnceAtEndOfPageActionBundle) {
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(kActorStabilizeOncePerBundle);
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ExpectOkResult(result);
    EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 2);
    EXPECT_THAT(observation_delays(),
                testing::ElementsAre(base::Seconds(1), base::Seconds(2)));
    histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 2);
    histograms_.ExpectTotalCount(
        "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait", 0);
  }

  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2)),
                           MakeBundleClickRequest(base::Seconds(3))),
             result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 3);
  EXPECT_THAT(fake_chrome_render_frame_.monitor_paint_stability_flags(),
              testing::ElementsAre(true, true, true));
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(1), base::Seconds(2),
                                   base::Seconds(3)));
  // Click1 and Click2 defer and aren't recorded; Click3 runs the shared wait
  // and is recorded (on top of the 2 samples from the disabled run).
  histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 3);
  histograms_.ExpectUniqueSample(
      "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait",
      std::to_underlying(mojom::ActionResultCode::kOk), 2);
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       PaintStabilityRequiresAllActionsInBundleToSupportIt) {
  ActResultFuture click_then_select;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleSelectRequest()),
             click_then_select.GetCallback());
  ExpectOkResult(click_then_select);

  ActResultFuture select_then_click;
  task_->Act(ToRequestList(MakeBundleSelectRequest(),
                           MakeBundleClickRequest(base::Seconds(2))),
             select_then_click.GetCallback());
  ExpectOkResult(select_then_click);

  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 2);
  EXPECT_THAT(fake_chrome_render_frame_.monitor_paint_stability_flags(),
              testing::ElementsAre(false, false));
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(1), base::Seconds(2)));
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       NonPageFollowupAndTabBoundariesSettleBeforeSplittingBundle) {
  std::vector<base::TimeDelta> delays_at_non_page;
  std::unique_ptr<ToolRequest> non_page = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&](DeprecatedToolCallback cb) {
        delays_at_non_page = observation_delays();
        std::move(cb).Run(MakeOkResult());
      }),
      base::DoNothing(), ActorSurfaceHandle::From(GetTab()->GetHandle()));
  ActResultFuture res1;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2)),
                           std::move(non_page),
                           MakeBundleClickRequest(base::Seconds(3)),
                           MakeBundleClickRequest(base::Seconds(4))),
             res1.GetCallback());
  ExpectOkResult(res1);
  EXPECT_THAT(delays_at_non_page, testing::ElementsAre(base::Seconds(2)));
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(2), base::Seconds(4)));
  // Click1 and Click3 defer and aren't recorded; Click2 and Click4 run the
  // shared waits and are recorded.
  histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.FakeTool", 1);
  histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 2);

  // A bundled PageToolRequest that enqueues a follow-up waits right away, and
  // the follow-up also never defers its wait even if the next request is a
  // page action on the same document.
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    task_->GetExecutionEngine().EnqueueFollowupAction(
        MakeBundleClickRequest(base::Seconds(5)));
  }));
  ActResultFuture res2;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             res2.GetCallback());
  ExpectOkResult(res2);
  EXPECT_THAT(
      observation_delays(),
      testing::ElementsAre(base::Seconds(2), base::Seconds(4), base::Seconds(1),
                           base::Seconds(5), base::Seconds(2)));
  // Click1, the follow-up, and Click2 all run standalone and are recorded.
  histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 5);

  // Switching tabs mid-sequence settles the first tab's bundle before acting on
  // the second tab.
  std::unique_ptr<content::WebContents> second_contents =
      CreateTestWebContents();
  TestTabState second_tab(second_contents.get());
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      second_contents.get(), GURL("http://localhost/other"));
  fake_chrome_render_frame_.OverrideBinder(
      second_contents->GetPrimaryMainFrame());
  std::string second_doc_id =
      *optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
          second_contents->GetPrimaryMainFrame()->GetGlobalFrameToken());
  std::unique_ptr<ToolRequest> second_tab_click =
      std::make_unique<ClickToolRequest>(
          ActorSurfaceHandle::From(second_tab.tab.GetHandle()),
          PageTarget(DomNode{.node_id = kFakeContentNodeId,
                             .document_identifier = second_doc_id}),
          mojom::ClickType::kLeft, mojom::ClickCount::kSingle,
          /*requires_opening_web_contents=*/false,
          ObservationDelayController::PageStabilityConfig{
              .supports_paint_stability = true,
              .start_delay = base::Seconds(6)});
  ActResultFuture res3;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2)),
                           std::move(second_tab_click)),
             res3.GetCallback());
  ExpectOkResult(res3);
  EXPECT_THAT(
      observation_delays(),
      testing::ElementsAre(base::Seconds(2), base::Seconds(4), base::Seconds(1),
                           base::Seconds(5), base::Seconds(2), base::Seconds(2),
                           base::Seconds(6)));
  // In res3, Click1 defers and isn't recorded; Click2 runs the shared wait and
  // second_tab_click runs standalone on the other tab, so both are recorded.
  histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 7);
  // Click2 ends the bundle because second_tab_click acts on another tab.
  histograms_.ExpectBucketCount("Actor.ExecutionEngine.Bundle.BoundaryReason",
                                ActorBundleBoundaryReason::kTabOrFrameChange,
                                1);
  task_->Stop(kTaskComplete);
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       NavigationMidBundleAndBoundaryParam) {
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    content::NavigationSimulator::CreateRendererInitiated(
        GURL("http://localhost/#section"), main_rfh())
        ->CommitSameDocument();
  }));
  ActResultFuture res1;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             res1.GetCallback());
  ExpectOkResult(res1);
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 2);
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(1), base::Seconds(2)));

  base::test::ScopedFeatureList params;
  params.InitAndEnableFeatureWithParameters(
      kActorStabilizeOncePerBundle,
      {{kActorBundleSameDocumentNavigationIsBoundary.name, "false"}});
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    content::NavigationSimulator::CreateRendererInitiated(
        GURL("http://localhost/#step2"), main_rfh())
        ->CommitSameDocument();
  }));
  ActResultFuture res2;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(3)),
                           MakeBundleClickRequest(base::Seconds(4))),
             res2.GetCallback());
  ExpectOkResult(res2);
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 3);
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(1), base::Seconds(2),
                                   base::Seconds(4)));
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       NoOpLastActionStillWaitsForEarlierDeferredActions) {
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    fake_chrome_render_frame_.SetNextToolResult(
        MakeOkResult(/*requires_page_stabilization=*/false));
  }));
  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 1);
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(2)));
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       EarlyTerminationSettlesOrPauseCancelsPendingObservation) {
  // Action 2 fails mid-bundle: action 1's pending wait settles and action 3
  // never runs.
  ActResultFuture toctou_res;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(
                               base::Seconds(2),
                               /*supports_paint_stability=*/true,
                               mojom::ClickType::kLeftOnOccludedTarget),
                           MakeBundleClickRequest(base::Seconds(3))),
             toctou_res.GetCallback());
  ASSERT_EQ(toctou_res.Get().size(), 2u);
  EXPECT_TRUE(toctou_res.Get()[0].tool_result.Ok());
  EXPECT_FALSE(toctou_res.Get()[1].tool_result.Ok());
  EXPECT_EQ(fake_chrome_render_frame_.page_stability_monitor_count(), 1);
  EXPECT_THAT(observation_delays(), testing::ElementsAre(base::Seconds(1)));
  histograms_.ExpectUniqueSample(
      "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait",
      std::to_underlying(
          toctou_res.Get()[1].tool_result.deprecated_action_result()->code),
      1);

  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    task_->GetExecutionEngine().FailCurrentTool(
        mojom::ActionResultCode::kLoginNotLoginPage);
  }));
  ActResultFuture ext_res;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(2)),
                           MakeBundleClickRequest(base::Seconds(3))),
             ext_res.GetCallback());
  ExpectErrorResult(ext_res, mojom::ActionResultCode::kLoginNotLoginPage);
  EXPECT_THAT(observation_delays(),
              testing::ElementsAre(base::Seconds(1), base::Seconds(2)));

  base::RunLoop held_loop;
  fake_chrome_render_frame_.page_stability_monitor().HoldNextWait(
      held_loop.QuitClosure());
  ActResultFuture pause_res;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(4)),
                           MakeBundleClickRequest(
                               base::Seconds(5),
                               /*supports_paint_stability=*/true,
                               mojom::ClickType::kLeftOnOccludedTarget,
                               /*requires_opening_web_contents=*/true)),
             pause_res.GetCallback());
  held_loop.Run();
  EXPECT_FALSE(task_->GetExecutionEngine().TabsCanOpenNewWebContents());
  task_->Pause(/*from_actor=*/false);
  ExpectErrorResult(pause_res, mojom::ActionResultCode::kTaskPaused);
  // The second action's own failure is recorded when it is reported, not the
  // pause that happens later while the bundle's wait is settling.
  histograms_.ExpectUniqueSample(
      "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait",
      std::to_underlying(
          toctou_res.Get()[1].tool_result.deprecated_action_result()->code),
      2);
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       StandaloneSkipDelayAndEarlySettlePageStabilizationMetrics) {
  // A standalone page action records PageStabilization.
  {
    ActResultFuture res;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1))),
               res.GetCallback());
    ExpectOkResult(res);
    histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 1);
    histograms_.ExpectTotalCount(
        "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait", 0);
  }

  // Page actions with skip-observation-delay do not form a coalesced run and
  // record PageStabilization.
  {
    auto skip1 = MakeBundleClickRequest(base::Seconds(1));
    skip1->SetSkipObservationDelay(true);
    auto skip2 = MakeBundleClickRequest(base::Seconds(2));
    skip2->SetSkipObservationDelay(true);
    ActResultFuture res;
    task_->Act(ToRequestList(std::move(skip1), std::move(skip2)),
               res.GetCallback());
    ExpectOkResult(res);
    histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 3);
    histograms_.ExpectTotalCount(
        "Actor.ExecutionEngine.Action.ResultCode.AfterSkippedWait", 0);
  }

  // Navigation during Click1 makes it wait for its own observation instead of
  // deferring it, and Click2 starts a new coalesced run with Click3. Click2
  // defers and isn't recorded; Click1 and Click3 run waits and are recorded.
  {
    fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
      content::NavigationSimulator::CreateRendererInitiated(
          GURL("http://localhost/#section"), main_rfh())
          ->CommitSameDocument();
    }));
    ActResultFuture res;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2)),
                             MakeBundleClickRequest(base::Seconds(3))),
               res.GetCallback());
    ExpectOkResult(res);
    histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 5);
  }

  // A bundled action followed by a skip-observation-delay action does not defer
  // its wait.
  {
    auto skip = MakeBundleClickRequest(base::Seconds(2));
    skip->SetSkipObservationDelay(true);
    ActResultFuture res;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(4)),
                             std::move(skip)),
               res.GetCallback());
    ExpectOkResult(res);
    EXPECT_EQ(observation_delays().back(), base::Seconds(4));
    histograms_.ExpectTotalCount("Actor.Tools.PageStabilization.Click", 7);
  }
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       ActionCountAndSkippedWaitsMetrics) {
  // With the flag disabled, ActionCount is still recorded as a baseline but
  // SkippedWaits isn't.
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(kActorStabilizeOncePerBundle);
    base::HistogramTester histograms;
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Act.ActionCount", 2,
                                  1);
    histograms.ExpectTotalCount("Actor.ExecutionEngine.Bundle.SkippedWaits", 0);
  }

  // A bundle of 3 page actions skips the waits of the first 2.
  {
    base::HistogramTester histograms;
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2)),
                             MakeBundleClickRequest(base::Seconds(3))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Act.ActionCount", 3,
                                  1);
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Bundle.SkippedWaits",
                                  2, 1);
  }

  // ActionCount includes enqueued follow-ups. The action enqueuing a follow-up
  // and the follow-up itself don't defer their waits, so none are skipped.
  {
    base::HistogramTester histograms;
    fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
      task_->GetExecutionEngine().EnqueueFollowupAction(
          MakeBundleClickRequest(base::Seconds(3)));
    }));
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Act.ActionCount", 3,
                                  1);
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Bundle.SkippedWaits",
                                  0, 1);
  }

  // When action 2 fails, ActionCount still records the planned length, and the
  // failed action doesn't count as a skipped wait.
  {
    base::HistogramTester histograms;
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(
                                 base::Seconds(2),
                                 /*supports_paint_stability=*/true,
                                 mojom::ClickType::kLeftOnOccludedTarget),
                             MakeBundleClickRequest(base::Seconds(3))),
               result.GetCallback());
    ASSERT_EQ(result.Get().size(), 2u);
    EXPECT_FALSE(result.Get()[1].tool_result.Ok());
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Act.ActionCount", 3,
                                  1);
    histograms.ExpectUniqueSample("Actor.ExecutionEngine.Bundle.SkippedWaits",
                                  0, 1);
  }
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest, BundleBoundaryReasonMetric) {
  constexpr char kBoundaryReason[] =
      "Actor.ExecutionEngine.Bundle.BoundaryReason";
  // A bundle running through the end of the Act() call has no boundary.
  {
    base::HistogramTester histograms;
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2)),
                             MakeBundleClickRequest(base::Seconds(3))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectTotalCount(kBoundaryReason, 0);
  }

  // The next request is a non-page tool.
  {
    base::HistogramTester histograms;
    std::unique_ptr<ToolRequest> non_page = std::make_unique<FakeToolRequest>(
        base::BindOnce([](DeprecatedToolCallback cb) {
          std::move(cb).Run(MakeOkResult());
        }),
        base::DoNothing(), ActorSurfaceHandle::From(GetTab()->GetHandle()));
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2)),
                             std::move(non_page),
                             MakeBundleClickRequest(base::Seconds(3))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample(kBoundaryReason,
                                  ActorBundleBoundaryReason::kNonPageTool, 1);
  }

  // The next request is a follow-up.
  {
    base::HistogramTester histograms;
    fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
      task_->GetExecutionEngine().EnqueueFollowupAction(
          MakeBundleClickRequest(base::Seconds(3)));
    }));
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample(
        kBoundaryReason, ActorBundleBoundaryReason::kFollowupAction, 1);
  }

  // The next request skips the observation delay.
  {
    base::HistogramTester histograms;
    std::unique_ptr<ToolRequest> skip =
        MakeBundleClickRequest(base::Seconds(2));
    skip->SetSkipObservationDelay(true);
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             std::move(skip)),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample(
        kBoundaryReason, ActorBundleBoundaryReason::kSkipObservationDelay, 1);
  }

  // The page navigated within the document.
  {
    base::HistogramTester histograms;
    fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
      content::NavigationSimulator::CreateRendererInitiated(
          GURL("http://localhost/#section"), main_rfh())
          ->CommitSameDocument();
    }));
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ExpectOkResult(result);
    histograms.ExpectUniqueSample(
        kBoundaryReason, ActorBundleBoundaryReason::kSameDocumentNavigation, 1);
  }

  // An action that started with a deferred wait pending fails.
  {
    base::HistogramTester histograms;
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(
                                 base::Seconds(2),
                                 /*supports_paint_stability=*/true,
                                 mojom::ClickType::kLeftOnOccludedTarget),
                             MakeBundleClickRequest(base::Seconds(3))),
               result.GetCallback());
    ASSERT_EQ(result.Get().size(), 2u);
    EXPECT_FALSE(result.Get()[1].tool_result.Ok());
    histograms.ExpectUniqueSample(
        kBoundaryReason, ActorBundleBoundaryReason::kEarlyTermination, 1);
  }
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       BundleBoundaryReasonMetricOnCancel) {
  constexpr char kBoundaryReason[] =
      "Actor.ExecutionEngine.Bundle.BoundaryReason";
  // An action that started with a deferred wait pending is cancelled.
  {
    base::HistogramTester histograms;
    fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
      fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting(
          [&]() { task_->Pause(/*from_actor=*/false); }));
    }));
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ExpectErrorResult(result, mojom::ActionResultCode::kTaskPaused);
    histograms.ExpectUniqueSample(
        kBoundaryReason, ActorBundleBoundaryReason::kEarlyTermination, 1);
  }
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       BundleBoundaryReasonMetricRecordsOnceOnCancelDuringWait) {
  constexpr char kBoundaryReason[] =
      "Actor.ExecutionEngine.Bundle.BoundaryReason";
  // An action that already ended the bundle doesn't also record
  // EarlyTermination if the task is cancelled during the bundle's wait.
  {
    base::HistogramTester histograms;
    std::unique_ptr<ToolRequest> non_page = std::make_unique<FakeToolRequest>(
        base::BindOnce([](DeprecatedToolCallback cb) {
          std::move(cb).Run(MakeOkResult());
        }),
        base::DoNothing(), ActorSurfaceHandle::From(GetTab()->GetHandle()));
    base::RunLoop wait_held;
    fake_chrome_render_frame_.page_stability_monitor().HoldNextWait(
        wait_held.QuitClosure());
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2)),
                             std::move(non_page)),
               result.GetCallback());
    wait_held.Run();
    task_->Pause(/*from_actor=*/false);
    ExpectErrorResult(result, mojom::ActionResultCode::kTaskPaused);
    histograms.ExpectUniqueSample(kBoundaryReason,
                                  ActorBundleBoundaryReason::kNonPageTool, 1);
  }
}

TEST_F(ExecutionEngineStabilizeOncePerBundleTest,
       BundleBoundaryReasonMetricOnCrossDocumentNavigation) {
  constexpr char kBoundaryReason[] =
      "Actor.ExecutionEngine.Bundle.BoundaryReason";
  // The page navigated to another document. This also invalidates the document
  // the next request is checked against, so navigation must be checked first.
  {
    base::HistogramTester histograms;
    fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
      std::unique_ptr<content::NavigationSimulator> navigation =
          content::NavigationSimulator::CreateRendererInitiated(
              GURL("http://localhost/next"), main_rfh());
      navigation->ReadyToCommit();
      fake_chrome_render_frame_.OverrideBinder(
          navigation->GetFinalRenderFrameHost());
      navigation->Commit();
    }));
    ActResultFuture result;
    task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                             MakeBundleClickRequest(base::Seconds(2))),
               result.GetCallback());
    ASSERT_TRUE(result.Wait());
    histograms.ExpectUniqueSample(
        kBoundaryReason, ActorBundleBoundaryReason::kCrossDocumentNavigation,
        1);
  }
}

class ExecutionEngineInterActionDelayTest
    : public ExecutionEngineStabilizeOncePerBundleTest {
 public:
  ExecutionEngineInterActionDelayTest() {
    delay_feature_list_.InitAndEnableFeatureWithParameters(
        kActorStabilizeOncePerBundle,
        {{kActorBundleInterActionDelay.name, "50ms"}});
  }

 private:
  base::test::ScopedFeatureList delay_feature_list_;
};

TEST_F(ExecutionEngineInterActionDelayTest, DelaysBetweenBundledActions) {
  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2)),
                           MakeBundleClickRequest(base::Seconds(3))),
             result.GetCallback());
  task_environment()->FastForwardBy(base::Milliseconds(49));
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 1);

  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 2);
  task_environment()->FastForwardBy(base::Milliseconds(49));
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 2);
  EXPECT_FALSE(result.IsReady());

  // No delay follows the final action.
  task_environment()->FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 3);
  EXPECT_TRUE(result.IsReady());
  ExpectOkResult(result);
}

TEST_F(ExecutionEngineInterActionDelayTest, SkipsDelayAtNavigationBoundary) {
  fake_chrome_render_frame_.SetNextToolHook(base::BindLambdaForTesting([&]() {
    content::NavigationSimulator::CreateRendererInitiated(
        GURL("http://localhost/#nav"), main_rfh())
        ->CommitSameDocument();
  }));
  const base::TimeTicks start = task_environment()->NowTicks();
  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             result.GetCallback());
  ExpectOkResult(result);
  EXPECT_EQ(task_environment()->NowTicks(), start);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 2);
}

TEST_F(ExecutionEngineInterActionDelayTest, PauseCancelsPendingDelay) {
  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             result.GetCallback());
  task_environment()->FastForwardBy(base::Milliseconds(10));
  ASSERT_EQ(fake_chrome_render_frame_.executed_tool_count(), 1);

  task_->Pause(/*from_actor=*/false);
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskPaused);
  task_environment()->FastForwardBy(base::Milliseconds(50));
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 1);
}

TEST_F(ExecutionEngineInterActionDelayTest,
       InterruptHoldsNextActionUntilUninterrupted) {
  ActResultFuture result;
  task_->Act(ToRequestList(MakeBundleClickRequest(base::Seconds(1)),
                           MakeBundleClickRequest(base::Seconds(2))),
             result.GetCallback());
  task_environment()->FastForwardBy(base::Milliseconds(10));
  ASSERT_EQ(fake_chrome_render_frame_.executed_tool_count(), 1);

  task_->Interrupt();
  task_environment()->FastForwardBy(base::Milliseconds(50));
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 1);
  EXPECT_FALSE(result.IsReady());

  task_->Uninterrupt(ActorTask::State::kActing);
  ExpectOkResult(result);
  EXPECT_EQ(fake_chrome_render_frame_.executed_tool_count(), 2);
}

class ExecutionEngineNavigationGatingTest : public ExecutionEngineTest {
 public:
  ExecutionEngineNavigationGatingTest() {
    scoped_feature_list_.InitAndEnableFeature(kGlicCrossOriginNavigationGating);
  }
  ~ExecutionEngineNavigationGatingTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ExecutionEngineNavigationGatingTest,
       NavigationGatingMetricsRecordInitiatorOrigin_SameOriginAllowed) {
  const GURL kInitiatorUrl("https://initiator.com/");
  const url::Origin kInitiatorOrigin = url::Origin::Create(kInitiatorUrl);
  const GURL kDestinationUrl("https://destination.com/");

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kDestinationUrl);

  content::MockNavigationHandle navigation_handle(kDestinationUrl, main_rfh());
  navigation_handle.set_initiator_origin(kInitiatorOrigin);

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  task_->GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                                     future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);

  histograms_.ExpectUniqueSample(
      "Actor.NavigationGating.GatingDecision2",
      /*sample=*/ExecutionEngine::GatingDecision::kAllowSameOrigin,
      /*expected_bucket_count=*/1);

  histograms_.ExpectUniqueSample("Actor.NavigationGating.SameOriginSource",
                                 /*sample=*/true, /*expected_bucket_count=*/1);
  histograms_.ExpectUniqueSample("Actor.NavigationGating.SameSiteSource",
                                 /*sample=*/true, /*expected_bucket_count=*/1);
  histograms_.ExpectUniqueSample("Actor.NavigationGating.SameOriginInitiator",
                                 /*sample=*/false, /*expected_bucket_count=*/1);
  histograms_.ExpectUniqueSample("Actor.NavigationGating.SameSiteInitiator",
                                 /*sample=*/false, /*expected_bucket_count=*/1);
}

TEST_F(ExecutionEngineNavigationGatingTest,
       ShouldDeferNavigation_OpaqueSourceWithPrecursor) {
  const GURL kPrecursorUrl("https://example.com/");
  const GURL kDestinationUrl("https://example.com/other");

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kPrecursorUrl);

  // Navigate to a data URL to get an opaque origin with the precursor.
  content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("data:text/html,foo"), main_rfh());

  content::MockNavigationHandle navigation_handle(kDestinationUrl, main_rfh());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  task_->GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                                     future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);

  // Verify that SameOriginSource is true, indicating it used the precursor
  // origin.
  histograms_.ExpectUniqueSample("Actor.NavigationGating.SameOriginSource",
                                 /*sample=*/true, /*expected_bucket_count=*/1);
}

TEST_F(ExecutionEngineNavigationGatingTest,
       ShouldDeferNavigation_ErrorDocumentPreservesPriorNonErrorOrigin) {
  const GURL kInitialUrl("https://a.test/");
  const GURL kErrorDestinationUrl("https://b.test/");

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialUrl);
  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  ASSERT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kInitialUrl));

  // Commit an error document at a different origin; the tracked non-error
  // origin must stay `kInitialUrl`, including across task pause and resume.
  task_->Pause(/*from_actor=*/false);
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), kErrorDestinationUrl, net::ERR_TOO_MANY_REDIRECTS);
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  EXPECT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kInitialUrl));
  task_->Resume();
  EXPECT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kInitialUrl));

  // Navigating back to the prior non-error origin is still allowed as same
  // origin without re-prompting.
  {
    content::MockNavigationHandle same_origin_handle(kInitialUrl, main_rfh());
    base::test::TestFuture<MayActOnUrlBlockReason> future;
    task_->GetExecutionEngine().ShouldNavigationCommit(same_origin_handle,
                                                       future.GetCallback());
    EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);
    histograms_.ExpectBucketCount(
        "Actor.NavigationGating.GatingDecision2",
        ExecutionEngine::GatingDecision::kAllowSameOrigin, 1);
  }

  // Reloading the failed destination must not be treated as same-origin.
  {
    EXPECT_CALL(mock_actor_task_delegate_,
                RequestToConfirmNavigation(
                    _, url::Origin::Create(kErrorDestinationUrl), _))
        .WillOnce(base::test::RunOnceCallback<2>(
            webui::mojom::NavigationConfirmationResponse::New(
                webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                    false))));
    content::MockNavigationHandle cross_origin_handle(kErrorDestinationUrl,
                                                      main_rfh());
    base::test::TestFuture<MayActOnUrlBlockReason> future;
    task_->GetExecutionEngine().ShouldNavigationCommit(cross_origin_handle,
                                                       future.GetCallback());
    EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kOptimizationGuideBlock);
    histograms_.ExpectBucketCount(
        "Actor.NavigationGating.GatingDecision2",
        ExecutionEngine::GatingDecision::kNeedsAsyncCheck, 1);
    histograms_.ExpectBucketCount("Actor.NavigationGating.SameOriginSource",
                                  false, 1);
  }
}

TEST_F(ExecutionEngineNavigationGatingTest,
       ShouldDeferNavigation_ErrorDocumentPreservesOriginAcrossPausedDiscard) {
  const GURL kInitialUrl("https://a.test/");
  const GURL kPausedNavUrl("https://c.test/");
  const GURL kErrorDestinationUrl("https://b.test/");

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialUrl);
  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  ASSERT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kInitialUrl));

  // Pause the task, then simulate a discard that replaces the tab's
  // WebContents. Observation must follow the replacement WebContents.
  task_->Pause(/*from_actor=*/false);
  std::unique_ptr<content::WebContents> replacement_contents =
      CreateTestWebContents();
  content::WebContents* raw_replacement = replacement_contents.get();
  web_contents()->AboutToBeDiscarded(raw_replacement);
  ON_CALL(*GetTab(), GetContents)
      .WillByDefault(testing::Return(raw_replacement));
  SetContents(std::move(replacement_contents));

  EXPECT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kInitialUrl));

  // Immediately after a legacy desktop discard, the replacement WebContents is
  // an uncommitted empty document. `ShouldNavigationCommit()` must still use
  // the preserved pre-discard non-error origin (`kInitialUrl`).
  ASSERT_FALSE(main_rfh()->IsErrorDocument());
  ASSERT_TRUE(main_rfh()->GetLastCommittedURL().is_empty());
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  {
    content::MockNavigationHandle same_origin_handle(kInitialUrl, main_rfh());
    base::test::TestFuture<MayActOnUrlBlockReason> future;
    task_->GetExecutionEngine().ShouldNavigationCommit(same_origin_handle,
                                                       future.GetCallback());
    EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);
    histograms_.ExpectBucketCount(
        "Actor.NavigationGating.GatingDecision2",
        ExecutionEngine::GatingDecision::kAllowSameOrigin, 1);
    histograms_.ExpectBucketCount("Actor.NavigationGating.SameOriginSource",
                                  true, 1);
  }
  {
    EXPECT_CALL(mock_actor_task_delegate_,
                RequestToConfirmNavigation(
                    _, url::Origin::Create(kErrorDestinationUrl), _))
        .WillOnce(base::test::RunOnceCallback<2>(
            webui::mojom::NavigationConfirmationResponse::New(
                webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                    false))));
    content::MockNavigationHandle cross_origin_handle(kErrorDestinationUrl,
                                                      main_rfh());
    base::test::TestFuture<MayActOnUrlBlockReason> future;
    task_->GetExecutionEngine().ShouldNavigationCommit(cross_origin_handle,
                                                       future.GetCallback());
    EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kOptimizationGuideBlock);
    histograms_.ExpectBucketCount(
        "Actor.NavigationGating.GatingDecision2",
        ExecutionEngine::GatingDecision::kNeedsAsyncCheck, 1);
    histograms_.ExpectBucketCount("Actor.NavigationGating.SameOriginSource",
                                  false, 1);
  }

  // A non-error navigation on the replacement WebContents while paused updates
  // the tracked origin, and a subsequent error document does not overwrite it.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kPausedNavUrl);
  EXPECT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kPausedNavUrl));

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), kErrorDestinationUrl, net::ERR_TOO_MANY_REDIRECTS);
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  EXPECT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kPausedNavUrl));

  // Resuming while sitting on the error document keeps the tracked non-error
  // origin intact.
  task_->Resume();
  EXPECT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents()),
            url::Origin::Create(kPausedNavUrl));
}

TEST_F(ExecutionEngineNavigationGatingTest,
       ShouldDeferNavigation_OpaquePrecursorPreservedAcrossErrorDocument) {
  const GURL kPrecursorUrl("https://a.test/");
  const GURL kErrorDestinationUrl("https://b.test/");

  // Commit a non-error CSP-sandboxed document on `kPrecursorUrl` so the frame
  // has an opaque origin carrying `kPrecursorUrl` as its precursor, then fail a
  // cross-origin navigation to commit an error document.
  {
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        kPrecursorUrl, web_contents());
    auto response_headers =
        base::MakeRefCounted<net::HttpResponseHeaders>("HTTP/1.1 200 OK");
    response_headers->SetHeader("Content-Security-Policy", "sandbox");
    navigation->SetResponseHeaders(response_headers);
    navigation->Commit();
  }
  ASSERT_FALSE(main_rfh()->IsErrorDocument());
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  ASSERT_EQ(main_rfh()
                ->GetLastCommittedOrigin()
                .GetTupleOrPrecursorTupleIfOpaque()
                .GetURL(),
            kPrecursorUrl);

  task_->AddActorSurface(ActorSurfaceHandle::From(GetTab()->GetHandle()),
                         /*stop_task_on_detach=*/true, base::DoNothing());
  ASSERT_TRUE(task_->GetLastCommittedNonErrorOrigin(web_contents()).opaque());
  ASSERT_EQ(task_->GetLastCommittedNonErrorOrigin(web_contents())
                .GetTupleOrPrecursorTupleIfOpaque()
                .GetURL(),
            kPrecursorUrl);

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), kErrorDestinationUrl, net::ERR_CONNECTION_RESET);
  ASSERT_TRUE(main_rfh()->IsErrorDocument());

  // Navigating back to the precursor origin is still allowed as same-origin.
  {
    content::MockNavigationHandle same_origin_handle(kPrecursorUrl, main_rfh());
    base::test::TestFuture<MayActOnUrlBlockReason> future;
    task_->GetExecutionEngine().ShouldNavigationCommit(same_origin_handle,
                                                       future.GetCallback());
    EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);
    histograms_.ExpectBucketCount("Actor.NavigationGating.SameOriginSource",
                                  true, 1);
  }

  // Reloading the failed destination must remain gated.
  {
    EXPECT_CALL(mock_actor_task_delegate_,
                RequestToConfirmNavigation(
                    _, url::Origin::Create(kErrorDestinationUrl), _))
        .WillOnce(base::test::RunOnceCallback<2>(
            webui::mojom::NavigationConfirmationResponse::New(
                webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                    false))));
    content::MockNavigationHandle cross_origin_handle(kErrorDestinationUrl,
                                                      main_rfh());
    base::test::TestFuture<MayActOnUrlBlockReason> future;
    task_->GetExecutionEngine().ShouldNavigationCommit(cross_origin_handle,
                                                       future.GetCallback());
    EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kOptimizationGuideBlock);
    histograms_.ExpectBucketCount("Actor.NavigationGating.SameOriginSource",
                                  false, 1);
  }
}

// Starts a `FakeToolRequest` that triggers `ShouldNavigationCommit` to
// `destination_url`, waits for `RequestToConfirmNavigation` to hold the
// confirmation callback in `*out_confirm_callback` while the tool is still
// running, and then finishes the tool so `ExecutionEngine` defers completion
// on the in-flight navigation confirmation.
void StartDeferredNavigationConfirmationAct(
    base::test::TaskEnvironment& task_environment,
    ActorTask& task,
    MockActorTaskDelegate& mock_delegate,
    ActorSurfaceHandle surface,
    const GURL& destination_url,
    content::MockNavigationHandle& navigation_handle,
    ExecutionEngine::NavigationDecisionCallback nav_callback,
    ActorTaskDelegate::NavigationConfirmationCallback* out_confirm_callback,
    ActResultFuture* out_act_result) {
  EXPECT_CALL(mock_delegate, RequestToConfirmNavigation(
                                 _, url::Origin::Create(destination_url), _))
      .WillOnce([out_confirm_callback](
                    TaskId, const url::Origin&,
                    ActorTaskDelegate::NavigationConfirmationCallback cb) {
        *out_confirm_callback = std::move(cb);
      });

  DeprecatedToolCallback tool_callback;
  auto request = std::make_unique<FakeToolRequest>(
      base::BindLambdaForTesting([&task, &navigation_handle, &tool_callback,
                                  nav_callback = std::move(nav_callback)](
                                     DeprecatedToolCallback callback) mutable {
        task.GetExecutionEngine().ShouldNavigationCommit(
            navigation_handle, std::move(nav_callback));
        tool_callback = std::move(callback);
      }),
      base::DoNothing(), surface);

  task.Act(ToRequestList(std::unique_ptr<ToolRequest>(std::move(request))),
           out_act_result->GetCallback());
  task_environment.RunUntilIdle();
  ASSERT_TRUE(tool_callback);
  ASSERT_TRUE(*out_confirm_callback);

  // Complete the tool while the navigation confirmation is still in flight;
  // `BeginDeferredActionCompletion()` must defer `Act()` completion.
  std::move(tool_callback)
      .Run(MakeOkResult(/*requires_page_stabilization=*/false));
  task_environment.RunUntilIdle();
}

TEST_F(ExecutionEngineNavigationGatingTest,
       NavigationConfirmationDroppedCancelsNavBeforeReleasingCompletion) {
  const GURL kInitialUrl("https://a.test/");
  const GURL kDestinationUrl("https://b.test/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialUrl);
  ActorTaskDelegate::NavigationConfirmationCallback confirm_callback;
  content::MockNavigationHandle cross_origin_handle(kDestinationUrl,
                                                    main_rfh());
  ActResultFuture act_result;
  std::optional<MayActOnUrlBlockReason> nav_block_reason;
  bool act_ready_when_nav_cancelled = true;

  ASSERT_NO_FATAL_FAILURE(StartDeferredNavigationConfirmationAct(
      *task_environment(), *task_, mock_actor_task_delegate_,
      ActorSurfaceHandle::From(GetTab()->GetHandle()), kDestinationUrl,
      cross_origin_handle,
      base::BindLambdaForTesting([&](MayActOnUrlBlockReason reason) {
        nav_block_reason = reason;
        act_ready_when_nav_cancelled = act_result.IsReady();
      }),
      &confirm_callback, &act_result));
  EXPECT_FALSE(act_result.IsReady());
  EXPECT_FALSE(nav_block_reason.has_value());

  // Dropping the confirmation callback without running it must destroy
  // `PendingNavigationConfirmation::callback` (cancelling the pending
  // navigation) before `deferred_completion` releases `Act()`.
  confirm_callback.Reset();
  EXPECT_EQ(nav_block_reason, MayActOnUrlBlockReason::kTaskCancelled);
  EXPECT_FALSE(act_ready_when_nav_cancelled);

  task_environment()->RunUntilIdle();
  ExpectOkResult(act_result);
}

TEST_F(ExecutionEngineNavigationGatingTest,
       NavigationConfirmationDeniedAfterFailCurrentToolPropagatesFailure) {
  const GURL kInitialUrl("https://a.test/");
  const GURL kDestinationUrl("https://b.test/");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             kInitialUrl);
  ActorTaskDelegate::NavigationConfirmationCallback confirm_callback;
  content::MockNavigationHandle cross_origin_handle(kDestinationUrl,
                                                    main_rfh());
  ActResultFuture act_result;
  std::optional<MayActOnUrlBlockReason> nav_block_reason;
  bool act_ready_when_nav_denied = true;

  ASSERT_NO_FATAL_FAILURE(StartDeferredNavigationConfirmationAct(
      *task_environment(), *task_, mock_actor_task_delegate_,
      ActorSurfaceHandle::From(GetTab()->GetHandle()), kDestinationUrl,
      cross_origin_handle,
      base::BindLambdaForTesting([&](MayActOnUrlBlockReason reason) {
        nav_block_reason = reason;
        task_->GetExecutionEngine().FailCurrentTool(
            mojom::ActionResultCode::kUrlBlocked);
        act_ready_when_nav_denied = act_result.IsReady();
      }),
      &confirm_callback, &act_result));
  EXPECT_FALSE(act_result.IsReady());

  std::move(confirm_callback)
      .Run(webui::mojom::NavigationConfirmationResponse::New(
          webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
              false)));
  task_environment()->RunUntilIdle();
  EXPECT_EQ(nav_block_reason, MayActOnUrlBlockReason::kOptimizationGuideBlock);
  EXPECT_FALSE(act_ready_when_nav_denied);
  ExpectErrorResult(act_result, mojom::ActionResultCode::kUrlBlocked);
}

class ExecutionEngineUrlGatingTest : public ChromeRenderViewHostTestHarness {
 public:
  ExecutionEngineUrlGatingTest() = default;
  ~ExecutionEngineUrlGatingTest() override = default;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicActor,
         optimization_guide::features::kOptimizationHints},
        {});

    ChromeRenderViewHostTestHarness::SetUp();
    // See ExecutionEngineTest::SetUp(). CheckUrl() navigates to localhost and
    // IP literals, which also connect synchronously.
    prefetch::SetPreloadPagesState(profile()->GetPrefs(),
                                   prefetch::PreloadPagesState::kNoPreloading);

    mock_optimization_guide_keyed_service_ = static_cast<
        MockOptimizationGuideKeyedService*>(
        OptimizationGuideKeyedServiceFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                profile(),
                base::BindOnce(
                    &ExecutionEngineUrlGatingTest::CreateOptimizationService)));

    // Simulate the component loading, as the implementation checks it, but the
    // actual outcomes are determined by the mock.
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    optimization_guide::OptimizationHintsComponentUpdateListener::GetInstance()
        ->MaybeUpdateHintsComponent(
            {base::Version("123"),
             temp_dir_.GetPath().Append(FILE_PATH_LITERAL("dont_care"))});

    ON_CALL(mock_actor_task_delegate_, RequestToShowUserConfirmationDialog)
        .WillByDefault([](TaskId, const url::Origin&, bool,
                          ActorTaskDelegate::UserConfirmationDialogCallback
                              callback) {
          std::move(callback).Run(
              webui::mojom::UserConfirmationDialogResponse::New(
                  webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                      false)));
        });
  }

  void TearDown() override {
    if (task_) {
      if (!task_->IsCompleted()) {
        task_->Stop(ActorTask::StoppedReason::kTabDetached);
      }
      task_.reset();
    }
    mock_optimization_guide_keyed_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  void SetExpectedOptimizationGuideCall(
      const GURL& url,
      optimization_guide::OptimizationGuideDecision result) {
    EXPECT_CALL(
        *mock_optimization_guide_keyed_service_,
        CanApplyOptimization(
            url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
            testing::An<
                optimization_guide::OptimizationGuideDecisionCallback>()))
        .WillOnce(base::test::RunOnceCallback<2>(
            result, optimization_guide::OptimizationMetadata{}));
  }

  ActorTask& GetTask() {
    GetExecutionEngine();
    CHECK(task_);
    return *task_;
  }

  void CheckUrl(const GURL& url,
                bool expected_allowed,
                EnterprisePolicyChecker::UrlBlockReason enterprise_reason) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               url);

    TestTabState tab_state(web_contents());

    task_policy_checker_.set_reason(enterprise_reason);

    base::AutoReset<bool> no_delay = WaitTool::SetNoDelayForTesting();
    std::unique_ptr<ToolRequest> tool_request = MakeWaitRequest(&tab_state.tab);
    ASSERT_TRUE(tool_request->RequiresUrlCheckInCurrentTab());
    ActResultFuture result;
    GetTask().Act(ToRequestList(tool_request), result.GetCallback());

    // The result should not be provided synchronously.
    EXPECT_FALSE(result.IsReady());
    ASSERT_EQ(result.Get().size(), 1u);
    EXPECT_THAT(result.Get()[0].tool_result.deprecated_action_result()->code,
                Conditional(expected_allowed, mojom::ActionResultCode::kOk,
                            Not(mojom::ActionResultCode::kOk)));
  }

  void CheckUrl(const GURL& url, bool expected_allowed) {
    return CheckUrl(url, expected_allowed,
                    EnterprisePolicyChecker::UrlBlockReason::kNotBlocked);
  }

  raw_ptr<MockOptimizationGuideKeyedService>
      mock_optimization_guide_keyed_service_;

  // Lazily creates a real ActorTask/ExecutionEngine and returns its engine, so
  // that IsAcceptableNavigationDestination tests can exercise the
  // OriginGatingChecker-backed path.
  ExecutionEngine& GetExecutionEngine(
      ExecutionEngine::AllowedSchemes allowed_schemes =
          ExecutionEngine::AllowedSchemes::kRequireHttpsOrHttp) {
    if (!task_) {
      std::unique_ptr<ui::UiEventDispatcher> task_dispatcher =
          ui::NewMockUiEventDispatcher();
      auto* mock =
          static_cast<ui::MockUiEventDispatcher*>(task_dispatcher.get());
      ON_CALL(*mock, OnPreTool)
          .WillByDefault(
              UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
                  MakeOkResult, /*requires_page_stabilization=*/true)));
      ON_CALL(*mock, OnPostTool)
          .WillByDefault(
              UiEventDispatcherCallback<ToolRequest>(base::BindRepeating(
                  MakeOkResult, /*requires_page_stabilization=*/true)));
      ON_CALL(*mock, OnActorTaskAsyncChange)
          .WillByDefault(UiEventDispatcherCallback<
                         ui::UiEventDispatcher::ActorTaskAsyncChange>(
              base::BindRepeating(MakeOkResult,
                                  /*requires_page_stabilization=*/true)));
      ActorTaskOptions options;
      options.delegate = mock_actor_task_delegate_.GetWeakPtr();
      options.allowed_schemes = allowed_schemes;
      task_ = ActorTask::CreateForTesting(*ActorKeyedService::Get(profile()),
                                          TaskId(1), std::move(task_dispatcher),
                                          TestTaskSourceInfo(),
                                          &task_policy_checker_, options);
    }
    return task_->GetExecutionEngine();
  }

  MockActorTaskDelegate& mock_actor_task_delegate() {
    return mock_actor_task_delegate_;
  }

 private:
  static std::unique_ptr<KeyedService> CreateOptimizationService(
      content::BrowserContext* context) {
    return std::make_unique<MockOptimizationGuideKeyedService>();
  }

  std::unique_ptr<ActorTask> task_;
  MockPolicyChecker task_policy_checker_{
      EnterprisePolicyChecker::UrlBlockReason::kNotBlocked};
  testing::NiceMock<MockActorTaskDelegate> mock_actor_task_delegate_;

  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
};

TEST_F(ExecutionEngineUrlGatingTest, LocalhostPromptsForUserConfirmation) {
  const GURL localhost_url("http://localhost/");
  EXPECT_CALL(mock_actor_task_delegate(),
              RequestToShowUserConfirmationDialog(
                  _, url::Origin::Create(localhost_url), _, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));
  CheckUrl(localhost_url, /*expected_allowed=*/true);

  const GURL ipv4_url("http://127.0.0.1/");
  EXPECT_CALL(mock_actor_task_delegate(),
              RequestToShowUserConfirmationDialog(
                  _, url::Origin::Create(ipv4_url), _, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));
  CheckUrl(ipv4_url, /*expected_allowed=*/true);

  const GURL ipv6_url("http://[::1]/");
  EXPECT_CALL(mock_actor_task_delegate(),
              RequestToShowUserConfirmationDialog(
                  _, url::Origin::Create(ipv6_url), _, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));
  CheckUrl(ipv6_url, /*expected_allowed=*/true);
}

TEST_F(ExecutionEngineUrlGatingTest, AllowAboutBlank) {
  CheckUrl(GURL(url::kAboutBlankURL), true);
}

TEST_F(ExecutionEngineUrlGatingTest, BlockIpAddress) {
  CheckUrl(GURL("https://8.8.8.8/"), false);
  CheckUrl(GURL("https://[2001:4860:4860::8888]/"), false);
}

TEST_F(ExecutionEngineUrlGatingTest, BlockNonHTTPScheme) {
  CheckUrl(GURL("file:///my_file"), false);
  CheckUrl(GURL("file://localhost/tmp"), false);
  CheckUrl(GURL(chrome::kChromeUIVersionURL), false);
}

TEST_F(ExecutionEngineUrlGatingTest, BlockBlobAndFilesystemWithHttpsOrigin) {
  const GURL allowed_url("https://c.test/");
  GetExecutionEngine().GetOriginGatingChecker().AllowNavigationTo(
      url::Origin::Create(allowed_url), /*is_user_confirmed=*/true);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             allowed_url);
  base::AutoReset<bool> no_delay = WaitTool::SetNoDelayForTesting();

  for (const GURL& scheme_url :
       {GURL("blob:https://c.test/1234-5678"),
        GURL("filesystem:https://c.test/temporary/file.html")}) {
    content::NavigationSimulator::NavigateAndCommitFromDocument(scheme_url,
                                                                main_rfh());
    TestTabState tab_state(web_contents());
    std::unique_ptr<ToolRequest> tool_request = MakeWaitRequest(&tab_state.tab);
    ActResultFuture result;
    GetTask().Act(ToRequestList(tool_request), result.GetCallback());
    ASSERT_EQ(result.Get().size(), 1u);
    EXPECT_EQ(result.Get()[0].tool_result.deprecated_action_result()->code,
              mojom::ActionResultCode::kActionsBlockedForScheme)
        << scheme_url;

    base::test::TestFuture<MayActOnUrlBlockReason> nav_decision;
    GetExecutionEngine().IsAcceptableNavigationDestination(
        scheme_url, nav_decision.GetCallback());
    EXPECT_EQ(nav_decision.Get(), MayActOnUrlBlockReason::kWrongScheme)
        << scheme_url;
  }
}

TEST_F(ExecutionEngineUrlGatingTest, BlockInsecureHTTP) {
  CheckUrl(GURL("http://a.test/"), false);
}

TEST_F(ExecutionEngineUrlGatingTest, InsecureHTTPAllowedWhenSpecified) {
  base::test::TestFuture<MayActOnUrlBlockReason> allowed;
  GetExecutionEngine().IsAcceptableNavigationDestination(GURL("http://a.test/"),
                                                         allowed.GetCallback());
  EXPECT_EQ(allowed.Get(), MayActOnUrlBlockReason::kAllowed);
}

TEST_F(ExecutionEngineUrlGatingTest, AllowIfNotBlocked) {
  const GURL url("https://c.test/");
  SetExpectedOptimizationGuideCall(
      url, optimization_guide::OptimizationGuideDecision::kTrue);
  CheckUrl(url, true);
}

TEST_F(ExecutionEngineUrlGatingTest, BlockIfInBlocklist) {
  const GURL url("https://c.test/");
  SetExpectedOptimizationGuideCall(
      url, optimization_guide::OptimizationGuideDecision::kFalse);
  CheckUrl(url, false);
}

TEST_F(ExecutionEngineUrlGatingTest, AllowIfNotBlockedForOriginGating) {
  const GURL url("https://c.test/");
  SetExpectedOptimizationGuideCall(
      url, optimization_guide::OptimizationGuideDecision::kTrue);
  base::test::TestFuture<bool> got_may_act;
  EXPECT_THAT(MaybeCheckOptimizationGuideForSensitiveUrl(
                  url, profile(), got_may_act.GetCallback()),
              base::test::HasValue());
  EXPECT_TRUE(got_may_act.Get());
}

TEST_F(ExecutionEngineUrlGatingTest, BlockIfInBlocklistForOriginGating) {
  const GURL url("https://c.test/");
  SetExpectedOptimizationGuideCall(
      url, optimization_guide::OptimizationGuideDecision::kFalse);
  base::test::TestFuture<bool> got_may_act;
  EXPECT_THAT(MaybeCheckOptimizationGuideForSensitiveUrl(
                  url, profile(), got_may_act.GetCallback()),
              base::test::HasValue());
  EXPECT_FALSE(got_may_act.Get());
}

TEST_F(ExecutionEngineUrlGatingTest, AllowedOriginsFromNavigationGating) {
  const GURL url("https://c.test/");

  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(2)
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kFalse,
          optimization_guide::OptimizationMetadata{}))
      .WillOnce(base::test::RunOnceCallback<2>(
          optimization_guide::OptimizationGuideDecision::kTrue,
          optimization_guide::OptimizationMetadata{}));

  CheckUrl(url, false);

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);
    CheckUrl(url, true);
  }
}

TEST_F(ExecutionEngineUrlGatingTest, AllowIfDecisionUnknown) {
  const GURL url("https://c.test/");
  SetExpectedOptimizationGuideCall(
      url, optimization_guide::OptimizationGuideDecision::kUnknown);
  CheckUrl(url, true);
}

TEST_F(ExecutionEngineUrlGatingTest, EnterprisePolicyBlock) {
  const GURL url("https://c.test/");
  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);
  CheckUrl(url, false,
           EnterprisePolicyChecker::UrlBlockReason::kExplicitlyBlocked);
}

TEST_F(ExecutionEngineUrlGatingTest, EnterprisePolicyOrder) {
  const GURL https_blocked_url("https://c.test/");
  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          https_blocked_url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);
  // Enterprise policy overrules the opt guide blocklist for a particular site.
  CheckUrl(https_blocked_url, true,
           EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
  // Enterprise policy can't be used to bypass invariants like supported
  // schemes.
  CheckUrl(GURL("file:///my_file"), false,
           EnterprisePolicyChecker::UrlBlockReason::kExplicitlyAllowed);
}

TEST_F(ExecutionEngineUrlGatingTest,
       IsAcceptableNavigationDestination_AllowedByCache) {
  const GURL url("https://c.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  ExecutionEngine& engine = GetExecutionEngine();
  engine.GetOriginGatingChecker().AllowNavigationTo(url::Origin::Create(url),
                                                    /*is_user_confirmed=*/true);
  base::test::TestFuture<MayActOnUrlBlockReason> allowed;
  engine.IsAcceptableNavigationDestination(url, allowed.GetCallback());
  // Allowed by cache.
  EXPECT_EQ(allowed.Get(), MayActOnUrlBlockReason::kAllowed);
}

TEST_F(ExecutionEngineUrlGatingTest,
       IsAcceptableNavigationDestination_FailsOpen) {
  const GURL url("https://c.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  base::test::TestFuture<MayActOnUrlBlockReason> allowed;
  GetExecutionEngine().IsAcceptableNavigationDestination(url,
                                                         allowed.GetCallback());
  // Not allowed by the cache, but the policy fails open (without consulting
  // the sensitive sites list).
  EXPECT_EQ(allowed.Get(), MayActOnUrlBlockReason::kAllowed);
}

TEST_F(ExecutionEngineUrlGatingTest,
       IsAcceptableNavigationDestination_DefaultRejectsNewTabPage) {
  base::test::TestFuture<MayActOnUrlBlockReason> allowed;
  GetExecutionEngine().IsAcceptableNavigationDestination(
      GURL("chrome://newtab/"), allowed.GetCallback());
  EXPECT_EQ(allowed.Get(), MayActOnUrlBlockReason::kWrongScheme);
}

TEST_F(ExecutionEngineUrlGatingTest,
       IsAcceptableNavigationDestination_TtcAllowsNewTabPage) {
  base::test::TestFuture<MayActOnUrlBlockReason> allowed_ntp;
  GetExecutionEngine(ExecutionEngine::AllowedSchemes::kRequireHttpsOrHttpOrNtp)
      .IsAcceptableNavigationDestination(GURL("chrome://newtab/"),
                                         allowed_ntp.GetCallback());
  EXPECT_EQ(allowed_ntp.Get(), MayActOnUrlBlockReason::kAllowed);

  // Still rejects non-NTP chrome:// URLs.
  base::test::TestFuture<MayActOnUrlBlockReason> allowed_settings;
  GetExecutionEngine(ExecutionEngine::AllowedSchemes::kRequireHttpsOrHttpOrNtp)
      .IsAcceptableNavigationDestination(GURL("chrome://settings/"),
                                         allowed_settings.GetCallback());
  EXPECT_EQ(allowed_settings.Get(), MayActOnUrlBlockReason::kWrongScheme);
}

TEST_F(ExecutionEngineUrlGatingTest,
       SafetyChecksForExecutingTool_AllowedByCache) {
  const GURL url("https://c.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  GetExecutionEngine().GetOriginGatingChecker().AllowNavigationTo(
      url::Origin::Create(url), /*is_user_confirmed=*/true);
  CheckUrl(url, /*expected_allowed=*/true);
}

TEST_F(ExecutionEngineUrlGatingTest, GetTaskPolicyConfig_EmptyByDefault) {
  EXPECT_FALSE(GetExecutionEngine().GetTaskPolicyConfig().has_value());
}

TEST_F(ExecutionEngineUrlGatingTest,
       GetTaskPolicyConfig_ReturnsAssignedConfig) {
  ExecutionEngine& engine = GetExecutionEngine();
  origin_gating::TaskPolicyConfigSlot& slot =
      engine.GetOriginGatingChecker().task_policy_config_slot();
  slot.Assign(origin_gating::TaskPolicyConfig());

  base::optional_ref<const origin_gating::TaskPolicyConfig> config =
      engine.GetTaskPolicyConfig();
  ASSERT_TRUE(config.has_value());
  EXPECT_EQ(config.as_ptr(), &slot.value());
}

TEST_F(ExecutionEngineUrlGatingTest,
       SafetyChecksForExecutingTool_PromptsForSensitiveSite) {
  const GURL url("https://c.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  SetExpectedOptimizationGuideCall(
      url, optimization_guide::OptimizationGuideDecision::kFalse);

  EXPECT_CALL(
      mock_actor_task_delegate(),
      RequestToShowUserConfirmationDialog(_, url::Origin::Create(url),
                                          /*for_blocklisted_origin=*/true, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));

  CheckUrl(url, /*expected_allowed=*/true);

  // Subsequent check for the same origin is allowed via cache without
  // re-prompting.
  EXPECT_CALL(mock_actor_task_delegate(),
              RequestToShowUserConfirmationDialog(_, _, _, _))
      .Times(0);
  CheckUrl(url, /*expected_allowed=*/true);

  // Subsequent check for a same-site subdomain is also allowed via cache
  // without re-prompting.
  const GURL sub_url("https://sub.c.test/");
  CheckUrl(sub_url, /*expected_allowed=*/true);
}

TEST_F(ExecutionEngineUrlGatingTest,
       SafetyChecksForExecutingTool_PromptsForSensitiveSiteFromCommandLine) {
  const GURL url("https://c.test/");
  const GURL sub_url("https://sub.c.test/");
  const GURL other_sub_url("https://sub.d.test/");
  const GURL non_matching_url("https://other.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kActorSensitiveSites, "https://c.test,https://d.test");

  // Matching URL prompts for confirmation without querying Optimization Guide.
  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);

  EXPECT_CALL(
      mock_actor_task_delegate(),
      RequestToShowUserConfirmationDialog(_, url::Origin::Create(url),
                                          /*for_blocklisted_origin=*/true, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));

  CheckUrl(url, /*expected_allowed=*/true);

  // Subsequent check for the same origin is allowed via cache.
  EXPECT_CALL(mock_actor_task_delegate(),
              RequestToShowUserConfirmationDialog(_, _, _, _))
      .Times(0);
  CheckUrl(url, /*expected_allowed=*/true);

  // Same-site subdomain is also allowed via cache without re-prompting.
  CheckUrl(sub_url, /*expected_allowed=*/true);

  // Same-site subdomain of an unconfirmed sensitive site matches SchemefulSite
  // and prompts without Optimization Guide.
  EXPECT_CALL(
      *mock_optimization_guide_keyed_service_,
      CanApplyOptimization(
          other_sub_url, optimization_guide::proto::GLIC_ACTION_PAGE_BLOCK,
          testing::An<optimization_guide::OptimizationGuideDecisionCallback>()))
      .Times(0);
  EXPECT_CALL(
      mock_actor_task_delegate(),
      RequestToShowUserConfirmationDialog(_, url::Origin::Create(other_sub_url),
                                          /*for_blocklisted_origin=*/true, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          webui::mojom::UserConfirmationDialogResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));
  CheckUrl(other_sub_url, /*expected_allowed=*/true);

  // Non-matching URL falls back to Optimization Guide.
  SetExpectedOptimizationGuideCall(
      non_matching_url, optimization_guide::OptimizationGuideDecision::kTrue);
  CheckUrl(non_matching_url, /*expected_allowed=*/true);
}

TEST_F(ExecutionEngineUrlGatingTest,
       ShouldDeferNavigation_CrossOriginNonSensitiveAllowed) {
  const GURL source_url("https://a.test/");
  const GURL destination_url("https://b.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  SetExpectedOptimizationGuideCall(
      destination_url, optimization_guide::OptimizationGuideDecision::kTrue);
  EXPECT_CALL(
      mock_actor_task_delegate(),
      RequestToConfirmNavigation(_, url::Origin::Create(destination_url), _))
      .WillOnce(base::test::RunOnceCallback<2>(
          webui::mojom::NavigationConfirmationResponse::New(
              webui::mojom::ConfirmationRequestResult::NewPermissionGranted(
                  true))));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             source_url);

  content::MockNavigationHandle navigation_handle(destination_url, main_rfh());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                              future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);
}

TEST_F(ExecutionEngineUrlGatingTest,
       ShouldDeferNavigation_CrossOriginSensitiveBlocked) {
  const GURL source_url("https://a.test/");
  const GURL destination_url("https://b.test/");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  SetExpectedOptimizationGuideCall(
      destination_url, optimization_guide::OptimizationGuideDecision::kFalse);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             source_url);

  content::MockNavigationHandle navigation_handle(destination_url, main_rfh());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                              future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kOptimizationGuideBlock);
}

TEST_F(ExecutionEngineUrlGatingTest,
       ShouldDeferNavigation_ErrorDocumentSourceDoesNotAllowSameOrigin) {
  const GURL destination_url("https://b.test/");

  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  SetExpectedOptimizationGuideCall(
      destination_url, optimization_guide::OptimizationGuideDecision::kFalse);

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), destination_url, net::ERR_TOO_MANY_REDIRECTS);
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  ASSERT_EQ(main_rfh()
                ->GetLastCommittedOrigin()
                .GetTupleOrPrecursorTupleIfOpaque()
                .GetURL(),
            destination_url);

  content::MockNavigationHandle navigation_handle(destination_url, main_rfh());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                              future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kOptimizationGuideBlock);
  histogram_tester.ExpectUniqueSample(
      "Actor.NavigationGating.GatingDecision2",
      ExecutionEngine::GatingDecision::kNeedsAsyncCheck, 1);
  histogram_tester.ExpectBucketCount(
      "Actor.NavigationGating.GatingDecision2",
      ExecutionEngine::GatingDecision::kAllowSameOrigin, 0);
  histogram_tester.ExpectUniqueSample("Actor.NavigationGating.SameOriginSource",
                                      false, 1);
  histogram_tester.ExpectUniqueSample("Actor.NavigationGating.SameSiteSource",
                                      false, 1);
}

TEST_F(ExecutionEngineUrlGatingTest,
       ShouldDeferNavigation_ErrorDocumentReloadAllowedForCachedOrigin) {
  const GURL destination_url("https://a.test/");

  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kGlicCrossOriginNavigationGating);

  GetExecutionEngine().GetOriginGatingChecker().AllowNavigationTo(
      url::Origin::Create(destination_url), /*is_user_confirmed=*/false);
  SetExpectedOptimizationGuideCall(
      destination_url, optimization_guide::OptimizationGuideDecision::kTrue);

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), destination_url, net::ERR_CONNECTION_RESET);
  ASSERT_TRUE(main_rfh()->IsErrorDocument());

  content::MockNavigationHandle navigation_handle(destination_url, main_rfh());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                              future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);
  histogram_tester.ExpectUniqueSample(
      "Actor.NavigationGating.GatingDecision2",
      ExecutionEngine::GatingDecision::kNeedsAsyncCheck, 1);
  histogram_tester.ExpectBucketCount(
      "Actor.NavigationGating.GatingDecision2",
      ExecutionEngine::GatingDecision::kAllowSameOrigin, 0);
}

struct MimeTestCase {
  std::optional<std::string_view> content_type_header;
  bool expected_allowed;
};

class ExecutionEngineMimeGatingTest
    : public ExecutionEngineUrlGatingTest,
      public testing::WithParamInterface<MimeTestCase> {
 public:
  std::optional<std::string_view> content_type_header() const {
    return GetParam().content_type_header;
  }

  MayActOnUrlBlockReason expected_reason() const {
    return GetParam().expected_allowed
               ? MayActOnUrlBlockReason::kAllowed
               : MayActOnUrlBlockReason::kDangerousMimeType;
  }
};

TEST_P(ExecutionEngineMimeGatingTest, HandlesMimeTypes) {
  const GURL source_url("https://example.com/");
  const GURL destination_url("https://example.com/api");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kGlicCrossOriginNavigationGating,
                            kGlicBlockNavigationToDangerousContentTypes},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             source_url);

  content::MockNavigationHandle navigation_handle(destination_url, main_rfh());
  navigation_handle.set_initiator_origin(url::Origin::Create(source_url));

  net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
  if (content_type_header().has_value()) {
    builder.AddHeader("Content-Type", *content_type_header());
  }
  navigation_handle.set_response_headers(builder.Build());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                              future.GetCallback());

  EXPECT_EQ(future.Get(), expected_reason());
}

INSTANTIATE_TEST_SUITE_P(,
                         ExecutionEngineMimeGatingTest,
                         testing::ValuesIn(std::initializer_list<MimeTestCase>{
                             {"application/json", false},
                             {"application/ld+json", false},
                             {"application/x-javascript", false},
                             {"application/hal+json", false},
                             {"application/xml", false},
                             {"text/csv", false},
                             {"text/comma-separated-values", false},
                             {"text/tsv", false},
                             {"text/tab-separated-values", false},
                             {"text/plain", true},
                             {std::nullopt, true},
                             {"text/html", true},
                         }),
                         [](const testing::TestParamInfo<MimeTestCase>& info) {
                           std::string mime_type(
                               info.param.content_type_header.value_or("null"));
                           std::ranges::replace(mime_type, '/', '_');
                           std::ranges::replace(mime_type, '+', '_');
                           std::ranges::replace(mime_type, '-', '_');
                           return mime_type;
                         });

TEST_F(ExecutionEngineUrlGatingTest,
       ShouldDeferNavigation_DangerousMimeTypeFeatureDisabled) {
  const GURL source_url("https://a.test/");
  const GURL destination_url("https://a.test/data.json");

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{kGlicCrossOriginNavigationGating},
      /*disabled_features=*/{kGlicBlockNavigationToDangerousContentTypes});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             source_url);

  content::MockNavigationHandle navigation_handle(destination_url, main_rfh());
  net::HttpResponseHeaders::Builder builder(net::HttpVersion(1, 1), "200 OK");
  builder.AddHeader("Content-Type", "application/json");
  navigation_handle.set_response_headers(builder.Build());

  base::test::TestFuture<MayActOnUrlBlockReason> future;
  GetExecutionEngine().ShouldNavigationCommit(navigation_handle,
                                              future.GetCallback());

  EXPECT_EQ(future.Get(), MayActOnUrlBlockReason::kAllowed);
}

mojom::ExecuteJsResponsePtr MakeForgedExecuteJsResponse() {
  return mojom::ExecuteJsResponse::New(
      /*result=*/"bad\xFF\xFEutf8" + std::string(kExecuteJsMaxResultBytes, 'r'),
      /*truncated=*/false,
      /*js_error_message=*/"bad\xFF\xFEmsg",
      /*console_logs=*/"bad\xFF\xFElog" +
          std::string(kExecuteJsMaxConsoleBytes, 'c'));
}

class ForgedExecuteJsResponseRenderFrame : public FakeChromeRenderFrame {
 public:
  void set_fail_initialize_tool(bool fail) { fail_initialize_tool_ = fail; }
  void set_populate_script_tool_response(bool populate) {
    populate_script_tool_response_ = populate;
  }

  int initialize_tool_calls() const { return initialize_tool_calls_; }
  int execute_tool_calls() const { return execute_tool_calls_; }
  int invoke_tool_calls() const { return invoke_tool_calls_; }

  void InitializeTool(actor::mojom::ToolInvocationPtr request,
                      InitializeToolCallback callback) override {
    ++initialize_tool_calls_;
    if (fail_initialize_tool_) {
      mojom::ActionResultPtr error =
          MakeResult(mojom::ActionResultCode::kInvalidDomNodeId,
                     /*requires_page_stabilization=*/false, "Target not found");
      error->execute_js_response = MakeForgedExecuteJsResponse();
      std::move(callback).Run(
          mojom::InitializeToolResult::NewErrorResult(std::move(error)));
      return;
    }
    FakeChromeRenderFrame::InitializeTool(std::move(request),
                                          std::move(callback));
  }

  void ExecuteTool(const actor::TaskId& task_id,
                   ExecuteToolCallback callback) override {
    ++execute_tool_calls_;
    mojom::ActionResultPtr result = MakeOkResult();
    result->execute_js_response = MakeForgedExecuteJsResponse();
    std::move(callback).Run(std::move(result));
  }

  void InvokeTool(actor::mojom::ToolInvocationPtr request,
                  InvokeToolCallback callback) override {
    ++invoke_tool_calls_;
    mojom::ActionResultPtr result = MakeOkResult();
    if (populate_script_tool_response_) {
      result->script_tool_response = mojom::ScriptToolResponse::New();
      result->script_tool_response->tool = blink::mojom::ScriptTool::New();
      result->script_tool_response->tool->name = "test_tool";
      result->script_tool_response->result = "ok";
    }
    result->execute_js_response = MakeForgedExecuteJsResponse();
    std::move(callback).Run(std::move(result));
  }

 private:
  bool fail_initialize_tool_ = false;
  bool populate_script_tool_response_ = false;
  int initialize_tool_calls_ = 0;
  int execute_tool_calls_ = 0;
  int invoke_tool_calls_ = 0;
};

TEST_F(ExecutionEngineTest, PageToolInvokeStripsForgedExecuteJsResponse) {
  base::test::ScopedFeatureList disable_split_mode;
  disable_split_mode.InitAndDisableFeature(
      features::kGlicActorSplitValidateAndExecute);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ForgedExecuteJsResponseRenderFrame fake_render_frame;
  fake_render_frame.OverrideBinder(main_rfh());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());

  const auto& action_results = result.Get();
  EXPECT_EQ(fake_render_frame.initialize_tool_calls(), 0);
  EXPECT_EQ(fake_render_frame.execute_tool_calls(), 0);
  EXPECT_EQ(fake_render_frame.invoke_tool_calls(), 1);
  ASSERT_EQ(action_results.size(), 1u);
  const mojom::ActionResultPtr& action_result =
      action_results[0].tool_result.deprecated_action_result();
  ASSERT_TRUE(action_result);
  EXPECT_TRUE(IsOk(*action_result));
  EXPECT_FALSE(action_result->execute_js_response);

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);
  EXPECT_EQ(actions_result.execute_js_results_size(), 0);
}

TEST_F(ExecutionEngineTest,
       PageToolSplitModeExecuteStripsForgedExecuteJsResponse) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeatures(
      /*enabled_features=*/{features::kGlicActorSplitValidateAndExecute,
                            features::kGlicActorUiMagicCursor},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ForgedExecuteJsResponseRenderFrame fake_render_frame;
  fake_render_frame.OverrideBinder(main_rfh());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());

  const auto& action_results = result.Get();
  EXPECT_EQ(fake_render_frame.initialize_tool_calls(), 1);
  EXPECT_EQ(fake_render_frame.execute_tool_calls(), 1);
  EXPECT_EQ(fake_render_frame.invoke_tool_calls(), 0);
  ASSERT_EQ(action_results.size(), 1u);
  const mojom::ActionResultPtr& action_result =
      action_results[0].tool_result.deprecated_action_result();
  ASSERT_TRUE(action_result);
  EXPECT_TRUE(IsOk(*action_result));
  EXPECT_FALSE(action_result->execute_js_response);

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);
  EXPECT_EQ(actions_result.execute_js_results_size(), 0);
}

TEST_F(ExecutionEngineTest,
       PageToolSplitModeInitializeErrorStripsForgedExecuteJsResponse) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeatures(
      /*enabled_features=*/{features::kGlicActorSplitValidateAndExecute,
                            features::kGlicActorUiMagicCursor},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ForgedExecuteJsResponseRenderFrame fake_render_frame;
  fake_render_frame.set_fail_initialize_tool(true);
  fake_render_frame.OverrideBinder(main_rfh());

  ActResultFuture result;
  std::unique_ptr<ToolRequest> action =
      MakeClickCallback(kFakeContentNodeId).Run();
  task_->Act(ToRequestList(action), result.GetCallback());

  const auto& action_results = result.Get();
  EXPECT_EQ(fake_render_frame.initialize_tool_calls(), 1);
  EXPECT_EQ(fake_render_frame.execute_tool_calls(), 0);
  EXPECT_EQ(fake_render_frame.invoke_tool_calls(), 0);
  ASSERT_EQ(action_results.size(), 1u);
  const mojom::ActionResultPtr& action_result =
      action_results[0].tool_result.deprecated_action_result();
  ASSERT_TRUE(action_result);
  EXPECT_EQ(action_result->code, mojom::ActionResultCode::kInvalidDomNodeId);
  EXPECT_FALSE(action_result->execute_js_response);

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);
  EXPECT_EQ(actions_result.execute_js_results_size(), 0);
}

TEST_F(ExecutionEngineTest, ScriptToolHostStripsForgedExecuteJsResponse) {
  base::test::ScopedFeatureList web_mcp_features;
  web_mcp_features.InitAndEnableFeature(blink::features::kWebMCP);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  ForgedExecuteJsResponseRenderFrame fake_render_frame;
  fake_render_frame.set_populate_script_tool_response(true);
  fake_render_frame.OverrideBinder(main_rfh());

  // The target document must expose the tool to the user agent.
  std::vector<blink::mojom::ScriptToolPtr> tools;
  tools.push_back(blink::mojom::ScriptTool::New());
  tools.back()->name = "test_tool";
  tools.back()->natural_language_properties =
      blink::mojom::NaturalLanguageProperties::New();
  content::RenderFrameHostTester::For(main_rfh())
      ->SetScriptToolsForHostedAgents(std::move(tools));

  const base::UnguessableToken document_id =
      optimization_guide::DocumentIdentifierUserData::
          GetOrCreateForCurrentDocument(main_rfh())
              ->token();
  std::unique_ptr<ToolRequest> action = std::make_unique<ScriptToolRequest>(
      ActorSurfaceHandle::From(GetTab()->GetHandle()), document_id, "test_tool",
      "{}");

  ActResultFuture result;
  task_->Act(ToRequestList(action), result.GetCallback());

  const auto& action_results = result.Get();
  EXPECT_EQ(fake_render_frame.initialize_tool_calls(), 0);
  EXPECT_EQ(fake_render_frame.execute_tool_calls(), 0);
  EXPECT_EQ(fake_render_frame.invoke_tool_calls(), 1);
  ASSERT_EQ(action_results.size(), 1u);
  const mojom::ActionResultPtr& action_result =
      action_results[0].tool_result.deprecated_action_result();
  ASSERT_TRUE(action_result);
  EXPECT_TRUE(IsOk(*action_result));
  ASSERT_TRUE(action_result->script_tool_response);
  EXPECT_EQ(action_result->script_tool_response->result, "ok");
  EXPECT_FALSE(action_result->execute_js_response);

  optimization_guide::proto::ActionsResult actions_result;
  CopyExecuteJsResults(actions_result, action_results);
  EXPECT_EQ(actions_result.execute_js_results_size(), 0);
}

class HoldingPolicyChecker : public NullEnterprisePolicyChecker {
 public:
  void ValidateContentSentToRenderer(
      content::RenderFrameHost* frame,
      const std::string& content,
      ContentValidationCallback callback) const override {
    held_callback_ = std::move(callback);
    if (on_held_) {
      std::move(on_held_).Run();
    }
  }

  void WaitForValidationCall(base::OnceClosure on_held) {
    on_held_ = std::move(on_held);
  }

  void CompleteValidation(ContentValidationReason reason) {
    ASSERT_TRUE(held_callback_);
    std::move(held_callback_).Run(reason);
  }

 private:
  mutable ContentValidationCallback held_callback_;
  mutable base::OnceClosure on_held_;
};

TEST_F(ExecutionEngineTest, PageToolSplitModeValidateFrameSwapped) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{features::kGlicActorSplitValidateAndExecute, {}},
       {features::kGlicActorUiMagicCursor, {}},
       {::features::kRenderDocument, {{"level", "all-frames"}}}},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  content::RenderFrameHost* old_rfh = main_rfh();

  FakeChromeRenderFrame fake_render_frame;
  base::RunLoop init_loop;
  fake_render_frame.HoldNextInitializeTool(init_loop.QuitClosure());
  fake_render_frame.OverrideBinder(old_rfh);

  ActResultFuture result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             result.GetCallback());
  init_loop.Run();
  EXPECT_FALSE(result.IsReady());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/page2"));
  ASSERT_NE(main_rfh(), old_rfh);

  task_environment()->RunUntilIdle();
  ASSERT_TRUE(result.IsReady());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(fake_render_frame.cancel_tool_calls(), 1);

  fake_render_frame.OverrideBinder(main_rfh());
  ActResultFuture followup_result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             followup_result.GetCallback());
  ExpectOkResult(followup_result);
}

TEST_F(ExecutionEngineTest, PageToolSplitModeValidateTimeout) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeatures(
      /*enabled_features=*/{features::kGlicActorSplitValidateAndExecute,
                            features::kGlicActorUiMagicCursor},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  FakeChromeRenderFrame fake_render_frame;
  base::RunLoop init_loop;
  fake_render_frame.HoldNextInitializeTool(init_loop.QuitClosure());
  fake_render_frame.OverrideBinder(main_rfh());

  ActResultFuture result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             result.GetCallback());
  init_loop.Run();
  EXPECT_FALSE(result.IsReady());

  task_environment()->FastForwardBy(kActorPageToolTimeoutParam.Get());
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(result.IsReady());
  ExpectErrorResult(result, mojom::ActionResultCode::kToolTimeout);
  EXPECT_EQ(fake_render_frame.cancel_tool_calls(), 1);
}

TEST_F(ExecutionEngineTest, PageToolSplitModeValidateFrameCrashed) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeatures(
      /*enabled_features=*/{features::kGlicActorSplitValidateAndExecute,
                            features::kGlicActorUiMagicCursor},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  FakeChromeRenderFrame fake_render_frame;
  base::RunLoop init_loop;
  fake_render_frame.HoldNextInitializeTool(init_loop.QuitClosure());
  fake_render_frame.OverrideBinder(main_rfh());

  ActResultFuture result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             result.GetCallback());
  init_loop.Run();
  EXPECT_FALSE(result.IsReady());

  process()->SimulateCrash();
  ASSERT_TRUE(web_contents()->IsCrashed());

  task_environment()->RunUntilIdle();
  ASSERT_TRUE(result.IsReady());
  ExpectErrorResult(result, mojom::ActionResultCode::kRendererCrashed);
}

TEST_F(ExecutionEngineTest, PageToolSplitModeValidateSubframeStateChanged) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      ::switches::kSitePerProcess);

  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{features::kGlicActorSplitValidateAndExecute, {}},
       {features::kGlicActorUiMagicCursor, {}},
       {::features::kRenderDocument, {{"level", "all-frames"}}}},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("http://127.0.0.1/"), subframe);
  ASSERT_TRUE(subframe);
  ASSERT_NE(subframe->GetRenderWidgetHost(), main_rfh()->GetRenderWidgetHost());

  content::WeakDocumentPtr subframe_doc = subframe->GetWeakDocumentPtr();
  FakeChromeRenderFrame fake_render_frame;
  base::RunLoop init_loop;
  fake_render_frame.HoldNextInitializeTool(init_loop.QuitClosure());
  fake_render_frame.OverrideBinder(subframe);

  std::string document_identifier =
      *optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
          subframe->GetGlobalFrameToken());
  std::unique_ptr<ToolRequest> action = std::make_unique<ClickToolRequest>(
      ActorSurfaceHandle::From(GetTab()->GetHandle()),
      actor::DomNode{.node_id = kFakeContentNodeId,
                     .document_identifier = document_identifier},
      mojom::ClickType::kLeft, mojom::ClickCount::kSingle);

  ActResultFuture result;
  task_->Act(ToRequestList(std::move(action)), result.GetCallback());
  init_loop.Run();
  EXPECT_FALSE(result.IsReady());

  // Navigating the main frame swaps the main RFH while keeping the old tree
  // alive in an inactive state, so only RenderFrameHostStateChanged notifies
  // the subframe observer.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/page2"));
  ASSERT_TRUE(subframe_doc.AsRenderFrameHostIfValid());
  ASSERT_FALSE(subframe_doc.AsRenderFrameHostIfValid()->IsActive());

  task_environment()->RunUntilIdle();
  ASSERT_TRUE(result.IsReady());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(fake_render_frame.cancel_tool_calls(), 1);
}

TEST_F(ExecutionEngineTest, PageToolSplitModeValidateContentScanFrameInactive) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{enterprise_connectors::kGlicBulkDataEntrySupport, {}},
       {features::kGlicActorSplitValidateAndExecute, {}},
       {features::kGlicActorUiMagicCursor, {}},
       {::features::kRenderDocument, {{"level", "all-frames"}}}},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));
  content::RenderFrameHost* old_rfh = main_rfh();
  content::WeakDocumentPtr old_doc = old_rfh->GetWeakDocumentPtr();

  FakeChromeRenderFrame fake_render_frame;
  fake_render_frame.OverrideBinder(old_rfh);

  HoldingPolicyChecker holding_checker;
  base::RunLoop scan_loop;
  holding_checker.WaitForValidationCall(scan_loop.QuitClosure());
  std::unique_ptr<ActorTask> scan_task =
      CreateTaskWithPolicyChecker(TaskId(2), &holding_checker);
  base::ScopedClosureRunner stop_scan_task(
      base::BindLambdaForTesting([&] { scan_task->Stop(kTabDetached); }));

  std::string document_identifier =
      *optimization_guide::DocumentIdentifierUserData::GetDocumentIdentifier(
          old_rfh->GetGlobalFrameToken());
  std::unique_ptr<ToolRequest> action = std::make_unique<TypeToolRequest>(
      ActorSurfaceHandle::From(GetTab()->GetHandle()),
      actor::DomNode{.node_id = kFakeContentNodeId,
                     .document_identifier = document_identifier},
      "hello", /*follow_by_enter=*/false, TypeToolRequest::Mode::kReplace);

  ActResultFuture result;
  scan_task->Act(ToRequestList(std::move(action)), result.GetCallback());
  scan_loop.Run();
  EXPECT_FALSE(result.IsReady());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/page2"));
  ASSERT_NE(main_rfh(), old_rfh);
  ASSERT_TRUE(old_doc.AsRenderFrameHostIfValid());
  ASSERT_FALSE(old_doc.AsRenderFrameHostIfValid()->IsActive() &&
               old_doc.AsRenderFrameHostIfValid()->IsRenderFrameLive());

  holding_checker.CompleteValidation(
      EnterprisePolicyChecker::ContentValidationReason::kAllowed);
  task_environment()->RunUntilIdle();
  ASSERT_TRUE(result.IsReady());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_EQ(fake_render_frame.initialize_tool_calls(), 0);
}

TEST_F(ExecutionEngineTest, PageToolSplitModeValidateOkErrorResult) {
  base::test::ScopedFeatureList split_features;
  split_features.InitWithFeatures(
      /*enabled_features=*/{features::kGlicActorSplitValidateAndExecute,
                            features::kGlicActorUiMagicCursor},
      /*disabled_features=*/{});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("http://localhost/"));

  FakeChromeRenderFrame fake_render_frame;
  fake_render_frame.SetNextInitializeToolResult(
      mojom::InitializeToolResult::NewErrorResult(MakeOkResult()));
  fake_render_frame.OverrideBinder(main_rfh());

  mojo::test::BadMessageObserver bad_message_observer;
  ActResultFuture result;
  task_->Act(ToRequestList(MakeClickCallback(kFakeContentNodeId).Run()),
             result.GetCallback());

  task_environment()->RunUntilIdle();
  ASSERT_TRUE(result.IsReady());
  ExpectErrorResult(result, mojom::ActionResultCode::kFrameWentAway);
  EXPECT_TRUE(bad_message_observer.got_bad_message());
  EXPECT_EQ(fake_render_frame.executed_tool_count(), 0);
}

}  // namespace

}  // namespace actor
