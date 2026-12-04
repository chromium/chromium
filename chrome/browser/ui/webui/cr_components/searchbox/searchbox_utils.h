// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_SEARCHBOX_UTILS_H_
#define CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_SEARCHBOX_UTILS_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"

class TemplateURLService;

namespace content {
class NavigationHandle;
class WebContents;
struct OpenURLParams;
}  // namespace content

namespace contextual_search {
class ContextualSearchSessionHandle;
}  // namespace contextual_search

// Returns the AimEntryPoint corresponding to the given PageClassification and
// optional session handle.
omnibox::ChromeAimEntryPoint GetAimEntryPoint(
    ::metrics::OmniboxEventProto::PageClassification classification,
    const contextual_search::ContextualSearchSessionHandle* session_handle =
        nullptr);

// Opens `params` in `web_contents` from a new task instead of on the caller's
// stack. Queued requests are owned by `web_contents`, so `params` and
// `navigation_handle_callback` are destroyed with `web_contents` if it is torn
// down before the task runs (and never outlive its `BrowserContext`). Does
// nothing if `web_contents` is null or being destroyed.
// `navigation_handle_callback` is passed on to `WebContents::OpenURL()`.
//
// A WebUI searchbox must navigate the tab that hosts it this way. The
// navigation can destroy the hosting WebUI before `WebContents::OpenURL()`
// returns: if the tab's renderer has crashed, for example, its RenderFrameHost
// and WebUI are replaced as soon as the navigation starts. That destroys the
// searchbox handler, its OmniboxController and OmniboxClient, and its
// contextual search session, and any of them still on the stack would carry on
// in freed memory. None of them is on the stack of the new task, so no caller
// has to check whether its own navigation destroyed it.
void OpenUrlAsync(content::WebContents* web_contents,
                  const content::OpenURLParams& params,
                  base::OnceCallback<void(content::NavigationHandle&)>
                      navigation_handle_callback);

// Returns the WebUI resource path or favicon URL for the DSE. In dark mode,
// Google DSE uses the monochrome Super G icon. `template_url_service` may be
// null, in which case the default search loupe icon path is returned.
std::string GetDefaultSearchProviderIcon(
    const TemplateURLService* template_url_service,
    bool is_dark_mode);

#endif  // CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_SEARCHBOX_SEARCHBOX_UTILS_H_
