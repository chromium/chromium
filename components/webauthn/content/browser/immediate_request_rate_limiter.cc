// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/content/browser/immediate_request_rate_limiter.h"

#include <memory>

#include "base/time/time.h"
#include "components/webauthn/core/browser/rate_limiter_slide_window.h"
#include "content/public/browser/render_frame_host.h"
#include "net/base/schemeful_site.h"
#include "net/base/url_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {
constexpr size_t kBucketCount = 1;

bool AcquireFromRateLimiter(
    base::flat_map<net::SchemefulSite,
                   std::unique_ptr<webauthn::RateLimiterSlideWindow>>& limiter,
    const net::SchemefulSite& site,
    int max_requests,
    int window_seconds) {
  auto it = limiter.find(site);
  if (it == limiter.end()) {
    base::TimeDelta time_window = base::Seconds(window_seconds);

    // Use try_emplace to insert the new rate limiter.
    it = limiter
             .try_emplace(site,
                          std::make_unique<webauthn::RateLimiterSlideWindow>(
                              max_requests, time_window, kBucketCount))
             .first;
  }
  return it->second->Acquire(1);
}
}  // namespace

namespace webauthn {

ImmediateRequestRateLimiter::ImmediateRequestRateLimiter()
    : limits_(Limits()) {}

ImmediateRequestRateLimiter::ImmediateRequestRateLimiter(Limits limits)
    : limits_(limits) {}

ImmediateRequestRateLimiter::~ImmediateRequestRateLimiter() = default;

bool ImmediateRequestRateLimiter::IsRequestAllowed(
    content::RenderFrameHost& render_frame_host) {
  const url::Origin top_frame_origin =
      render_frame_host.GetMainFrame()->GetLastCommittedOrigin();
  if (top_frame_origin.opaque()) {
    return false;
  }
  if (net::IsLocalhost(top_frame_origin.GetURL())) {
    return true;
  }
  const net::SchemefulSite site(top_frame_origin);

  return AcquireFromRateLimiter(long_period_rate_limits_, site,
                                limits_.max_requests_long,
                                limits_.window_seconds_long) &&
         AcquireFromRateLimiter(short_period_rate_limits_, site,
                                limits_.max_requests_short,
                                limits_.window_seconds_short);
}

}  // namespace webauthn
