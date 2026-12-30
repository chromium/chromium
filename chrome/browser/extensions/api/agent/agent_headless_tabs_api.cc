// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_headless_tabs_api.h"

#include <optional>
#include <utility>

#include "build/build_config.h"
#include "chrome/common/extensions/api/agent_headless_tabs.h"

#if !BUILDFLAG(IS_ANDROID)
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/extensions/api/agent/agent_api_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "components/tabs/public/tab_interface.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/extension_event_histogram_value.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace extensions {

namespace {

#if BUILDFLAG(IS_ANDROID)
constexpr char kHeadlessTabsNotSupportedError[] =
    "Headless tabs are not supported on this platform.";
#else
constexpr char kHeadlessTabNotFoundError[] = "Headless tab not found.";
constexpr char kNoEligibleWindowError[] = "No eligible browser window found.";

base::expected<agents::AgentHeadlessTabManager*, std::string>
ResolveHeadlessTabManager(content::BrowserContext* browser_context,
                          const ExtensionId& extension_id) {
  ASSIGN_OR_RETURN(
      agents::AgentService * service,
      agent_api_utils::ResolveAgentService(browser_context, extension_id));
  agents::AgentHeadlessTabManager* manager = service->GetHeadlessTabManager();
  if (!manager) {
    return base::unexpected(agent_api_utils::kAgentsNotAvailableError);
  }
  return manager;
}

api::agent_headless_tabs::HeadlessTab ToApiHeadlessTab(
    const agents::AgentHeadlessTabInfo& info) {
  api::agent_headless_tabs::HeadlessTab api_tab;
  api_tab.id = info.id;
  api_tab.navigable_id = info.navigable_id;
  api_tab.task_id = info.task_id;
  api_tab.url = info.url.spec();
  api_tab.title = base::UTF16ToUTF8(info.title);
  if (info.fav_icon_url.is_valid()) {
    api_tab.fav_icon_url = info.fav_icon_url.spec();
  }
  return api_tab;
}

api::agent_headless_tabs::HeadlessTabRemoveReason ToApiHeadlessTabRemoveReason(
    agents::AgentHeadlessTabRemoveReason reason) {
  switch (reason) {
    case agents::AgentHeadlessTabRemoveReason::kClosed:
      return api::agent_headless_tabs::HeadlessTabRemoveReason::kClosed;
    case agents::AgentHeadlessTabRemoveReason::kPromoted:
      return api::agent_headless_tabs::HeadlessTabRemoveReason::kPromoted;
  }
  NOTREACHED();
}

base::expected<BrowserWindowInterface*, std::string> ResolveTargetWindow(
    Profile* profile,
    std::optional<int> window_id) {
  if (window_id.has_value()) {
    return agent_api_utils::ResolveNormalWindow(*window_id, profile);
  }
  BrowserWindowInterface* active =
      agent_api_utils::GetActiveBrowserForProfile(profile);
  if (!active) {
    return base::unexpected(kNoEligibleWindowError);
  }
  return active;
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

#if !BUILDFLAG(IS_ANDROID)
void DispatchAgentHeadlessTabCreated(content::BrowserContext* browser_context,
                                     const agents::AgentHeadlessTabInfo& tab) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  auto event = std::make_unique<Event>(
      events::AGENT_HEADLESS_TABS_ON_CREATED,
      api::agent_headless_tabs::OnCreated::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_headless_tabs::OnCreated::Create(ToApiHeadlessTab(tab))),
      browser_context);
  event_router->DispatchEventToExtension(tab.agent_id, std::move(event));
}

void DispatchAgentHeadlessTabUpdated(content::BrowserContext* browser_context,
                                     int headless_tab_id,
                                     const agents::AgentHeadlessTabInfo& tab) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  auto event =
      std::make_unique<Event>(events::AGENT_HEADLESS_TABS_ON_UPDATED,
                              api::agent_headless_tabs::OnUpdated::kEventName,
                              base::MakeRefCounted<EventArgs>(
                                  api::agent_headless_tabs::OnUpdated::Create(
                                      headless_tab_id, ToApiHeadlessTab(tab))),
                              browser_context);
  event_router->DispatchEventToExtension(tab.agent_id, std::move(event));
}

void DispatchAgentHeadlessTabRemoved(
    content::BrowserContext* browser_context,
    const ExtensionId& agent_id,
    int headless_tab_id,
    agents::AgentHeadlessTabRemoveReason reason) {
  EventRouter* event_router = EventRouter::Get(browser_context);
  if (!event_router) {
    return;
  }
  auto event = std::make_unique<Event>(
      events::AGENT_HEADLESS_TABS_ON_REMOVED,
      api::agent_headless_tabs::OnRemoved::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent_headless_tabs::OnRemoved::Create(
              headless_tab_id, ToApiHeadlessTabRemoveReason(reason))),
      browser_context);
  event_router->DispatchEventToExtension(agent_id, std::move(event));
}
#endif  // !BUILDFLAG(IS_ANDROID)

AgentHeadlessTabsCreateFunction::AgentHeadlessTabsCreateFunction() = default;
AgentHeadlessTabsCreateFunction::~AgentHeadlessTabsCreateFunction() = default;

