// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_panes_api.h"

#include <optional>

#include "build/build_config.h"
#include "chrome/common/extensions/api/agent_panes.h"

#if !BUILDFLAG(IS_ANDROID)
#include <string>
#include <utility>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/profiles/profile.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/extension.h"
#include "ui/gfx/geometry/rect.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace extensions {

namespace {

#if BUILDFLAG(IS_ANDROID)
constexpr char kPanesNotSupportedError[] =
    "Agent panes are not supported on this platform.";
#else
using agent_api_utils::GetActiveBrowserForProfile;
using agent_api_utils::ParseId;
using agent_api_utils::ParseOrderedTabHandles;
using agent_api_utils::ResolveNormalWindow;
using agent_api_utils::ResolvePaneManager;
using agent_api_utils::ResolveTabHandle;
using agent_api_utils::ToExtensionTabId;

base::expected<gfx::Rect, std::string> ParsePaneBounds(
    const api::agent_panes::PaneBounds& bounds) {
  static constexpr char kInvalidPaneBoundsSizeError[] =
      "Pane bounds width and height must be positive.";
  static constexpr char kIncompletePaneBoundsOriginError[] =
      "Pane bounds left and top must be provided together.";
  static constexpr char kPaneBoundsOutOfRangeError[] =
      "Pane bounds coordinates are out of range.";

  if (bounds.width <= 0 || bounds.height <= 0) {
    return base::unexpected(kInvalidPaneBoundsSizeError);
  }
  if (bounds.left.has_value() != bounds.top.has_value()) {
    return base::unexpected(kIncompletePaneBoundsOriginError);
  }
  const gfx::Rect rect(bounds.left.value_or(0), bounds.top.value_or(0),
                       bounds.width, bounds.height);
  if (rect.width() != bounds.width || rect.height() != bounds.height) {
    return base::unexpected(kPaneBoundsOutOfRangeError);
  }
  return rect;
}

api::agent_panes::PaneMode ToApiPaneMode(agents::AgentPaneMode mode) {
  switch (mode) {
    case agents::AgentPaneMode::kCobrowse:
      return api::agent_panes::PaneMode::kCobrowse;
    case agents::AgentPaneMode::kTab:
      return api::agent_panes::PaneMode::kTab;
    case agents::AgentPaneMode::kPip:
      return api::agent_panes::PaneMode::kPip;
    case agents::AgentPaneMode::kHidden:
      return api::agent_panes::PaneMode::kHidden;
    case agents::AgentPaneMode::kClosed:
      return api::agent_panes::PaneMode::kClosed;
  }
  NOTREACHED();
}

agents::AgentPaneMode FromApiPaneMode(api::agent_panes::PaneMode mode) {
  switch (mode) {
    case api::agent_panes::PaneMode::kCobrowse:
      return agents::AgentPaneMode::kCobrowse;
    case api::agent_panes::PaneMode::kTab:
      return agents::AgentPaneMode::kTab;
    case api::agent_panes::PaneMode::kPip:
      return agents::AgentPaneMode::kPip;
    case api::agent_panes::PaneMode::kHidden:
      return agents::AgentPaneMode::kHidden;
    case api::agent_panes::PaneMode::kClosed:
      return agents::AgentPaneMode::kClosed;
    case api::agent_panes::PaneMode::kNone:
      return agents::AgentPaneMode::kCobrowse;
  }
  NOTREACHED();
}

api::agent_panes::PaneChangeReason ToApiPaneChangeReason(
    agents::AgentPaneChangeReason reason) {
  switch (reason) {
    case agents::AgentPaneChangeReason::kApi:
      return api::agent_panes::PaneChangeReason::kApi;
    case agents::AgentPaneChangeReason::kUserAction:
      return api::agent_panes::PaneChangeReason::kUserAction;
    case agents::AgentPaneChangeReason::kBindingReplaced:
      return api::agent_panes::PaneChangeReason::kBindingReplaced;
    case agents::AgentPaneChangeReason::kTabClosed:
      return api::agent_panes::PaneChangeReason::kTabClosed;
    case agents::AgentPaneChangeReason::kTabDetachedToOtherWindow:
      return api::agent_panes::PaneChangeReason::kTabDetachedToOtherWindow;
    case agents::AgentPaneChangeReason::kNavigatedAway:
      return api::agent_panes::PaneChangeReason::kNavigatedAway;
  }
  NOTREACHED();
}

api::agent_panes::PaneInfo ToApiPaneInfo(const agents::AgentPaneInfo& info) {
  api::agent_panes::PaneInfo api_info;
  api_info.pane_id = info.pane_id;
  api_info.url = info.url.spec();
  api_info.mode = ToApiPaneMode(info.mode);
  if (info.window_id && info.window_id->is_valid()) {
    api_info.window_id = info.window_id->id();
  }
  if (info.tab != tabs::TabHandle::Null()) {
    api_info.tab_id = ToExtensionTabId(info.tab);
  }
  api_info.target_tabs.reserve(info.target_tabs.size());
  for (tabs::TabHandle handle : info.target_tabs) {
    if (std::optional<int> tab_id = ToExtensionTabId(handle)) {
      api_info.target_tabs.push_back(*tab_id);
    }
  }
  api_info.task_id = info.conversation_id;
  return api_info;
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

#if !BUILDFLAG(IS_ANDROID)
void DispatchAgentPanesPresentationChanged(
    content::BrowserContext* browser_context,
    const agents::AgentPanePresentationChange& change) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  api::agent_panes::PanePresentationChange api_change;
  api_change.pane_id = change.pane_id;
  api_change.previous_mode = ToApiPaneMode(change.previous_mode);
  api_change.new_mode = ToApiPaneMode(change.new_mode);
  api_change.reason = ToApiPaneChangeReason(change.reason);
  api_change.pane = ToApiPaneInfo(change.pane);
  if (change.detached_tab != tabs::TabHandle::Null()) {
    api_change.detached_tab_id = ToExtensionTabId(change.detached_tab);
  }

  auto event = std::make_unique<Event>(
      events::AGENT_PANES_ON_PANE_PRESENTATION_CHANGED,
      api::agent_panes::OnPanePresentationChanged::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_panes::OnPanePresentationChanged::Create(api_change)),
      browser_context);
  event_router->DispatchEventToExtension(change.agent_id, std::move(event));
}
#endif  // !BUILDFLAG(IS_ANDROID)

