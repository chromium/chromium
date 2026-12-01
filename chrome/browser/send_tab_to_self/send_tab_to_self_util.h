// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_UTIL_H_
#define CHROME_BROWSER_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_UTIL_H_

#include <iosfwd>
#include <optional>
#include <string>

#include "components/send_tab_to_self/entry_point_display_reason.h"
#include "components/send_tab_to_self/page_context.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}  // namespace content

namespace url {
class Origin;
}  // namespace url

namespace send_tab_to_self {

class SendTabToSelfEntry;

// `web_contents` can be null. If `url` is not provided, defaults to
// `web_contents->GetLastCommittedURL()`.
std::optional<EntryPointDisplayReason> GetEntryPointDisplayReason(
    content::WebContents* web_contents,
    const std::optional<GURL>& url = std::nullopt);

// Returns true if the entry point should be shown. If `url` is not provided,
// defaults to `web_contents->GetLastCommittedURL()`.
bool ShouldDisplayEntryPoint(content::WebContents* web_contents,
                             const std::optional<GURL>& url = std::nullopt);

// Creates a `PageContext::FormFieldInfo` for `web_contents` by extracting form
// data across all active frames when `shared_url` matches the primary main
// frame's last committed URL.
PageContext::FormFieldInfo ExtractFormFieldsFromWebContents(
    content::WebContents* web_contents,
    const GURL& shared_url);

// Similar to `ExtractFormFieldsFromWebContents`, but allows injecting an
// ostream for detailed insights into the extraction process.
PageContext::FormFieldInfo ExtractFormFieldsFromWebContentsForTesting(
    content::WebContents* web_contents,
    const GURL& shared_url,
    std::ostream& os);

// Fills form fields in `web_contents` from `page_context` if the field's origin
// matches `origin`.
void FillWebContents(content::WebContents* web_contents,
                     const url::Origin& origin,
                     const PageContext& page_context);

// Returns the scroll position from `entry` as a text fragment string if `entry`
// has a scroll position.
// See https://wicg.github.io/scroll-to-text-fragment/
std::optional<std::string> GetScrollPositionAsTextFragment(
    const SendTabToSelfEntry* entry);

}  // namespace send_tab_to_self

#endif  // CHROME_BROWSER_SEND_TAB_TO_SELF_SEND_TAB_TO_SELF_UTIL_H_
