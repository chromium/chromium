// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/history_tool.h"

#include "base/auto_reset.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/site_policy.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/validate_url_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "net/base/net_errors.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"

namespace actor {

namespace {

// The polling interval used to update the pending_navigations_ list.
constexpr base::TimeDelta kPendingNavigationPollingInterval =
    base::Milliseconds(100);

}  // namespace

using ::content::NavigationController;
using ::content::NavigationHandle;

NAVIGATION_HANDLE_USER_DATA_KEY_IMPL(HistoryToolNavigation);

HistoryToolNavigation::HistoryToolNavigation(NavigationHandle&) {}

HistoryToolNavigation::~HistoryToolNavigation() = default;

HistoryTool::HistoryTool(TaskId task_id,
                         ToolDelegate& tool_delegate,
                         ActorSurface& actor_surface,
                         Direction direction)
    : Tool(task_id, tool_delegate),
      WebContentsObserver(actor_surface.GetWebContents()),
      direction_(direction),
      actor_surface_handle_(actor_surface.GetHandle()) {}

HistoryTool::~HistoryTool() = default;

void HistoryTool::Validate(DeprecatedToolCallback callback) {
  // Get the navigation entry that would be navigated to.
  content::NavigationEntry* entry = GetTargetEntry();

  // When reloading, if the current entry is an initial blank entry, reload
  // cannot succeed.
  if ((direction_ == Direction::kReload ||
       direction_ == Direction::kReloadBypassingCache) &&
      entry && entry->IsInitialEntry()) {
    PostResponseTask(
        std::move(callback),
        MakeResult(mojom::ActionResultCode::kHistoryNoNavigationsCreated,
                   /*requires_page_stabilization=*/false,
                   "No committed navigation entry to reload."));
    return;
  }

  // If there is no entry, the navigation will fail at the time of use, so we
  // can pass validation for now.
  if (!entry) {
    PostResponseTask(std::move(callback), MakeOkResult());
    return;
  }

  validated_entry_id_ = entry->GetUniqueID();

  // Back/forward may only target entries shared with the task. Reload stays on
  // the current entry.
  if (direction_ != Direction::kReload &&
      direction_ != Direction::kReloadBypassingCache &&
      !IsEntryReachedByTask(*entry)) {
    // Don't log the entry's URL; it wasn't shared with the task.
    journal().Log(GURL(), task_id(), "HistoryTool::Validate",
                  JournalDetailsBuilder()
                      .AddError("Target entry not shared with the task")
                      .Build());
    PostResponseTask(
        std::move(callback),
        MakeResult(mojom::ActionResultCode::kHistoryEntryNotShared,
                   /*requires_page_stabilization=*/false,
                   "The history entry isn't available to this task."));
    return;
  }

  // Check if the destination URL is blocked.
  ValidateUrlIsAcceptableNavigationDestination(entry->GetURL(), tool_delegate(),
                                               std::move(callback));
}

mojom::ActionResultPtr HistoryTool::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  NavigationController& controller = web_contents()->GetController();
  mojom::ActionResultPtr result;

  if (direction_ == Direction::kBack && !controller.CanGoBack()) {
    result = MakeResult(mojom::ActionResultCode::kHistoryNoBackEntries);
  } else if (direction_ == Direction::kForward && !controller.CanGoForward()) {
    result = MakeResult(mojom::ActionResultCode::kHistoryNoForwardEntries);
  } else {
    // Ensure the entry being navigated to is the same as when it was
    // validated.
    content::NavigationEntry* entry = GetTargetEntry();
    if (!entry || entry->GetUniqueID() != validated_entry_id_) {
      result =
          MakeResult(mojom::ActionResultCode::kHistoryNavigationEntryChanged);
    } else {
      result = MakeOkResult();
    }
  }

  return result;
}

