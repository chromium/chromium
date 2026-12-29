// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_utils.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "chrome/browser/devtools/devtools_ui_bindings.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace agents {

bool IsEligibleWindowOfType(const Profile* profile,
                            const BrowserWindowInterface* window,
                            BrowserWindowInterface::Type expected_type) {
  if (!window || window->GetProfile() != profile ||
      window->GetType() != expected_type || window->IsDeleteScheduled()) {
    return false;
  }
  const TabStripModel* tab_strip = window->GetTabStripModel();
  if (!tab_strip || tab_strip->closing_all()) {
    return false;
  }
  return tab_strip->delegate() && tab_strip->delegate()->IsTabStripEditable();
}

void CloseDevToolsForWebContents(content::WebContents* web_contents) {
  CHECK(web_contents);
  if (DevToolsUIBindings::Delegate* devtools =
          DevToolsWindow::GetInstanceForInspectedWebContents(web_contents)) {
    devtools->CloseWindow();
  }
}

tabs::TabInterface* InsertWebContentsAsTab(
    BrowserWindowInterface* target_window,
    std::unique_ptr<content::WebContents> web_contents,
    std::optional<int> index,
    bool active) {
  CHECK(target_window);
  TabStripModel* target_strip = target_window->GetTabStripModel();
  const int insert_index = index.has_value()
                               ? std::clamp(*index, 0, target_strip->count())
                               : target_strip->count();
  const int add_types = active ? ADD_ACTIVE : ADD_NONE;
  const int inserted_index = target_strip->InsertWebContentsAt(
      insert_index, std::move(web_contents), add_types);
  tabs::TabInterface* new_tab = target_strip->GetTabAtIndex(inserted_index);
  CHECK(new_tab);
  return new_tab;
}

}  // namespace agents
