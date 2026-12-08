// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/project_resume/project_resume_fetcher.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/extend.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/time/time.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/project_resume/project_card_sanitizer.h"
#include "chrome/browser/context_hub/project_resume/project_resume_store.h"
#include "components/personal_context/core/personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/project_resume.pb.h"

namespace context_hub {

ProjectResumeFetchResult::ProjectResumeFetchResult() = default;
ProjectResumeFetchResult::ProjectResumeFetchResult(
    const ProjectResumeFetchResult&) = default;
ProjectResumeFetchResult& ProjectResumeFetchResult::operator=(
    const ProjectResumeFetchResult&) = default;
ProjectResumeFetchResult::ProjectResumeFetchResult(
    ProjectResumeFetchResult&&) noexcept = default;
ProjectResumeFetchResult& ProjectResumeFetchResult::operator=(
    ProjectResumeFetchResult&&) noexcept = default;
ProjectResumeFetchResult::~ProjectResumeFetchResult() = default;

ProjectResumeFetcher::ProjectResumeFetcher(
    personal_context::PersonalContextService* personal_context_service,
    std::unique_ptr<ProjectResumeStore> store)
    : personal_context_service_(CHECK_DEREF(personal_context_service)),
      store_(std::move(store)) {
  CHECK(store_);
}

ProjectResumeFetcher::~ProjectResumeFetcher() {
  weak_factory_.InvalidateWeakPtrs();
  AbandonWaitingCallbacks();
}

void ProjectResumeFetcher::Fetch(bool force_refresh,
                                 ProjectResumeFetchCallback callback) {
  if (force_refresh || !generation_callbacks_.empty()) {
    std::vector<ProjectResumeFetchCallback> callbacks;
    if (!cache_read_callbacks_.empty()) {
      // A forced refresh supersedes an in-flight cache read: invalidate the
      // pending read so it cannot pair pre-refresh cards with post-refresh
      // metadata, and let its callers share the new generation.
      CHECK(generation_callbacks_.empty());
      weak_factory_.InvalidateWeakPtrs();
      callbacks = std::exchange(cache_read_callbacks_, {});
    }
    callbacks.push_back(std::move(callback));
    Request(std::move(callbacks));
    return;
  }

  const bool is_reading_cache = !cache_read_callbacks_.empty();
  cache_read_callbacks_.push_back(std::move(callback));
  if (!is_reading_cache) {
    store_->GetCards(base::BindOnce(&ProjectResumeFetcher::OnCacheRead,
                                    weak_factory_.GetWeakPtr()));
  }
}

void ProjectResumeFetcher::Reset() {
  // Anything started before this point was for the previous account.
  weak_factory_.InvalidateWeakPtrs();
  store_->Clear(base::DoNothing());
  last_generation_time_ = base::Time();
  last_generation_failed_ = false;
  AbandonWaitingCallbacks();
}

void ProjectResumeFetcher::OnCacheRead(
    std::optional<std::vector<personal_context::proto::ProjectCard>> cached) {
  std::vector<ProjectResumeFetchCallback> callbacks =
      std::exchange(cache_read_callbacks_, {});
  if (cached.has_value()) {
    const ProjectResumeFetchResult result = MakeResult(std::move(*cached));
    for (ProjectResumeFetchCallback& callback : callbacks) {
      std::move(callback).Run(result);
    }
    return;
  }

  Request(std::move(callbacks));
}

void ProjectResumeFetcher::Request(
    std::vector<ProjectResumeFetchCallback> callbacks) {
  const bool is_generating = !generation_callbacks_.empty();
  base::Extend(generation_callbacks_, std::move(callbacks));
  // Share the generation that is already in progress rather than cancelling
  // one that can take minutes.
  if (is_generating) {
    return;
  }

  personal_context::proto::ProjectResumeRequest request_metadata;
  personal_context::ContextMemoryRequestOptions options;
  options.request_timeout = features::kProjectResumeTimeout.Get();

  // Nothing may follow this call: the reply can arrive before it returns, and
  // a callback run with the reply may destroy this object.
  personal_context_service_->FetchContext(
      personal_context::proto::CONTEXT_MEMORY_FEATURE_PROJECT_RESUME,
      request_metadata, options,
      base::BindOnce(&ProjectResumeFetcher::OnResponse,
                     weak_factory_.GetWeakPtr()));
}

void ProjectResumeFetcher::OnResponse(
    personal_context::FetchContextResult result) {
  personal_context::proto::ProjectResumeResponse response;
  if (!result.response.has_value() ||
      !response.ParseFromString(result.response.value().value())) {
    last_generation_failed_ = true;
    // Fall back to the last snapshot, if it has not expired.
    ReadSnapshot();
    return;
  }

  last_generation_time_ = base::Time::Now();
  last_generation_failed_ = false;
  // Answer from the store, which may keep only some of the cards, so that this
  // result and later cached ones are the same.
  store_->SetCards(SanitizeProjectCards(std::move(response)),
                   base::BindOnce(&ProjectResumeFetcher::ReadSnapshot,
                                  weak_factory_.GetWeakPtr()));
}

void ProjectResumeFetcher::ReadSnapshot() {
  store_->GetCards(base::BindOnce(&ProjectResumeFetcher::OnSnapshotRead,
                                  weak_factory_.GetWeakPtr()));
}

void ProjectResumeFetcher::OnSnapshotRead(
    std::optional<std::vector<personal_context::proto::ProjectCard>> cached) {
  const ProjectResumeFetchResult result = MakeResult(std::move(cached).value_or(
      std::vector<personal_context::proto::ProjectCard>()));
  for (ProjectResumeFetchCallback& callback :
       std::exchange(generation_callbacks_, {})) {
    std::move(callback).Run(result);
  }
}

void ProjectResumeFetcher::AbandonWaitingCallbacks() {
  // Take both lists before running anything: a callback may call `Fetch()`,
  // and what that queues must not be abandoned with the callbacks from before.
  std::vector<ProjectResumeFetchCallback> cache_read_callbacks =
      std::exchange(cache_read_callbacks_, {});
  std::vector<ProjectResumeFetchCallback> generation_callbacks =
      std::exchange(generation_callbacks_, {});
  ProjectResumeFetchResult result;
  result.has_error = true;
  for (ProjectResumeFetchCallback& callback : cache_read_callbacks) {
    std::move(callback).Run(result);
  }
  for (ProjectResumeFetchCallback& callback : generation_callbacks) {
    std::move(callback).Run(result);
  }
}

ProjectResumeFetchResult ProjectResumeFetcher::MakeResult(
    std::vector<personal_context::proto::ProjectCard> cards) const {
  ProjectResumeFetchResult result;
  result.cards = std::move(cards);
  result.last_generation_time = last_generation_time_;
  result.has_error = last_generation_failed_;
  return result;
}

}  // namespace context_hub