void HistoryTool::Invoke(DeprecatedToolCallback callback) {
  CHECK(web_contents());
  CHECK(!IsInvokeInProgress());
  CHECK(pending_navigations_.empty());

  invoke_callback_ = std::move(callback);

  CHECK(IsInvokeInProgress());

  // TODO(crbug.com/417521502): A navigation may need to send a BeforeUnload
  // event which could result in a modal dialog being presented the the user and
  // the navigation is deferred until this dialog is confirmed (navigation
  // proceeds) or canceled. The current approach here will wait until the dialog
  // is manually dismissed by the user but we may want to provide automatic
  // resolution here.

  if (direction_ == Direction::kBack) {
    base::AutoReset<bool> starting(&starting_navigations_, true);
    pending_navigations_ = web_contents()->GetController().GoBack();
  } else if (direction_ == Direction::kForward) {
    base::AutoReset<bool> starting(&starting_navigations_, true);
    pending_navigations_ = web_contents()->GetController().GoForward();
  } else {
    content::ReloadType reload_type =
        direction_ == Direction::kReloadBypassingCache
            ? content::ReloadType::BYPASSING_CACHE
            : content::ReloadType::NORMAL;
    // TODO(crbug.com/549189716): Reload() returns void and does not return
    // NavigationHandles. The reload may not initiate a navigation synchronously
    // (e.g. if a repost confirmation dialog is shown or if deferred by
    // beforeunload handlers). For now, return success immediately after
    // calling Reload(). A follow-up in content/ should provide an API to
    // observe reload completion uniformly with back/forward history traversals.
    web_contents()->GetController().Reload(reload_type,
                                           /*check_for_repost=*/true);
    PostResponseTask(std::move(invoke_callback_), MakeOkResult());
    return;
  }

  // For GoBack/GoForward, pending_navigations_ holds synchronously returned
  // handles. If no navigations were created, return failure immediately.
  if (pending_navigations_.empty()) {
    PostResponseTask(
        std::move(invoke_callback_),
        MakeResult(mojom::ActionResultCode::kHistoryNoNavigationsCreated));
    return;
  }

  // Ensure navigations that were started synchronously are moved to the
  // in-flight list and start polling for navigation cancellation.
  PurgePendingNavigations();
}

std::string HistoryTool::DebugString() const {
  return absl::StrFormat("HistoryTool[%s]", JournalEvent());
}

std::string HistoryTool::JournalEvent() const {
  switch (direction_) {
    case Direction::kBack:
      return "Back";
    case Direction::kForward:
      return "Forward";
    case Direction::kReload:
      return "Reload";
    case Direction::kReloadBypassingCache:
      return "ReloadBypassingCache";
  }
}

std::unique_ptr<ObservationDelayController> HistoryTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  return std::make_unique<ObservationDelayController>(
      *web_contents()->GetPrimaryMainFrame(), task_id(), journal(),
      page_stability_config);
}

ActorSurfaceHandle HistoryTool::GetTargetActorSurface() const {
  return actor_surface_handle_;
}

void HistoryTool::DidStartNavigation(NavigationHandle* navigation_handle) {
  if (!IsInvokeInProgress()) {
    return;
  }

  // Reload navigations complete immediately on Invoke() and are not tracked
  // here (see crbug.com/549189716).
  if (direction_ == Direction::kReload ||
      direction_ == Direction::kReloadBypassingCache) {
    return;
  }

  if (!navigation_handle->IsHistory()) {
    return;
  }

  size_t matching_navigations = std::erase_if(
      pending_navigations_,
      [navigation_handle](const base::WeakPtr<NavigationHandle>& other) {
        return other &&
               navigation_handle->GetNavigationId() == other->GetNavigationId();
      });
  CHECK_LE(matching_navigations, 1ul);

  // GoBack() and GoForward() can start navigations before they return the
  // handles that fill `pending_navigations_`. Claim those while
  // `starting_navigations_` is set, and later starts only by navigation ID.
  // An unrelated history navigation, such as a user Back while this tool
  // waits, is neither tracked nor tagged.
  if (starting_navigations_ || matching_navigations > 0) {
    in_flight_navigation_ids_.insert(navigation_handle->GetNavigationId());
    HistoryToolNavigation::CreateForNavigationHandle(*navigation_handle);
  }
}

