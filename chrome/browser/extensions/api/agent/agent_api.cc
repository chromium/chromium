// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_api.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_navigation_review.h"
#include "chrome/browser/agents/agent_permissions_manager.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/agents/agent_task_permission_request.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/common/extensions/api/agent.h"
#include "chrome/common/extensions/api/tabs.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/api/constants.h"
#include "extensions/browser/event_router.h"
#include "extensions/browser/event_router_factory.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/error_utils.h"
#include "extensions/common/extension.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/values.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/views/agents/agent_side_panel_coordinator.h"
#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"
#include "components/sessions/core/session_id.h"
#include "ui/gfx/geometry/rect.h"
#endif

namespace extensions {

namespace {

constexpr size_t kMaxConversations = 100;
constexpr size_t kMaxIdLength = 256;
constexpr size_t kMaxShortcuts = 10;
constexpr size_t kMaxTaskOrigins = 100;
constexpr size_t kMaxTaskTabs = 100;
constexpr size_t kMaxTabStates = 100;
constexpr size_t kMaxTextLength = 256;
// Largest timestamp representable by an ECMAScript Date (in milliseconds).
constexpr int64_t kMaxDateMs = 8'640'000'000'000'000;

constexpr char kAgentsNotAvailableError[] = "Agents are not available.";
constexpr char kPermissionDeniedError[] = "Permission denied.";
constexpr char kTabReadPermissionDeniedError[] =
    "Tab does not have read permission: *.";
constexpr char kTabWritePermissionDeniedError[] =
    "Tab does not have write permission: *.";
constexpr char kTooManyConversationsError[] =
    "Too many conversations: maximum is *.";
constexpr char kTooManyShortcutsError[] = "Too many shortcuts: maximum is *.";
constexpr char kTooManyReadTabsError[] = "Too many read tabs: maximum is *.";
constexpr char kTooManyWriteTabsError[] = "Too many write tabs: maximum is *.";
constexpr char kTooManyDoneTabsError[] = "Too many done tabs: maximum is *.";
constexpr char kTooManyTabStatesError[] = "Too many tab states: maximum is *.";
constexpr char kTooManyOriginsError[] = "Too many origins: maximum is *.";
constexpr char kEmptyIdError[] = "ID must not be empty.";
constexpr char kDuplicateIdError[] = "Duplicate ID: *.";
constexpr char kDuplicateTabIdError[] = "Duplicate tab ID: *.";
constexpr char kConversationNotFoundError[] = "Conversation not found: *.";
constexpr char kTaskAlreadyActiveError[] =
    "Conversation already has an active task: *.";
constexpr char kNoActiveTaskError[] = "Conversation has no active task: *.";
constexpr char kNoTaskAllowedOriginsError[] =
    "Conversation has no active or completed task: *.";
constexpr char kNavigationReviewNotFoundError[] =
    "Navigation review request not found: *.";
constexpr char kInvalidOriginError[] = "Invalid origin: *.";
constexpr char kInvalidOriginSettingsError[] = "Invalid origin settings.";
constexpr char kSessionAttachFailedError[] =
    "Session not found or already attached: *.";
constexpr char kTextTooLongError[] = "* is limited to * characters.";
constexpr char kEmptyTitleError[] = "Title must not be empty.";
constexpr char kControlCharacterError[] =
    "* must not contain control characters.";
constexpr char kInvalidLastActivityTimeError[] =
    "lastActivityTime must be between 0 and * milliseconds.";
#if BUILDFLAG(IS_ANDROID)
constexpr char kPanesNotSupportedError[] =
    "Agent panes are not supported on this platform.";
#else
constexpr size_t kMaxPaneTargetTabs = 100;
constexpr char kTooManyPaneTargetTabsError[] =
    "Too many target tabs: maximum is *.";
constexpr char kWindowNotFoundError[] = "Window not found: *.";
#endif  // BUILDFLAG(IS_ANDROID)

// Validates an ID chosen by the agent. IDs are opaque and never rendered, so
// unlike display text they are not sanitized.
base::expected<std::string, std::string> ParseId(std::string_view input) {
  if (input.empty()) {
    return base::unexpected(kEmptyIdError);
  }
  // Count UTF-16 code units, like `SanitizeText()` and JavaScript's
  // `String.length`.
  if (base::UTF8ToUTF16(input).size() > kMaxIdLength) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTextTooLongError, "ID", base::NumberToString(kMaxIdLength)));
  }
  return base::ok(std::string(input));
}

base::expected<std::u16string, std::string> SanitizeText(
    std::string_view input,
    std::string_view field_name) {
  std::u16string text = base::UTF8ToUTF16(input);
  if (text.size() > kMaxTextLength) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTextTooLongError, field_name, base::NumberToString(kMaxTextLength)));
  }
  // Collapse whitespace before rejecting control characters so whitespace
  // controls such as \t, \n, \r, \v, \f, and U+0085 are normalized to spaces
  // rather than rejected.
  text = base::CollapseWhitespace(text,
                                  /*trim_sequences_with_line_breaks=*/false);
  if (std::ranges::any_of(
          text, [](char16_t c) { return base::IsUnicodeControl(c); })) {
    return base::unexpected(
        ErrorUtils::FormatErrorMessage(kControlCharacterError, field_name));
  }
  base::i18n::EnsureTerminatedDirectionalFormatting(&text);
  return text;
}

base::expected<std::u16string, std::string> SanitizeTitle(
    std::string_view input) {
  ASSIGN_OR_RETURN(std::u16string title, SanitizeText(input, "Title"));
  if (title.empty()) {
    return base::unexpected(kEmptyTitleError);
  }
  return title;
}

agents::Agent::Conversation::Status ToConversationStatus(
    api::agent::ConversationStatus status) {
  switch (status) {
    case api::agent::ConversationStatus::kOngoing:
      return agents::Agent::Conversation::Status::kOngoing;
    case api::agent::ConversationStatus::kNeedsHumanInput:
      return agents::Agent::Conversation::Status::kNeedsHumanInput;
    case api::agent::ConversationStatus::kFinished:
      return agents::Agent::Conversation::Status::kFinished;
    case api::agent::ConversationStatus::kFailed:
      return agents::Agent::Conversation::Status::kFailed;
    case api::agent::ConversationStatus::kNone:
      break;
  }
  NOTREACHED();
}

base::expected<base::Time, std::string> ParseLastActivityTime(
    double last_activity_time) {
  if (!std::isfinite(last_activity_time) || last_activity_time < 0 ||
      last_activity_time > kMaxDateMs) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kInvalidLastActivityTimeError, base::NumberToString(kMaxDateMs)));
  }
  return base::Time::FromMillisecondsSinceUnixEpoch(last_activity_time);
}

base::expected<agents::Agent::Conversation, std::string> ParseConversation(
    const api::agent::Conversation& input) {
  ASSIGN_OR_RETURN(std::string id, ParseId(input.id));
  ASSIGN_OR_RETURN(std::u16string title, SanitizeTitle(input.title));

  std::u16string subtitle;
  if (input.subtitle) {
    ASSIGN_OR_RETURN(subtitle, SanitizeText(*input.subtitle, "Subtitle"));
  }

  ASSIGN_OR_RETURN(base::Time last_activity_time,
                   ParseLastActivityTime(input.last_activity_time));

  agents::Agent::Conversation conversation;
  conversation.id = std::move(id);
  conversation.title = std::move(title);
  conversation.subtitle = std::move(subtitle);
  conversation.status = ToConversationStatus(input.status);
  conversation.last_activity_time = last_activity_time;
  return conversation;
}

base::expected<agents::AgentService::ConversationUpdate, std::string>
ParseConversationUpdate(const api::agent::ConversationUpdate& input) {
  agents::AgentService::ConversationUpdate update;
  if (input.title) {
    ASSIGN_OR_RETURN(update.title, SanitizeTitle(*input.title));
  }
  if (input.subtitle) {
    ASSIGN_OR_RETURN(update.subtitle,
                     SanitizeText(*input.subtitle, "Subtitle"));
  }
  if (input.status != api::agent::ConversationStatus::kNone) {
    update.status = ToConversationStatus(input.status);
  }
  if (input.last_activity_time) {
    ASSIGN_OR_RETURN(update.last_activity_time,
                     ParseLastActivityTime(*input.last_activity_time));
  }
  return update;
}

base::expected<agents::Agent::Shortcut, std::string> ParseShortcut(
    const api::agent::Shortcut& input) {
  ASSIGN_OR_RETURN(std::string id, ParseId(input.id));
  ASSIGN_OR_RETURN(std::u16string title, SanitizeTitle(input.title));
  agents::Agent::Shortcut shortcut;
  shortcut.id = std::move(id);
  shortcut.title = std::move(title);
  return shortcut;
}

struct AgentCallContext {
  raw_ptr<agents::AgentService> service = nullptr;
  raw_ptr<const agents::Agent> agent = nullptr;
  std::string conversation_id;
};

base::expected<AgentCallContext, std::string> ResolveAgentCallContext(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    std::string_view raw_conversation_id) {
  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context));
  if (!service) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  const agents::Agent* agent = service->GetAgent(extension_id);
  if (!agent) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  ASSIGN_OR_RETURN(std::string conversation_id, ParseId(raw_conversation_id));
  return AgentCallContext{
      .service = service,
      .agent = agent,
      .conversation_id = std::move(conversation_id),
  };
}

