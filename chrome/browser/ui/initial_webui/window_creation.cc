// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/window_creation.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"

namespace initial_webui {

BrowserWindowInterface* CreateBrowserWindowAndRecordCreationSource(
    BrowserWindowCreateParams create_params,
    NewWindowCreationSource creation_source,
    base::TimeTicks trigger_time) {
  const base::TimeTicks now = base::TimeTicks::Now();
  BrowserWindowInterface* browser_window =
      CreateBrowserWindow(std::move(create_params));
  if (auto* manager = InitialWebUIWindowMetricsManager::From(browser_window)) {
    manager->SetWindowCreationInfo(creation_source, now, trigger_time);
  }
  return browser_window;
}

void CreateBrowserWindowAndRecordCreationSource(
    BrowserWindowCreateParams create_params,
    NewWindowCreationSource creation_source,
    base::OnceCallback<void(BrowserWindowInterface*)> callback) {
  const base::TimeTicks now = base::TimeTicks::Now();
  CreateBrowserWindow(
      std::move(create_params),
      base::BindOnce(
          [](NewWindowCreationSource source, base::TimeTicks creation_time,
             base::OnceCallback<void(BrowserWindowInterface*)> cb,
             BrowserWindowInterface* browser_window) {
            if (auto* manager =
                    InitialWebUIWindowMetricsManager::From(browser_window)) {
              manager->SetWindowCreationInfo(source, creation_time);
            }
            std::move(cb).Run(browser_window);
          },
          creation_source, now, std::move(callback)));
}

}  // namespace initial_webui
