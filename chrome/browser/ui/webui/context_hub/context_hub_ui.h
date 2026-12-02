// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_UI_H_
#define CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_UI_H_

#include <memory>

#include "build/build_config.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/internal_webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/mojo_web_ui_controller.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/launchpad/mojom/launchpad.mojom.h"  // nogncheck
#endif

namespace content {
class BrowserContext;
}

class ContextHubPageHandler;
class ContextHubUI;
#if !BUILDFLAG(IS_ANDROID)
class LaunchpadPageHandler;
#endif

class ContextHubUIConfig
    : public content::DefaultInternalWebUIConfig<ContextHubUI> {
 public:
  ContextHubUIConfig()
      : DefaultInternalWebUIConfig(chrome::kChromeUIContextHubHost) {}

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

class ContextHubUI : public ui::MojoWebUIController,
#if !BUILDFLAG(IS_ANDROID)
                     public launchpad::mojom::PageHandlerFactory,
#endif
                     public browser::context_hub::mojom::PageHandlerFactory {
 public:
  explicit ContextHubUI(content::WebUI* web_ui);
  ~ContextHubUI() override;

  ContextHubUI(const ContextHubUI&) = delete;
  ContextHubUI& operator=(const ContextHubUI&) = delete;

  void BindInterface(
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandlerFactory>
          receiver);
#if !BUILDFLAG(IS_ANDROID)
  void BindInterface(
      mojo::PendingReceiver<launchpad::mojom::PageHandlerFactory> receiver);
#endif

 private:
  // browser::context_hub::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<browser::context_hub::mojom::Page> page,
      mojo::PendingReceiver<browser::context_hub::mojom::PageHandler> handler)
      override;

#if !BUILDFLAG(IS_ANDROID)
  // launchpad::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<launchpad::mojom::Page> page,
      mojo::PendingReceiver<launchpad::mojom::PageHandler> handler) override;
#endif

  std::unique_ptr<ContextHubPageHandler> page_handler_;
  mojo::Receiver<browser::context_hub::mojom::PageHandlerFactory>
      page_factory_receiver_{this};
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<LaunchpadPageHandler> launchpad_page_handler_;
  mojo::Receiver<launchpad::mojom::PageHandlerFactory>
      launchpad_factory_receiver_{this};
#endif

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_CONTEXT_HUB_CONTEXT_HUB_UI_H_
