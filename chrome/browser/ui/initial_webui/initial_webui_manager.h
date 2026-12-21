// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_MANAGER_H_
#define CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_MANAGER_H_

#include <memory>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;

namespace content {
class WebContents;
}

// Manages the initialization state and pre-warmed contents of initial WebUI
// toolbar components for a browser window.
class InitialWebUIManager {
 public:
  DECLARE_USER_DATA(InitialWebUIManager);

  explicit InitialWebUIManager(BrowserWindowInterface* browser);
  InitialWebUIManager(const InitialWebUIManager&) = delete;
  InitialWebUIManager& operator=(const InitialWebUIManager&) = delete;
  ~InitialWebUIManager();

  static InitialWebUIManager* From(
      BrowserWindowInterface* browser_window_interface);

  // Configures the WebContents used for the toolbar (e.g. metrics, background
  // color).
  static void ConfigureToolbarWebContents(content::WebContents* web_contents,
                                          BrowserWindowInterface* browser);

  // Registers `unsafe_callback` to be invoked when the initial WebUI finishes
  // loading. Returns true if the WebUI is still pending and the callback was
  // registered. Returns false if the WebUI is not pending or has already
  // finished loading.
  //
  // Note: the callback is unsafe since it will be added to the list and maybe
  // invoked after the caller is already destructed. The caller should ensure
  // the safety (e.g. by binding it to a weak pointer).
  bool RegisterWebUIReadyCallback(base::OnceClosure unsafe_callback);

  // Returns true if the initial WebUI is still loading.
  bool IsInitialWebUIPending() const;

  // Notifies that the web UI toolbar has finished loading and invokes any
  // callbacks registered via `RegisterWebUIReadyCallback()`.
  void OnWebUIToolbarLoaded();

  // Transfers ownership of the pre-warmed `WebContents` for the toolbar to the
  // caller. Returns nullptr if pre-warming was disabled or if the contents
  // have already been taken.
  std::unique_ptr<content::WebContents> TakeToolbarContents();

  // Attaches an inline-built toolbar `WebContents` to a pending prerender
  // refill when prerendering is enabled and a refill is awaiting a WebContents.
  void ObserveToolbarForRefill(content::WebContents* toolbar_contents);

  content::WebContents* GetToolbarContentsForTesting() {
    return toolbar_web_contents_.get();
  }

 private:
  // These callbacks are triggered when the initial WebUI is ready.
  base::OnceClosureList web_ui_ready_callbacks_;

  // True while the initial WebUI toolbar is still loading; becomes false once
  // `OnWebUIToolbarLoaded()` is called.
  bool is_initial_web_ui_pending_;

  const raw_ptr<BrowserWindowInterface> browser_;

  ui::ScopedUnownedUserData<InitialWebUIManager> scoped_data_holder_;

  std::unique_ptr<content::WebContents> toolbar_web_contents_;
};

#endif  // CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_MANAGER_H_
