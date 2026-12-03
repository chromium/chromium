// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"

#include <utility>

namespace ttc {

namespace {

ttc_debug::mojom::SnapshotPtr EmptySnapshot() {
  auto snapshot = ttc_debug::mojom::Snapshot::New();
  snapshot->has_session = false;
  return snapshot;
}

}  // namespace

TtcDebugPageHandler::TtcDebugPageHandler(
    TtcDebugToolsService& service,
    mojo::PendingRemote<ttc_debug::mojom::Page> page,
    mojo::PendingReceiver<ttc_debug::mojom::PageHandler> receiver)
    : service_(service.GetWeakPtr()),
      page_(std::move(page)),
      receiver_(this, std::move(receiver)) {}

TtcDebugPageHandler::~TtcDebugPageHandler() = default;

// static
ttc_debug::mojom::SnapshotPtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::Snapshot& snapshot) {
  auto result = ttc_debug::mojom::Snapshot::New();
  result->has_session = true;
  return result;
}

TtcDebugSession* TtcDebugPageHandler::GetSession() {
  if (!service_) {
    return nullptr;
  }
  return service_->current_session();
}

void TtcDebugPageHandler::RequestState() {
  auto state = ttc_debug::mojom::State::New();
  if (TtcDebugSession* session = GetSession()) {
    state->snapshot = ToMojo(session->GetSnapshot());
  } else {
    state->snapshot = EmptySnapshot();
  }
  page_->OnState(std::move(state));
}

}  // namespace ttc
