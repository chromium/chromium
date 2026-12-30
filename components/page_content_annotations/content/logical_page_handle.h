// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_LOGICAL_PAGE_HANDLE_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_LOGICAL_PAGE_HANDLE_H_

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"

namespace content {
class Page;
}  // namespace content

namespace page_content_annotations {

class PageContext;

// Read-only lifecycle handle representing a single logical page load of a
// primary `content::Page` -- i.e., an active primary-frame navigation state
// spanning from a committed cross-document navigation (including BFCache
// restore) or eligible same-document navigation (committed history-updating
// same-document navigations on documents with non-404 HTTP response headers;
// see `ShouldExtractPageContent()` in `annotate_page_content_request.cc` and
// `PageContentExtractionService::Observer::OnPageContentReset()`) until that
// view leaves or is superseded in the primary slot. Non-navigation
// re-extractions on the same navigation entry (such as on-hide or on-demand
// refreshes) reuse the existing `LogicalPageHandle`.
//
// A `LogicalPageHandle` is invalidated (resetting all
// `base::WeakPtr<LogicalPageHandle>`s, then running callbacks registered via
// `RegisterInvalidatedCallback()` while `page()` remains alive) when:
//   - A committed cross-document navigation replaces the primary
//     `content::Page` (including when the outgoing `content::Page` survives in
//     BFCache or in `LifecycleState::kPendingDeletion` during unload; a later
//     BFCache restore uses a distinct `LogicalPageHandle`).
//   - An eligible same-document navigation commits on the primary
//     `content::Page`.
//   - The associated `AnnotatedPageContentRequest` or owning `content::Page` is
//     destroyed.
//
// Pipeline consumers receive `LogicalPageHandle&` synchronously via
// `ConsumerCallback<T>` while the handle is active and can bind
// `base::WeakPtr<LogicalPageHandle>` (via `GetWeakPtr()`) across asynchronous
// stage work to cancel or suppress stale results after navigation, accessing
// `content::Page&` via `handle->page()`. Consumers that record or retain data
// across subsequent navigations should snapshot value identifiers (e.g.,
// `GURL`, `ukm::SourceId`) from `handle.page()` at delivery time rather than
// holding `WeakPtr<LogicalPageHandle>` across navigations.
class LogicalPageHandle {
 public:
  LogicalPageHandle(base::PassKey<PageContext>, content::Page& page);
  ~LogicalPageHandle();

  LogicalPageHandle(const LogicalPageHandle&) = delete;
  LogicalPageHandle& operator=(const LogicalPageHandle&) = delete;

  content::Page& page() { return *page_; }

  base::WeakPtr<LogicalPageHandle> GetWeakPtr();

  // Registers `callback` to be invoked synchronously when this handle is
  // invalidated (at which point `page().IsPrimary()` may already be false,
  // while `page()` remains alive until the destructor returns). All
  // `base::WeakPtr<LogicalPageHandle>`s to this handle are invalidated before
  // `callback` runs. Must not be called after invalidation has begun.
  //
  // Prefer `GetWeakPtr()` over this method for stateless async stages: checking
  // `if (!logical_page)` in the completion callback is sufficient when the
  // stage has no per-page cache, deferred observer, or cancellable job handle
  // to tear down synchronously.
  base::CallbackListSubscription RegisterInvalidatedCallback(
      base::OnceClosure callback);

 private:
  const raw_ref<content::Page> page_;
  bool is_invalidated_ = false;
  base::OnceClosureList invalidated_callbacks_;
  base::WeakPtrFactory<LogicalPageHandle> weak_ptr_factory_{this};
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_LOGICAL_PAGE_HANDLE_H_
