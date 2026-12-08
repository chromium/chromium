// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/common/security/opaque_origin_trustworthiness.h"

#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace blink {
namespace {

TEST(OpaqueOriginTrustworthinessTest, NonOpaqueOriginReturnsFalse) {
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.test/"));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("https://example.test/"), https_origin,
      {.is_subframe = true,
       .candidate_owner = {{.origin = https_origin,
                            .is_potentially_trustworthy = true}},
       .initiator_origin = https_origin},
      [] { return true; }));
}

TEST(OpaqueOriginTrustworthinessTest, SandboxedHttpsAndHttpUrls) {
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.test/"));
  const url::Origin opaque_from_https = https_origin.DeriveNewOpaqueOrigin();
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("https://example.test/page"), opaque_from_https,
      {.is_origin_sandboxed = true}));

  const url::Origin http_origin =
      url::Origin::Create(GURL("http://example.test/"));
  const url::Origin opaque_from_http = http_origin.DeriveNewOpaqueOrigin();
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("http://example.test/page"), opaque_from_http,
      {.is_origin_sandboxed = true}));

  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("http://localhost:8000/page"),
      url::Origin::Create(GURL("http://localhost:8000/"))
          .DeriveNewOpaqueOrigin(),
      {.is_origin_sandboxed = true}));

  // Other potentially trustworthy fallback schemes (e.g. `file://`) are
  // handled via
  // `net::IsOriginPotentiallyTrustworthy(url::Origin::Create(url))`.
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("file:///tmp/test.html"), url::Origin(),
      {.is_origin_sandboxed = true}));
}

TEST(OpaqueOriginTrustworthinessTest, BlobUrls) {
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.test/"));
  const url::Origin opaque_from_https = https_origin.DeriveNewOpaqueOrigin();

  // Sandboxed `blob:https://...` parses to an `https://` origin.
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("blob:https://example.test/550e8400-e29b-41d4-a716-446655440000"),
      opaque_from_https, {.is_origin_sandboxed = true}));

  // `blob:http://...` parses to a non-trustworthy `http://` origin even if the
  // opaque origin carries an HTTPS precursor.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("blob:http://example.test/550e8400-e29b-41d4-a716-446655440000"),
      opaque_from_https, {.is_origin_sandboxed = true}));

  // `blob:null/...` is untrustworthy even when carrying an HTTPS precursor.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("blob:null/550e8400-e29b-41d4-a716-446655440000"), opaque_from_https,
      {}));
}

TEST(OpaqueOriginTrustworthinessTest, DataUrls) {
  base::test::ScopedFeatureList feature_list(
      features::kDataUrlSubframeSecureContext);
  const GURL data_url("data:text/html,hello");
  const url::Origin opaque_with_https_precursor =
      url::Origin::Create(GURL("https://example.test/"))
          .DeriveNewOpaqueOrigin();
  const url::Origin opaque_no_precursor;

  // Top-level `data:` is never potentially trustworthy, even with an HTTPS
  // precursor.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      data_url, opaque_with_https_precursor, {.is_subframe = false},
      [] { return true; }));

  // Subframe `data:` under insecure ancestors is never potentially trustworthy.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      data_url, opaque_with_https_precursor, {.is_subframe = true},
      [] { return false; }));

  // Subframe `data:` under secure ancestors is potentially trustworthy, even
  // without a precursor (e.g. browser-initiated navigation).
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      data_url, opaque_no_precursor, {.is_subframe = true},
      [] { return true; }));

  // Subframe `data:` without an ancestor-security callback is treated as false.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      data_url, opaque_with_https_precursor, {.is_subframe = true}));

  // Respects the `DataUrlSubframeSecureContext` killswitch via explicit
  // override or `base::FeatureList`.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      data_url, opaque_with_https_precursor,
      {.is_subframe = true, .data_url_subframe_secure_context_enabled = false},
      [] { return true; }));
  {
    base::test::ScopedFeatureList disable_feature;
    disable_feature.InitAndDisableFeature(
        features::kDataUrlSubframeSecureContext);
    EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
        data_url, opaque_with_https_precursor, {.is_subframe = true},
        [] { return true; }));
  }
}

