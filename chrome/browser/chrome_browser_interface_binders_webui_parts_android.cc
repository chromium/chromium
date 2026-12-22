// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chrome_browser_interface_binders_webui_parts.h"

#include "base/feature_list.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/ui/webui/chrome_finds_internals/chrome_finds_internals.mojom.h"
#include "chrome/browser/ui/webui/chrome_finds_internals/chrome_finds_internals_ui.h"
#include "chrome/browser/ui/webui/feed_internals/feed_internals.mojom.h"
#include "chrome/browser/ui/webui/feed_internals/feed_internals_ui.h"
#include "chrome/browser/ui/webui/notifications_internals/notifications_internals.mojom.h"
#include "chrome/browser/ui/webui/notifications_internals/notifications_internals_ui.h"
#include "chrome/browser/ui/webui/tabstrip_ntb/tabstrip_ntb_ui.h"
#include "components/browser_apis/tab_strip/tab_strip_api.mojom.h"
#include "components/commerce/core/commerce_feature_list.h"
#include "components/notebooks/internals/webui/notebooks_internals.mojom.h"
#include "components/notebooks/internals/webui/notebooks_internals_ui.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/browser/web_ui_controller_interface_binder.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "ui/webui/buildflags.h"

#if BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)
// No `nogncheck` needed: `bookmarks_ui.h`'s target is excluded when disabled
// (`assert(enable_webui_bookmarks)`), and `bookmarks_api.mojom.h` is reachable
// via `//chrome/browser/bookmarks` public deps.
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)

#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
// The `nogncheck` Mojo targets below exist in the build graph on all Android
// builds, but are only added as dependencies of `//chrome/browser:core` when
// `enable_webui_history` is true (e.g. on desktop Android). Because this file
// is compiled for all Android targets, `gn check` must ignore them when the
// buildflag is disabled.
#include "chrome/browser/ui/webui/history/history_ui.h"
#include "components/page_image_service/mojom/page_image_service.mojom.h"  // nogncheck
#include "components/user_education/webui/user_education.mojom.h"  // nogncheck
#include "ui/webui/resources/cr_components/history/foreign_sessions.mojom.h"
#include "ui/webui/resources/cr_components/history/history.mojom.h"
#endif

namespace chrome::internal {

using content::RegisterWebUIControllerInterfaceBinder;

void PopulateChromeWebUIFrameBindersPartsAndroid(
    mojo::BinderMapWithContext<content::RenderFrameHost*>* map,
    content::RenderFrameHost* render_frame_host) {
  RegisterWebUIControllerInterfaceBinder<
      chrome_finds_internals::mojom::PageHandlerFactory,
      chrome_finds_internals::ChromeFindsInternalsUI>(map);
#if BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)
  // Gate runtime Mojo binding on the feature flag so the interface is only
  // exposed when WebUI bookmarks is active.
  if (base::FeatureList::IsEnabled(
          chrome::android::kUseWebUiBookmarksAndroid)) {
    RegisterWebUIControllerInterfaceBinder<
        bookmarks_api::mojom::BookmarksService, BookmarksUI>(map);
  }
#endif  // BUILDFLAG(ENABLE_WEBUI_BOOKMARKS)
#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
  RegisterWebUIControllerInterfaceBinder<history::mojom::PageHandlerFactory,
                                         HistoryUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      history::mojom::ForeignSessionPageHandlerFactory, HistoryUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      user_education::mojom::UserEducationMixedTrustHandlerFactory, HistoryUI>(
      map);
  RegisterWebUIControllerInterfaceBinder<
      page_image_service::mojom::PageImageServiceHandler, HistoryUI>(map);
#endif
  RegisterWebUIControllerInterfaceBinder<feed_internals::mojom::PageHandler,
                                         FeedInternalsUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      notifications_internals::mojom::PageHandler, NotificationsInternalsUI>(
      map);
  RegisterWebUIControllerInterfaceBinder<
      notebooks_internals::mojom::PageHandlerFactory,
      notebooks::NotebooksInternalsUI>(map);
}

void PopulateChromeWebUIFrameInterfaceBrokersTrustedPartsAndroid(
    content::WebUIBrowserInterfaceBrokerRegistry& registry) {
  if (base::FeatureList::IsEnabled(
          chrome::android::kAndroidNewTabButtonTabstripWebUI)) {
    registry.ForWebUI<tabstrip_ntb::TabStripNtbUI>()
        .Add<tabs_api::mojom::TabStripService>()
        .Add<tabstrip_ntb::mojom::PageHandlerFactory>();
  }
}

}  // namespace chrome::internal
