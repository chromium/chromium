// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_RATE_LIMITER_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_RATE_LIMITER_H_

#include <map>
#include <utility>

#include "base/containers/circular_deque.h"
#include "base/sequence_checker.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"

class Profile;

namespace password_manager {

// Per-Profile sliding-window rate limiter for remote actor authentication
// requests. Stored as `Profile` user data so state persists across tabs,
// frames, and reloads within a profile while remaining isolated across
// profiles (including regular vs. off-the-record profiles).
class RemoteActorRateLimiter : public base::SupportsUserData::Data {
 public:
  // Separate rate-limit buckets so calling one API does not consume quota for
  // the other (e.g. `requestAgentAuthentication` followed by
  // `requestAgentManualAuthentication` for the same actor).
  enum class ApiType {
    kAuthentication,
    kManualAuthentication,
  };

  RemoteActorRateLimiter();
  RemoteActorRateLimiter(const RemoteActorRateLimiter&) = delete;
  RemoteActorRateLimiter& operator=(const RemoteActorRateLimiter&) = delete;
  ~RemoteActorRateLimiter() override;

  // Returns the rate limiter attached to `profile`, creating one on first use.
  // `profile` must be non-null.
  static RemoteActorRateLimiter& GetForProfile(Profile* profile);

  // Checks whether `actor_type` is within the sliding-window limit for
  // `api_type`, configured by
  // `features::kRemoteActorCredentialSharingRateLimiting` and its max-requests
  // and window feature parameters.
  //
  // Entries at or older than the configured window (`now - timestamp >=
  // window`) are expired and pruned before checking. Returns `true` and records
  // `now` if allowed; returns `false` without recording if the limit has been
  // reached.
  //
  // Returns `true` without recording or clearing timestamps when rate limiting
  // is disabled or either configured parameter is non-positive.
  [[nodiscard]] bool TryAcquire(ApiType api_type, RemoteActorType actor_type);

 private:
  using BucketKey = std::pair<ApiType, RemoteActorType>;

  SEQUENCE_CHECKER(sequence_checker_);

  // Per-(API, actor) timestamps of accepted requests.
  std::map<BucketKey, base::circular_deque<base::TimeTicks>> requests_
      GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace password_manager

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_REMOTE_ACTOR_REMOTE_ACTOR_RATE_LIMITER_H_