const agents::Agent::Conversation* FindConversation(
    const agents::Agent& agent,
    std::string_view conversation_id) {
  auto it = std::ranges::find(agent.conversations, conversation_id,
                              &agents::Agent::Conversation::id);
  return it == agent.conversations.end() ? nullptr : &*it;
}

agents::Agent::Conversation::Task::TabState ToTaskTabState(
    api::agent::TabActivityState state) {
  using TabState = agents::Agent::Conversation::Task::TabState;
  switch (state) {
    case api::agent::TabActivityState::kReading:
      return TabState::kReading;
    case api::agent::TabActivityState::kWorking:
      return TabState::kWorking;
    case api::agent::TabActivityState::kPaused:
      return TabState::kPaused;
    case api::agent::TabActivityState::kNeedsHumanInput:
      return TabState::kNeedsHumanInput;
    case api::agent::TabActivityState::kNone:
      break;
  }
  NOTREACHED();
}

base::expected<tabs::TabHandle, std::string> ResolveTabHandle(
    int tab_id,
    content::BrowserContext* browser_context,
    const Extension* extension) {
  WindowController* window = nullptr;
  content::WebContents* web_contents = nullptr;
  // AgentService is regular-profile-only, so exclude incognito tabs even for
  // spanning-mode extensions with "Allow in Incognito" enabled, and exclude
  // DevTools and other windows not visible to the tabs API.
  // TODO(crbug.com/595634851): Reject restricted internal URLs (e.g., chrome://
  // and other extensions' pages) before launching outside `features::kAgents`.
  if (!ExtensionTabUtil::GetTabById(tab_id, browser_context,
                                    /*include_incognito=*/false, &window,
                                    &web_contents, /*tab_index=*/nullptr) ||
      !window || !web_contents || web_contents->IsPrivileged() ||
      DevToolsWindow::IsDevToolsWindow(web_contents) ||
      !window->IsVisibleToTabsAPIForExtension(
          extension, /*include_dev_tools_windows=*/false)) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTabNotFoundError, base::NumberToString(tab_id)));
  }
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTabNotFoundError, base::NumberToString(tab_id)));
  }
  return tab->GetHandle();
}

base::expected<base::flat_set<tabs::TabHandle>, std::string> ParseTabHandles(
    const std::vector<int>& tab_ids,
    const char* too_many_error,
    content::BrowserContext* browser_context,
    const Extension* extension) {
  if (tab_ids.size() > kMaxTaskTabs) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        too_many_error, base::NumberToString(kMaxTaskTabs)));
  }
  std::vector<tabs::TabHandle> handles;
  handles.reserve(tab_ids.size());
  for (int tab_id : tab_ids) {
    ASSIGN_OR_RETURN(tabs::TabHandle handle,
                     ResolveTabHandle(tab_id, browser_context, extension));
    handles.push_back(handle);
  }
  return base::flat_set<tabs::TabHandle>(std::move(handles));
}

struct ParsedTabStates {
  base::flat_map<tabs::TabHandle, agents::Agent::Conversation::Task::TabState>
      states;
  // Caller-supplied order for formatting permission errors.
  std::vector<std::pair<tabs::TabHandle, int>> tab_ids;
};

base::expected<ParsedTabStates, std::string> ParseTabStates(
    const std::vector<api::agent::TabState>& input,
    content::BrowserContext* browser_context,
    const Extension* extension) {
  if (input.size() > kMaxTabStates) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTooManyTabStatesError, base::NumberToString(kMaxTabStates)));
  }
  ParsedTabStates parsed;
  parsed.states.reserve(input.size());
  parsed.tab_ids.reserve(input.size());
  for (const api::agent::TabState& entry : input) {
    ASSIGN_OR_RETURN(
        tabs::TabHandle handle,
        ResolveTabHandle(entry.tab_id, browser_context, extension));
    if (!parsed.states.try_emplace(handle, ToTaskTabState(entry.state))
             .second) {
      return base::unexpected(ErrorUtils::FormatErrorMessage(
          kDuplicateTabIdError, base::NumberToString(entry.tab_id)));
    }
    parsed.tab_ids.emplace_back(handle, entry.tab_id);
  }
  return parsed;
}

base::expected<url::Origin, std::string> ParseOrigin(std::string_view input) {
  GURL gurl(input);
  if (!gurl.is_valid() || !gurl.SchemeIsHTTPOrHTTPS() || gurl.has_username() ||
      gurl.has_password() || gurl.has_query() || gurl.has_ref() ||
      (!gurl.path().empty() && gurl.path() != "/")) {
    return base::unexpected(
        ErrorUtils::FormatErrorMessage(kInvalidOriginError, input));
  }
  url::Origin origin = url::Origin::Create(gurl);
  if (!agents::prefs::IsValidHttpOrHttpsOrigin(origin)) {
    return base::unexpected(
        ErrorUtils::FormatErrorMessage(kInvalidOriginError, input));
  }
  return origin;
}

base::expected<agents::Agent::Conversation::Permissions, std::string>
ParseTaskPermissions(const api::agent::TaskPermissions& input,
                     content::BrowserContext* browser_context,
                     const Extension* extension) {
  agents::Agent::Conversation::Permissions permissions;
  if (input.allowed_read_tabs) {
    ASSIGN_OR_RETURN(
        permissions.allowed_read_tabs,
        ParseTabHandles(*input.allowed_read_tabs, kTooManyReadTabsError,
                        browser_context, extension));
  }
  if (input.allowed_write_tabs) {
    ASSIGN_OR_RETURN(
        permissions.allowed_write_tabs,
        ParseTabHandles(*input.allowed_write_tabs, kTooManyWriteTabsError,
                        browser_context, extension));
  }
  if (input.allowed_origins) {
    if (input.allowed_origins->size() > kMaxTaskOrigins) {
      return base::unexpected(ErrorUtils::FormatErrorMessage(
          kTooManyOriginsError, base::NumberToString(kMaxTaskOrigins)));
    }
    std::vector<url::Origin> origins;
    origins.reserve(input.allowed_origins->size());
    for (const std::string& origin_str : *input.allowed_origins) {
      ASSIGN_OR_RETURN(url::Origin origin, ParseOrigin(origin_str));
      origins.push_back(std::move(origin));
    }
    permissions.allowed_origins =
        base::flat_set<url::Origin>(std::move(origins));
  }
  return permissions;
}

std::optional<int> ToExtensionTabId(tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab || !tab->GetContents()) {
    return std::nullopt;
  }
  const int tab_id = ExtensionTabUtil::GetTabId(tab->GetContents());
  if (tab_id == api::tabs::TAB_ID_NONE) {
    return std::nullopt;
  }
  return tab_id;
}

std::vector<int> ToExtensionTabIds(
    const base::flat_set<tabs::TabHandle>& handles) {
  std::vector<int> tab_ids;
  tab_ids.reserve(handles.size());
  for (tabs::TabHandle handle : handles) {
    if (std::optional<int> tab_id = ToExtensionTabId(handle)) {
      tab_ids.push_back(*tab_id);
    }
  }
  return tab_ids;
}

api::agent::TaskPermissions ToApiTaskPermissions(
    const agents::Agent::Conversation::Permissions& permissions) {
  api::agent::TaskPermissions api_permissions;
  api_permissions.allowed_read_tabs =
      ToExtensionTabIds(permissions.allowed_read_tabs);
  api_permissions.allowed_write_tabs =
      ToExtensionTabIds(permissions.allowed_write_tabs);
  api_permissions.allowed_origins.emplace();
  api_permissions.allowed_origins->reserve(permissions.allowed_origins.size());
  for (const url::Origin& origin : permissions.allowed_origins) {
    api_permissions.allowed_origins->push_back(origin.Serialize());
  }
  return api_permissions;
}

base::expected<agents::Agent::Conversation::Task, std::string> ParseTask(
    const api::agent::Task& input,
    content::BrowserContext* browser_context,
    const Extension* extension) {
  ASSIGN_OR_RETURN(std::u16string title, SanitizeTitle(input.title));

  std::u16string description;
  if (input.description) {
    ASSIGN_OR_RETURN(description,
                     SanitizeText(*input.description, "Description"));
  }

  agents::Agent::Conversation::Permissions permissions;
  if (input.permissions) {
    ASSIGN_OR_RETURN(
        permissions,
        ParseTaskPermissions(*input.permissions, browser_context, extension));
  }

  agents::Agent::Conversation::Task task;
  task.title = std::move(title);
  task.description = std::move(description);
  task.permissions = std::move(permissions);
  return task;
}

api::agent::AgentOriginSettings ToApiAgentOriginSettings(
    const agents::AgentOriginSettings& settings) {
  api::agent::AgentOriginSettings api_settings;
  api_settings.always_allowed_origins.emplace();
  api_settings.always_allowed_origins->reserve(
      settings.always_allowed_origins.size());
  for (const url::Origin& origin : settings.always_allowed_origins) {
    api_settings.always_allowed_origins->push_back(origin.Serialize());
  }
  api_settings.always_disallowed_origins.emplace();
  api_settings.always_disallowed_origins->reserve(
      settings.always_disallowed_origins.size());
  for (const url::Origin& origin : settings.always_disallowed_origins) {
    api_settings.always_disallowed_origins->push_back(origin.Serialize());
  }
  return api_settings;
}

