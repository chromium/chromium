// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_internals_ui.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "chrome/grit/ttc_debug_resources.h"
#include "chrome/grit/ttc_debug_resources_map.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "ui/webui/webui_util.h"

namespace ttc {

TtcInternalsUIConfig::TtcInternalsUIConfig()
    : DefaultInternalWebUIConfig(kTtcInternalsHost) {}

bool TtcInternalsUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // The service only exists if the TTC debug tools flag is enabled.
  return TtcDebugToolsService::Get(browser_context) != nullptr;
}

TtcInternalsUI::TtcInternalsUI(content::WebUI* web_ui)
    : content::WebUIController(web_ui) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      Profile::FromWebUI(web_ui), kTtcInternalsHost);
  webui::SetupWebUIDataSource(source, kTtcDebugResources,
                              IDR_TTC_DEBUG_TTC_INTERNALS_HTML);
}

TtcInternalsUI::~TtcInternalsUI() = default;

}  // namespace ttc
