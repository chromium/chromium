// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_WHATS_NEW_WHATS_NEW_FETCHER_H_
#define CHROME_BROWSER_UI_WEBUI_WHATS_NEW_WHATS_NEW_FETCHER_H_

#include "base/functional/callback_forward.h"
#include "components/user_education/webui/whats_new_registry.h"
#include "url/gurl.h"

class BrowserWindowInterface;

namespace network::mojom {
class URLLoaderFactory;
}  // namespace network::mojom

namespace whats_new {

extern const char kChromeWhatsNewURL[];

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(WhatsNewLoadEvent)
enum class LoadEvent {
  kLoadStart = 0,
  kLoadSuccess = 1,
  kLoadFailAndShowError = 2,
  kLoadFailAndFallbackToNtp = 3,
  kLoadFailAndCloseTab = 4,
  kLoadFailAndDoNotShow = 5,
  kLoadAbort = 6,
  kLoadFailCrossOriginRedirect = 7,
  kMaxValue = kLoadFailCrossOriginRedirect,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:WhatsNewLoadEvent)

// Gets the server side URL for the What's New page for the current version
// of Chrome.
GURL GetServerURL(const whats_new::WhatsNewRegistry& whats_new_registry,
                  bool is_staging = false);

// Gets the server side URL for the What's New page including all
// query parameters necessary to render the page. If `use_native_mobile_qr` is
// true, the page is told that Chrome shows its own native QR code bubble to
// sign in on the phone, so the page hides its inline QR code.
GURL GetServerURLForRender(
    const whats_new::WhatsNewRegistry& whats_new_registry,
    bool is_staging = false,
    bool use_native_mobile_qr = false);

// Starts fetching the What's New page and will open the page in |browser| if
// it exists.
void StartWhatsNewFetch(BrowserWindowInterface* browser);

// Same as StartWhatsNewFetch, but uses |loader_factory| instead of the system
// URLLoaderFactory and invokes |open_tab_callback| (when non-null) instead of
// opening a tab via BrowserWindowInterface.
void StartWhatsNewFetchForTesting(
    BrowserWindowInterface* browser,
    network::mojom::URLLoaderFactory* loader_factory,
    base::OnceCallback<void(const GURL&)> open_tab_callback);

}  // namespace whats_new

#endif  // CHROME_BROWSER_UI_WEBUI_WHATS_NEW_WHATS_NEW_FETCHER_H_
