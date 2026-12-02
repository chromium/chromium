// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_internals_ui.h"

#include <utility>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"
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
    : ui::MojoWebUIController(web_ui) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      Profile::FromWebUI(web_ui), kTtcInternalsHost);
  webui::SetupWebUIDataSource(source, kTtcDebugResources,
                              IDR_TTC_DEBUG_TTC_INTERNALS_HTML);
}

TtcInternalsUI::~TtcInternalsUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(TtcInternalsUI)

void TtcInternalsUI::BindInterface(
    mojo::PendingReceiver<ttc_debug::mojom::PageHandlerFactory> receiver) {
  factory_receiver_.reset();
  factory_receiver_.Bind(std::move(receiver));
}

void TtcInternalsUI::CreatePageHandler(
    mojo::PendingRemote<ttc_debug::mojom::Page> page,
    mojo::PendingReceiver<ttc_debug::mojom::PageHandler> receiver) {
  // IsWebUIEnabled() makes sure the service exists, but this is reachable from
  // the renderer, so don't rely on it.
  TtcDebugToolsService* service =
      TtcDebugToolsService::Get(Profile::FromWebUI(web_ui()));
  if (!service) {
    return;
  }
  page_handler_ = std::make_unique<TtcDebugPageHandler>(
      *service, std::move(page), std::move(receiver));
}

}  // namespace ttc
