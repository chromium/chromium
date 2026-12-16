// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_ACTOR_NEW_GLIC_ACTOR_FUNCTIONAL_BROWSERTEST_H_
#define CHROME_BROWSER_GLIC_ACTOR_NEW_GLIC_ACTOR_FUNCTIONAL_BROWSERTEST_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/test_support/glic_api_test.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/common/actor_webui.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_types.mojom-forward.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "content/public/test/browser_test_utils.h"

namespace glic::actor {

using ::actor::ActorTask;
using ::actor::TaskId;
using ::base::test::TestFuture;

MATCHER_P(HasResultCode, expected_code, "") {
  return arg.action_result() == static_cast<int32_t>(expected_code);
}

// Helper class that utilizes content::DOMMessageQueue to capture the result of
// an asynchronous PerformActions call. It listens for messages sent via
// domAutomationController and filters by request ID to ensure the correct
// result is returned.
class AsyncActionWaiter {
 public:
  AsyncActionWaiter(content::RenderFrameHost* rfh, std::string request_id);

  base::expected<::optimization_guide::proto::ActionsResult, std::string>
  Wait();

 private:
  content::DOMMessageQueue queue_;
  std::string request_id_;
};

// Matches a base::expected<T, std::string> which has an error string
// that contains `expected_substring`.
MATCHER_P(ErrorHasSubstr, expected_substring, "") {
  return testing::Matches(
      base::test::ErrorIs(testing::HasSubstr(expected_substring)))(arg);
}

template <typename T>
class GlicActorFunctionalBrowserTestMixin : public T {
 public:
  static constexpr base::TimeDelta kShortWaitTime = base::Milliseconds(10);
  static constexpr base::TimeDelta kLongWaitTime = base::Minutes(2);

  template <typename... Args>
  explicit GlicActorFunctionalBrowserTestMixin(Args&&... args)
      : T(std::forward<Args>(args)...) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{::actor::kActorBindCreatedTabToTask, {}},
                              {features::kGlicActor, {}},
                              {features::kGlicActorPolicyControlExemption, {}}},
        /*disabled_features=*/{});
  }
  ~GlicActorFunctionalBrowserTestMixin() override = default;

  void SetUpOnMainThread() override {
    T::embedded_test_server()->ServeFilesFromSourceDirectory(
        "components/test/data");
    T::embedded_https_test_server().ServeFilesFromSourceDirectory(
        "components/test/data");
    T::SetUpOnMainThread();
    ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                         T::OpenGlicForActiveTab());
    glic_instance_id_ = instance->id();
  }

  GlicInstanceImpl* glic_instance() {
    if (glic_instance_id_) {
      if (auto* instance = T::GetInstanceById(*glic_instance_id_)) {
        return instance;
      }
    }
    return T::GetOnlyGlicInstance();
  }

  content::WebContents* web_contents() {
    return T::GetTabListInterface()->GetActiveTab()->GetContents();
  }

  tabs::TabInterface* active_tab() {
    return T::GetTabListInterface()->GetActiveTab();
  }

  ::actor::ActorKeyedService* actor_keyed_service() {
    return ::actor::ActorKeyedService::Get(T::GetProfile());
  }

  base::CallbackListSubscription CreateTaskCompletionSubscription(
      TaskId for_task_id,
      TestFuture<ActorTask::State>& future) {
    ActorTask* existing_task = actor_keyed_service()->GetTask(for_task_id);
    if (existing_task &&
        ActorTask::IsCompletedState(existing_task->GetState())) {
      future.SetValue(existing_task->GetState());
      return base::CallbackListSubscription();
    }
    return actor_keyed_service()->AddTaskStateChangedCallback(
        base::BindLambdaForTesting([&future, for_task_id](ActorTask& task) {
          if (task.id() == for_task_id &&
              ActorTask::IsCompletedState(task.GetState())) {
            future.SetValue(task.GetState());
          }
        }));
  }

  ActorTask::State GetActorTaskState(TaskId task_id) {
    ActorTask* task = actor_keyed_service()->GetTask(task_id);
    CHECK_NE(task, nullptr) << "ActorTask " << task_id << " not found.";
    return task->GetState();
  }

  TaskId ExtractTaskIdFromStepData() {
    CHECK(T::step_data().has_value());
    CHECK(T::step_data()->is_dict());
    std::optional<int> task_id_opt =
        T::step_data()->GetDict().FindInt("taskId");
    CHECK(task_id_opt.has_value());
    return TaskId(*task_id_opt);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<InstanceId> glic_instance_id_;
};

