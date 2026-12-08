// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_SECURITY_OPAQUE_ORIGIN_TRUSTWORTHINESS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_SECURITY_OPAQUE_ORIGIN_TRUSTWORTHINESS_H_

#include <optional>

#include "base/functional/function_ref.h"
#include "base/memory/stack_allocated.h"
#include "base/types/optional_ref.h"
#include "third_party/blink/public/common/common_export.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace blink {

// Stack-only context needed to determine whether a document with an opaque
// origin should be considered potentially trustworthy. Callers should construct
// this as a temporary argument to `IsOriginOpaqueAndPotentiallyTrustworthy()`,
// as `initiator_origin` is a non-owning reference.
struct OpaqueOriginTrustworthinessContext {
  struct OwnerOriginInfo {
    url::Origin origin;
    bool is_potentially_trustworthy = false;
  };

  // Whether `network::mojom::WebSandboxFlags::kOrigin` applies to the document.
  bool is_origin_sandboxed = false;

  // Whether this is the initial empty document of a newly created frame.
  bool is_initial_empty_document = false;

  // Whether the document is in a subframe (i.e. has a parent frame).
  bool is_subframe = false;

  // Origin and potential trustworthiness of the candidate owner frame (`parent`
  // if `is_subframe`, else `opener`), if any.
  std::optional<OwnerOriginInfo> candidate_owner;

  // Navigation initiator origin, if any.
  base::optional_ref<const url::Origin> initiator_origin;

  // Optional override for `blink::features::kDataUrlSubframeSecureContext`
  // (e.g. for a runtime enabled feature). If unset, falls back to
  // `base::FeatureList::IsEnabled(features::kDataUrlSubframeSecureContext)`.
  std::optional<bool> data_url_subframe_secure_context_enabled;

  STACK_ALLOCATED();
};

// Computes whether a document committing `url` with opaque `origin` should be
// treated as having a potentially trustworthy opaque origin. Designed to be
// shared between Blink and the browser process for consistency.
//
// `are_ancestors_secure`, if provided, lazily returns whether all ancestor
// frames (stopping at any secure-context root) have potentially trustworthy
// origins. It is only invoked for `data:` subframes and treated as false if
// unset.
BLINK_COMMON_EXPORT bool IsOriginOpaqueAndPotentiallyTrustworthy(
    const GURL& url,
    const url::Origin& origin,
    const OpaqueOriginTrustworthinessContext& context,
    std::optional<base::FunctionRef<bool()>> are_ancestors_secure =
        std::nullopt);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_SECURITY_OPAQUE_ORIGIN_TRUSTWORTHINESS_H_
