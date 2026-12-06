// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_ACTOR_KEYED_SERVICE_PROTO_WRAPPER_H_
#define CHROME_BROWSER_ACTOR_ACTOR_KEYED_SERVICE_PROTO_WRAPPER_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/actor/tab_observation_strategy.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/task_id.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"

namespace actor {

class ActorKeyedService;
struct ObservationResult;
class TabObservationController;
struct ToolResultWithLatencyInfo;

// Wraps `ActorKeyedService` to convert and execute an
// `optimization_guide::proto::Actions` request and collect post-action tab and
// window observations into an `optimization_guide::proto::ActionsResult`.
class ActorKeyedServiceProtoWrapper {
 public:
  // Controls post-action observation collection after an action batch finishes.
  enum class PostActionObservationMode {
    // Collect full tab and window observations (including async APC /
    // screenshots).
    kCollectAll,
    // Collect synchronous tab and window metadata only, skipping async
    // observation collection.
    kSkipAsync,
    // Bypass `TabObservationController` completely and return an action-only
    // `ActionsResult` (for example, when the caller will discard observations).
    kSkipAll,
  };

  using PerformActionsCallback =
      base::OnceCallback<void(optimization_guide::proto::ActionsResult)>;
  using PostActionObservationModeCallback =
      base::OnceCallback<PostActionObservationMode()>;

  explicit ActorKeyedServiceProtoWrapper(ActorKeyedService* actor_service);
  ActorKeyedServiceProtoWrapper(const ActorKeyedServiceProtoWrapper&) = delete;
  ActorKeyedServiceProtoWrapper& operator=(
      const ActorKeyedServiceProtoWrapper&) = delete;
  ~ActorKeyedServiceProtoWrapper();

  void PerformActions(const optimization_guide::proto::Actions& actions,
                      PerformActionsCallback callback);
  // Same as above, but also runs `on_actions_accepted` once the task accepts
  // `actions`, right before the first of them starts. It never runs if
  // `actions` are rejected or superseded. See `ActorTask::Act()`.
  void PerformActions(const optimization_guide::proto::Actions& actions,
                      base::OnceClosure on_actions_accepted,
                      PerformActionsCallback callback);
  // Same as above, and if `post_action_observation_mode_callback` is non-null,
  // invokes it synchronously when actions finish (right before starting tab
  // observation) to select observation collection behavior, overriding
  // `actions.skip_async_observation_collection()`. It is not called for
  // rejected batches (unknown task or invalid actions), paused batches, or
  // batches where the task went away. The callback must not stop or destroy the
  // task or destroy this wrapper (`TabObservationController` CHECKs that the
  // task still exists).
  void PerformActions(
      const optimization_guide::proto::Actions& actions,
      base::OnceClosure on_actions_accepted,
      PostActionObservationModeCallback post_action_observation_mode_callback,
      PerformActionsCallback callback);

  // Collects tab and window observations for `task_id` without executing any
  // actions.
  void CollectObservations(TaskId task_id,
                           bool skip_async_observation_information,
                           PerformActionsCallback callback);

 private:
  friend class ActorKeyedServiceProtoWrapperTest;

  static optimization_guide::proto::ActionsResult BuildActionsResult(
      base::TimeTicks start_time,
      const std::vector<ToolResultWithLatencyInfo>& action_results,
      ObservationResult& observation_result);

  void OnPerformActionsFinished(
      PerformActionsCallback callback,
      TaskId task_id,
      base::TimeTicks start_time,
      PostActionObservationMode default_observation_mode,
      PostActionObservationModeCallback post_action_observation_mode_callback,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>
          screenshot_collection_options,
      std::vector<ToolResultWithLatencyInfo> action_results,
      TabObservationStrategy observation_strategy);

  void StartTabObservation(
      PerformActionsCallback callback,
      TaskId task_id,
      base::TimeTicks start_time,
      bool skip_async_observation_information,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>
          screenshot_collection_options,
      std::vector<ToolResultWithLatencyInfo> action_results,
      TabObservationStrategy observation_strategy,
      mojom::ActionResultCode result_code);

  void OnTabObservationComplete(
      PerformActionsCallback callback,
      base::TimeTicks start_time,
      std::vector<ToolResultWithLatencyInfo> action_results,
      std::unique_ptr<AggregatedJournal::PendingAsyncEntry> journal_entry,
      TabObservationController* controller_ptr,
      std::unique_ptr<ObservationResult> result);

  // ActorKeyedService outlives this wrapper.
  raw_ptr<ActorKeyedService> actor_service_;
  std::vector<std::unique_ptr<TabObservationController>>
      observation_controllers_;
  base::WeakPtrFactory<ActorKeyedServiceProtoWrapper> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_ACTOR_KEYED_SERVICE_PROTO_WRAPPER_H_
