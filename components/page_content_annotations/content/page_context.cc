// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_context.h"

#include "base/check.h"
#include "base/types/pass_key.h"
#include "content/public/browser/page.h"

namespace page_content_annotations {

PageContext::PageContext(content::Page& page)
    : content::PageUserData<PageContext>(page),
      logical_page_handle_(base::PassKey<PageContext>(), page) {
  CHECK(page.IsPrimary());
}

PageContext::~PageContext() = default;

// static
void PageContext::ClearLogicalPageHandle(
    base::PassKey<AnnotatedPageContentRequest>,
    content::Page& page) {
  ClearLogicalPageHandleImpl(page);
}

// static
void PageContext::ClearLogicalPageHandleForTesting(content::Page& page) {
  ClearLogicalPageHandleImpl(page);
}

// static
void PageContext::ClearLogicalPageHandleImpl(content::Page& page) {
  if (GetForPage(page)) {
    DeleteForPage(page);
  }
}

// static
LogicalPageHandle& PageContext::GetOrCreateLogicalPageHandle(
    content::Page& page) {
  CHECK(page.IsPrimary());
  return GetOrCreateForPage(page)->logical_page_handle_;
}

PAGE_USER_DATA_KEY_IMPL(PageContext);

}  // namespace page_content_annotations
