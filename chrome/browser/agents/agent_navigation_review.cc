// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_navigation_review.h"

namespace agents {

NavigationReviewRequest::NavigationReviewRequest() = default;
NavigationReviewRequest::NavigationReviewRequest(
    const NavigationReviewRequest&) = default;
NavigationReviewRequest& NavigationReviewRequest::operator=(
    const NavigationReviewRequest&) = default;
NavigationReviewRequest::NavigationReviewRequest(NavigationReviewRequest&&) =
    default;
NavigationReviewRequest& NavigationReviewRequest::operator=(
    NavigationReviewRequest&&) = default;
NavigationReviewRequest::~NavigationReviewRequest() = default;

}  // namespace agents
