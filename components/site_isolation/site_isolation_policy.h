// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SITE_ISOLATION_SITE_ISOLATION_POLICY_H_
#define COMPONENTS_SITE_ISOLATION_SITE_ISOLATION_POLICY_H_

#include "content/public/browser/child_process_security_policy.h"

class GURL;

namespace content {
enum class SiteIsolationMode;
class BrowserContext;
}

namespace url {
class Origin;
}

namespace site_isolation {

// A centralized place for making policy decisions about site isolation modes
// which can be shared between content embedders. This supplements
// content::SiteIsolationPolicy with features that may be useful to embedders.
//
// Unless otherwise stated, these methods can be called from any thread.
class SiteIsolationPolicy {
 public:
  SiteIsolationPolicy() = delete;
  SiteIsolationPolicy(const SiteIsolationPolicy&) = delete;
  SiteIsolationPolicy& operator=(const SiteIsolationPolicy&) = delete;

  // Returns true if the site isolation mode for isolating sites where users
  // enter passwords is enabled for `browser_context`. Must be called on the UI
  // thread.
  static bool IsIsolationForPasswordSitesEnabled(
      const content::BrowserContext& browser_context);

  // Returns true if the site isolation mode for isolating sites where users
  // log in via OAuth, as determined by runtime heuristics, is enabled for
  // `browser_context`. Must be called on the UI thread.
  static bool IsIsolationForOAuthSitesEnabled(
      const content::BrowserContext& browser_context);

  // Returns true if the isolation mode for isolating origins that match
  // Jitless policy exceptions is enabled.
  static bool IsOriginIsolationForJitlessExceptionsEnabled(
      content::BrowserContext* browser_context);

  // Returns true if the isolation mode for isolating origins that match
  // JavaScript optimizer exceptions is enabled. This is different than
  // IsOriginIsolationForJsOptExceptionsSupported() because
  // IsOriginIsolationForJsOptExceptionsEnabled() returns false if the
  // feature is unneeded due to strict origin isolation being enabled.
  static bool IsOriginIsolationForJsOptExceptionsEnabled(
      content::BrowserContext* browser_context);

  // Returns whether isolating origins that match JavaScript optimizer
  // exceptions is supported.
  static bool IsOriginIsolationForJsOptExceptionsSupported();

  // Returns true if Site Isolation related enterprise policies should take
  // effect (e.g. such policies might not be applicable to low-end Android
  // devices because of 1) performance impact and 2) infeasibility of
  // Spectre-like attacks on such devices).
  static bool IsEnterprisePolicyApplicable();

  // Saves a new dynamic isolated origin to user prefs associated with
  // `context` so that it can be persisted across restarts. `source`
  // specifies why the isolated origin was added; different sources may have
  // different persistence policies.
  static void PersistIsolatedOrigin(
      content::BrowserContext* context,
      const url::Origin& origin,
      content::ChildProcessSecurityPolicy::IsolatedOriginSource source);

  // Reads and applies any isolated origins stored in user prefs associated with
  // `browser_context` (including password-triggered, COOP, and OAuth signed-in
  // sites). This is expected to be called on startup after user prefs have been
  // loaded and before any navigations in `browser_context`.
  static void ApplyPersistedIsolatedOrigins(
      content::BrowserContext* browser_context);

  // Called when runtime heuristics have determined a user logging in via
  // OAuth on `signed_in_url`, so that site isolation can be applied to the
  // corresponding site (i.e., scheme + eTLD+1).  Used only when site isolation
  // for OAuth sites is enabled (see IsIsolationForOAuthSitesEnabled() above),
  // which is typically on Android.
  static void IsolateNewOAuthURL(content::BrowserContext* browser_context,
                                 const GURL& signed_in_url);

  // Determines whether Site Isolation should be disabled because the device
  // does not have the minimum required amount of memory. `site_isolation_mode`
  // determines the type of memory threshold to apply; for example, strict site
  // isolation on Android might require a higher memory threshold than partial
  // site isolation.
  static bool ShouldDisableSiteIsolationDueToMemoryThreshold(
      content::SiteIsolationMode site_isolation_mode);

  // Determines whether Origin Isolation should be disabled because the device
  // does not have the minimum required amount of memory.
  static bool ShouldDisableOriginIsolationDueToMemoryThreshold();

  // Returns true if the PDF compositor should be enabled to allow out-of-
  // process iframes (OOPIF's) to print properly in `browser_context`. Must be
  // called on the UI thread.
  static bool ShouldPdfCompositorBeEnabledForOopifs(
      const content::BrowserContext& browser_context);

  // When set to true bypasses the caching of the results of
  // ShouldDisableSiteIsolationDueToMemoryThreshold(). Setting to false allows
  // caching.
  static void SetDisallowMemoryThresholdCachingForTesting(
      bool disallow_caching);

 private:
  // Helpers for implementing PersistIsolatedOrigin().
  static void PersistUserTriggeredIsolatedOrigin(
      content::BrowserContext* context,
      const url::Origin& origin);
  static void PersistWebTriggeredIsolatedOrigin(
      content::BrowserContext* context,
      const url::Origin& origin);
};

}  // namespace site_isolation

#endif  // COMPONENTS_SITE_ISOLATION_SITE_ISOLATION_POLICY_H_
