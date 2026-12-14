// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/undo_close_tab_tool.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/actor/tools/observation_delay_controller.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "chrome/browser/actor/tools/tool_delegate.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_types.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/tab_model/android_live_tab_context.h"
#else
// The dep for this header is only added off Android, and gn check ignores
// preprocessor guards.
#include "chrome/browser/ui/browser_live_tab_context.h"  // nogncheck
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#endif

namespace actor {

namespace {

std::optional<SessionID> FindMostRecentClosedTabId(
    const sessions::TabRestoreService& service) {
  for (const auto& entry : service.entries()) {
    if (entry->type == sessions::tab_restore::Type::TAB) {
      return entry->id;
    }
  }
  return std::nullopt;
}

#if !BUILDFLAG(IS_ANDROID)
bool IsUsableNormalBrowser(const BrowserWindowInterface* browser) {
  return browser && browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
         !browser->IsDeleteScheduled();
}
#endif

sessions::LiveTabContext* ResolveLiveTabContext(Profile& profile,
                                                SessionID window_id) {
#if BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/583989975): Restore the tab into its group on Android.
  return AndroidLiveTabContext::FindContextWithID(window_id, &profile);
#else
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(&profile);
  if (!collection) {
    return nullptr;
  }
  BrowserWindowInterface* browser =
      window_id.is_valid() ? collection->FindBrowserWithID(window_id) : nullptr;
  if (!IsUsableNormalBrowser(browser)) {
    browser = nullptr;
    collection->ForEach(
        [&browser](BrowserWindowInterface* candidate) {
          if (IsUsableNormalBrowser(candidate)) {
            browser = candidate;
            return false;
          }
          return true;
        },
        BrowserCollection::Order::kActivation);
  }
  if (!browser) {
    return nullptr;
  }
  return BrowserLiveTabContext::From(browser);
#endif
}

}  // namespace

// static
UndoCloseTabTool::LiveTabContextResolver
UndoCloseTabTool::DefaultLiveTabContextResolver() {
  return base::BindRepeating(&ResolveLiveTabContext);
}

UndoCloseTabTool::UndoCloseTabTool(
    TaskId task_id,
    ToolDelegate& tool_delegate,
    SessionID window_id,
    LiveTabContextResolver live_tab_context_resolver)
    : Tool(task_id, tool_delegate),
      window_id_(window_id),
      live_tab_context_resolver_(std::move(live_tab_context_resolver)) {}

UndoCloseTabTool::~UndoCloseTabTool() = default;

void UndoCloseTabTool::Validate(DeprecatedToolCallback callback) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(&tool_delegate().GetProfile());
  if (!service) {
    PostResponseTask(
        std::move(callback),
        MakeResult(mojom::ActionResultCode::kUndoCloseTabServiceUnavailable));
    return;
  }

  if (service->IsLoaded()) {
    FinishValidation(*service, std::move(callback));
    return;
  }

  validate_callback_ = std::move(callback);
  tab_restore_observation_.Observe(service);
  // Must stay last: the load can finish synchronously and re-enter this tool.
  service->LoadTabsFromLastSession();
}

void UndoCloseTabTool::Invoke(ToolResultCallback callback) {
  sessions::TabRestoreService* service =
      TabRestoreServiceFactory::GetForProfile(&tool_delegate().GetProfile());
  if (!service || !service->IsLoaded()) {
    PostResponseTask(
        std::move(callback),
        ToolResult(ToolError(
            mojom::ActionResultCode::kUndoCloseTabServiceUnavailable)));
    return;
  }

  std::optional<SessionID> tab_id = FindMostRecentClosedTabId(*service);
  if (!tab_id) {
    PostResponseTask(
        std::move(callback),
        ToolResult(
            ToolError(mojom::ActionResultCode::kUndoCloseTabNoClosedEntries)));
    return;
  }

  sessions::LiveTabContext* context =
      live_tab_context_resolver_.Run(tool_delegate().GetProfile(), window_id_);
  if (!context) {
    PostResponseTask(
        std::move(callback),
        ToolResult(ToolError(mojom::ActionResultCode::kWindowWentAway)));
    return;
  }

  // TODO(crbug.com/583989975): Decide whether to safety-check the restored URL.
  //
  // The restore can close the window that owns the context, so neither is used
  // after this call.
  using RestoreResult = sessions::TabRestoreService::RestoreResult;
  RestoreResult result = service->RestoreEntryById(
      context, *tab_id, ui::mojom::WindowOpenDisposition::kUnknown);

  // TODO(crbug.com/583989975): Decide whether the reload is attributed to the
  // actor task.
  if (result.status != RestoreResult::Status::kRestored ||
      result.restored_tabs.empty()) {
    PostResponseTask(std::move(callback),
                     ToolResult(ToolError(
                         mojom::ActionResultCode::kUndoCloseTabRestoreFailed)));
    return;
  }

  PostResponseTask(std::move(callback), ToolResult::Success());
}

void UndoCloseTabTool::Cancel() {
  tab_restore_observation_.Reset();
  if (!validate_callback_) {
    return;
  }
  PostResponseTask(std::move(validate_callback_),
                   MakeResult(mojom::ActionResultCode::kInvokeCanceled));
}

std::string UndoCloseTabTool::DebugString() const {
  return absl::StrFormat("UndoCloseTabTool:window_id(%d)", window_id_.id());
}

std::string UndoCloseTabTool::JournalEvent() const {
  return "UndoCloseTab";
}

std::unique_ptr<ObservationDelayController>
UndoCloseTabTool::GetObservationDelayer(
    ObservationDelayController::PageStabilityConfig page_stability_config) {
  return nullptr;
}

ActorSurfaceHandle UndoCloseTabTool::GetTargetActorSurface() const {
  return ActorSurfaceHandle::Null();
}

void UndoCloseTabTool::TabRestoreServiceChanged(
    sessions::TabRestoreService* service) {}

void UndoCloseTabTool::TabRestoreServiceDestroyed(
    sessions::TabRestoreService* service) {
  tab_restore_observation_.Reset();
  if (!validate_callback_) {
    return;
  }
  PostResponseTask(
      std::move(validate_callback_),
      MakeResult(mojom::ActionResultCode::kUndoCloseTabServiceUnavailable));
}

void UndoCloseTabTool::TabRestoreServiceLoaded(
    sessions::TabRestoreService* service) {
  tab_restore_observation_.Reset();
  if (!validate_callback_) {
    return;
  }
  FinishValidation(*service, std::move(validate_callback_));
}

void UndoCloseTabTool::FinishValidation(
    const sessions::TabRestoreService& service,
    DeprecatedToolCallback callback) {
  if (!FindMostRecentClosedTabId(service)) {
    PostResponseTask(
        std::move(callback),
        MakeResult(mojom::ActionResultCode::kUndoCloseTabNoClosedEntries));
    return;
  }

  sessions::LiveTabContext* context =
      live_tab_context_resolver_.Run(tool_delegate().GetProfile(), window_id_);
  if (!context) {
    PostResponseTask(std::move(callback),
                     MakeResult(mojom::ActionResultCode::kWindowWentAway));
    return;
  }

  PostResponseTask(std::move(callback), MakeOkResult());
}

}  // namespace actor