base::expected<std::vector<url::Origin>, std::string> ParsePerAgentOriginList(
    const std::vector<std::string>& raw_origins) {
  if (raw_origins.size() > agents::kMaxPerAgentOriginListSize) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTooManyOriginsError,
        base::NumberToString(agents::kMaxPerAgentOriginListSize)));
  }
  std::vector<url::Origin> origins;
  origins.reserve(raw_origins.size());
  for (const std::string& raw : raw_origins) {
    ASSIGN_OR_RETURN(url::Origin parsed, ParseOrigin(raw));
    origins.push_back(std::move(parsed));
  }
  return origins;
}

api::agent::OriginPermissionSource ToApiOriginPermissionSource(
    agents::OriginPermissionSource source) {
  switch (source) {
    case agents::OriginPermissionSource::kUser:
      return api::agent::OriginPermissionSource::kUser;
    case agents::OriginPermissionSource::kChrome:
      return api::agent::OriginPermissionSource::kChrome;
    case agents::OriginPermissionSource::kAgent:
      return api::agent::OriginPermissionSource::kAgent;
    case agents::OriginPermissionSource::kEnterprisePolicy:
      return api::agent::OriginPermissionSource::kEnterprisePolicy;
  }
  NOTREACHED();
}

agents::NavigationReviewDecision FromApiNavigationReviewDecision(
    api::agent::NavigationReviewDecision decision) {
  switch (decision) {
    case api::agent::NavigationReviewDecision::kAllow:
      return agents::NavigationReviewDecision::kAllow;
    case api::agent::NavigationReviewDecision::kDeny:
      return agents::NavigationReviewDecision::kDeny;
    case api::agent::NavigationReviewDecision::kPrompt:
      return agents::NavigationReviewDecision::kPrompt;
    case api::agent::NavigationReviewDecision::kNone:
      break;
  }
  NOTREACHED();
}

api::agent::FlyoutActionType ToApiFlyoutActionType(
    agents::AgentService::FlyoutAction::Type type) {
  using Type = agents::AgentService::FlyoutAction::Type;
  switch (type) {
    case Type::kNewConversation:
      return api::agent::FlyoutActionType::kNewConversation;
    case Type::kChatAboutTab:
      return api::agent::FlyoutActionType::kChatAboutTab;
    case Type::kOpenConversation:
      return api::agent::FlyoutActionType::kOpenConversation;
    case Type::kOpenShortcut:
      return api::agent::FlyoutActionType::kOpenShortcut;
  }
  NOTREACHED();
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/595634851): Look up the browser window associated with the
// request rather than guessing the most recently active window.
BrowserWindowInterface* GetActiveBrowserForProfile(Profile* profile) {
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(profile);
  if (!collection) {
    return nullptr;
  }
  BrowserWindowInterface* result = nullptr;
  collection->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
            !browser->IsDeleteScheduled()) {
          result = browser;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
  return result;
}

std::optional<agents::AgentTaskPermissionTab> ResolvePermissionTab(
    tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return std::nullopt;
  }
  content::WebContents* contents = tab->GetContents();
  agents::AgentTaskPermissionTab entry;
  entry.handle = handle;
  entry.title = contents->GetTitle();
  entry.origin = contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  if (TabUIHelper* tab_ui_helper = TabUIHelper::From(tab)) {
    entry.favicon = tab_ui_helper->GetFavicon();
  }
  return entry;
}

#endif  // !BUILDFLAG(IS_ANDROID)

// Returns true if `handle` is a live tab in a normal window that is either:
// 1) created by `extension_id` (on `about:blank`, including an uncommitted
//    initial blank navigation, or a committed, non-opaque HTTP(S) page),
// 2) an active tab showing `extension_id`'s user-authorized `chrome.agent`
//    co-browse pane on its authorized HTTP(S) origin, or
// 3) an active tab showing `extension_id`'s legacy tab-scoped
//    `chrome.sidePanel` entry on a committed, non-opaque HTTP(S) page (kept
//    while agents migrate to panes).
// TODO(crbug.com/595634851): Handle the close animation
// (`IsSidePanelEntryShowing()` stays true until it ends), cross-origin
// navigations, restricted HTTP(S) URLs, and agents clearing a user's actuation
// pause by dropping and re-requesting a write tab.
bool IsTabImplicitlyAuthorized(const Profile* profile,
                               const agents::AgentService& service,
                               const ExtensionId& extension_id,
                               tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  if (!tab) {
    return false;
  }
  // TODO(crbug.com/597119501): Handle null browser and side panel objects on
  // Desktop Android instead of CHECKing.
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  CHECK(browser);
  CHECK_EQ(browser->GetProfile(), profile);
  if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      browser->IsDeleteScheduled()) {
    return false;
  }
  content::RenderFrameHost* main_frame =
      tab->GetContents()->GetPrimaryMainFrame();
  const GURL& url = main_frame->GetLastCommittedURL();
  const bool is_http_or_https = url.SchemeIsHTTPOrHTTPS() &&
                                !main_frame->GetLastCommittedOrigin().opaque();
  if (service.IsTabCreatedByAgent(extension_id, handle)) {
    // `chrome.tabs.create()` returns before `about:blank` commits, so allow
    // the initial empty document until a non-blank navigation is pending.
    content::NavigationController& controller =
        tab->GetContents()->GetController();
    const content::NavigationEntry* pending = controller.GetPendingEntry();
    const bool is_uncommitted_blank =
        controller.IsInitialBlankNavigation() &&
        (!pending || pending->GetURL().IsAboutBlank());
    return is_http_or_https || url.IsAboutBlank() || is_uncommitted_blank;
  }
  // `IsSidePanelEntryShowing()` does not take a tab, so require `tab` to be
  // active. This also skips inactive Split View tabs.
  if (!tab->IsActivated()) {
    return false;
  }
  const SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  CHECK(side_panel_ui);

