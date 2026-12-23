// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_apis/bookmarks/bookmarks_service_host.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/browser_apis/bookmarks/bookmarks_service_impl.h"
#include "components/browser_apis/bookmarks/bookmarks_view.h"

namespace bookmarks_api {

BookmarksServiceHost::BookmarksServiceHost(bookmarks::BookmarkModel* model,
                                           PrefService* prefs,
                                           ViewFactory view_factory)
    : model_(model), prefs_(prefs), view_factory_(std::move(view_factory)) {
  CHECK(model_);
  CHECK(prefs_);
  CHECK(view_factory_);
  observation_.Observe(model_);
  if (model_->loaded()) {
    InitializeService();
  }
}

BookmarksServiceHost::~BookmarksServiceHost() = default;

void BookmarksServiceHost::Accept(
    mojo::PendingReceiver<mojom::BookmarksService> receiver) {
  if (bookmarks_service_) {
    bookmarks_service_->Accept(std::move(receiver));
    return;
  }
  if (!model_) {
    return;
  }
  queued_receivers_.push_back(std::move(receiver));
}

BookmarksService* BookmarksServiceHost::GetBookmarksService() {
  return bookmarks_service_.get();
}

void BookmarksServiceHost::Shutdown() {
  ShutdownService();
}

void BookmarksServiceHost::BookmarkModelChanged() {}

void BookmarksServiceHost::BookmarkModelLoaded(bool ids_reassigned) {
  InitializeService();
}

void BookmarksServiceHost::BookmarkModelBeingDeleted() {
  ShutdownService();
}

void BookmarksServiceHost::InitializeService() {
  if (bookmarks_service_) {
    return;
  }
  CHECK(model_);
  CHECK(model_->client());
  CHECK(prefs_);
  CHECK(view_factory_);
  bookmarks_service_ = std::make_unique<BookmarksServiceImpl>(
      std::move(view_factory_).Run(), *model_->client(), *prefs_);
  // Drain via a local to guard against re-entrancy.
  auto queued_receivers = std::exchange(queued_receivers_, {});
  for (auto& receiver : queued_receivers) {
    bookmarks_service_->Accept(std::move(receiver));
  }
}

void BookmarksServiceHost::ShutdownService() {
  observation_.Reset();
  bookmarks_service_.reset();
  queued_receivers_.clear();
  view_factory_.Reset();
  model_ = nullptr;
  prefs_ = nullptr;
}

}  // namespace bookmarks_api
