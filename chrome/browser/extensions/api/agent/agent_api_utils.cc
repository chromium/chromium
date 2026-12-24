// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/agent/agent_api_utils.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/i18n/rtl.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/extensions/api/tabs.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/api/constants.h"
#include "extensions/common/error_utils.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "components/sessions/core/session_id.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace extensions::agent_api_utils {

namespace {

constexpr size_t kMaxIdLength = 256;
constexpr size_t kMaxTextLength = 256;

constexpr char kEmptyIdError[] = "ID must not be empty.";
constexpr char kInvalidOriginError[] = "Invalid origin: *.";
constexpr char kTextTooLongError[] = "* is limited to * characters.";
constexpr char kEmptyTitleError[] = "Title must not be empty.";
constexpr char kControlCharacterError[] =
    "* must not contain control characters.";

#if !BUILDFLAG(IS_ANDROID)
constexpr size_t kMaxPaneTargetTabs = 100;
constexpr char kTooManyPaneTargetTabsError[] =
    "Too many target tabs: maximum is *.";
constexpr char kWindowNotFoundError[] = "Window not found: *.";
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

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

base::expected<agents::AgentService*, std::string> ResolveAgentService(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id) {
  agents::AgentService* service = agents::AgentServiceFactory::GetForProfile(
      Profile::FromBrowserContext(browser_context));
  // AgentService decides which extensions are agents. Don't assume every
  // enabled extension with the `agent` key is one.
  if (!service || !service->GetAgent(extension_id)) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  return service;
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

base::expected<agents::AgentPaneManager*, std::string> ResolvePaneManager(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id) {
  ASSIGN_OR_RETURN(agents::AgentService * service,
                   ResolveAgentService(browser_context, extension_id));
  agents::AgentPaneManager* pane_manager = service->GetPaneManager();
  if (!pane_manager) {
    return base::unexpected(kAgentsNotAvailableError);
  }
  return pane_manager;
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace extensions::agent_api_utils