AgentPanesCreatePaneFunction::AgentPanesCreatePaneFunction() = default;
AgentPanesCreatePaneFunction::~AgentPanesCreatePaneFunction() = default;

// TODO(crbug.com/595634851): Before shipping beyond ApiAgent, for `mode: "pip"`
// (since `CreateDefaultFloatingWindow()` hardcodes `from_user_gesture = true`):
// (1) protect agent permission dialogs against occlusion by always-on-top pip
//     panes (matching standard permission prompts),
// (2) gate creating a pip pane on a user gesture, and
// (3) cap the number of concurrent pip panes per agent.
ExtensionFunction::ResponseAction AgentPanesCreatePaneFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::CreatePane::Params> params =
      api::agent_panes::CreatePane::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::CreatePaneOptions options;
  options.url = ExtensionTabUtil::ResolvePossiblyRelativeURL(
      params->options.url, extension());
  options.mode = FromApiPaneMode(params->options.mode);
  options.active = params->options.active.value_or(true);
  // TODO(crbug.com/595634851): Scope implicit tab authorization to a focused
  // window's active tab instead of forwarding raw `user_gesture()`, so a click
  // in an extension page, popup, or pip pane cannot skip `startTask()` prompts
  // for active tabs in unfocused or minimized windows.
  options.initiated_by_user_gesture = user_gesture();

  if (params->options.task_id) {
    ASSIGN_OR_RETURN(
        std::string task_id, ParseId(*params->options.task_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    options.conversation_id = std::move(task_id);
  }

  if (params->options.target_tabs) {
    ASSIGN_OR_RETURN(
        options.target_tabs,
        ParseOrderedTabHandles(*params->options.target_tabs, browser_context(),
                               extension()),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }

  if (options.mode == agents::AgentPaneMode::kPip &&
      params->options.pip_bounds) {
    ASSIGN_OR_RETURN(
        options.pip_bounds, ParsePaneBounds(*params->options.pip_bounds),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }

  if (options.mode == agents::AgentPaneMode::kTab) {
    Profile* profile = Profile::FromBrowserContext(browser_context());
    if (params->options.window_id) {
      ASSIGN_OR_RETURN(options.window,
                       ResolveNormalWindow(*params->options.window_id, profile),
                       [&](std::string error) {
                         return RespondNow(Error(std::move(error)));
                       });
    } else {
      options.window = GetActiveBrowserForProfile(profile);
    }
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo created,
      pane_manager->CreatePane(extension_id(), std::move(options)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent_panes::CreatePane::Results::Create(ToApiPaneInfo(created))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesCreatePaneFromTabFunction::AgentPanesCreatePaneFromTabFunction() =
    default;
AgentPanesCreatePaneFromTabFunction::~AgentPanesCreatePaneFromTabFunction() =
    default;

ExtensionFunction::ResponseAction AgentPanesCreatePaneFromTabFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::CreatePaneFromTab::Params> params =
      api::agent_panes::CreatePaneFromTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      tabs::TabHandle tab_handle,
      ResolveTabHandle(params->tab_id, browser_context(), extension()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::CreatePaneFromTabOptions options;
  // TODO(crbug.com/595634851): Scope implicit tab authorization to a focused
  // window's active tab instead of forwarding raw `user_gesture()`, so a click
  // in an extension page, popup, or pip pane cannot skip `startTask()` prompts
  // for active tabs in unfocused or minimized windows.
  options.initiated_by_user_gesture = user_gesture();
  ASSIGN_OR_RETURN(
      options.target_tabs,
      ParseOrderedTabHandles(params->options.target_tabs, browser_context(),
                             extension()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (params->options.task_id) {
    ASSIGN_OR_RETURN(
        std::string task_id, ParseId(*params->options.task_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    options.conversation_id = std::move(task_id);
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo claimed,
      pane_manager->CreatePaneFromTab(extension_id(), tab_handle,
                                      std::move(options)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(
      ArgumentList(api::agent_panes::CreatePaneFromTab::Results::Create(
          ToApiPaneInfo(claimed))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesBindToTabsFunction::AgentPanesBindToTabsFunction() = default;
AgentPanesBindToTabsFunction::~AgentPanesBindToTabsFunction() = default;

ExtensionFunction::ResponseAction AgentPanesBindToTabsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::BindToTabs::Params> params =
      api::agent_panes::BindToTabs::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      std::vector<tabs::TabHandle> target_tabs,
      ParseOrderedTabHandles(params->target_tabs, browser_context(),
                             extension()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo updated,
      pane_manager->BindToTabs(extension_id(), params->pane_id,
                               std::move(target_tabs)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent_panes::BindToTabs::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesShowAsTabFunction::AgentPanesShowAsTabFunction() = default;
AgentPanesShowAsTabFunction::~AgentPanesShowAsTabFunction() = default;

ExtensionFunction::ResponseAction AgentPanesShowAsTabFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::ShowAsTab::Params> params =
      api::agent_panes::ShowAsTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  Profile* profile = Profile::FromBrowserContext(browser_context());
  agents::ShowAsTabOptions options;
  if (params->options) {
    options.active = params->options->active.value_or(true);
    options.index = params->options->index;
    if (params->options->window_id) {
      ASSIGN_OR_RETURN(
          options.window,
          ResolveNormalWindow(*params->options->window_id, profile),
          [&](std::string error) {
            return RespondNow(Error(std::move(error)));
          });
    }
  }
  if (!options.window) {
    std::optional<agents::AgentPaneInfo> existing =
        pane_manager->GetPane(params->pane_id);
    if (existing && existing->agent_id == extension_id() &&
        (existing->mode == agents::AgentPaneMode::kHidden ||
         existing->mode == agents::AgentPaneMode::kPip)) {
      options.window = GetActiveBrowserForProfile(profile);
    }
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo updated,
      pane_manager->ShowAsTab(extension_id(), params->pane_id, options),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent_panes::ShowAsTab::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesShowAsPipFunction::AgentPanesShowAsPipFunction() = default;
AgentPanesShowAsPipFunction::~AgentPanesShowAsPipFunction() = default;

// TODO(crbug.com/595634851): Before shipping beyond ApiAgent:
// (1) protect agent permission dialogs against occlusion by always-on-top pip
//     panes (matching standard permission prompts),
// (2) gate showAsPip() on a user gesture, and
// (3) cap the number of concurrent pip panes per agent.
ExtensionFunction::ResponseAction AgentPanesShowAsPipFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::ShowAsPip::Params> params =
      api::agent_panes::ShowAsPip::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::ShowAsPipOptions options;
  if (params->options && params->options->bounds) {
    ASSIGN_OR_RETURN(
        options.bounds, ParsePaneBounds(*params->options->bounds),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo updated,
      pane_manager->ShowAsPip(extension_id(), params->pane_id, options),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent_panes::ShowAsPip::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesSetPaneTaskFunction::AgentPanesSetPaneTaskFunction() = default;
AgentPanesSetPaneTaskFunction::~AgentPanesSetPaneTaskFunction() = default;

ExtensionFunction::ResponseAction AgentPanesSetPaneTaskFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::SetPaneTask::Params> params =
      api::agent_panes::SetPaneTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  std::optional<std::string> task_id;
  if (params->task_id) {
    ASSIGN_OR_RETURN(
        std::string parsed_id, ParseId(*params->task_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    task_id = std::move(parsed_id);
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo updated,
      pane_manager->SetPaneConversation(extension_id(), params->pane_id,
                                        std::move(task_id)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent_panes::SetPaneTask::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesGetPanesFunction::AgentPanesGetPanesFunction() = default;
AgentPanesGetPanesFunction::~AgentPanesGetPanesFunction() = default;

ExtensionFunction::ResponseAction AgentPanesGetPanesFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::GetPanes::Params> params =
      api::agent_panes::GetPanes::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::PaneFilter filter;
  filter.agent_id = extension_id();
  if (params->filter) {
    if (params->filter->mode != api::agent_panes::PaneMode::kNone) {
      filter.mode = FromApiPaneMode(params->filter->mode);
    }
    if (params->filter->task_id) {
      filter.conversation_id = *params->filter->task_id;
    }
    if (params->filter->window_id) {
      filter.window_id =
          SessionID::FromSerializedValue(*params->filter->window_id);
    }
    if (params->filter->target_tab) {
      base::expected<tabs::TabHandle, std::string> handle = ResolveTabHandle(
          *params->filter->target_tab, browser_context(), extension());
      if (!handle.has_value()) {
        std::vector<api::agent_panes::PaneInfo> empty;
        return RespondNow(
            ArgumentList(api::agent_panes::GetPanes::Results::Create(empty)));
      }
      filter.target_tab = *handle;
    }
  }

  std::vector<agents::AgentPaneInfo> panes = pane_manager->GetPanes(filter);
  std::vector<api::agent_panes::PaneInfo> result;
  result.reserve(panes.size());
  for (const agents::AgentPaneInfo& pane : panes) {
    result.push_back(ToApiPaneInfo(pane));
  }
  return RespondNow(
      ArgumentList(api::agent_panes::GetPanes::Results::Create(result)));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesGetCurrentPaneFunction::AgentPanesGetCurrentPaneFunction() = default;
AgentPanesGetCurrentPaneFunction::~AgentPanesGetCurrentPaneFunction() = default;

ExtensionFunction::ResponseAction AgentPanesGetCurrentPaneFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  content::WebContents* sender_wc = GetSenderWebContents();
  if (!sender_wc) {
    return RespondNow(WithArguments(base::Value()));
  }
  std::optional<agents::AgentPaneInfo> pane =
      pane_manager->GetPaneForWebContents(sender_wc);
  if (!pane || pane->agent_id != extension_id()) {
    return RespondNow(WithArguments(base::Value()));
  }
  return RespondNow(ArgumentList(
      api::agent_panes::GetCurrentPane::Results::Create(ToApiPaneInfo(*pane))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentPanesClosePaneFunction::AgentPanesClosePaneFunction() = default;
AgentPanesClosePaneFunction::~AgentPanesClosePaneFunction() = default;

ExtensionFunction::ResponseAction AgentPanesClosePaneFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_panes::ClosePane::Params> params =
      api::agent_panes::ClosePane::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  base::expected<void, std::string> result =
      pane_manager->ClosePane(extension_id(), params->pane_id);
  if (!result.has_value()) {
    return RespondNow(Error(std::move(result.error())));
  }
  return RespondNow(NoArguments());
#endif  // BUILDFLAG(IS_ANDROID)
}

}  // namespace extensions
