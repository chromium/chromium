// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_RESULT_H_
#define CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_RESULT_H_

#include <optional>

#include "base/types/expected.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/ttc/app/public/page_context_types.h"

namespace page_content_annotations {
enum class FetchPageContextError;
}

namespace ttc {

// Describes why fetching page context failed.
struct PageContextError {
  static PageContextError FetchFailed();
  static PageContextError Restricted(PageRestrictionReason reason);

  // Maps this error to `FetchPageContextError` for debug tools.
  page_content_annotations::FetchPageContextError ToFetchPageContextError()
      const;

  // Set when page context is withheld due to a restriction; `std::nullopt` when
  // extraction failed transiently or produced no APC on an unrestricted page.
  std::optional<PageRestrictionReason> restriction;
};

// The result of fetching page context; on failure, why context could not be
// provided.
using PageContextResult =
    base::expected<optimization_guide::proto::AnnotatedPageContent,
                   PageContextError>;

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_RESULT_H_
