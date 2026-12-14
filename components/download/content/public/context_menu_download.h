// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_CONTEXT_MENU_DOWNLOAD_H_
#define COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_CONTEXT_MENU_DOWNLOAD_H_

#include <string>

#include "url/gurl.h"

namespace content {
class WebContents;
struct ContextMenuParams;
}  // namespace content

namespace download {

// Starts a download for the given ContextMenuParams. The download referrer is
// derived from `params.frame_url` without falling back to `params.page_url`
// when `params.frame_url` is empty.
void CreateContextMenuDownload(const GURL& url,
                               content::WebContents* web_contents,
                               const content::ContextMenuParams& params,
                               const std::string& origin,
                               bool is_media);

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_CONTENT_PUBLIC_CONTEXT_MENU_DOWNLOAD_H_
