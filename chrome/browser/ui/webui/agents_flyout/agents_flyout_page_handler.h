// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_PAGE_HANDLER_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"

class Profile;

// Serves agents data from agents::AgentService to the agents flyout WebUI.
class AgentsFlyoutPageHandler : public agents_flyout::mojom::PageHandler {
 public:
  AgentsFlyoutPageHandler(
      mojo::PendingReceiver<agents_flyout::mojom::PageHandler> receiver,
      Profile& profile,
      base::RepeatingClosure show_ui_callback);
  AgentsFlyoutPageHandler(const AgentsFlyoutPageHandler&) = delete;
  AgentsFlyoutPageHandler& operator=(const AgentsFlyoutPageHandler&) = delete;
  ~AgentsFlyoutPageHandler() override;

  // agents_flyout::mojom::PageHandler:
  void GetAgents(GetAgentsCallback callback) override;
  void ShowUI() override;

 private:
  mojo::Receiver<agents_flyout::mojom::PageHandler> receiver_;
  // Owns the WebUI, which owns this.
  const raw_ref<Profile> profile_;
  // Shows the WebUI in its embedder, if any.
  base::RepeatingClosure show_ui_callback_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_PAGE_HANDLER_H_