TEST(OpaqueOriginTrustworthinessTest, AboutSrcdoc) {
  const GURL srcdoc_url("about:srcdoc");
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.test/"));
  const url::Origin opaque_with_https_precursor =
      https_origin.DeriveNewOpaqueOrigin();
  const url::Origin opaque_with_http_precursor =
      url::Origin::Create(GURL("http://example.test/")).DeriveNewOpaqueOrigin();
  const url::Origin opaque_no_precursor;

  // Inherits parent trustworthiness when parent is known (including overriding
  // a trustworthy precursor when the parent is an untrustworthy `data:`
  // subframe, or trusting a precursor-less trustworthy `data:` parent).
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_no_precursor,
      {.is_origin_sandboxed = true,
       .is_subframe = true,
       .candidate_owner = {{.origin = opaque_no_precursor,
                            .is_potentially_trustworthy = true}}}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_with_https_precursor,
      {.is_origin_sandboxed = true,
       .is_subframe = true,
       .candidate_owner = {{.origin = opaque_with_https_precursor,
                            .is_potentially_trustworthy = false}}}));
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_no_precursor,
      {.is_origin_sandboxed = false,
       .is_subframe = true,
       .candidate_owner = {{.origin = opaque_no_precursor,
                            .is_potentially_trustworthy = true}}}));

  // Main-frame `about:srcdoc` ignores opener as owner and never falls back to
  // precursor, even when sandboxed.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_no_precursor,
      {.is_origin_sandboxed = false,
       .is_subframe = false,
       .candidate_owner = {
           {.origin = https_origin, .is_potentially_trustworthy = true}}}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_with_https_precursor,
      {.is_origin_sandboxed = true,
       .is_subframe = false,
       .candidate_owner = {
           {.origin = https_origin, .is_potentially_trustworthy = true}}}));

  // Falls back to precursor for sandboxed `about:srcdoc` when no parent is
  // available.
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_with_https_precursor,
      {.is_origin_sandboxed = true, .is_subframe = true}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_with_http_precursor,
      {.is_origin_sandboxed = true, .is_subframe = true}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_no_precursor,
      {.is_origin_sandboxed = true, .is_subframe = true}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      srcdoc_url, opaque_with_https_precursor,
      {.is_origin_sandboxed = false, .is_subframe = true}));
}

TEST(OpaqueOriginTrustworthinessTest, AboutBlankAndInitialEmptyDocument) {
  const url::Origin https_origin =
      url::Origin::Create(GURL("https://example.test/"));
  const url::Origin other_https_origin =
      url::Origin::Create(GURL("https://other.test/"));
  const url::Origin opaque_with_https_precursor =
      https_origin.DeriveNewOpaqueOrigin();

  // Initial empty document inherits unconditionally from creator/owner without
  // requiring an initiator origin.
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL(), opaque_with_https_precursor,
      {.is_initial_empty_document = true,
       .candidate_owner = {
           {.origin = https_origin, .is_potentially_trustworthy = true}}}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL(), opaque_with_https_precursor,
      {.is_initial_empty_document = true,
       .candidate_owner = {
           {.origin = https_origin, .is_potentially_trustworthy = false}}}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL(), opaque_with_https_precursor,
      {.is_initial_empty_document = true}));

  // Non-initial `about:blank` requires an initiator origin matching a
  // trustworthy candidate owner's origin.
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:blank"), opaque_with_https_precursor,
      {.candidate_owner = {{.origin = https_origin,
                            .is_potentially_trustworthy = true}},
       .initiator_origin = https_origin}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:blank"), opaque_with_https_precursor,
      {.candidate_owner = {{.origin = https_origin,
                            .is_potentially_trustworthy = false}},
       .initiator_origin = https_origin}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:blank"), opaque_with_https_precursor,
      {.candidate_owner = {{.origin = https_origin,
                            .is_potentially_trustworthy = true}},
       .initiator_origin = other_https_origin}));
  // Browser-initiated `about:blank` (no initiator) is untrustworthy even with
  // a trustworthy candidate owner and precursor.
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:blank"), opaque_with_https_precursor,
      {.candidate_owner = {
           {.origin = https_origin, .is_potentially_trustworthy = true}}}));
  EXPECT_FALSE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:blank#blocked"), opaque_with_https_precursor, {}));
  // Other `about:` URLs (such as `about:blank#blocked` and `about:mumble`) also
  // inherit from a matching trustworthy owner.
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:blank#blocked"), opaque_with_https_precursor,
      {.candidate_owner = {{.origin = https_origin,
                            .is_potentially_trustworthy = true}},
       .initiator_origin = https_origin}));
  EXPECT_TRUE(IsOriginOpaqueAndPotentiallyTrustworthy(
      GURL("about:mumble"), opaque_with_https_precursor,
      {.candidate_owner = {{.origin = https_origin,
                            .is_potentially_trustworthy = true}},
       .initiator_origin = https_origin}));
}

}  // namespace
}  // namespace blink
