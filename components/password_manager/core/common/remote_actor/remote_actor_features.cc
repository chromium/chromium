// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace password_manager::features {

#if !BUILDFLAG(IS_ANDROID)
// Enables sharing credentials with Gemini (`RemoteActorType::kGemini`) by
// uploading them to Passbox and granting the actor permission to use them.
BASE_FEATURE(kRemoteActorCredentialSharing, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables sharing credentials with Search Agent (`RemoteActorType::kSearch`)
// by uploading them to Passbox and granting the actor permission to use them.
BASE_FEATURE(kRemoteActorCredentialSharingSearch,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Gates pre-consented remote actor credential sharing. Disabled by default;
// when disabled, `user_has_already_consented` is ignored and normal
// confirmation and device reauthentication behavior is preserved.
BASE_FEATURE(kRemoteActorCredentialSharingAlreadyConsented,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Gates the remote actor add-password flow. Disabled by default; when disabled,
// incoming add-password requests are rejected.
BASE_FEATURE(kRemoteActorCredentialSharingSaveNewCredential,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Gates the Passbox upload step of the remote actor add-password flow. Disabled
// by default.
BASE_FEATURE(kRemoteActorCredentialSharingUploadNewCredential,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, requires transient/popup user activation for primary
// main-frame `chrome.requestAgentAuthentication()` calls in both the renderer
// and browser processes. Disabled by default so primary main-frame requests do
// not require user activation unless explicitly enabled; Search subframes
// always require transient user activation (checked without consuming)
// regardless of this flag.
BASE_FEATURE(kRemoteActorCredentialSharingRequireUserActivation,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_IOS)
// When enabled, `chrome.requestAgentAuthentication()` returns granular
// `RequestAgentAuthenticationResult` outcomes over Mojo and passes a
// `{status, reason?}` details object as an optional second callback argument
// on Desktop. Disabled by default; when disabled, non-success Mojo results are
// clamped to `kFailed` and callbacks receive only the single boolean argument.
BASE_FEATURE(kRemoteActorCredentialSharingErrorDetails,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for per-actor browser-side rate limiting on Desktop
// `chrome.requestAgentAuthentication()` and
// `chrome.requestAgentManualAuthentication()` requests. Enabled by default.
BASE_FEATURE(kRemoteActorCredentialSharingRateLimiting,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Maximum number of requests allowed per remote actor per API within
// `kRemoteActorCredentialSharingRateLimitWindow`. Non-positive values disable
// rate limiting.
BASE_FEATURE_PARAM(int,
                   kRemoteActorCredentialSharingRateLimitMaxRequests,
                   &kRemoteActorCredentialSharingRateLimiting,
                   2);

// Sliding window duration for `kRemoteActorCredentialSharingRateLimiting`.
// Non-positive durations disable rate limiting.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kRemoteActorCredentialSharingRateLimitWindow,
                   &kRemoteActorCredentialSharingRateLimiting,
                   base::Minutes(1));

// Kill switch for isolating enabled hardcoded remote actor origins (and their
// non-OAC host subtrees, per `AddFutureIsolatedOrigins()`) in dedicated
// processes on Desktop so they cannot share a renderer process with other
// `*.google.com` or `*.corp.google.com` origins. Enabled by default.
BASE_FEATURE(kRemoteActorCredentialSharingOriginIsolation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for allowing `https://search.google.com` direct child iframes
// embedded in allowlisted Search embedder origins to call
// `chrome.requestAgentAuthentication()` and
// `chrome.requestAgentManualAuthentication()` on Desktop. Enabled by default.
BASE_FEATURE(kRemoteActorCredentialSharingSearchIframe,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for skipping device reauthentication when auto-sharing a single
// credential for pre-consented (`user_has_already_consented`) remote actor
// requests on Desktop. Enabled by default; disabling restores device
// reauthentication when enabled by the user.
BASE_FEATURE(kRemoteActorCredentialSharingSkipReauthAlreadyConsented,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Gates the Desktop manual authentication flow for Gemini
// (`RemoteActorType::kGemini`). Disabled by default.
BASE_FEATURE(kRemoteActorManualAuthentication,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Gates the Desktop manual authentication flow for Search Agent
// (`RemoteActorType::kSearch`). Disabled by default.
BASE_FEATURE(kRemoteActorManualAuthenticationSearch,
             base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, requires and consumes transient/popup user activation for
// primary main-frame `chrome.requestAgentManualAuthentication()` calls in both
// the renderer and browser processes. Enabled by default so manual
// authentication requires a user gesture unless explicitly disabled; Search
// subframes always require and consume transient user activation regardless of
// this flag.
BASE_FEATURE(kRemoteActorManualAuthenticationRequireUserActivation,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_IOS)

// Optional JSON dictionary overriding Gemini (`RemoteActorType::kGemini`)
// configuration. Supported keys:
// - "actor_name": UTF-8 display name shown as-is in the credential selection
//   dialog (will not be translated)
// - "learn_more_url": HTTPS URL opened from the dialog's learn-more link
// - "icon_url": HTTPS URL for the actor icon rendered in the dialog header
// - "oauth_client_id": OAuth2 client ID used for APS permission grants
// - "task_namespace_id": positive integer APS conversation namespace ID
BASE_FEATURE_PARAM(std::string,
                   kRemoteActorGeminiConfigJson,
                   &kRemoteActorCredentialSharing,
                   "gemini_config_json",
                   "");

// Optional JSON dictionary overriding Search Agent (`RemoteActorType::kSearch`)
// configuration. Supports the same keys as `kRemoteActorGeminiConfigJson`.
BASE_FEATURE_PARAM(std::string,
                   kRemoteActorSearchConfigJson,
                   &kRemoteActorCredentialSharingSearch,
                   "search_config_json",
                   "");
#endif  // !BUILDFLAG(IS_ANDROID)

bool RemoteActorCredentialSharingEnabled() {
  return RemoteActorCredentialSharingGeminiEnabled() ||
         RemoteActorCredentialSharingSearchEnabled();
}

bool RemoteActorCredentialSharingGeminiEnabled() {
#if !BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(kRemoteActorCredentialSharing);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingSearchEnabled() {
#if !BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(kRemoteActorCredentialSharingSearch);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingAlreadyConsentedEnabled() {
#if !BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingAlreadyConsented);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingSaveNewCredentialEnabled() {
#if !BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingSaveNewCredential);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingUploadNewCredentialEnabled() {
#if !BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingUploadNewCredential);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingRequireUserActivationEnabled() {
#if !BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingRequireUserActivation);
#else
  return true;
#endif
}

bool RemoteActorCredentialSharingErrorDetailsEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingErrorDetails);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingRateLimitingEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingRateLimiting);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingOriginIsolationEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingOriginIsolation);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingSearchIframeEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return RemoteActorCredentialSharingSearchEnabled() &&
         RemoteActorCredentialSharingOriginIsolationEnabled() &&
         base::FeatureList::IsEnabled(
             kRemoteActorCredentialSharingSearchIframe);
#else
  return false;
#endif
}

bool RemoteActorCredentialSharingSkipReauthAlreadyConsentedEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(
      kRemoteActorCredentialSharingSkipReauthAlreadyConsented);
#else
  return false;
#endif
}

bool RemoteActorManualAuthenticationGeminiEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(kRemoteActorManualAuthentication);
#else
  return false;
#endif
}

bool RemoteActorManualAuthenticationSearchEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(kRemoteActorManualAuthenticationSearch);
#else
  return false;
#endif
}

bool RemoteActorManualAuthenticationRequireUserActivationEnabled() {
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  return base::FeatureList::IsEnabled(
      kRemoteActorManualAuthenticationRequireUserActivation);
#else
  return true;
#endif
}
}  // namespace password_manager::features
