// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_FEATURES_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace password_manager::features {

#if !BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharing);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingSearch);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingAlreadyConsented);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingSaveNewCredential);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingUploadNewCredential);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingRequireUserActivation);
#if !BUILDFLAG(IS_IOS)
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingErrorDetails);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingRateLimiting);
BASE_DECLARE_FEATURE_PARAM(int,
                           kRemoteActorCredentialSharingRateLimitMaxRequests);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                           kRemoteActorCredentialSharingRateLimitWindow);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingOriginIsolation);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingSearchIframe);
BASE_DECLARE_FEATURE(kRemoteActorCredentialSharingSkipReauthAlreadyConsented);
BASE_DECLARE_FEATURE(kRemoteActorManualAuthentication);
BASE_DECLARE_FEATURE(kRemoteActorManualAuthenticationSearch);
BASE_DECLARE_FEATURE(kRemoteActorManualAuthenticationRequireUserActivation);
#endif  // !BUILDFLAG(IS_IOS)

BASE_DECLARE_FEATURE_PARAM(std::string, kRemoteActorGeminiConfigJson);
BASE_DECLARE_FEATURE_PARAM(std::string, kRemoteActorSearchConfigJson);
#endif  // !BUILDFLAG(IS_ANDROID)

// Returns whether remote actor credential sharing is enabled for at least one
// actor (`kRemoteActorCredentialSharing` or
// `kRemoteActorCredentialSharingSearch`). Always returns false on platforms
// where the feature is not available.
bool RemoteActorCredentialSharingEnabled();

// Returns whether remote actor credential sharing is enabled for Gemini
// origins (`RemoteActorType::kGemini`). Always returns false on platforms
// where the feature is not available.
bool RemoteActorCredentialSharingGeminiEnabled();

// Returns whether remote actor credential sharing is enabled for Search Agent
// origins (`RemoteActorType::kSearch`). Always returns false on platforms
// where the feature is not available.
bool RemoteActorCredentialSharingSearchEnabled();

// Returns whether pre-consented remote actor credential sharing is enabled
// (`kRemoteActorCredentialSharingAlreadyConsented`). Always returns false on
// platforms where the feature is not available.
bool RemoteActorCredentialSharingAlreadyConsentedEnabled();

// Returns whether the remote actor add-password flow is enabled
// (`kRemoteActorCredentialSharingSaveNewCredential`). Always returns false on
// platforms where the feature is not available.
bool RemoteActorCredentialSharingSaveNewCredentialEnabled();

// Returns whether uploading new credentials to Passbox in the remote actor
// add-password flow is enabled
// (`kRemoteActorCredentialSharingUploadNewCredential`). Always returns false on
// platforms where the feature is not available.
bool RemoteActorCredentialSharingUploadNewCredentialEnabled();

// Returns whether transient/popup user activation is required for primary
// main-frame remote actor credential sharing requests
// (`chrome.requestAgentAuthentication()`). Search subframes always require
// transient user activation (checked without consuming) regardless of this
// flag. Disabled by default; returns true on platforms where the feature is not
// available.
bool RemoteActorCredentialSharingRequireUserActivationEnabled();

// Returns whether `chrome.requestAgentAuthentication()` returns granular Mojo
// outcomes and passes a `{status, reason?}` second callback argument on Desktop
// (`kRemoteActorCredentialSharingErrorDetails`, disabled by default).
bool RemoteActorCredentialSharingErrorDetailsEnabled();

// Kill switch controlling whether Desktop `chrome.requestAgentAuthentication()`
// and `chrome.requestAgentManualAuthentication()` requests are rate limited per
// remote actor (`kRemoteActorCredentialSharingRateLimiting`, enabled by
// default). Always returns false on Android and iOS.
bool RemoteActorCredentialSharingRateLimitingEnabled();

// Returns whether hardcoded remote actor origins should be isolated in
// dedicated processes on Desktop
// (`kRemoteActorCredentialSharingOriginIsolation`). Always returns false on
// Android and iOS.
bool RemoteActorCredentialSharingOriginIsolationEnabled();

// Returns whether `https://search.google.com` direct child iframes embedded in
// allowlisted Search embedder origins are allowed to use
// `chrome.requestAgentAuthentication()` and
// `chrome.requestAgentManualAuthentication()` on Desktop (the latter is still
// separately gated by `RemoteActorManualAuthenticationSearchEnabled()`).
// Requires Search credential sharing, remote actor origin isolation, and
// `kRemoteActorCredentialSharingSearchIframe` to all be enabled. Always returns
// false on Android and iOS.
bool RemoteActorCredentialSharingSearchIframeEnabled();

// Kill switch controlling whether device reauthentication is skipped during
// pre-consented remote actor credential sharing on Desktop
// (`kRemoteActorCredentialSharingSkipReauthAlreadyConsented`, enabled by
// default). Always returns false on Android and iOS.
bool RemoteActorCredentialSharingSkipReauthAlreadyConsentedEnabled();

// Returns whether remote actor manual authentication is enabled for Gemini
// origins (`RemoteActorType::kGemini`). Always returns false on platforms where
// the feature is not available.
bool RemoteActorManualAuthenticationGeminiEnabled();

// Returns whether remote actor manual authentication is enabled for Search
// Agent origins (`RemoteActorType::kSearch`). Always returns false on platforms
// where the feature is not available.
bool RemoteActorManualAuthenticationSearchEnabled();

// Returns whether transient/popup user activation is required and consumed for
// primary main-frame `chrome.requestAgentManualAuthentication()` calls
// (`kRemoteActorManualAuthenticationRequireUserActivation`). Search subframes
// always require and consume transient user activation regardless of this flag.
// Enabled by default; returns true on platforms where the feature is not
// available.
bool RemoteActorManualAuthenticationRequireUserActivationEnabled();
}  // namespace password_manager::features

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_COMMON_REMOTE_ACTOR_REMOTE_ACTOR_FEATURES_H_
