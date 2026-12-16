// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/tab_management_tool.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tab_management_tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/actor.mojom.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/application_status_listener.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/actor/android/actor_keyed_service_android.h"
#include "chrome/browser/profiles/profile.h"
#endif

namespace actor {

using ::tabs::TabHandle;

#if BUILDFLAG(IS_ANDROID)
namespace {

void PostDiscardOffscreenTab(TaskId task_id, tabs::TabInterface* tab) {
  if (!tab) {
    return;
  }
  // Post teardown so `tab.destroy()` never runs synchronously inside a
  // `WebContentsObserver` notification such as `DidFinishLoad`.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](TaskId task_id, TabHandle tab_handle) {
                       tabs::TabInterface* live_tab = tab_handle.Get();
                       if (!live_tab || !live_tab->GetContents()) {
                         return;
                       }
                       DiscardBackgroundTabForTask(
                           Profile::FromBrowserContext(
                               live_tab->GetContents()->GetBrowserContext()),
                           task_id, live_tab);
                     },
                     task_id, tab->GetHandle()));
}

}  // namespace
#endif

TabManagementTool::TabManagementTool(
    TaskId task_id,
    ToolDelegate& tool_delegate,
    int32_t window_id,
    ::ui::mojom::WindowOpenDisposition create_disposition)
    : Tool(task_id, tool_delegate),
      action_(Action::kCreate),
      create_disposition_(create_disposition),
      window_id_(window_id) {}

TabManagementTool::TabManagementTool(TaskId task_id,
                                     ToolDelegate& tool_delegate,
                                     Action action,
                                     TabHandle tab_handle)
    : Tool(task_id, tool_delegate), action_(action), target_tab_(tab_handle) {}

TabManagementTool::~TabManagementTool() {
#if BUILDFLAG(IS_ANDROID)
  if (unattached_offscreen_tab_) {
    PostDiscardOffscreenTab(task_id(), unattached_offscreen_tab_->Get());
  }
#endif
}

void TabManagementTool::Validate(DeprecatedToolCallback callback) {
  PostResponseTask(std::move(callback), MakeOkResult());
}

mojom::ActionResultPtr TabManagementTool::TimeOfUseValidation(
    const optimization_guide::proto::AnnotatedPageContent* last_observation) {
  if (action_ == kCreate) {
    return window_id_.has_value() ? ValidateWindowForCreateTab()
                                  : MakeOkResult();
  }
  tabs::TabInterface* tab = target_tab_.value().Get();
  if (!tab) {
    return MakeResult(mojom::ActionResultCode::kTabWentAway);
  }
  return ValidateBrowserWindow(tab->GetBrowserWindowInterface());
}

void TabManagementTool::Invoke(ToolResultCallback callback) {
  callback_ = std::move(callback);
  CHECK(window_id_.has_value() || target_tab_.has_value());

  // `kCreate` can provision an offscreen tab without a foreground window or
  // `TabListInterface`. Skip observing the foreground tab list and window-close
  // events in that case so closing a stopped foreground window (e.g. swiping
  // Chrome away) does not cancel offscreen tab provisioning.
  const bool use_offscreen_tab =
      action_ == kCreate && ShouldCreateOffscreenTab();
  TabListInterface* tab_list = nullptr;
  if (!use_offscreen_tab) {
    BrowserWindowInterface* browser_window_interface =
        window_id_.has_value()
            ? FindBrowserWindow(
                  SessionID::FromSerializedValue(window_id_.value()))
            : target_tab_.value().Get()->GetBrowserWindowInterface();
    tab_list = browser_window_interface
                   ? TabListInterface::From(browser_window_interface)
                   : nullptr;
    if (!tab_list) {
      PostResponseTask(
          std::move(callback_),
          ToolResult(ToolError(mojom::ActionResultCode::kWindowWentAway)));
      return;
    }

    tab_list_observation_.Observe(tab_list);

    // Watch for the window going away as well so we don't wait indefinitely.
    browser_did_close_subscription_ =
        browser_window_interface->RegisterBrowserDidClose(base::BindRepeating(
            &TabManagementTool::OnBrowserDidClose, base::Unretained(this)));
  }

  // Each of these functions result in a `TabListInterfaceObserver` call (or an
  // async offscreen tab callback) if they complete successfully. Otherwise,
  // they will fire `callback_` early and return.
  switch (action_) {
    case kCreate:
      CreateTab(tab_list);
      break;
    case kActivate:
      ActivateTab(tab_list);
      break;
    case kClose:
      CloseTab(tab_list);
      break;
  }
}

bool TabManagementTool::ShouldCreateOffscreenTab() {
#if BUILDFLAG(IS_ANDROID)
  return !base::android::ApplicationStatusListener::HasVisibleActivities() &&
         tool_delegate().SupportsOffscreenTabCreation();
#else
  return false;
#endif
}