#if !BUILDFLAG(IS_ANDROID)
  // Require the authorized co-browse pane to actually be displayed in this
  // window's side panel so a bound pane shadowed by another entry does not
  // silently auto-approve access.
  if (const agents::AgentPaneManager* pane_manager = service.GetPaneManager();
      pane_manager &&
      pane_manager->IsTabImplicitlyAuthorized(extension_id, handle)) {
    std::optional<agents::AgentPaneInfo> bound_pane =
        pane_manager->GetBoundPaneForTab(handle);
    const agents::AgentSidePanelCoordinator* coordinator =
        agents::AgentSidePanelCoordinator::From(browser);
    if (bound_pane && coordinator &&
        coordinator->displayed_pane().has_value() &&
        coordinator->displayed_pane()->pane_id == bound_pane->pane_id &&
        side_panel_ui->IsSidePanelEntryShowing(
            SidePanelEntryKey(SidePanelEntryId::kAgentPane))) {
      return true;
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  const SidePanelEntryKey entry_key(SidePanelEntryId::kExtension, extension_id);
  if (!side_panel_ui->IsSidePanelEntryShowing(entry_key, /*for_tab=*/true)) {
    return false;
  }
  // Check `tab`'s own registry too. `SidePanelUI` keeps reporting the previous
  // tab's entry while a replacement loads or a close animation finishes.
  SidePanelRegistry* registry = SidePanelRegistry::From(tab);
  CHECK(registry);
  std::optional<SidePanelEntry*> active_entry = registry->GetActiveEntry();
  if (!active_entry.has_value() || (*active_entry)->key() != entry_key) {
    return false;
  }
  return is_http_or_https;
}

struct SplitPermissions {
  agents::Agent::Conversation::Permissions implicit;
  agents::Agent::Conversation::Permissions prompted;
};

// Returns true if `existing` already grants `handle` the requested access level
// (write implies read) and the tab is still alive.
bool IsTabAlreadyGranted(
    const agents::Agent::Conversation::Permissions& existing,
    tabs::TabHandle handle,
    bool require_write) {
  const bool granted =
      existing.allowed_write_tabs.contains(handle) ||
      (!require_write && existing.allowed_read_tabs.contains(handle));
  return granted && handle.Get() != nullptr;
}

// Splits `requested` into permissions to skip (already granted in `existing`,
// or tabs implicitly authorized for `extension_id` via tab-scoped side panel or
// agent creation) and permissions to prompt for. When `auto_approve` is true,
// places all of `requested` in `implicit` and leaves `prompted` empty. When
// `deduplicate_read_write` is true, tabs present in `allowed_write_tabs` are
// omitted from `allowed_read_tabs` (for prompt/apply flows); when false, read
// and write lists are evaluated independently (for query flows). New
// `allowed_origins` are still prompted: same-origin navigation on an approved
// write tab is already allowed by `AgentService`, so agents only need to pass
// additional origins.
SplitPermissions SplitTaskPermissions(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    bool auto_approve,
    const agents::Agent::Conversation::Permissions& existing,
    const agents::Agent::Conversation::Permissions& requested,
    bool deduplicate_read_write = true) {
  SplitPermissions split;
  if (auto_approve) {
    split.implicit = requested;
    return split;
  }
  for (tabs::TabHandle handle : requested.allowed_write_tabs) {
    const bool skip_prompt =
        IsTabAlreadyGranted(existing, handle, /*require_write=*/true) ||
        service.HasPersistedTabPermission(extension_id, handle,
                                          /*require_write=*/true) ||
        IsTabImplicitlyAuthorized(profile, service, extension_id, handle);
    auto& target = skip_prompt ? split.implicit.allowed_write_tabs
                               : split.prompted.allowed_write_tabs;
    target.insert(handle);
  }
  for (tabs::TabHandle handle : requested.allowed_read_tabs) {
    if (deduplicate_read_write &&
        requested.allowed_write_tabs.contains(handle)) {
      continue;
    }
    const bool skip_prompt =
        IsTabAlreadyGranted(existing, handle, /*require_write=*/false) ||
        service.HasPersistedTabPermission(extension_id, handle,
                                          /*require_write=*/false) ||
        IsTabImplicitlyAuthorized(profile, service, extension_id, handle);
    auto& target = skip_prompt ? split.implicit.allowed_read_tabs
                               : split.prompted.allowed_read_tabs;
    target.insert(handle);
  }
  for (const url::Origin& origin : requested.allowed_origins) {
    // TODO(crbug.com/593046030): Decide before launch whether skipping prompts
    // for profile-wide always-allowed origins should be restricted so agents
    // cannot probe the shared always-allowed list (matching the decision for
    // `getTaskAllowedOrigins`).
    const bool skip_prompt =
        existing.allowed_origins.contains(origin) ||
        service.HasPersistedOriginPermission(extension_id, origin) ||
        agents::prefs::IsOriginAlwaysAllowed(profile->GetPrefs(), origin);
    auto& target = skip_prompt ? split.implicit.allowed_origins
                               : split.prompted.allowed_origins;
    target.insert(origin);
  }
  return split;
}

void PopulateImplicitOriginSources(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    const agents::Agent::Conversation::Permissions& existing,
    agents::Agent::Conversation::Permissions& permissions) {
  for (const url::Origin& origin : permissions.allowed_origins) {
    if (existing.allowed_origins.contains(origin)) {
      const agents::OriginPermissionSource* tracked =
          base::FindOrNull(existing.allowed_origin_sources, origin);
      permissions.allowed_origin_sources[origin] =
          tracked ? *tracked : agents::OriginPermissionSource::kUser;
    } else if (service.HasPersistedOriginPermission(extension_id, origin) ||
               agents::prefs::IsOriginAlwaysAllowed(profile->GetPrefs(),
                                                    origin)) {
      permissions.allowed_origin_sources[origin] =
          agents::OriginPermissionSource::kUser;
    } else {
      permissions.allowed_origin_sources[origin] =
          agents::OriginPermissionSource::kChrome;
    }
  }
}

// Applies `result` to `permissions` and merges back any tabs or origins from
// `implicit_permissions` that are still granted in `existing`, persisted in
// memory, or still implicitly authorized. `permissions.allowed_origins` must
// hold only the prompted origins. Prompted tabs the user unchecked or
// downgraded stay that way.
void ApplyApprovedPermissions(
    const Profile* profile,
    agents::AgentService& service,
    const ExtensionId& extension_id,
    const agents::Agent::Conversation::Permissions& existing,
    const agents::Agent::Conversation::Permissions& implicit_permissions,
    agents::AgentTaskPermissionResult result,
    agents::Agent::Conversation::Permissions& permissions) {
  permissions.allowed_write_tabs = std::move(result.allowed_write_tabs);
  for (tabs::TabHandle tab : implicit_permissions.allowed_write_tabs) {
    if (IsTabAlreadyGranted(existing, tab, /*require_write=*/true) ||
        service.HasPersistedTabPermission(extension_id, tab,
                                          /*require_write=*/true) ||
        IsTabImplicitlyAuthorized(profile, service, extension_id, tab)) {
      permissions.allowed_write_tabs.insert(tab);
    }
  }
  permissions.allowed_read_tabs.clear();
  for (tabs::TabHandle tab : result.allowed_read_tabs) {
    if (!permissions.allowed_write_tabs.contains(tab)) {
      permissions.allowed_read_tabs.insert(tab);
    }
  }
  for (tabs::TabHandle tab : implicit_permissions.allowed_read_tabs) {
    if (!permissions.allowed_write_tabs.contains(tab) &&
        (IsTabAlreadyGranted(existing, tab, /*require_write=*/false) ||
         service.HasPersistedTabPermission(extension_id, tab,
                                           /*require_write=*/false) ||
         IsTabImplicitlyAuthorized(profile, service, extension_id, tab))) {
      permissions.allowed_read_tabs.insert(tab);
    }
  }
  for (const url::Origin& origin : permissions.allowed_origins) {
    permissions.allowed_origin_sources[origin] =
        agents::OriginPermissionSource::kUser;
  }
  for (const url::Origin& origin : implicit_permissions.allowed_origins) {
    if (existing.allowed_origins.contains(origin)) {
      permissions.allowed_origins.insert(origin);
      const agents::OriginPermissionSource* tracked =
          base::FindOrNull(existing.allowed_origin_sources, origin);
      permissions.allowed_origin_sources[origin] =
          tracked ? *tracked : agents::OriginPermissionSource::kUser;
    } else if (service.HasPersistedOriginPermission(extension_id, origin) ||
               agents::prefs::IsOriginAlwaysAllowed(profile->GetPrefs(),
                                                    origin)) {
      permissions.allowed_origins.insert(origin);
      permissions.allowed_origin_sources[origin] =
          agents::OriginPermissionSource::kUser;
    }
  }
}

void RefreshCommittedPersistedPermissions(
    agents::AgentService& service,
    const ExtensionId& extension_id,
    const agents::Agent::Conversation::Permissions& permissions) {
  for (tabs::TabHandle tab : permissions.allowed_write_tabs) {
    service.HasPersistedTabPermission(extension_id, tab, /*require_write=*/true,
                                      /*refresh_ttl=*/true);
  }
  for (tabs::TabHandle tab : permissions.allowed_read_tabs) {
    service.HasPersistedTabPermission(extension_id, tab,
                                      /*require_write=*/false,
                                      /*refresh_ttl=*/true);
  }
  for (const url::Origin& origin : permissions.allowed_origins) {
    service.HasPersistedOriginPermission(extension_id, origin,
                                         /*refresh_ttl=*/true);
  }
}

agents::AgentTaskPermissionRequest BuildPermissionRequest(
    const agents::Agent& agent,
    std::u16string_view task_title,
    std::u16string_view task_description,
    const agents::Agent::Conversation::Permissions& permissions) {
  agents::AgentTaskPermissionRequest request;
#if !BUILDFLAG(IS_ANDROID)
  request.agent_title = agent.title;
  request.agent_icon = agent.icon;
  request.task_title = std::u16string(task_title);
  request.task_description = std::u16string(task_description);
  for (tabs::TabHandle handle : permissions.allowed_write_tabs) {
    if (std::optional<agents::AgentTaskPermissionTab> tab =
            ResolvePermissionTab(handle)) {
      request.write_tabs.push_back(std::move(*tab));
    }
  }
  for (tabs::TabHandle handle : permissions.allowed_read_tabs) {
    if (permissions.allowed_write_tabs.contains(handle)) {
      continue;
    }
    if (std::optional<agents::AgentTaskPermissionTab> tab =
            ResolvePermissionTab(handle)) {
      request.read_tabs.push_back(std::move(*tab));
    }
  }
  request.allowed_origins.assign(permissions.allowed_origins.begin(),
                                 permissions.allowed_origins.end());
#endif  // !BUILDFLAG(IS_ANDROID)
  return request;
}

// Shows the task permission dialog for `profile` and runs `callback` with the
// user's decision. Returns false if no prompt can be shown (no active browser
// window, or on Android where the prompt is not yet implemented).
//
// TODO(crbug.com/595634851): Handle concurrent permission requests and tab
// lifecycle changes (e.g. closing, hiding, or navigating away while the prompt
// is open) once the permission request scoping and lifetime settle.
bool RequestTaskPermission(Profile* profile,
                           agents::AgentTaskPermissionRequest request,
                           agents::AgentTaskPermissionCallback callback) {
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* browser = GetActiveBrowserForProfile(profile);
  if (!browser) {
    return false;
  }
  agents::ShowAgentTaskPermissionDialog(*browser, std::move(request),
                                        std::move(callback));
  return true;
#else
  // TODO(crbug.com/595634851): Show a permission prompt on Android when
  // auto-approve is disabled.
  return false;
#endif
}

// Re-validates the agent call context after an asynchronous permission prompt
// resolves.
base::expected<AgentCallContext, std::string> ResolveAllowedPermissionContext(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    std::string_view conversation_id,
    agents::AgentTaskPermissionDecision decision) {
  if (decision != agents::AgentTaskPermissionDecision::kAllowed) {
    return base::unexpected(kPermissionDeniedError);
  }
  if (!browser_context) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  ASSIGN_OR_RETURN(
      AgentCallContext context,
      ResolveAgentCallContext(browser_context, extension_id, conversation_id));
  if (!FindConversation(*context.agent, context.conversation_id)) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kConversationNotFoundError, context.conversation_id));
  }
  return context;
}

