// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_ui_config.h"

#include <string_view>

#include "chrome/browser/glic/host/glic_overlay_ui.h"
#include "chrome/browser/glic/internals/glic_internals_ui.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/url_constants.h"
#include "url/gurl.h"

namespace glic {

GlicUIConfig::GlicUIConfig()
    : WebUIConfig(content::kChromeUIScheme, chrome::kChromeUIGlicHost) {}

GlicUIConfig::~GlicUIConfig() = default;

bool GlicUIConfig::IsWebUIEnabled(content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return GlicEnabling::IsEnabledForProfile(profile) ||
         GlicEnabling::IsInternalsWebUIEnabled(profile);
}

std::unique_ptr<content::WebUIController> GlicUIConfig::CreateWebUIController(
    content::WebUI* web_ui,
    const GURL& url) {
  std::string_view path = url.path();
  if (path == "/internals" || path.starts_with("/internals/")) {
    return std::make_unique<GlicInternalsUI>(web_ui);
  }
  return std::make_unique<GlicOverlayUI>(web_ui);
}

}  // namespace glic
