// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_MODULES_V2_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_MODULES_V2_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "chrome/browser/launchpad/mojom/launchpad.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class Profile;

namespace content {
class WebContents;
}  // namespace content

// Browser-side Mojo handler for the NTP Launchpad widget. Wraps
// `launchpad::LaunchpadService` to serve Launchpad tasks and generation
// metadata to the WebUI renderer.
class LaunchpadPageHandler : public launchpad::mojom::PageHandler {
 public:
  LaunchpadPageHandler(
      mojo::PendingReceiver<launchpad::mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<launchpad::mojom::Page> pending_page,
      content::WebContents* web_contents);
  LaunchpadPageHandler(const LaunchpadPageHandler&) = delete;
  LaunchpadPageHandler& operator=(const LaunchpadPageHandler&) = delete;
  ~LaunchpadPageHandler() override;

 private:
  // launchpad::mojom::PageHandler:
  void GetTasks(GetTasksCallback callback) override;

  const raw_ref<Profile> profile_;
  mojo::Remote<launchpad::mojom::Page> page_;
  mojo::Receiver<launchpad::mojom::PageHandler> page_handler_;
};

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_MODULES_V2_LAUNCHPAD_LAUNCHPAD_PAGE_HANDLER_H_
