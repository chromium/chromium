// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/loader/referrer_utils.h"

#include <atomic>

#include "base/command_line.h"
#include "base/notreached.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/switches.h"

namespace blink {

network::mojom::ReferrerPolicy ReferrerUtils::NetToMojoReferrerPolicy(
    net::ReferrerPolicy net_policy) {
  switch (net_policy) {
    case net::ReferrerPolicy::CLEAR_ON_TRANSITION_FROM_SECURE_TO_INSECURE:
      return network::mojom::ReferrerPolicy::kNoReferrerWhenDowngrade;
    case net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN:
      return network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin;
    case net::ReferrerPolicy::ORIGIN_ONLY_ON_TRANSITION_CROSS_ORIGIN:
      return network::mojom::ReferrerPolicy::kOriginWhenCrossOrigin;
    case net::ReferrerPolicy::NEVER_CLEAR:
      return network::mojom::ReferrerPolicy::kAlways;
    case net::ReferrerPolicy::ORIGIN:
      return network::mojom::ReferrerPolicy::kOrigin;
    case net::ReferrerPolicy::CLEAR_ON_TRANSITION_CROSS_ORIGIN:
      return network::mojom::ReferrerPolicy::kSameOrigin;
    case net::ReferrerPolicy::
        ORIGIN_CLEAR_ON_TRANSITION_FROM_SECURE_TO_INSECURE:
      return network::mojom::ReferrerPolicy::kStrictOrigin;
    case net::ReferrerPolicy::NO_REFERRER:
      return network::mojom::ReferrerPolicy::kNever;
  }
  NOTREACHED();
}

net::ReferrerPolicy ReferrerUtils::GetDefaultNetReferrerPolicy() {
  return net::ReferrerPolicy::REDUCE_GRANULARITY_ON_TRANSITION_CROSS_ORIGIN;
}

network::mojom::ReferrerPolicy ReferrerUtils::MojoReferrerPolicyResolveDefault(
    network::mojom::ReferrerPolicy referrer_policy) {
  if (referrer_policy == network::mojom::ReferrerPolicy::kDefault)
    return NetToMojoReferrerPolicy(GetDefaultNetReferrerPolicy());
  return referrer_policy;
}

// Returns the most permissive referrer policy that never reveals more of the
// referrer URL than either `a` or `b` for any request, after resolving
// `kDefault` to the default referrer policy.
//
// Note that referrer policies are not totally ordered by strictness (see the
// diagram below; following lines downward moves to a stricter policy).
//
// - If `a` is stricter than `b` (or vice versa), returns the stricter policy.
// - Otherwise, (`a` is stricter on some requests and `b` is stricter on other
//   requests; "Mixed strictness" in the `switch` below), returns a policy that
//   is stricter than both `a` and `b`.
//   - `no-referrer-when-downgrade` and `origin-when-cross-origin` ->
//     `strict-origin-when-cross-origin`.
//   - `no-referrer-when-downgrade` and `origin` -> `strict-origin`.
//   - `strict-origin-when-cross-origin` and `origin` -> `strict-origin`.
//   - `same-origin` and `origin` -> `no-referrer`.
//   - `same-origin` and `strict-origin` -> `no-referrer`.
//
// In order-theoretic terms: the diagram below is the Hasse diagram of the
// referrer policy lattice under the strictness partial order, and
// `RestrictReferrerPolicy()` returns the meet / greatest lower bound.
//
//                           unsafe-url (most permissive)
//                                /  |
//                               /   |
//      no-referrer-when-downgrade   |
//                              |    |
//                              |   origin-when-cross-origin
//                              |   / \
//                              |  /   \
//   strict-origin-when-cross-origin   origin
//                              |  \   /
//                              |   \ /
//                              |   strict-origin
//                              |    |
//                     same-origin   |
//                               \   |
//                                \  |
//                          no-referrer (most strict)
//
network::mojom::ReferrerPolicy ReferrerUtils::RestrictReferrerPolicy(
    network::mojom::ReferrerPolicy a_before_resolve_default,
    network::mojom::ReferrerPolicy b_before_resolve_default) {
  using enum network::mojom::ReferrerPolicy;
  const network::mojom::ReferrerPolicy a =
      MojoReferrerPolicyResolveDefault(a_before_resolve_default);
  const network::mojom::ReferrerPolicy b =
      MojoReferrerPolicyResolveDefault(b_before_resolve_default);

  switch (a) {
    case kAlways:
      // `a = kAlways` (`unsafe-url`) always sends the full URL, so it is at
      // least as relaxed as any policy `b`. Use the stricter policy `b`.
      return b;

    case kNoReferrerWhenDowngrade:
      // `a = kNoReferrerWhenDowngrade` sends the full URL except on HTTPS->HTTP
      // downgrade (where it sends nothing).
      switch (b) {
        // `a = kNoReferrerWhenDowngrade` is at least as strict as `b`, so use
        // the stricter policy `a`.
        case kAlways:
        case kNoReferrerWhenDowngrade:
          return a;

        // `a = kNoReferrerWhenDowngrade` is more relaxed than `b`, so use the
        // stricter policy `b`.
        case kStrictOriginWhenCrossOrigin:
        case kSameOrigin:
        case kStrictOrigin:
        case kNever:
          return b;

        // Mixed strictness:
        // - `a = kNoReferrerWhenDowngrade` is stricter on HTTPS->HTTP downgrade
        //   (sends nothing vs. origin), while
        // - `b = kOriginWhenCrossOrigin` is stricter on non-downgrade
        //   cross-origin requests (sends origin vs. full URL).
        // Applying both restrictions gives `kStrictOriginWhenCrossOrigin`.
        case kOriginWhenCrossOrigin:
          return kStrictOriginWhenCrossOrigin;

        // Mixed strictness:
        // - `a = kNoReferrerWhenDowngrade` is stricter on HTTPS->HTTP downgrade
        //   (sends nothing vs. origin), while
        // - `b = kOrigin` is stricter on non-downgrade requests (sends origin
        //   vs. full URL).
        // Applying both restrictions gives `kStrictOrigin`.
        case kOrigin:
          return kStrictOrigin;

        case kDefault:
          NOTREACHED();
      }
      NOTREACHED();

    case kOriginWhenCrossOrigin:
      // `a = kOriginWhenCrossOrigin` sends the full URL on same-origin requests
      // and the origin on cross-origin requests (including HTTPS->HTTP
      // downgrade).
      switch (b) {
        // `a = kOriginWhenCrossOrigin` is at least as strict as `b`, so use the
        // stricter policy `a`.
        case kAlways:
        case kOriginWhenCrossOrigin:
          return a;

        // `a = kOriginWhenCrossOrigin` is more relaxed than `b`, so use the
        // stricter policy `b`.
        case kStrictOriginWhenCrossOrigin:
        case kOrigin:
        case kSameOrigin:
        case kStrictOrigin:
        case kNever:
          return b;

        // Mixed strictness:
        // - `a = kOriginWhenCrossOrigin` is stricter on non-downgrade
        //   cross-origin requests (sends origin vs. full URL), while
        // - `b = kNoReferrerWhenDowngrade` is stricter on HTTPS->HTTP downgrade
        //   (sends nothing vs. origin).
        // Applying both restrictions gives `kStrictOriginWhenCrossOrigin`.
        case kNoReferrerWhenDowngrade:
          return kStrictOriginWhenCrossOrigin;

        case kDefault:
          NOTREACHED();
      }
      NOTREACHED();

    case kStrictOriginWhenCrossOrigin:
      // `a = kStrictOriginWhenCrossOrigin` sends the full URL on same-origin
      // requests, the origin on non-downgrade cross-origin requests, and
      // nothing on HTTPS->HTTP downgrade.
      switch (b) {
        // `a = kStrictOriginWhenCrossOrigin` is at least as strict as `b`, so
        // use the stricter policy `a`.
        case kAlways:
        case kNoReferrerWhenDowngrade:
        case kOriginWhenCrossOrigin:
        case kStrictOriginWhenCrossOrigin:
          return a;

        // `a = kStrictOriginWhenCrossOrigin` is more relaxed than `b`, so use
        // the stricter policy `b`.
        case kSameOrigin:
        case kStrictOrigin:
        case kNever:
          return b;

        // Mixed strictness:
        // - `a = kStrictOriginWhenCrossOrigin` is stricter on HTTPS->HTTP
        //   downgrade (sends nothing vs. origin), while
        // - `b = kOrigin` is stricter on same-origin requests (sends origin vs.
        //   full URL).
        // Applying both restrictions gives `kStrictOrigin`.
        case kOrigin:
          return kStrictOrigin;

        case kDefault:
          NOTREACHED();
      }
      NOTREACHED();

    case kOrigin:
      // `a = kOrigin` always sends only the origin (including on same-origin
      // requests and HTTPS->HTTP downgrade).
      switch (b) {
        // `a = kOrigin` is at least as strict as `b`, so use the stricter
        // policy `a`.
        case kAlways:
        case kOriginWhenCrossOrigin:
        case kOrigin:
          return a;

        // `a = kOrigin` is more relaxed than `b`, so use the stricter policy
        // `b`.
        case kStrictOrigin:
        case kNever:
          return b;

        // Mixed strictness:
        // - `a = kOrigin` is stricter on same-origin requests (and on
        //   non-downgrade cross-origin requests vs.
        //   `kNoReferrerWhenDowngrade`), sending only the origin instead of the
        //   full URL, while
        // - `b` (`kNoReferrerWhenDowngrade` or `kStrictOriginWhenCrossOrigin`)
        //   is stricter on HTTPS->HTTP downgrade (sends nothing vs. origin).
        // Applying both restrictions gives `kStrictOrigin`.
        case kNoReferrerWhenDowngrade:
        case kStrictOriginWhenCrossOrigin:
          return kStrictOrigin;

        // Mixed strictness:
        // - `a = kOrigin` is stricter on same-origin requests (sends origin vs.
        //   full URL), while
        // - `b = kSameOrigin` is stricter on cross-origin requests (sends
        //   nothing vs. origin).
        // Applying both restrictions would send only the origin on same-origin
        // requests and nothing on cross-origin requests, but no referrer policy
        // has that behavior, so the most permissive (and only) policy
        // satisfying both is `kNever`.
        case kSameOrigin:
          return kNever;

        case kDefault:
          NOTREACHED();
      }
      NOTREACHED();

    case kSameOrigin:
      // `a = kSameOrigin` sends the full URL on same-origin requests and
      // nothing on cross-origin requests.
      switch (b) {
        // `a = kSameOrigin` is at least as strict as `b`, so use the stricter
        // policy `a`.
        case kAlways:
        case kNoReferrerWhenDowngrade:
        case kOriginWhenCrossOrigin:
        case kStrictOriginWhenCrossOrigin:
        case kSameOrigin:
          return a;

        // `a = kSameOrigin` is more relaxed than `b`, so use the stricter
        // policy `b`.
        case kNever:
          return b;

        // Mixed strictness:
        // - `a = kSameOrigin` is stricter on cross-origin requests (sends
        //   nothing vs. origin on non-downgrade cross-origin requests, and also
        //   on HTTPS->HTTP downgrade vs. `kOrigin`), while
        // - `b` (`kOrigin` or `kStrictOrigin`) is stricter on same-origin
        //   requests (sends origin vs. full URL).
        // Applying both restrictions would send only the origin on same-origin
        // requests and nothing on cross-origin requests, but no referrer policy
        // has that behavior, so the most permissive (and only) policy
        // satisfying both is `kNever`.
        case kOrigin:
        case kStrictOrigin:
          return kNever;

        case kDefault:
          NOTREACHED();
      }
      NOTREACHED();

    case kStrictOrigin:
      // `a = kStrictOrigin` sends the origin on non-downgrade requests and
      // nothing on HTTPS->HTTP downgrade.
      switch (b) {
        // `a = kStrictOrigin` is at least as strict as `b`, so use the stricter
        // policy `a`.
        case kAlways:
        case kNoReferrerWhenDowngrade:
        case kOriginWhenCrossOrigin:
        case kStrictOriginWhenCrossOrigin:
        case kOrigin:
        case kStrictOrigin:
          return a;

        // `a = kStrictOrigin` is more relaxed than `b`, so use the stricter
        // policy `b`.
        case kNever:
          return b;

        // Mixed strictness:
        // - `a = kStrictOrigin` is stricter on same-origin requests (sends
        //   origin vs. full URL), while
        // - `b = kSameOrigin` is stricter on non-downgrade cross-origin
        //   requests (sends nothing vs. origin).
        // Applying both restrictions would send only the origin on same-origin
        // requests and nothing on cross-origin requests, but no referrer policy
        // has that behavior, so the most permissive (and only) policy
        // satisfying both is `kNever`.
        case kSameOrigin:
          return kNever;

        case kDefault:
          NOTREACHED();
      }
      NOTREACHED();

    case kNever:
      // `a = kNever` (`no-referrer`) never sends a referrer, so it is at least
      // as strict as any policy `b`. Use the stricter policy `a`.
      return a;

    case kDefault:
      NOTREACHED();
  }
  NOTREACHED();
}

}  // namespace blink
