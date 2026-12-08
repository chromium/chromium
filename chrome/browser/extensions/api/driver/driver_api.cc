// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/driver/driver_api.h"

#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/strings/string_number_conversions.h"
#include "base/unguessable_token.h"
#include "chrome/browser/extensions/api/driver/driver_connection_manager.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/window_controller.h"
#include "chrome/browser/extensions/window_controller_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/extensions/api/driver.h"
#include "chrome/common/extensions/api/tabs.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/api/constants.h"

namespace extensions {

namespace {

constexpr char kNavigableNotFoundError[] = "No navigable with id: *.";
constexpr char kInvalidNavigableIdError[] = "Invalid navigable id.";

bool ContainsNavigable(content::WebContents* web_contents,
                       const base::UnguessableToken& token) {
  DCHECK(!web_contents->IsPrivileged());
  content::RenderFrameHost* primary_main_frame =
      web_contents->GetPrimaryMainFrame();
  bool found = false;
  primary_main_frame->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* frame) {
        // Stay within `web_contents`'s primary page frame tree: skip inner
        // WebContents (such as privileged embedded contents, embedded tabs, and
        // GuestViews) as well as MPArch GuestView frame trees, which WebDriver
        // BiDi does not attach as child navigables of the tab.
        if (content::WebContents::FromRenderFrameHost(frame) != web_contents ||
            frame->GetMainFrame() != primary_main_frame) {
          return content::RenderFrameHost::FrameIterationAction::kSkipChildren;
        }
        if (frame->GetDevToolsFrameToken() != token) {
          return content::RenderFrameHost::FrameIterationAction::kContinue;
        }
        found = true;
        return content::RenderFrameHost::FrameIterationAction::kStop;
      });
  return found;
}

}  // namespace

// TODO(crbug.com/585298118): Apply target restrictions (restricted/extension
// URLs, policy-blocked hosts, and split-mode incognito visibility) to
// getNavigableId() and getTabId() before enabling ChromeDriverExtensionApi by
// default.
ExtensionFunction::ResponseAction DriverGetNavigableIdFunction::Run() {
  std::optional<api::driver::GetNavigableId::Params> params =
      api::driver::GetNavigableId::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  if (std::optional<std::string> error =
          DriverConnectionManager::CheckAccess(browser_context())) {
    return RespondNow(Error(std::move(*error)));
  }

  WindowController* window = nullptr;
  content::WebContents* contents = nullptr;
  if (!ExtensionTabUtil::GetTabById(params->tab_id, browser_context(),
                                    include_incognito_information(), &window,
                                    &contents, /*tab_index=*/nullptr) ||
      !window || !contents || contents->IsPrivileged()) {
    return RespondNow(
        Error(kTabNotFoundError, base::NumberToString(params->tab_id)));
  }

  std::string navigable_id =
      contents->GetPrimaryMainFrame()->GetDevToolsFrameToken().ToString();
  return RespondNow(ArgumentList(
      api::driver::GetNavigableId::Results::Create(std::move(navigable_id))));
}

ExtensionFunction::ResponseAction DriverGetTabIdFunction::Run() {
  std::optional<api::driver::GetTabId::Params> params =
      api::driver::GetTabId::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  if (std::optional<std::string> error =
          DriverConnectionManager::CheckAccess(browser_context())) {
    return RespondNow(Error(std::move(*error)));
  }

  std::optional<base::UnguessableToken> token =
      base::UnguessableToken::DeserializeFromString(params->navigable_id);
  if (!token || token->ToString() != params->navigable_id) {
    return RespondNow(Error(kInvalidNavigableIdError));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  Profile* incognito_profile =
      include_incognito_information()
          ? profile->GetPrimaryOTRProfile(/*create_if_needed=*/false)
          : nullptr;

  for (WindowController* window : *WindowControllerList::GetInstance()) {
    bool is_alive = !window->GetBrowserWindowInterface() ||
                    !window->GetBrowserWindowInterface()->IsDeleteScheduled();
    bool profile_matches =
        window->profile() == profile ||
        (incognito_profile && window->profile() == incognito_profile);
    if (!is_alive || !profile_matches) {
      continue;
    }
    for (int i = 0; i < window->GetTabCount(); ++i) {
      content::WebContents* contents = window->GetWebContentsAt(i);
      if (!contents || contents->IsPrivileged() ||
          !ContainsNavigable(contents, *token)) {
        continue;
      }
      int tab_id = ExtensionTabUtil::GetTabId(contents);
      if (tab_id != api::tabs::TAB_ID_NONE) {
        return RespondNow(
            ArgumentList(api::driver::GetTabId::Results::Create(tab_id)));
      }
      return RespondNow(Error(kNavigableNotFoundError, params->navigable_id));
    }
  }

  return RespondNow(Error(kNavigableNotFoundError, params->navigable_id));
}

}  // namespace extensions