#if !BUILDFLAG(IS_ANDROID)
base::expected<gfx::Rect, std::string> ParsePaneBounds(
    const api::agent::PaneBounds& bounds) {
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

api::agent::PaneMode ToApiPaneMode(agents::AgentPaneMode mode) {
  switch (mode) {
    case agents::AgentPaneMode::kCobrowse:
      return api::agent::PaneMode::kCobrowse;
    case agents::AgentPaneMode::kTab:
      return api::agent::PaneMode::kTab;
    case agents::AgentPaneMode::kPip:
      return api::agent::PaneMode::kPip;
    case agents::AgentPaneMode::kHidden:
      return api::agent::PaneMode::kHidden;
    case agents::AgentPaneMode::kClosed:
      return api::agent::PaneMode::kClosed;
  }
  NOTREACHED();
}

agents::AgentPaneMode FromApiPaneMode(api::agent::PaneMode mode) {
  switch (mode) {
    case api::agent::PaneMode::kCobrowse:
      return agents::AgentPaneMode::kCobrowse;
    case api::agent::PaneMode::kTab:
      return agents::AgentPaneMode::kTab;
    case api::agent::PaneMode::kPip:
      return agents::AgentPaneMode::kPip;
    case api::agent::PaneMode::kHidden:
      return agents::AgentPaneMode::kHidden;
    case api::agent::PaneMode::kClosed:
      return agents::AgentPaneMode::kClosed;
    case api::agent::PaneMode::kNone:
      return agents::AgentPaneMode::kCobrowse;
  }
  NOTREACHED();
}

api::agent::PaneChangeReason ToApiPaneChangeReason(
    agents::AgentPaneChangeReason reason) {
  switch (reason) {
    case agents::AgentPaneChangeReason::kApi:
      return api::agent::PaneChangeReason::kApi;
    case agents::AgentPaneChangeReason::kUserAction:
      return api::agent::PaneChangeReason::kUserAction;
    case agents::AgentPaneChangeReason::kBindingReplaced:
      return api::agent::PaneChangeReason::kBindingReplaced;
    case agents::AgentPaneChangeReason::kTabClosed:
      return api::agent::PaneChangeReason::kTabClosed;
    case agents::AgentPaneChangeReason::kTabDetachedToOtherWindow:
      return api::agent::PaneChangeReason::kTabDetachedToOtherWindow;
    case agents::AgentPaneChangeReason::kNavigatedAway:
      return api::agent::PaneChangeReason::kNavigatedAway;
  }
  NOTREACHED();
}

api::agent::PaneInfo ToApiPaneInfo(const agents::AgentPaneInfo& info) {
  api::agent::PaneInfo api_info;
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
  api_info.conversation_id = info.conversation_id;
  return api_info;
}

base::expected<agents::AgentPaneManager*, std::string> ResolvePaneManager(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id) {
  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context));
  if (!service || !service->GetAgent(extension_id)) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  agents::AgentPaneManager* pane_manager = service->GetPaneManager();
  if (!pane_manager) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  return pane_manager;
}

base::expected<std::vector<tabs::TabHandle>, std::string>
ParseOrderedTabHandles(const std::vector<int>& tab_ids,
                       content::BrowserContext* browser_context,
                       const Extension* extension) {
  if (tab_ids.size() > kMaxPaneTargetTabs) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kTooManyPaneTargetTabsError, base::NumberToString(kMaxPaneTargetTabs)));
  }
  std::vector<tabs::TabHandle> handles;
  handles.reserve(tab_ids.size());
  for (int tab_id : tab_ids) {
    ASSIGN_OR_RETURN(tabs::TabHandle handle,
                     ResolveTabHandle(tab_id, browser_context, extension));
    handles.push_back(handle);
  }
  return handles;
}

base::expected<BrowserWindowInterface*, std::string> ResolveNormalWindow(
    int window_id,
    Profile* profile) {
  BrowserWindowInterface* window = BrowserWindowInterface::FromSessionID(
      SessionID::FromSerializedValue(window_id));
  if (!window || window->GetProfile() != profile ||
      window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      window->IsDeleteScheduled()) {
    return base::unexpected(ErrorUtils::FormatErrorMessage(
        kWindowNotFoundError, base::NumberToString(window_id)));
  }
  return window;
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

AgentAPI::AgentAPI(content::BrowserContext* context,
                   agents::AgentService& agent_service)
    : browser_context_(context), agent_service_(&agent_service) {
  agent_service_observation_.Observe(&agent_service);
  agent_service.SetNavigationReviewDispatchCallback(base::BindRepeating(
      &AgentAPI::DispatchNavigationReviewRequest, base::Unretained(this)));
#if !BUILDFLAG(IS_ANDROID)
  if (agents::AgentPaneManager* pane_manager = agent_service.GetPaneManager()) {
    pane_manager_observation_.Observe(pane_manager);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

AgentAPI::~AgentAPI() = default;

void AgentAPI::Shutdown() {
  if (agent_service_) {
    agent_service_->SetNavigationReviewDispatchCallback(
        agents::NavigationReviewDispatchCallback());
    agent_service_ = nullptr;
  }
#if !BUILDFLAG(IS_ANDROID)
  pane_manager_observation_.Reset();
#endif  // !BUILDFLAG(IS_ANDROID)
  agent_service_observation_.Reset();
}

agents::NavigationReviewDispatchResult
AgentAPI::DispatchNavigationReviewRequest(
    const agents::NavigationReviewRequest& request) {
  EventRouter* event_router = EventRouter::Get(browser_context_);
  if (!event_router ||
      !event_router->ExtensionHasEventListener(
          request.extension_id,
          api::agent::OnNavigationReviewRequested::kEventName)) {
    return agents::NavigationReviewDispatchResult::kNoListener;
  }
  std::optional<int> tab_id = ToExtensionTabId(request.tab);
  if (!tab_id) {
    return agents::NavigationReviewDispatchResult::kFailed;
  }

  api::agent::NavigationReviewRequest api_request;
  api_request.request_id = request.request_id;
  api_request.conversation_id = request.conversation_id;
  api_request.tab_id = *tab_id;
  api_request.url = request.destination_url.spec();
  if (!request.source_url.is_empty()) {
    api_request.source_url = request.source_url.spec();
  }
  api_request.is_redirect = request.is_redirect;
  api_request.is_api_initiated = request.is_api_initiated;

  auto event = std::make_unique<Event>(
      events::AGENT_ON_NAVIGATION_REVIEW_REQUESTED,
      api::agent::OnNavigationReviewRequested::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent::OnNavigationReviewRequested::Create(api_request)),
      browser_context_);
  event_router->DispatchEventToExtension(request.extension_id,
                                         std::move(event));
  return agents::NavigationReviewDispatchResult::kDispatched;
}

void AgentAPI::OnAgentsChanged() {}

void AgentAPI::OnFlyoutAction(
    const ExtensionId& extension_id,
    const agents::AgentService::FlyoutAction& action) {
#if !BUILDFLAG(IS_ANDROID)
  if (action.type == agents::AgentService::FlyoutAction::Type::kChatAboutTab &&
      action.tab_id && pane_manager_observation_.IsObserving()) {
    content::WebContents* contents = nullptr;
    if (ExtensionTabUtil::GetTabById(*action.tab_id, browser_context_,
                                     /*include_incognito=*/false,
                                     /*window_out=*/nullptr, &contents,
                                     /*tab_index=*/nullptr) &&
        contents) {
      if (tabs::TabInterface* tab =
              tabs::TabInterface::MaybeGetFromContents(contents)) {
        pane_manager_observation_.GetSource()->GrantPendingTabAuthorization(
            extension_id, tab->GetHandle());
      }
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  api::agent::FlyoutAction api_action;
  api_action.type = ToApiFlyoutActionType(action.type);
  if (!action.id.empty()) {
    api_action.id = action.id;
  }
  api_action.tab_id = action.tab_id;
  auto event = std::make_unique<Event>(
      events::AGENT_ON_FLYOUT_ACTION, api::agent::OnFlyoutAction::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent::OnFlyoutAction::Create(api_action)),
      browser_context_);
  // The action comes from a click in browser UI, like action.onClicked, so let
  // the agent respond with APIs that require a user gesture, such as
  // sidePanel.open().
  event->user_gesture = EventRouter::UserGestureState::kEnabled;
  // Only the agent whose flyout it is may learn about the action, and the IDs
  // in it are that agent's own.
  EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(extension_id, std::move(event));
}

#if !BUILDFLAG(IS_ANDROID)
void AgentAPI::OnPanePresentationChanged(
    const agents::AgentPanePresentationChange& change) {
  api::agent::PanePresentationChange api_change;
  api_change.pane_id = change.pane_id;
  api_change.previous_mode = ToApiPaneMode(change.previous_mode);
  api_change.new_mode = ToApiPaneMode(change.new_mode);
  api_change.reason = ToApiPaneChangeReason(change.reason);
  api_change.pane = ToApiPaneInfo(change.pane);
  if (change.detached_tab != tabs::TabHandle::Null()) {
    api_change.detached_tab_id = ToExtensionTabId(change.detached_tab);
  }

  auto event = std::make_unique<Event>(
      events::AGENT_ON_PANE_PRESENTATION_CHANGED,
      api::agent::OnPanePresentationChanged::kEventName,
      base::MakeRefCounted<EventArgs>(
          api::agent::OnPanePresentationChanged::Create(api_change)),
      browser_context_);
  EventRouter::Get(browser_context_)
      ->DispatchEventToExtension(change.agent_id, std::move(event));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// static
AgentAPIFactory* AgentAPIFactory::GetInstance() {
  static base::NoDestructor<AgentAPIFactory> instance;
  return instance.get();
}

AgentAPIFactory::AgentAPIFactory()
    : ProfileKeyedServiceFactory("AgentAPI",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(EventRouterFactory::GetInstance());
  DependsOn(agents::AgentServiceFactory::GetInstance());
}

AgentAPIFactory::~AgentAPIFactory() = default;

std::unique_ptr<KeyedService>
AgentAPIFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  // Only profiles with agents need to dispatch agent events.
  agents::AgentService* agent_service =
      agents::AgentServiceFactory::GetForProfile(
          Profile::FromBrowserContext(context));
  if (!agent_service) {
    return nullptr;
  }
  return std::make_unique<AgentAPI>(context, *agent_service);
}

bool AgentAPIFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

bool AgentAPIFactory::ServiceIsNULLWhileTesting() const {
  return true;
}

AgentSetConversationsFunction::AgentSetConversationsFunction() = default;
AgentSetConversationsFunction::~AgentSetConversationsFunction() = default;

ExtensionFunction::ResponseAction AgentSetConversationsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetConversations::Params> params =
      api::agent::SetConversations::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  if (params->conversations.size() > kMaxConversations) {
    return RespondNow(Error(kTooManyConversationsError,
                            base::NumberToString(kMaxConversations)));
  }

  std::vector<agents::Agent::Conversation> conversations;
  conversations.reserve(params->conversations.size());
  base::flat_set<std::string_view> ids;
  for (const api::agent::Conversation& input : params->conversations) {
    base::expected<agents::Agent::Conversation, std::string> conversation =
        ParseConversation(input);
    if (!conversation.has_value()) {
      return RespondNow(Error(std::move(conversation.error())));
    }
    if (!ids.insert(input.id).second) {
      return RespondNow(Error(kDuplicateIdError, input.id));
    }
    conversations.push_back(std::move(*conversation));
  }

  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service->SetConversations(extension_id(), std::move(conversations))) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(NoArguments());
}

AgentUpdateConversationFunction::AgentUpdateConversationFunction() = default;
AgentUpdateConversationFunction::~AgentUpdateConversationFunction() = default;

ExtensionFunction::ResponseAction AgentUpdateConversationFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::UpdateConversation::Params> params =
      api::agent::UpdateConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  base::expected<std::string, std::string> id = ParseId(params->id);
  if (!id.has_value()) {
    return RespondNow(Error(std::move(id.error())));
  }

  base::expected<agents::AgentService::ConversationUpdate, std::string> update =
      ParseConversationUpdate(params->update);
  if (!update.has_value()) {
    return RespondNow(Error(std::move(update.error())));
  }

  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service->GetAgent(extension_id())) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  if (!service->UpdateConversation(extension_id(), *id, std::move(*update))) {
    return RespondNow(Error(kConversationNotFoundError, *id));
  }
  return RespondNow(NoArguments());
}