// TODO(crbug.com/593046030): Gate headless tabs behind a per-agent capability
// toggle and an enterprise policy switch, and also gate `adoptFromTab()` and
// `toTab()` on the `Capability::kTabs` tab-access toggle via `kApiCapabilities`
// in `chrome/browser/agents/agent_capabilities.cc`.
ExtensionFunction::ResponseAction AgentHeadlessTabsCreateFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_headless_tabs::Create::Params> params =
      api::agent_headless_tabs::Create::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kHeadlessTabsNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabManager * manager,
      ResolveHeadlessTabManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  ASSIGN_OR_RETURN(
      std::string task_id, agent_api_utils::ParseId(params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabInfo info,
      manager->Create(extension_id(), task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  return RespondNow(
      ArgumentList(api::agent_headless_tabs::Create::Results::Create(
          ToApiHeadlessTab(info))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentHeadlessTabsCloseFunction::AgentHeadlessTabsCloseFunction() = default;
AgentHeadlessTabsCloseFunction::~AgentHeadlessTabsCloseFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsCloseFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_headless_tabs::Close::Params> params =
      api::agent_headless_tabs::Close::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kHeadlessTabsNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabManager * manager,
      ResolveHeadlessTabManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  base::expected<void, std::string> result =
      manager->Close(extension_id(), params->headless_tab_id);
  if (!result.has_value()) {
    return RespondNow(Error(std::move(result.error())));
  }
  return RespondNow(NoArguments());
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentHeadlessTabsAdoptFromTabFunction::AgentHeadlessTabsAdoptFromTabFunction() =
    default;
AgentHeadlessTabsAdoptFromTabFunction::
    ~AgentHeadlessTabsAdoptFromTabFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsAdoptFromTabFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_headless_tabs::AdoptFromTab::Params> params =
      api::agent_headless_tabs::AdoptFromTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kHeadlessTabsNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabManager * manager,
      ResolveHeadlessTabManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  ASSIGN_OR_RETURN(
      std::string task_id, agent_api_utils::ParseId(params->task_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  ASSIGN_OR_RETURN(
      tabs::TabHandle handle,
      agent_api_utils::ResolveTabHandle(params->tab_id, browser_context(),
                                        extension()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabInfo info,
      manager->AdoptFromTab(extension_id(), task_id, handle),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  return RespondNow(
      ArgumentList(api::agent_headless_tabs::AdoptFromTab::Results::Create(
          ToApiHeadlessTab(info))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentHeadlessTabsToTabFunction::AgentHeadlessTabsToTabFunction() = default;
AgentHeadlessTabsToTabFunction::~AgentHeadlessTabsToTabFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsToTabFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_headless_tabs::ToTab::Params> params =
      api::agent_headless_tabs::ToTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kHeadlessTabsNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabManager * manager,
      ResolveHeadlessTabManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  Profile* profile = Profile::FromBrowserContext(browser_context());
  std::optional<int> requested_window_id;
  if (params->options && params->options->window_id) {
    requested_window_id = *params->options->window_id;
  }
  ASSIGN_OR_RETURN(
      BrowserWindowInterface * target_window,
      ResolveTargetWindow(profile, requested_window_id),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  agents::PromoteHeadlessTabOptions promote_options;
  promote_options.window = target_window;
  if (params->options) {
    promote_options.index = params->options->index;
    promote_options.active = params->options->active.value_or(false);
    promote_options.unmute = params->options->unmute.value_or(false);
  }
  promote_options.has_user_gesture = user_gesture();

  ASSIGN_OR_RETURN(
      agents::PromotedHeadlessTabInfo promoted,
      manager->ToTab(extension_id(), params->headless_tab_id,
                     std::move(promote_options)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  api::agent_headless_tabs::PromotedTabInfo api_info;
  api_info.tab_id = promoted.tab_id;
  api_info.window_id = promoted.window_id.id();
  return RespondNow(
      ArgumentList(api::agent_headless_tabs::ToTab::Results::Create(api_info)));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentHeadlessTabsGetFunction::AgentHeadlessTabsGetFunction() = default;
AgentHeadlessTabsGetFunction::~AgentHeadlessTabsGetFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsGetFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_headless_tabs::Get::Params> params =
      api::agent_headless_tabs::Get::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kHeadlessTabsNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabManager * manager,
      ResolveHeadlessTabManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  std::optional<agents::AgentHeadlessTabInfo> info =
      manager->Get(extension_id(), params->headless_tab_id);
  if (!info) {
    return RespondNow(Error(kHeadlessTabNotFoundError));
  }
  return RespondNow(ArgumentList(
      api::agent_headless_tabs::Get::Results::Create(ToApiHeadlessTab(*info))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentHeadlessTabsQueryFunction::AgentHeadlessTabsQueryFunction() = default;
AgentHeadlessTabsQueryFunction::~AgentHeadlessTabsQueryFunction() = default;

ExtensionFunction::ResponseAction AgentHeadlessTabsQueryFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent_headless_tabs::Query::Params> params =
      api::agent_headless_tabs::Query::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kHeadlessTabsNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentHeadlessTabManager * manager,
      ResolveHeadlessTabManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });
  std::optional<std::string> task_id_filter;
  if (params->task_id) {
    ASSIGN_OR_RETURN(
        task_id_filter, agent_api_utils::ParseId(*params->task_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
  }
  std::vector<agents::AgentHeadlessTabInfo> tabs = manager->Query(
      extension_id(), task_id_filter
                          ? std::optional<std::string_view>(*task_id_filter)
                          : std::nullopt);
  std::vector<api::agent_headless_tabs::HeadlessTab> api_tabs;
  api_tabs.reserve(tabs.size());
  for (const agents::AgentHeadlessTabInfo& info : tabs) {
    api_tabs.push_back(ToApiHeadlessTab(info));
  }
  return RespondNow(
      ArgumentList(api::agent_headless_tabs::Query::Results::Create(api_tabs)));
#endif  // BUILDFLAG(IS_ANDROID)
}

}  // namespace extensions
