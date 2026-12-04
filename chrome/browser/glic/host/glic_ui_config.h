// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_UI_CONFIG_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_UI_CONFIG_H_

#include <memory>

#include "content/public/browser/webui_config.h"

class GURL;

namespace content {
class BrowserContext;
class WebUI;
class WebUIController;
}  // namespace content

namespace glic {

// WebUIConfig for `chrome://glic`, routing `/internals` to `GlicInternalsUI`
// and all other paths (e.g. `/overlay`) to `GlicOverlayUI`.
class GlicUIConfig : public content::WebUIConfig {
 public:
  GlicUIConfig();
  ~GlicUIConfig() override;
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  std::unique_ptr<content::WebUIController> CreateWebUIController(
      content::WebUI* web_ui,
      const GURL& url) override;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_UI_CONFIG_H_