using GlicActorFunctionalBrowserTestBase =
    GlicActorFunctionalBrowserTestMixin<GlicApiBrowserTest>;

// Fixture for C++-driven actor functional browsertests that execute TS API
// calls against `/glic/test_client/index.html` using `GlicBrowserTest`.
class GlicActorTestClientFunctionalBrowserTestBase
    : public GlicActorFunctionalBrowserTestMixin<GlicBrowserTest> {
 public:
  GlicActorTestClientFunctionalBrowserTestBase();
  ~GlicActorTestClientFunctionalBrowserTestBase() override;

 protected:
  void SetUpOnMainThread() override;

  content::RenderFrameHost* FindGlicGuestMainFrame();

  // Helpers to run EvalJs in the Glic guest frame.
  base::expected<base::Value, std::string> EvalJsInGlic(
      std::string_view script);
  base::expected<int, std::string> EvalJsInGlicForInt(std::string_view script);
  base::expected<std::string, std::string> EvalJsInGlicForString(
      std::string_view script);

  base::expected<glic::mojom::CancelActionsResult, std::string> CancelActions(
      TaskId task_id);

  // Helper to call the CreateTask TS API.
  // Returns the TaskId of the newly created ActorTask.
  base::expected<TaskId, std::string> CreateTask(
      ::actor::webui::mojom::TaskOptionsPtr options = nullptr);

  // Helper to call the PerformActions TS API synchronously.
  // Takes an `Actions` proto and returns the resulting `ActionsResult` proto.
  // Note: This blocks until all Actions are completed by wrapping
  // PerformActionsAsync.
  [[nodiscard]] base::expected<::optimization_guide::proto::ActionsResult,
                               std::string>
  PerformActions(const ::optimization_guide::proto::Actions& actions);

  // Helper to run PerformActions asynchronously.
  // Returns an AsyncActionWaiter that can be used to wait for the result.
  [[nodiscard]] std::unique_ptr<AsyncActionWaiter> PerformActionsAsync(
      const ::optimization_guide::proto::Actions& actions);

  // Helper to call the StopActorTask TS API.
  // Note: Inactive tasks are cleared right after entering a "Completed" state,
  // so you need to listen for state changes using a subscription before calling
  // this method if you want to verify the task stopped correctly.
  void StopActorTask(TaskId task_id,
                     glic::mojom::ActorTaskStopReason stop_reason);

  // Helper to call the UpdateActorTaskStepProgress TS API.
  void UpdateActorTaskStepProgress(TaskId task_id,
                                   const std::string& step_progress);

  // Waits until the task reaches the `expected_state`.
  void WaitForTaskState(TaskId task_id, ActorTask::State expected_state);

  // Helper to call the CreateActorTab TS API.
  // Returns the TabId of the newly created tab, or base::unexpected on failure.
  base::expected<tabs::TabHandle, std::string> CreateActorTab(
      TaskId task_id,
      std::optional<bool> open_in_background,
      std::optional<std::string> initiator_tab_id,
      std::optional<std::string> initiator_window_id);
};

}  // namespace glic::actor

#endif  // CHROME_BROWSER_GLIC_ACTOR_NEW_GLIC_ACTOR_FUNCTIONAL_BROWSERTEST_H_
