// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"

#include <string>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"

namespace ttc {

namespace {

template <typename T>
auto ToMojoArray(const std::vector<T>& items) {
  return base::ToVector(
      items, [](const T& item) { return TtcDebugPageHandler::ToMojo(item); });
}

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
      receiver_(this, std::move(receiver)) {
  // Unretained is safe: subscriptions are destroyed with this object.
  update_subscription_ = service.AddUpdateCallback(base::BindRepeating(
      &TtcDebugPageHandler::OnDebugUpdate, base::Unretained(this)));
  session_subscription_ = service.AddSessionChangedCallback(base::BindRepeating(
      &TtcDebugPageHandler::OnSessionChanged, base::Unretained(this)));
}

TtcDebugPageHandler::~TtcDebugPageHandler() = default;

// static
ttc_debug::mojom::SnapshotPtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::Snapshot& snapshot) {
  auto result = ttc_debug::mojom::Snapshot::New();
  result->has_session = true;
  result->now_ms = snapshot.now_ms;
  result->ended = snapshot.ended;
  result->transport_connected = snapshot.transport_connected;
  result->server_session_id = snapshot.server_session_id;
  return result;
}

// static
ttc_debug::mojom::TimelineEventPtr TtcDebugPageHandler::ToMojo(
    const TtcDebugSession::TimelineEvent& event) {
  return ttc_debug::mojom::TimelineEvent::New(
      event.t_ms, std::string(TtcDebugSession::EventKindName(event.kind)),
      event.value, event.label);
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
    state->events = ToMojoArray(session->events());
  } else {
    state->snapshot = EmptySnapshot();
  }
  page_->OnState(std::move(state));
}

void TtcDebugPageHandler::OnDebugUpdate(const TtcDebugSession::Update& update) {
  page_->OnUpdate(ToMojo(update.snapshot), update.first_event_index,
                  ToMojoArray(update.new_events));
}

void TtcDebugPageHandler::OnSessionChanged() {
  page_->OnSessionChanged();
}

}  // namespace ttc
