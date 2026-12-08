// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/security/opaque_origin_trustworthiness.h"

#include "base/feature_list.h"
#include "net/base/is_potentially_trustworthy.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

namespace blink {

bool IsOriginOpaqueAndPotentiallyTrustworthy(
    const GURL& url,
    const url::Origin& origin,
    const OpaqueOriginTrustworthinessContext& context,
    std::optional<base::FunctionRef<bool()>> are_ancestors_secure) {
  if (!origin.opaque()) {
    return false;
  }

  // `data:` URLs are potentially trustworthy URLs [1], but have opaque origins.
  // Per the HTML Standard's secure context algorithm [2], a `data:` document is
  // a secure context iff it is a subframe whose ancestors are all secure (so a
  // top-level `data:` document is never secure).
  //
  // [1]:
  // https://w3c.github.io/webappsec-secure-contexts/#potentially-trustworthy-url
  // [2]: https://html.spec.whatwg.org/C/#secure-context
  if (url.SchemeIs(url::kDataScheme)) {
    const bool feature_enabled =
        context.data_url_subframe_secure_context_enabled.value_or(
            base::FeatureList::IsEnabled(
                features::kDataUrlSubframeSecureContext));
    return context.is_subframe && feature_enabled &&
           are_ancestors_secure.has_value() && (*are_ancestors_secure)();
  }

  if (url.IsAboutSrcdoc()) {
    if (!context.is_subframe) {
      return false;
    }
    if (context.candidate_owner.has_value()) {
      return context.candidate_owner->is_potentially_trustworthy;
    }
    if (context.is_origin_sandboxed) {
      const url::SchemeHostPort& precursor =
          origin.GetTupleOrPrecursorTupleIfOpaque();
      return precursor.IsValid() &&
             net::IsUrlPotentiallyTrustworthy(precursor.GetURL());
    }
    return false;
  }

  if (url.is_empty() || url.SchemeIs(url::kAboutScheme)) {
    if (!context.candidate_owner.has_value()) {
      return false;
    }
    if (context.is_initial_empty_document) {
      return context.candidate_owner->is_potentially_trustworthy;
    }
    return context.initiator_origin.has_value() &&
           context.candidate_owner->origin.IsSameOriginWith(
               *context.initiator_origin) &&
           context.candidate_owner->is_potentially_trustworthy;
  }

  // Other opaque origins (e.g. CSP-sandboxed `https://` or `blob:https://`
  // documents) derive potential trustworthiness from `url`'s parsed origin, not
  // from `origin`'s precursor tuple. In particular, `blob:null/...` parses to
  // an opaque origin and is not potentially trustworthy even if it carries a
  // trustworthy precursor tuple.
  return net::IsOriginPotentiallyTrustworthy(url::Origin::Create(url));
}

}  // namespace blink
