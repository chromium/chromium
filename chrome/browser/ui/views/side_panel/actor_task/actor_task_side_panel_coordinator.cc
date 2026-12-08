// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/side_panel/actor_task/actor_task_side_panel_coordinator.h"

#include <memory>
#include <utility>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_scope.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/side_panel/side_panel_web_ui_view.h"
#include "chrome/browser/ui/webui/side_panel/actor_task/actor_task_side_panel_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/browser/ui/webui_browser/webui_browser.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/views/view.h"
#include "url/gurl.h"

using SidePanelWebUIViewT_ActorTaskSidePanelUI =
    SidePanelWebUIViewT<ActorTaskSidePanelUI>;
BEGIN_TEMPLATE_METADATA(SidePanelWebUIViewT_ActorTaskSidePanelUI,
                        SidePanelWebUIViewT)
END_METADATA

namespace {

std::unique_ptr<views::View> CreateActorTaskWebView(
    SidePanelEntryScope& scope) {
  auto contents_wrapper =
      std::make_unique<WebUIContentsWrapperT<ActorTaskSidePanelUI>>(
          GURL(chrome::kChromeUIActorTaskSidePanelURL),
          scope.GetBrowserWindowInterface().GetProfile(),
          IDS_SIDE_PANEL_ACTOR_TASK_TITLE,
          /*esc_closes_ui=*/false,
          /*supports_draggable_regions=*/false);
  return std::make_unique<SidePanelWebUIViewT<ActorTaskSidePanelUI>>(
      scope, base::RepeatingClosure(), base::RepeatingClosure(),
      std::move(contents_wrapper));
}

}  // namespace

DEFINE_USER_DATA(ActorTaskSidePanelCoordinator);

ActorTaskSidePanelCoordinator::ActorTaskSidePanelCoordinator(
    BrowserWindowInterface* browser)
    : scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this),
      browser_(CHECK_DEREF(browser)) {
  auto entry = std::make_unique<SidePanelEntry>(
      SidePanelEntry::Key(SidePanelEntry::Id::kActorTask),
      base::BindRepeating(&CreateActorTaskWebView),
      /*default_content_width_callback=*/base::NullCallback());
  entry->set_should_show_ephemerally_in_toolbar(false);
  SidePanelRegistry::From(browser)->Register(std::move(entry));
}

ActorTaskSidePanelCoordinator::~ActorTaskSidePanelCoordinator() = default;

// static
ActorTaskSidePanelCoordinator* ActorTaskSidePanelCoordinator::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

// static
bool ActorTaskSidePanelCoordinator::IsSupported(Profile* profile) {
  return profile->IsRegularProfile() &&
         base::FeatureList::IsEnabled(features::kActorTaskUi) &&
         !webui_browser::IsWebUIBrowserEnabled();
}

void ActorTaskSidePanelCoordinator::Show() {
  if (SidePanelUI* side_panel_ui = SidePanelUI::From(&browser_.get())) {
    side_panel_ui->Show(SidePanelEntryId::kActorTask);
  }
}

void ActorTaskSidePanelCoordinator::Close() {
  SidePanelUI* side_panel_ui = SidePanelUI::From(&browser_.get());
  if (!side_panel_ui) {
    return;
  }
  const SidePanelEntryKey key(SidePanelEntryId::kActorTask);
  if (side_panel_ui->IsSidePanelEntryShowing(key)) {
    side_panel_ui->Close();
  } else {
    side_panel_ui->ResetLoadingEntry(key);
  }
}

bool ActorTaskSidePanelCoordinator::IsShowing() const {
  const BrowserWindowInterface* browser = &browser_.get();
  const SidePanelUI* side_panel_ui = SidePanelUI::From(browser);
  return side_panel_ui && side_panel_ui->IsSidePanelEntryShowing(
                              SidePanelEntryKey(SidePanelEntryId::kActorTask));
}