mojom::ActionResultPtr TabManagementTool::ValidateWindowForCreateTab() {
  BrowserWindowInterface* browser =
      FindBrowserWindow(SessionID::FromSerializedValue(window_id_.value()));
  if (!ShouldCreateOffscreenTab()) {
    return ValidateBrowserWindow(browser);
  }
  if (browser && browser->GetProfile() != &tool_delegate().GetProfile()) {
    return MakeResult(mojom::ActionResultCode::kActionTargetCrossProfile,
                      /*requires_page_stabilization=*/false,
                      "The target window belongs to a different profile.");
  }
  return MakeOkResult();
}

void TabManagementTool::CreateTab(TabListInterface* tab_list) {
  CHECK(window_id_.has_value());
  CHECK(create_disposition_.has_value());
  if (!tab_list) {
    CreateOffscreenTab();
    return;
  }
  // Open a blank tab.
  tab_list->OpenTab(GURL(url::kAboutBlankURL), /*index=*/-1,
                    create_disposition_.value() ==
                        ::ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

void TabManagementTool::ActivateTab(TabListInterface* tab_list) {
  CHECK(target_tab_.has_value());
  // The tab might already be activated. In which case, treat that as a
  // successful tool invocation.
  if (target_tab_->Get()->IsActivated()) {
    PostResponseTask(std::move(callback_), ToolResult::Success());
    return;
  }

  tab_list->ActivateTab(*target_tab_);
}

void TabManagementTool::CloseTab(TabListInterface* tab_list) {
  CHECK(target_tab_.has_value());
  tab_list->CloseTab(*target_tab_);
}

void TabManagementTool::CreateOffscreenTab() {
#if BUILDFLAG(IS_ANDROID)
  CreateBackgroundTabForTask(&tool_delegate().GetProfile(), task_id(),
                             base::BindOnce(
                                 [](base::WeakPtr<TabManagementTool> tool,
                                    TaskId task_id, tabs::TabInterface* tab) {
                                   if (!tool) {
                                     PostDiscardOffscreenTab(task_id, tab);
                                     return;
                                   }
                                   tool->OnOffscreenTabCreated(tab);
                                 },
                                 weak_ptr_factory_.GetWeakPtr(), task_id()));
#else
  NOTREACHED();
#endif
}

void TabManagementTool::OnOffscreenTabCreated(tabs::TabInterface* tab) {
#if !BUILDFLAG(IS_ANDROID)
  NOTREACHED();
#else
  if (!callback_) {
    PostDiscardOffscreenTab(task_id(), tab);
    return;
  }
  if (!tab) {
    journal().Log(GURL(), task_id(), "CreateBackgroundTabForTask",
                  JournalDetailsBuilder()
                      .AddError("Offscreen tab creation failed")
                      .Build());
    PostResponseTask(
        std::move(callback_),
        ToolResult(ToolError(mojom::ActionResultCode::kNewTabCreationFailed,
                             "Failed to create offscreen tab for task.")));
    return;
  }
  target_tab_ = tab->GetHandle();
  unattached_offscreen_tab_ = target_tab_;
  journal().Log(GURL(), task_id(), "CreateBackgroundTabForTask",
                JournalDetailsBuilder().Add("Success", true).Build());
  PostResponseTask(std::move(callback_),
                   ToolResult(CreateTabToolResult(*target_tab_)));
#endif
}

std::string TabManagementTool::DebugString() const {
  return absl::StrFormat("TabManagementTool:%s", JournalEvent().c_str());
}

std::string TabManagementTool::JournalEvent() const {
  switch (action_) {
    case kCreate:
      return "CreateTab";
    case kActivate:
      return "ActivateTab";
    case kClose:
      return "CloseTab";
  }
}

std::unique_ptr<ObservationDelayController>
TabManagementTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  if (action_ != kCreate) {
    return nullptr;
  }

  return std::make_unique<ObservationDelayController>(task_id(), journal());
}

void TabManagementTool::UpdateTaskBeforeInvoke(
    ActorTask& task,
    DeprecatedToolCallback callback) const {
  if (action_ == kClose) {
    CHECK(target_tab_.has_value());
    task.RemoveActorSurface(ActorSurfaceHandle::From(*target_tab_));
  }
  std::move(callback).Run(MakeOkResult());
}

void TabManagementTool::UpdateTaskAfterInvoke(
    ActorTask& task,
    ToolResult result,
    ToolResultCallback callback) const {
  if (action_ == kCreate && target_tab_) {
    // On Android, background new-tab creation provisions a headless offscreen
    // tab owned by the per-task `BackgroundSession` (not in any foreground
    // `TabModel`). Once `ActorTask::AddActorSurface()` attaches it to the task,
    // the task's lifecycle owns its restoration or cleanup. Hand off ownership
    // here so `~TabManagementTool()` won't discard it, and only discard it if
    // `AddActorSurface()` fails to attach it.
    std::optional<TabHandle> offscreen_tab_to_discard =
        std::exchange(unattached_offscreen_tab_, std::nullopt);
    // TODO(crbug.com/591518862): This is brittle. ToolController shouldn't
    // require clients to propagate the ToolResult back.
    // Preserve `result` on success so callers (e.g. composite dispatchers) keep
    // the `CreateTabToolResult` payload attached during `Invoke`.
    task.AddActorSurface(
        ActorSurfaceHandle::From(*target_tab_),
        /*stop_task_on_detach=*/true,
        base::BindOnce(
            [](TaskId task_id, ToolResult invoke_result,
               std::optional<TabHandle> offscreen_tab_to_discard,
               mojom::ActionResultPtr add_tab_result) {
              if (!IsOk(*add_tab_result)) {
#if BUILDFLAG(IS_ANDROID)
                if (offscreen_tab_to_discard) {
                  PostDiscardOffscreenTab(task_id,
                                          offscreen_tab_to_discard->Get());
                }
#endif
                return ToolResult::FromDeprecatedActionResult(
                    std::move(add_tab_result));
              }
              return invoke_result;
            },
            task_id(), std::move(result), offscreen_tab_to_discard)
            .Then(std::move(callback)));
  } else {
    std::move(callback).Run(std::move(result));
  }
}

ActorSurfaceHandle TabManagementTool::GetTargetActorSurface() const {
  return target_tab_.has_value() ? ActorSurfaceHandle::From(*target_tab_)
                                 : ActorSurfaceHandle::Null();
}

void TabManagementTool::OnTabAdded(TabListInterface& tab_list,
                                   tabs::TabInterface* tab,
                                   int index) {
  if (!callback_ || action_ != kCreate || !tab) {
    return;
  }

  target_tab_ = tab->GetHandle();
  PostResponseTask(std::move(callback_),
                   ToolResult(CreateTabToolResult(*target_tab_)));
}

void TabManagementTool::OnActiveTabChanged(TabListInterface& tab_list,
                                           tabs::TabInterface* tab) {
  if (!callback_ || action_ != kActivate || !tab) {
    return;
  }

  if (*target_tab_ == tab->GetHandle()) {
    PostResponseTask(std::move(callback_), ToolResult::Success());
  }
}

void TabManagementTool::OnTabRemoved(TabListInterface& tab_list,
                                     tabs::TabInterface* tab,
                                     TabRemovedReason removed_reason) {
  // This fires once per removed tab, so a single handle comparison covers
  // every case that matters here: a removal of some other tab (e.g. the user
  // closing an unrelated tab while we wait for `target_tab_` to close or
  // activate) is ignored, and `target_tab_` is unset for kCreate until
  // OnTabAdded() runs, so removals during tab creation are ignored too.
  if (!callback_ || !tab || !target_tab_.has_value() ||
      *target_tab_ != tab->GetHandle()) {
    return;
  }

  // The tab we are waiting to activate closed unexpectedly.
  if (action_ == kActivate) {
    PostResponseTask(
        std::move(callback_),
        ToolResult(ToolError(mojom::ActionResultCode::kTabWentAway)));
    return;
  }

  // Handle tab removal when closing a tab.
  if (action_ == kClose) {
    // Our single tab should have been deleted, rather than moved elsewhere.
    if (!TabRemoveReasonUtils::WillDeleteTab(removed_reason)) {
      PostResponseTask(
          std::move(callback_),
          ToolResult(ToolError(mojom::ActionResultCode::kTabWentAway)));
      return;
    }

    PostResponseTask(std::move(callback_), ToolResult::Success());
    return;
  }
}

void TabManagementTool::OnTabCloseCancelled(TabListInterface& tab_list,
                                            tabs::TabInterface* tab) {
  if (!callback_ || action_ != kClose || !tab || !target_tab_.has_value() ||
      *target_tab_ != tab->GetHandle()) {
    return;
  }

  PostResponseTask(
      std::move(callback_),
      ToolResult(ToolError(mojom::ActionResultCode::kInvokeCanceled,
                           "Tab close was cancelled.")));
}

void TabManagementTool::OnTabListDestroyed(TabListInterface& tab_list) {
  tab_list_observation_.Reset();
}

void TabManagementTool::OnBrowserDidClose(BrowserWindowInterface* browser) {
  // If the window is destroyed in the interval after a tab action has been
  // invoked but before the action is completed, this ensures we don't hang
  // waiting for the action.
  if (callback_) {
    PostResponseTask(
        std::move(callback_),
        ToolResult(ToolError(mojom::ActionResultCode::kWindowWentAway)));
  }
}

}  // namespace actor
