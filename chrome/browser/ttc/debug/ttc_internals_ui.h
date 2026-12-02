// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_DEBUG_TTC_INTERNALS_UI_H_
#define CHROME_BROWSER_TTC_DEBUG_TTC_INTERNALS_UI_H_

#include <memory>

#include "chrome/browser/ttc/debug/ttc_debug.mojom.h"
#include "content/public/browser/internal_webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace ttc {

inline constexpr char kTtcInternalsHost[] = "ttc-internals";
inline constexpr char kTtcInternalsURL[] = "chrome://ttc-internals/";

class TtcDebugPageHandler;
class TtcInternalsUI;

// chrome://ttc-internals exists whenever the TTC debug tools are enabled.
class TtcInternalsUIConfig
    : public content::DefaultInternalWebUIConfig<TtcInternalsUI> {
 public:
  TtcInternalsUIConfig();

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

// The UI for chrome://ttc-internals/: a live view of the current (or last) TTC
// session's pipeline health, timeline, turns, tool calls, problems and audio.
class TtcInternalsUI : public ui::MojoWebUIController,
                       public ttc_debug::mojom::PageHandlerFactory {
 public:
  explicit TtcInternalsUI(content::WebUI* web_ui);
  TtcInternalsUI(const TtcInternalsUI&) = delete;
  TtcInternalsUI& operator=(const TtcInternalsUI&) = delete;
  ~TtcInternalsUI() override;

  void BindInterface(
      mojo::PendingReceiver<ttc_debug::mojom::PageHandlerFactory> receiver);

 private:
  // ttc_debug::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<ttc_debug::mojom::Page> page,
      mojo::PendingReceiver<ttc_debug::mojom::PageHandler> receiver) override;

  std::unique_ptr<TtcDebugPageHandler> page_handler_;
  mojo::Receiver<ttc_debug::mojom::PageHandlerFactory> factory_receiver_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_DEBUG_TTC_INTERNALS_UI_H_
