// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PAGE_CONTEXT_FETCHER_H_
#define CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PAGE_CONTEXT_FETCHER_H_

#include "base/functional/callback_forward.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "chrome/browser/page_content_annotations/multi_source_page_context_fetcher.h"

namespace tabs {
class TabInterface;
}  // namespace tabs
namespace glic {

using FetchPageContextCallback = base::OnceCallback<void(
    base::expected<glic::mojom::GetContextResultPtr,
                   page_content_annotations::FetchPageContextErrorDetails>)>;

// Controls whether committed primary main frame same-document URL changes
// (ignoring fragment) during an in-flight fetch fail with
// `kWebContentsChanged`.
enum class UrlChangePolicy {
  kAllowSameDocument,
  kFailOnChange,
};

// `tab` must be non-null.
// `is_screenshot_annotated` indicates if the screenshot contains a selection
// region.
// When `url_change_policy` is `kFailOnChange`, any committed primary main frame
// same-document navigation during the fetch whose URL (ignoring fragment)
// differs from the starting URL fails with `kWebContentsChanged`.
void FetchPageContext(
    tabs::TabInterface* tab,
    const mojom::TabContextOptions& options,
    FetchPageContextCallback callback,
    std::unique_ptr<page_content_annotations::FetchPageProgressListener>
        progress_listener,
    bool is_screenshot_annotated,
    UrlChangePolicy url_change_policy);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_CONTEXT_GLIC_PAGE_CONTEXT_FETCHER_H_
