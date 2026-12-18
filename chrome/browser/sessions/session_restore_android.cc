// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sessions/session_restore.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "components/sessions/content/content_serialized_navigation_builder.h"
#include "components/sessions/core/session_types.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"

namespace {

#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
BrowserWindowInterface::Type BrowserTypeFromWindowType(
    sessions::SessionWindow::WindowType type) {
  switch (type) {
    case sessions::SessionWindow::TYPE_NORMAL:
      return BrowserWindowInterface::TYPE_NORMAL;
    case sessions::SessionWindow::TYPE_POPUP:
      return BrowserWindowInterface::TYPE_POPUP;
    case sessions::SessionWindow::TYPE_APP:
      return BrowserWindowInterface::TYPE_APP;
    case sessions::SessionWindow::TYPE_DEVTOOLS:
      // BrowserWindowInterface does not have a window type for devtools.
      return BrowserWindowInterface::TYPE_NORMAL;
    case sessions::SessionWindow::TYPE_APP_POPUP:
      return BrowserWindowInterface::TYPE_APP_POPUP;
  }
}
#endif  // #if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)

std::unique_ptr<content::WebContents> CreateRestoredWebContents(
    Profile* profile,
    const sessions::SessionTab& session_tab,
    bool skip_renderer_creation) {
  CHECK(session_tab.navigations.size() > 0, base::NotFatalUntil::M163);
  std::vector<std::unique_ptr<content::NavigationEntry>> entries =
      sessions::ContentSerializedNavigationBuilder::ToNavigationEntries(
          session_tab.navigations, profile);

  content::WebContents::CreateParams create_params(profile);
  if (skip_renderer_creation) {
    create_params.initially_hidden = true;
    create_params.desired_renderer_state =
        content::WebContents::CreateParams::kNoRendererProcess;
  }
  std::unique_ptr<content::WebContents> new_web_contents =
      content::WebContents::Create(create_params);
  new_web_contents->GetController().Restore(
      session_tab.normalized_navigation_index(),
      content::RestoreType::kRestored, &entries);
  return new_web_contents;
}

}  // namespace

// The android implementation does not do anything "foreign session" specific.
// It is also used to replace the current tab when restoring from "recently
// closed".
// static
content::WebContents* SessionRestore::RestoreForeignSessionTab(
    content::WebContents* web_contents,
    const sessions::SessionTab& session_tab,
    ui::mojom::WindowOpenDisposition disposition,
    bool skip_renderer_creation) {
  content::BrowserContext* context = web_contents->GetBrowserContext();
  Profile* profile = Profile::FromBrowserContext(context);
  TabModel* tab_model = TabModelList::GetTabModelForWebContents(web_contents);
  CHECK(tab_model, base::NotFatalUntil::M163);

  bool is_background_tab =
      disposition == ui::mojom::WindowOpenDisposition::kNewBackgroundTab;
  // Ensure that skipping renderer creation is only enabled for background tabs.
  CHECK(skip_renderer_creation ? is_background_tab : true,
        base::NotFatalUntil::M163);
  std::unique_ptr<content::WebContents> new_web_contents =
      CreateRestoredWebContents(profile, session_tab,
                                is_background_tab && skip_renderer_creation);
  content::WebContents* raw_new_web_contents = new_web_contents.get();

  TabAndroid* current_tab = TabAndroid::FromWebContents(web_contents);
  CHECK(current_tab, base::NotFatalUntil::M163);
  // Fake replacing the current tab's WebContents with a new one by creating and
  // selecting a new tab then closing the old one. Using the current tab as the
  // parent will ensure group state, position, etc. should be kept.
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab) {
    // This will never be a bulk session restore so we can select the tab here.
    // CreateTab() destroys the WebContents when it fails, so keep the current
    // tab and report the failure.
    if (!tab_model->CreateTab(
            current_tab, std::move(new_web_contents), TabModel::kInvalidIndex,
            TabModel::TabLaunchType::FROM_RECENT_TABS_FOREGROUND,
            /*should_pin=*/false)) {
      return nullptr;
    }
    tab_model->CloseTab(current_tab->GetHandle());
    return raw_new_web_contents;
  }
  CHECK(disposition == ui::mojom::WindowOpenDisposition::kNewForegroundTab ||
            disposition == ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
        base::NotFatalUntil::M163);
  // Do not select a tab here it will interrupt bulk session restores.
  TabModel::TabLaunchType launch_type =
      disposition == ui::mojom::WindowOpenDisposition::kNewForegroundTab
          ? TabModel::TabLaunchType::FROM_RECENT_TABS_FOREGROUND
          : TabModel::TabLaunchType::FROM_RECENT_TABS;
  if (!tab_model->CreateTab(current_tab, std::move(new_web_contents),
                            TabModel::kInvalidIndex, launch_type,
                            /*should_pin=*/false)) {
    return nullptr;
  }
  return raw_new_web_contents;
}

// static
content::WebContents* SessionRestore::RestoreForeignSessionTabInBackground(
    TabModel* tab_model,
    const sessions::SessionTab& session_tab) {
  CHECK(tab_model);
  Profile* profile = tab_model->GetProfile();
  if (!profile || session_tab.navigations.empty()) {
    return nullptr;
  }
  std::unique_ptr<content::WebContents> new_web_contents =
      CreateRestoredWebContents(profile, session_tab,
                                /*skip_renderer_creation=*/true);
  content::WebContents* raw_new_web_contents = new_web_contents.get();
  if (!tab_model->CreateTab(/*parent=*/nullptr, std::move(new_web_contents),
                            TabModel::kInvalidIndex,
                            TabModel::TabLaunchType::FROM_RECENT_TABS,
                            /*should_pin=*/false)) {
    return nullptr;
  }
  return raw_new_web_contents;
}

// static
void SessionRestore::RestoreForeignSessionWindows(
    Profile* profile,
    std::vector<const sessions::SessionWindow*>::const_iterator begin,
    std::vector<const sessions::SessionWindow*>::const_iterator end,
    base::OnceCallback<void(std::vector<BrowserWindowInterface*>)> callback) {
#if BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
  // The extensions sessions API can restore foreign windows.
  size_t window_count = std::distance(begin, end);
  // Wait for `window_count` callbacks.
  auto barrier_callback = base::BarrierCallback<BrowserWindowInterface*>(
      window_count,
      base::BindOnce([](std::vector<BrowserWindowInterface*> windows) {
        std::erase(windows, nullptr);
        return windows;
      }).Then(std::move(callback)));
  for (auto it = begin; it != end; ++it) {
    BrowserWindowCreateParams params(*profile,
                                     /*from_user_gesture=*/false);
    params.type = BrowserTypeFromWindowType((*it)->type);
    params.initial_bounds = (*it)->bounds;
    params.app_name = (*it)->app_name;
    params.initial_show_state = (*it)->show_state;
    // When `window_count` windows have been created, `barrier_callback` will
    // have accumulated the created BrowserWindowInterfaces and will invoke
    // `callback` with them.
    CreateBrowserWindow(std::move(params), barrier_callback);
  }
#else
  NOTREACHED();
#endif  // BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
}
