// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PAGE_CONTEXT_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PAGE_CONTEXT_H_

#include "base/types/pass_key.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "content/public/browser/page_user_data.h"

namespace content {
class Page;
}  // namespace content

namespace page_content_annotations {

class AnnotatedPageContentRequest;

// `PageUserData` scoped to the active logical page load on a primary
// `content::Page` (created lazily by `GetOrCreateLogicalPageHandle()` and
// destroyed on `ClearLogicalPageHandle()` or `~Page()`, so callers must not
// retain `PageContext*` across navigations).
//
// Separating `PageContext` (lifecycle owner and mutator) from
// `LogicalPageHandle` (read-only consumer capability) keeps lifecycle reset and
// teardown authority scoped to the root navigation listener while allowing
// downstream `Producer<T>` stages to observe validity without coupling to
// `PageUserData` or mutating lifecycle state.
class PageContext : public content::PageUserData<PageContext> {
 public:
  ~PageContext() override;

  PageContext(const PageContext&) = delete;
  PageContext& operator=(const PageContext&) = delete;

  // Destroys the active `PageContext` and its `LogicalPageHandle` on `page` if
  // present (running invalidation callbacks and resetting all `WeakPtr`s to the
  // handle), e.g. on navigation, BFCache entry, or request teardown. No-op when
  // no handle has been created on `page`.
  static void ClearLogicalPageHandle(base::PassKey<AnnotatedPageContentRequest>,
                                     content::Page& page);
  static void ClearLogicalPageHandleForTesting(content::Page& page);

  // Returns the active `LogicalPageHandle` on `page`, lazily creating a
  // `PageContext` and `LogicalPageHandle` if none is currently active.
  // `page.IsPrimary()` must be true, and must not be called re-entrantly for
  // `page` while an invalidation callback on `page`'s outgoing handle is
  // running.
  static LogicalPageHandle& GetOrCreateLogicalPageHandle(content::Page& page);

 private:
  explicit PageContext(content::Page& page);
  static void ClearLogicalPageHandleImpl(content::Page& page);
  friend content::PageUserData<PageContext>;
  // Hide inherited `DeleteForPage()` so callers must go through the
  // PassKey-gated `ClearLogicalPageHandle()`.
  using content::PageUserData<PageContext>::DeleteForPage;
  PAGE_USER_DATA_KEY_DECL();

  // Declared first so any logical-page-scoped members added after it are
  // destroyed before `~LogicalPageHandle()` runs invalidation callbacks.
  LogicalPageHandle logical_page_handle_;
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PAGE_CONTEXT_H_
