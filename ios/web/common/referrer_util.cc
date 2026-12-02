// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/web/common/referrer_util.h"

#include "base/notreached.h"
#include "ios/web/public/navigation/referrer.h"
#include "net/url_request/referrer_policy.h"
#include "net/url_request/url_request_job.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace web {

std::string ReferrerHeaderValueForNavigation(const GURL& destination,
                                             const web::Referrer& referrer) {
  return net::URLRequestJob::ComputeReferrerForPolicy(
             PolicyForNavigation(destination, referrer), referrer.url,
             destination)
      .spec();
}

// LINT.IfChange(PolicyForNavigation)
net::ReferrerPolicy PolicyForNavigation(const GURL& destination,
                                        const web::Referrer& referrer) {
  // Based on the matching logic in
  // services/network/public/cpp/resource_request.cc
  switch (referrer.policy) {
    case ReferrerPolicyAlways:
      return net::ReferrerPolicy::NEVER_CLEAR;
    case ReferrerPolicyNever:
      return net::ReferrerPolicy::NO_REFERRER;
    case ReferrerPolicyOrigin:
      return net::ReferrerPolicy::ORIGIN;
    case ReferrerPolicyNoReferrerWhenDowngrade:
      return net::ReferrerPolicy::CLEAR_ON_TRANSITION_FROM_SECURE_TO_INSECURE;
    case ReferrerPolicyOriginWhenCrossOrigin:
      return net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN;
    case ReferrerPolicySameOrigin:
      return net::ReferrerPolicy::CLEAR_ON_TRANSITION_CROSS_ORIGIN;
    case ReferrerPolicyStrictOrigin:
      return net::ReferrerPolicy::
          ORIGIN_CLEAR_ON_TRANSITION_FROM_SECURE_TO_INSECURE;
    case ReferrerPolicyDefault:
    case ReferrerPolicyStrictOriginWhenCrossOrigin:
      return net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN;
  }
  NOTREACHED();
}
// LINT.ThenChange(:ReferrerPolicyFromString)

// LINT.IfChange(ReferrerPolicyFromString)
ReferrerPolicy ReferrerPolicyFromString(std::string_view policy) {
  // https://w3c.github.io/webappsec-referrer-policy/#determine-policy-for-token
  if (policy == "never" || policy == "no-referrer") {
    return ReferrerPolicyNever;
  }
  if (policy == "origin") {
    return ReferrerPolicyOrigin;
  }
  if (policy == "no-referrer-when-downgrade") {
    return ReferrerPolicyNoReferrerWhenDowngrade;
  }
  if (policy == "origin-when-cross-origin") {
    return ReferrerPolicyOriginWhenCrossOrigin;
  }
  if (policy == "always" || policy == "unsafe-url") {
    return ReferrerPolicyAlways;
  }
  if (policy == "same-origin") {
    return ReferrerPolicySameOrigin;
  }
  if (policy == "strict-origin") {
    return ReferrerPolicyStrictOrigin;
  }
  if (policy == "default" || policy == "strict-origin-when-cross-origin") {
    return ReferrerPolicyStrictOriginWhenCrossOrigin;
  }
  return ReferrerPolicyDefault;
}
// LINT.ThenChange(:PolicyForNavigation)

}  // namespace web