AgentSetShortcutsFunction::AgentSetShortcutsFunction() = default;
AgentSetShortcutsFunction::~AgentSetShortcutsFunction() = default;

ExtensionFunction::ResponseAction AgentSetShortcutsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetShortcuts::Params> params =
      api::agent::SetShortcuts::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  if (params->shortcuts.size() > kMaxShortcuts) {
    return RespondNow(
        Error(kTooManyShortcutsError, base::NumberToString(kMaxShortcuts)));
  }

  std::vector<agents::Agent::Shortcut> shortcuts;
  shortcuts.reserve(params->shortcuts.size());
  base::flat_set<std::string_view> ids;
  for (const api::agent::Shortcut& input : params->shortcuts) {
    base::expected<agents::Agent::Shortcut, std::string> shortcut =
        ParseShortcut(input);
    if (!shortcut.has_value()) {
      return RespondNow(Error(std::move(shortcut.error())));
    }
    if (!ids.insert(input.id).second) {
      return RespondNow(Error(kDuplicateIdError, input.id));
    }
    shortcuts.push_back(std::move(*shortcut));
  }

  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service->SetShortcuts(extension_id(), std::move(shortcuts))) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(NoArguments());
}

AgentStartTaskFunction::AgentStartTaskFunction() = default;
AgentStartTaskFunction::~AgentStartTaskFunction() = default;

bool AgentStartTaskFunction::ShouldKeepWorkerAliveIndefinitely() {
  // This function shows a user-facing permission prompt and may wait
  // indefinitely for user input.
  return true;
}

ExtensionFunction::ResponseAction AgentStartTaskFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::StartTask::Params> params =
      api::agent::StartTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  base::expected<agents::Agent::Conversation::Task, std::string> task =
      ParseTask(params->task, browser_context(), extension());
  if (!task.has_value()) {
    return RespondNow(Error(std::move(task.error())));
  }

  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  if (!conversation) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }
  if (conversation->active_task.has_value()) {
    return RespondNow(Error(kTaskAlreadyActiveError, context->conversation_id));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  SplitPermissions split =
      SplitTaskPermissions(profile, *context->service, extension_id(),
                           context->service->GetAutoApprovePermissions(),
                           /*existing=*/{}, task->permissions);
  if (split.prompted.IsEmpty()) {
    PopulateImplicitOriginSources(profile, *context->service, extension_id(),
                                  /*existing=*/{}, task->permissions);
    if (!context->service->StartTask(extension_id(), context->conversation_id,
                                     std::move(*task))) {
      return RespondNow(
          Error(kTaskAlreadyActiveError, context->conversation_id));
    }
    RefreshCommittedPersistedPermissions(*context->service, extension_id(),
                                         split.implicit);
    return RespondNow(NoArguments());
  }

  agents::AgentTaskPermissionRequest request = BuildPermissionRequest(
      *context->agent, task->title, task->description, split.prompted);
  task->permissions.allowed_origins = std::move(split.prompted.allowed_origins);
  if (!RequestTaskPermission(
          profile, std::move(request),
          base::BindOnce(&AgentStartTaskFunction::OnPermissionDecision, this,
                         std::move(context->conversation_id), std::move(*task),
                         std::move(split.implicit)))) {
    return RespondNow(Error(kPermissionDeniedError));
  }
  return RespondLater();
}

void AgentStartTaskFunction::OnPermissionDecision(
    std::string conversation_id,
    agents::Agent::Conversation::Task task,
    agents::Agent::Conversation::Permissions implicit_permissions,
    agents::AgentTaskPermissionResult result) {
  base::expected<AgentCallContext, std::string> context =
      ResolveAllowedPermissionContext(browser_context(), extension_id(),
                                      conversation_id, result.decision);
  if (!context.has_value()) {
    Respond(Error(std::move(context.error())));
    return;
  }
  agents::Agent::Conversation::Permissions user_granted;
  user_granted.allowed_write_tabs = result.allowed_write_tabs;
  user_granted.allowed_read_tabs = result.allowed_read_tabs;
  user_granted.allowed_origins = task.permissions.allowed_origins;
  ApplyApprovedPermissions(Profile::FromBrowserContext(browser_context()),
                           *context->service, extension_id(), /*existing=*/{},
                           implicit_permissions, std::move(result),
                           task.permissions);
  if (!context->service->StartTask(extension_id(), context->conversation_id,
                                   std::move(task))) {
    Respond(Error(kTaskAlreadyActiveError, context->conversation_id));
    return;
  }
  context->service->RecordGrantedPermissions(extension_id(), user_granted);
  RefreshCommittedPersistedPermissions(*context->service, extension_id(),
                                       implicit_permissions);
  Respond(NoArguments());
}

AgentSetTaskPermissionsFunction::AgentSetTaskPermissionsFunction() = default;
AgentSetTaskPermissionsFunction::~AgentSetTaskPermissionsFunction() = default;

bool AgentSetTaskPermissionsFunction::ShouldKeepWorkerAliveIndefinitely() {
  // This function shows a user-facing permission prompt and may wait
  // indefinitely for user input.
  return true;
}

ExtensionFunction::ResponseAction AgentSetTaskPermissionsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetTaskPermissions::Params> params =
      api::agent::SetTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  base::expected<agents::Agent::Conversation::Permissions, std::string>
      permissions = ParseTaskPermissions(params->permissions, browser_context(),
                                         extension());
  if (!permissions.has_value()) {
    return RespondNow(Error(std::move(permissions.error())));
  }

  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  if (!conversation) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }
  if (!conversation->active_task.has_value()) {
    return RespondNow(Error(kNoActiveTaskError, context->conversation_id));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  SplitPermissions split = SplitTaskPermissions(
      profile, *context->service, extension_id(),
      context->service->GetAutoApprovePermissions(),
      conversation->active_task->permissions, *permissions);
  if (split.prompted.IsEmpty()) {
    PopulateImplicitOriginSources(profile, *context->service, extension_id(),
                                  conversation->active_task->permissions,
                                  *permissions);
    if (!context->service->UpdateTaskPermissions(extension_id(),
                                                 context->conversation_id,
                                                 std::move(*permissions))) {
      return RespondNow(Error(kNoActiveTaskError, context->conversation_id));
    }
    RefreshCommittedPersistedPermissions(*context->service, extension_id(),
                                         split.implicit);
    return RespondNow(NoArguments());
  }

  agents::AgentTaskPermissionRequest request = BuildPermissionRequest(
      *context->agent, conversation->active_task->title,
      conversation->active_task->description, split.prompted);
  permissions->allowed_origins = std::move(split.prompted.allowed_origins);
  if (!RequestTaskPermission(
          profile, std::move(request),
          base::BindOnce(&AgentSetTaskPermissionsFunction::OnPermissionDecision,
                         this, std::move(context->conversation_id),
                         std::move(*permissions), std::move(split.implicit)))) {
    return RespondNow(Error(kPermissionDeniedError));
  }
  return RespondLater();
}

