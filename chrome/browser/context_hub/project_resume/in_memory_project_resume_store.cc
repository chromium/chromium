// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/project_resume/in_memory_project_resume_store.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/time/time.h"
#include "chrome/browser/context_hub/features.h"
#include "components/personal_context/proto/features/project_resume.pb.h"

namespace context_hub {

InMemoryProjectResumeStore::InMemoryProjectResumeStore()
    : ttl_(features::kProjectResumeCacheTtl.Get()) {}

InMemoryProjectResumeStore::~InMemoryProjectResumeStore() = default;

bool InMemoryProjectResumeStore::IsExpired() const {
  if (!snapshot_.has_value()) {
    return true;
  }
  // A negative elapsed time means the wall clock moved backward since the
  // snapshot was stored, so its age is unknown; treat it as expired.
  const base::TimeDelta elapsed = base::Time::Now() - snapshot_->stored_at;
  return elapsed.is_negative() || elapsed > ttl_;
}

void InMemoryProjectResumeStore::SetCards(
    std::vector<personal_context::proto::ProjectCard> cards,
    OperationCallback callback) {
  if (cards.size() > kMaxProjectCards) {
    cards.resize(kMaxProjectCards);
  }
  snapshot_ =
      Snapshot{.cards = std::move(cards), .stored_at = base::Time::Now()};
  if (callback) {
    std::move(callback).Run();
  }
}

void InMemoryProjectResumeStore::GetCards(GetCardsCallback callback) {
  if (IsExpired()) {
    // Release an expired snapshot instead of keeping it until the next
    // `SetCards()`.
    snapshot_.reset();
    std::move(callback).Run(std::nullopt);
    return;
  }
  std::move(callback).Run(snapshot_->cards);
}

void InMemoryProjectResumeStore::Clear(OperationCallback callback) {
  snapshot_.reset();
  if (callback) {
    std::move(callback).Run();
  }
}

}  // namespace context_hub
