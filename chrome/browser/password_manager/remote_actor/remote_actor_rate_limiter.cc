// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_rate_limiter.h"

#include <cstddef>
#include <memory>
#include <utility>

#include "base/check.h"
#include "base/containers/circular_deque.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"

namespace password_manager {

namespace {

const void* const kUserDataKey = &kUserDataKey;

}  // namespace

RemoteActorRateLimiter::RemoteActorRateLimiter() = default;

RemoteActorRateLimiter::~RemoteActorRateLimiter() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

// static
RemoteActorRateLimiter& RemoteActorRateLimiter::GetForProfile(
    Profile* profile) {
  CHECK(profile);
  auto* limiter =
      static_cast<RemoteActorRateLimiter*>(profile->GetUserData(kUserDataKey));
  if (!limiter) {
    auto owned = std::make_unique<RemoteActorRateLimiter>();
    limiter = owned.get();
    profile->SetUserData(kUserDataKey, std::move(owned));
  }
  return *limiter;
}

bool RemoteActorRateLimiter::TryAcquire(ApiType api_type,
                                        RemoteActorType actor_type) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!features::RemoteActorCredentialSharingRateLimitingEnabled()) {
    return true;
  }

  const int max_requests =
      features::kRemoteActorCredentialSharingRateLimitMaxRequests.Get();
  const base::TimeDelta window =
      features::kRemoteActorCredentialSharingRateLimitWindow.Get();
  if (max_requests <= 0 || window <= base::TimeDelta()) {
    return true;
  }

  const base::TimeTicks now = base::TimeTicks::Now();
  base::circular_deque<base::TimeTicks>& timestamps =
      requests_[BucketKey{api_type, actor_type}];
  while (!timestamps.empty() && now - timestamps.front() >= window) {
    timestamps.pop_front();
  }
  if (timestamps.size() >= static_cast<size_t>(max_requests)) {
    return false;
  }
  timestamps.push_back(now);
  return true;
}

}  // namespace password_manager
