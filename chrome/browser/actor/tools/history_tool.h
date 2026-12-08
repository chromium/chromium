// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_HISTORY_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_HISTORY_TOOL_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/common/actor.mojom-forward.h"
#include "components/actor/core/actor_surface_handle.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle_user_data.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace content {
class NavigationEntry;
class NavigationHandle;
}  // namespace content

namespace actor {

class ActorSurface;

// Marks a navigation that HistoryTool started, so the leave confirmation can
// tell it from a user Back/Forward with the same transition.
class HistoryToolNavigation
    : public content::NavigationHandleUserData<HistoryToolNavigation> {
 public:
  ~HistoryToolNavigation() override;

 private:
  friend NavigationHandleUserData;

  explicit HistoryToolNavigation(content::NavigationHandle& navigation_handle);

  NAVIGATION_HANDLE_USER_DATA_KEY_DECL();
};

// Performs a history navigation in a WebContents.
class HistoryTool : public Tool, content::WebContentsObserver {
 public:
  enum class Direction {
    kBack,
    kForward,
    kReload,
    kReloadBypassingCache,
  };

  HistoryTool(TaskId task_id,
              ToolDelegate& tool_delegate,
              ActorSurface& actor_surface,
              Direction direction);
  ~HistoryTool() override;

  // actor::Tool
  void Validate(DeprecatedToolCallback callback) override;
  mojom::ActionResultPtr TimeOfUseValidation(
      const optimization_guide::proto::AnnotatedPageContent* last_observation)
      override;
  void Invoke(DeprecatedToolCallback callback) override;
  std::string DebugString() const override;
  std::string JournalEvent() const override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

  // content::WebContentsObserver
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

 private:
  void FinishToolInvocationIfNeeded(mojom::ActionResultPtr result);

  void PurgePendingNavigations();

  bool IsInvokeInProgress() const;

  content::NavigationEntry* GetTargetEntry() const;

  // See ActorTask::IsHistoryEntryReachedByTask().
  bool IsEntryReachedByTask(const content::NavigationEntry& entry);

  // Whether the navigation is backwards or forwards in session history.
  Direction direction_;

  // This class tracks all navigation handles created as a result of the history
  // traversal in `pending_navigations_`. However, these navigations may or may
  // not start. When they are started (or canceled), they are removed from this
  // vector. Started navigations that are added to `in_flight_navigation_ids_`.
  // Note: these are vector/set since a history traversal can navigate multiple
  // frames.
  content::NavigationController::WeakNavigationHandleVector
      pending_navigations_;
  absl::flat_hash_set<uint64_t> in_flight_navigation_ids_;

  // True only during the GoBack() or GoForward() call in Invoke(). A
  // navigation that starts in that call arrives before `pending_navigations_`
  // holds its handle.
  bool starting_navigations_ = false;

  // Holds the callback to the Invoke method. Null before invoke is called.
  DeprecatedToolCallback invoke_callback_;

  // The unique ID of the navigation entry at the time of validation.
  int validated_entry_id_ = 0;

  ActorSurfaceHandle actor_surface_handle_;

  base::WeakPtrFactory<HistoryTool> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_HISTORY_TOOL_H_