void AgentSetTaskPermissionsFunction::OnPermissionDecision(
    std::string conversation_id,
    agents::Agent::Conversation::Permissions permissions,
    agents::Agent::Conversation::Permissions implicit_permissions,
    agents::AgentTaskPermissionResult result) {
  base::expected<AgentCallContext, std::string> context =
      ResolveAllowedPermissionContext(browser_context(), extension_id(),
                                      conversation_id, result.decision);
  if (!context.has_value()) {
    Respond(Error(std::move(context.error())));
    return;
  }
  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  CHECK(conversation);
  if (!conversation->active_task.has_value()) {
    Respond(Error(kNoActiveTaskError, context->conversation_id));
    return;
  }
  agents::Agent::Conversation::Permissions user_granted;
  user_granted.allowed_write_tabs = result.allowed_write_tabs;
  user_granted.allowed_read_tabs = result.allowed_read_tabs;
  user_granted.allowed_origins = permissions.allowed_origins;
  ApplyApprovedPermissions(
      Profile::FromBrowserContext(browser_context()), *context->service,
      extension_id(), conversation->active_task->permissions,
      implicit_permissions, std::move(result), permissions);
  if (!context->service->UpdateTaskPermissions(
          extension_id(), context->conversation_id, std::move(permissions))) {
    Respond(Error(kNoActiveTaskError, context->conversation_id));
    return;
  }
  context->service->RecordGrantedPermissions(extension_id(), user_granted);
  RefreshCommittedPersistedPermissions(*context->service, extension_id(),
                                       implicit_permissions);
  Respond(NoArguments());
}

AgentGetOriginSettingsFunction::AgentGetOriginSettingsFunction() = default;
AgentGetOriginSettingsFunction::~AgentGetOriginSettingsFunction() = default;

ExtensionFunction::ResponseAction AgentGetOriginSettingsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  std::optional<agents::AgentOriginSettings> settings =
      service->GetAgentOriginSettings(extension_id());
  if (!settings.has_value()) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }
  return RespondNow(ArgumentList(api::agent::GetOriginSettings::Results::Create(
      ToApiAgentOriginSettings(*settings))));
}

AgentSetOriginSettingsFunction::AgentSetOriginSettingsFunction() = default;
AgentSetOriginSettingsFunction::~AgentSetOriginSettingsFunction() = default;

ExtensionFunction::ResponseAction AgentSetOriginSettingsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetOriginSettings::Params> params =
      api::agent::SetOriginSettings::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service || !service->GetAgent(extension_id())) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  std::optional<std::vector<url::Origin>> always_allowed;
  if (params->settings.always_allowed_origins) {
    base::expected<std::vector<url::Origin>, std::string> parsed =
        ParsePerAgentOriginList(*params->settings.always_allowed_origins);
    if (!parsed.has_value()) {
      return RespondNow(Error(std::move(parsed.error())));
    }
    always_allowed = std::move(*parsed);
  }

  std::optional<std::vector<url::Origin>> always_disallowed;
  if (params->settings.always_disallowed_origins) {
    base::expected<std::vector<url::Origin>, std::string> parsed =
        ParsePerAgentOriginList(*params->settings.always_disallowed_origins);
    if (!parsed.has_value()) {
      return RespondNow(Error(std::move(parsed.error())));
    }
    always_disallowed = std::move(*parsed);
  }

  std::optional<agents::AgentOriginSettings> updated =
      service->SetAgentOriginSettings(extension_id(), always_allowed,
                                      always_disallowed);
  if (!updated.has_value()) {
    return RespondNow(Error(kInvalidOriginSettingsError));
  }
  return RespondNow(ArgumentList(api::agent::SetOriginSettings::Results::Create(
      ToApiAgentOriginSettings(*updated))));
}

AgentGetTaskAllowedOriginsFunction::AgentGetTaskAllowedOriginsFunction() =
    default;
AgentGetTaskAllowedOriginsFunction::~AgentGetTaskAllowedOriginsFunction() =
    default;

ExtensionFunction::ResponseAction AgentGetTaskAllowedOriginsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::GetTaskAllowedOrigins::Params> params =
      api::agent::GetTaskAllowedOrigins::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  if (!conversation) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }

  std::optional<std::vector<agents::AllowedOriginEntry>> origins =
      context->service->GetTaskAllowedOrigins(extension_id(),
                                              context->conversation_id);
  if (!origins.has_value()) {
    return RespondNow(
        Error(kNoTaskAllowedOriginsError, context->conversation_id));
  }

  std::vector<api::agent::AllowedOrigin> api_origins;
  api_origins.reserve(origins->size());
  for (const agents::AllowedOriginEntry& entry : *origins) {
    api::agent::AllowedOrigin api_entry;
    api_entry.origin = entry.origin.Serialize();
    api_entry.granted_by = ToApiOriginPermissionSource(entry.granted_by);
    api_origins.push_back(std::move(api_entry));
  }
  return RespondNow(ArgumentList(
      api::agent::GetTaskAllowedOrigins::Results::Create(api_origins)));
}

AgentRespondToNavigationReviewFunction::
    AgentRespondToNavigationReviewFunction() = default;
AgentRespondToNavigationReviewFunction::
    ~AgentRespondToNavigationReviewFunction() = default;

ExtensionFunction::ResponseAction
AgentRespondToNavigationReviewFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::RespondToNavigationReview::Params> params =
      api::agent::RespondToNavigationReview::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context()));
  if (!service || !service->GetAgent(extension_id())) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  base::expected<std::string, std::string> request_id =
      ParseId(params->request_id);
  if (!request_id.has_value()) {
    return RespondNow(Error(std::move(request_id.error())));
  }

  if (!service->RespondToNavigationReview(
          extension_id(), *request_id,
          FromApiNavigationReviewDecision(params->decision))) {
    return RespondNow(Error(kNavigationReviewNotFoundError, *request_id));
  }
  return RespondNow(NoArguments());
}

AgentQueryTaskPermissionsFunction::AgentQueryTaskPermissionsFunction() =
    default;
AgentQueryTaskPermissionsFunction::~AgentQueryTaskPermissionsFunction() =
    default;

ExtensionFunction::ResponseAction AgentQueryTaskPermissionsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::QueryTaskPermissions::Params> params =
      api::agent::QueryTaskPermissions::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  base::expected<agents::Agent::Conversation::Permissions, std::string>
      requested = ParseTaskPermissions(params->permissions, browser_context(),
                                       extension());
  if (!requested.has_value()) {
    return RespondNow(Error(std::move(requested.error())));
  }

  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  if (!conversation) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }

  // TODO(crbug.com/595634851): Revisit whether exposing auto-approve and
  // implicit tab authorization via silent probing should be restricted before
  // launching outside `features::kAgents` / `extensions_features::kApiAgent`.
  Profile* profile = Profile::FromBrowserContext(browser_context());
  const agents::Agent::Conversation::Permissions empty_existing;
  const agents::Agent::Conversation::Permissions& existing =
      conversation->active_task.has_value()
          ? conversation->active_task->permissions
          : empty_existing;
  SplitPermissions split = SplitTaskPermissions(
      profile, *context->service, extension_id(),
      context->service->GetAutoApprovePermissions(), existing, *requested,
      /*deduplicate_read_write=*/false);

  api::agent::QueryTaskPermissionsResult result;
  result.granted = ToApiTaskPermissions(split.implicit);
  result.not_granted = ToApiTaskPermissions(split.prompted);
  return RespondNow(
      ArgumentList(api::agent::QueryTaskPermissions::Results::Create(result)));
}

AgentStopTaskFunction::AgentStopTaskFunction() = default;
AgentStopTaskFunction::~AgentStopTaskFunction() = default;

ExtensionFunction::ResponseAction AgentStopTaskFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::StopTask::Params> params =
      api::agent::StopTask::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  if (!conversation) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }
  if (!conversation->active_task.has_value()) {
    return RespondNow(Error(kNoActiveTaskError, context->conversation_id));
  }

  base::flat_set<tabs::TabHandle> done_tabs;
  if (params->options && params->options->done_tabs) {
    const std::vector<int>& done_tab_ids = *params->options->done_tabs;
    if (done_tab_ids.size() > kMaxTaskTabs) {
      return RespondNow(
          Error(kTooManyDoneTabsError, base::NumberToString(kMaxTaskTabs)));
    }
    const agents::Agent::Conversation::Permissions& permissions =
        conversation->active_task->permissions;
    std::vector<tabs::TabHandle> handles;
    handles.reserve(done_tab_ids.size());
    for (int tab_id : done_tab_ids) {
      base::expected<tabs::TabHandle, std::string> handle =
          ResolveTabHandle(tab_id, browser_context(), extension());
      if (!handle.has_value()) {
        return RespondNow(Error(std::move(handle.error())));
      }
      if (!permissions.allowed_read_tabs.contains(*handle) &&
          !permissions.allowed_write_tabs.contains(*handle)) {
        return RespondNow(
            Error(kTabReadPermissionDeniedError, base::NumberToString(tab_id)));
      }
      handles.push_back(*handle);
    }
    done_tabs = base::flat_set<tabs::TabHandle>(std::move(handles));
  }

  if (!context->service->StopTask(extension_id(), context->conversation_id,
                                  std::move(done_tabs))) {
    return RespondNow(Error(kNoActiveTaskError, context->conversation_id));
  }
  return RespondNow(NoArguments());
}

AgentSetTabStatesFunction::AgentSetTabStatesFunction() = default;
AgentSetTabStatesFunction::~AgentSetTabStatesFunction() = default;