void HistoryTool::DidFinishNavigation(NavigationHandle* navigation_handle) {
  if (!IsInvokeInProgress()) {
    return;
  }

  if (in_flight_navigation_ids_.erase(navigation_handle->GetNavigationId())) {
    mojom::ActionResultPtr result;
    auto details_msg = [](NavigationHandle* handle) {
      std::string msg;
      if (handle->GetNavigationDiscardReason()) {
        msg = absl::StrFormat("DiscardReason[%d] ",
                              handle->GetNavigationDiscardReason().value());
      }
      if (handle->GetNetErrorCode() != net::OK) {
        msg +=
            absl::StrFormat("ErrorCode[%s]",
                            net::ErrorToShortString(handle->GetNetErrorCode()));
      }
      return msg;
    };

    if (!navigation_handle->HasCommitted()) {
      result = MakeResult(mojom::ActionResultCode::kHistoryFailedBeforeCommit,
                          /*requires_page_stabilization=*/false,
                          details_msg(navigation_handle));
    } else if (navigation_handle->IsErrorPage()) {
      result = MakeResult(mojom::ActionResultCode::kHistoryErrorPage,
                          /*requires_page_stabilization=*/false,
                          details_msg(navigation_handle));
    } else if (content::NavigationEntry* entry =
                   navigation_handle->GetNavigationEntry();
               !entry || entry->GetUniqueID() != validated_entry_id_) {
      result = MakeResult(
          mojom::ActionResultCode::kHistoryNavigationEntryChanged,
          /*requires_page_stabilization=*/false,
          "Committed navigation entry differs from validated entry.");
    } else {
      result = MakeOkResult();
    }
    FinishToolInvocationIfNeeded(std::move(result));
  }
}

void HistoryTool::FinishToolInvocationIfNeeded(mojom::ActionResultPtr result) {
  CHECK(IsInvokeInProgress());

  // This responds with failure if any navigations fails.
  if ((in_flight_navigation_ids_.empty() && pending_navigations_.empty()) ||
      !IsOk(*result)) {
    PostResponseTask(std::move(invoke_callback_), std::move(result));
  }
}

void HistoryTool::PurgePendingNavigations() {
  if (!IsInvokeInProgress()) {
    return;
  }

  std::erase_if(
      pending_navigations_, [this](base::WeakPtr<NavigationHandle>& handle) {
        // Also remove navigations that have been started. This typically
        // happens in DidStartNavigation but navigations started synchronously
        // will happen before this list is populated.
        return !handle ||
               in_flight_navigation_ids_.contains(handle->GetNavigationId());
      });

  if (pending_navigations_.empty() && in_flight_navigation_ids_.empty()) {
    // If no navigations were started and all handles were destroyed, the tool
    // has completed without navigating.
    FinishToolInvocationIfNeeded(
        MakeResult(mojom::ActionResultCode::kHistoryCancelledBeforeStart));
  } else if (!pending_navigations_.empty()) {
    // If there are still unstarted navigations, poll this method again.
    // TODO(crbug.com/417756996): Ideally the content API would have a signal
    // for when a navigation was canceled before starting so we wouldn't have to
    // poll.
    content::GetUIThreadTaskRunner()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&HistoryTool::PurgePendingNavigations,
                       weak_ptr_factory_.GetWeakPtr()),
        kPendingNavigationPollingInterval);
  }
}

bool HistoryTool::IsInvokeInProgress() const {
  return !invoke_callback_.is_null();
}

content::NavigationEntry* HistoryTool::GetTargetEntry() const {
  NavigationController& controller = web_contents()->GetController();
  switch (direction_) {
    case Direction::kBack: {
      std::optional<int> index = controller.GetIndexForGoBack();
      return index ? controller.GetEntryAtIndex(*index) : nullptr;
    }
    case Direction::kForward: {
      std::optional<int> index = controller.GetIndexForGoForward();
      return index ? controller.GetEntryAtIndex(*index) : nullptr;
    }
    case Direction::kReload:
    case Direction::kReloadBypassingCache:
      return controller.GetEntryAtOffset(0);
  }
}

bool HistoryTool::IsEntryReachedByTask(const content::NavigationEntry& entry) {
  ActorKeyedService* actor_service =
      ActorKeyedService::Get(&tool_delegate().GetProfile());
  const ActorTask* task =
      actor_service ? actor_service->GetTask(task_id()) : nullptr;
  return task &&
         task->IsHistoryEntryReachedByTask(actor_surface_handle_, entry);
}

}  // namespace actor
