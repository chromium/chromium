// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_URL_LOADING_MODEL_URL_LOADING_UTIL_H_
#define IOS_CHROME_BROWSER_URL_LOADING_MODEL_URL_LOADING_UTIL_H_

#import <Foundation/Foundation.h>

#import "components/search_engines/template_url.h"
#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/url_loading/model/url_loading_params.h"
#import "ui/base/mojom/window_open_disposition.mojom-forward.h"
#import "ui/base/page_transition_types.h"

class Browser;
class GURL;

// true if `url` can be loaded in an incognito tab.
bool IsURLAllowedInIncognito(const GURL& url);

// Returns true if `url` is the chrome: browser crash debug URL.
bool IsChromeBrowserCrashURL(const GURL& url);

// Restores the closed tab identified by `session_id`, using `disposition`,
// into `browser`.
void RestoreTab(const SessionID session_id,
                ui::mojom::WindowOpenDisposition disposition,
                Browser* browser);

// Returns a UrlLoadParams object populated with the given parameters.
// This method handles:
// - HTTPS upgrades
// - POST content
// - Variation headers
UrlLoadParams CreateOmniboxUrlLoadParams(
    const GURL& destination_url,
    TemplateURLRef::PostContent* post_content,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    bool destination_url_entered_without_scheme,
    bool is_incognito);

#endif  // IOS_CHROME_BROWSER_URL_LOADING_MODEL_URL_LOADING_UTIL_H_