ExtensionFunction::ResponseAction AgentSetTabStatesFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetTabStates::Params> params =
      api::agent::SetTabStates::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  base::expected<ParsedTabStates, std::string> parsed =
      ParseTabStates(params->tab_states, browser_context(), extension());
  if (!parsed.has_value()) {
    return RespondNow(Error(std::move(parsed.error())));
  }

  const agents::Agent::Conversation* conversation =
      FindConversation(*context->agent, context->conversation_id);
  if (!conversation) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }
  if (!conversation->active_task.has_value()) {
    return RespondNow(Error(kNoActiveTaskError, context->conversation_id));
  }
  const agents::Agent::Conversation::Permissions& permissions =
      conversation->active_task->permissions;
  using TabState = agents::Agent::Conversation::Task::TabState;
  for (const auto& [handle, tab_id] : parsed->tab_ids) {
    switch (parsed->states.at(handle)) {
      case TabState::kReading:
      case TabState::kNeedsHumanInput:
        if (!permissions.allowed_read_tabs.contains(handle) &&
            !permissions.allowed_write_tabs.contains(handle)) {
          return RespondNow(Error(kTabReadPermissionDeniedError,
                                  base::NumberToString(tab_id)));
        }
        break;
      case TabState::kWorking:
      case TabState::kPaused:
        if (!permissions.allowed_write_tabs.contains(handle)) {
          return RespondNow(Error(kTabWritePermissionDeniedError,
                                  base::NumberToString(tab_id)));
        }
        break;
    }
  }

  // TODO(crbug.com/595634851): Gate BiDi write execution in
  // `AgentPermissionsManager` on active actuation / non-paused state so an
  // extension cannot suppress actuation indicators via `setTabStates()` while
  // continuing to actuate a tab.
  if (!context->service->SetTabStates(extension_id(), context->conversation_id,
                                      std::move(parsed->states))) {
    return RespondNow(Error(kNoActiveTaskError, context->conversation_id));
  }
  return RespondNow(NoArguments());
}

AgentAttachSessionFunction::AgentAttachSessionFunction() = default;
AgentAttachSessionFunction::~AgentAttachSessionFunction() = default;

ExtensionFunction::ResponseAction AgentAttachSessionFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::AttachSession::Params> params =
      api::agent::AttachSession::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  base::expected<AgentCallContext, std::string> context =
      ResolveAgentCallContext(browser_context(), extension_id(),
                              params->conversation_id);
  if (!context.has_value()) {
    return RespondNow(Error(std::move(context.error())));
  }

  base::expected<std::string, std::string> session_id =
      ParseId(params->session_id);
  if (!session_id.has_value()) {
    return RespondNow(Error(std::move(session_id.error())));
  }

  if (!FindConversation(*context->agent, context->conversation_id)) {
    return RespondNow(
        Error(kConversationNotFoundError, context->conversation_id));
  }

  agents::AgentPermissionsManager* permissions_manager =
      context->service->GetPermissionsManager(extension_id());
  if (!permissions_manager) {
    return RespondNow(Error(kAgentsNotAvailableError));
  }

  if (!permissions_manager->AttachSession(*session_id,
                                          context->conversation_id)) {
    return RespondNow(Error(kSessionAttachFailedError, *session_id));
  }
  return RespondNow(NoArguments());
}

AgentCreatePaneFunction::AgentCreatePaneFunction() = default;
AgentCreatePaneFunction::~AgentCreatePaneFunction() = default;

ExtensionFunction::ResponseAction AgentCreatePaneFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::CreatePane::Params> params =
      api::agent::CreatePane::Params::Create(args());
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
  options.initiated_by_user_gesture = user_gesture();

  if (params->options.conversation_id) {
    ASSIGN_OR_RETURN(
        std::string conversation_id, ParseId(*params->options.conversation_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    options.conversation_id = std::move(conversation_id);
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
      api::agent::CreatePane::Results::Create(ToApiPaneInfo(created))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentCreatePaneFromTabFunction::AgentCreatePaneFromTabFunction() = default;
AgentCreatePaneFromTabFunction::~AgentCreatePaneFromTabFunction() = default;

ExtensionFunction::ResponseAction AgentCreatePaneFromTabFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::CreatePaneFromTab::Params> params =
      api::agent::CreatePaneFromTab::Params::Create(args());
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
  options.initiated_by_user_gesture = user_gesture();
  ASSIGN_OR_RETURN(
      options.target_tabs,
      ParseOrderedTabHandles(params->options.target_tabs, browser_context(),
                             extension()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  if (params->options.conversation_id) {
    ASSIGN_OR_RETURN(
        std::string conversation_id, ParseId(*params->options.conversation_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    options.conversation_id = std::move(conversation_id);
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo claimed,
      pane_manager->CreatePaneFromTab(extension_id(), tab_handle,
                                      std::move(options)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(ArgumentList(
      api::agent::CreatePaneFromTab::Results::Create(ToApiPaneInfo(claimed))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentBindToTabsFunction::AgentBindToTabsFunction() = default;
AgentBindToTabsFunction::~AgentBindToTabsFunction() = default;

ExtensionFunction::ResponseAction AgentBindToTabsFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::BindToTabs::Params> params =
      api::agent::BindToTabs::Params::Create(args());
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
      api::agent::BindToTabs::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentShowAsTabFunction::AgentShowAsTabFunction() = default;
AgentShowAsTabFunction::~AgentShowAsTabFunction() = default;

ExtensionFunction::ResponseAction AgentShowAsTabFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::ShowAsTab::Params> params =
      api::agent::ShowAsTab::Params::Create(args());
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
      api::agent::ShowAsTab::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentShowAsPipFunction::AgentShowAsPipFunction() = default;
AgentShowAsPipFunction::~AgentShowAsPipFunction() = default;

// TODO(crbug.com/595634851): Before shipping beyond ApiAgent:
// (1) protect agent permission dialogs against occlusion by always-on-top pip
//     panes (matching standard permission prompts),
// (2) gate showAsPip() on a user gesture, and
// (3) cap the number of concurrent pip panes per agent.
ExtensionFunction::ResponseAction AgentShowAsPipFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::ShowAsPip::Params> params =
      api::agent::ShowAsPip::Params::Create(args());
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
      api::agent::ShowAsPip::Results::Create(ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentSetPaneConversationFunction::AgentSetPaneConversationFunction() = default;
AgentSetPaneConversationFunction::~AgentSetPaneConversationFunction() = default;

ExtensionFunction::ResponseAction AgentSetPaneConversationFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::SetPaneConversation::Params> params =
      api::agent::SetPaneConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);
#if BUILDFLAG(IS_ANDROID)
  return RespondNow(Error(kPanesNotSupportedError));
#else
  ASSIGN_OR_RETURN(
      agents::AgentPaneManager * pane_manager,
      ResolvePaneManager(browser_context(), extension_id()),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  std::optional<std::string> conversation_id;
  if (params->conversation_id) {
    ASSIGN_OR_RETURN(
        std::string parsed_id, ParseId(*params->conversation_id),
        [&](std::string error) { return RespondNow(Error(std::move(error))); });
    conversation_id = std::move(parsed_id);
  }

  ASSIGN_OR_RETURN(
      agents::AgentPaneInfo updated,
      pane_manager->SetPaneConversation(extension_id(), params->pane_id,
                                        std::move(conversation_id)),
      [&](std::string error) { return RespondNow(Error(std::move(error))); });

  return RespondNow(
      ArgumentList(api::agent::SetPaneConversation::Results::Create(
          ToApiPaneInfo(updated))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentGetPanesFunction::AgentGetPanesFunction() = default;
AgentGetPanesFunction::~AgentGetPanesFunction() = default;

ExtensionFunction::ResponseAction AgentGetPanesFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::GetPanes::Params> params =
      api::agent::GetPanes::Params::Create(args());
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
    if (params->filter->mode != api::agent::PaneMode::kNone) {
      filter.mode = FromApiPaneMode(params->filter->mode);
    }
    if (params->filter->conversation_id) {
      filter.conversation_id = *params->filter->conversation_id;
    }
    if (params->filter->window_id) {
      filter.window_id =
          SessionID::FromSerializedValue(*params->filter->window_id);
    }
    if (params->filter->target_tab) {
      base::expected<tabs::TabHandle, std::string> handle = ResolveTabHandle(
          *params->filter->target_tab, browser_context(), extension());
      if (!handle.has_value()) {
        std::vector<api::agent::PaneInfo> empty;
        return RespondNow(
            ArgumentList(api::agent::GetPanes::Results::Create(empty)));
      }
      filter.target_tab = *handle;
    }
  }

  std::vector<agents::AgentPaneInfo> panes = pane_manager->GetPanes(filter);
  std::vector<api::agent::PaneInfo> result;
  result.reserve(panes.size());
  for (const agents::AgentPaneInfo& pane : panes) {
    result.push_back(ToApiPaneInfo(pane));
  }
  return RespondNow(
      ArgumentList(api::agent::GetPanes::Results::Create(result)));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentGetCurrentPaneFunction::AgentGetCurrentPaneFunction() = default;
AgentGetCurrentPaneFunction::~AgentGetCurrentPaneFunction() = default;

ExtensionFunction::ResponseAction AgentGetCurrentPaneFunction::Run() {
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
      api::agent::GetCurrentPane::Results::Create(ToApiPaneInfo(*pane))));
#endif  // BUILDFLAG(IS_ANDROID)
}

AgentClosePaneFunction::AgentClosePaneFunction() = default;
AgentClosePaneFunction::~AgentClosePaneFunction() = default;

ExtensionFunction::ResponseAction AgentClosePaneFunction::Run() {
  EXTENSION_FUNCTION_VALIDATE(extension());
  std::optional<api::agent::ClosePane::Params> params =
      api::agent::ClosePane::Params::Create(args());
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
