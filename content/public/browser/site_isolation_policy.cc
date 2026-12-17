// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/site_isolation_policy.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_split.h"
#include "build/build_config.h"
#include "content/browser/browser_context_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/site_isolation_mode.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/switches.h"
#include "url/origin.h"

namespace content {

namespace {

bool g_disable_flag_caching_for_tests = false;
bool g_ignore_origin_keyed_process_overrides_for_testing = false;

bool IsDisableSiteIsolationFlagPresent() {
  static const bool site_isolation_disabled =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableSiteIsolation);
  if (g_disable_flag_caching_for_tests) {
    return base::CommandLine::ForCurrentProcess()->HasSwitch(
        switches::kDisableSiteIsolation);
  }
  return site_isolation_disabled;
}

#if BUILDFLAG(IS_ANDROID)
bool IsDisableSiteIsolationForPolicyFlagPresent() {
  static const bool site_isolation_disabled_by_policy =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableSiteIsolationForPolicy);
  if (g_disable_flag_caching_for_tests) {
    return base::CommandLine::ForCurrentProcess()->HasSwitch(
        switches::kDisableSiteIsolationForPolicy);
  }
  return site_isolation_disabled_by_policy;
}
#endif

bool IsSiteIsolationDisabled(SiteIsolationMode site_isolation_mode) {
  if (IsDisableSiteIsolationFlagPresent()) {
    return true;
  }

#if BUILDFLAG(IS_ANDROID)
  // Desktop platforms no longer support disabling Site Isolation by policy.
  if (IsDisableSiteIsolationForPolicyFlagPresent()) {
    return true;
  }
#endif

  // Check with the embedder.  In particular, chrome/ uses this to disable site
  // isolation when below a memory threshold.
  return GetContentClient() &&
         GetContentClient()->browser()->ShouldDisableSiteIsolation(
             site_isolation_mode);
}

// Returns the embedder's override, or nullopt if overrides are ignored for
// testing.
std::optional<bool> GetOriginKeyedProcessesOverride() {
  if (g_ignore_origin_keyed_process_overrides_for_testing) {
    return std::nullopt;
  }
  return GetContentClient()
      ->browser()
      ->GetOverrideValueForOriginKeyedProcesses();
}

bool IsPartialSiteIsolationEnabledForBrowserContext(
    const BrowserContext& browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (IsDisableSiteIsolationFlagPresent()) {
    return false;
  }

#if BUILDFLAG(IS_ANDROID)
  if (IsDisableSiteIsolationForPolicyFlagPresent()) {
    return false;
  }
#endif

  if (BrowserContextImpl::From(&browser_context)
          ->partial_site_isolation_enabled()) {
    return true;
  }

  return !(GetContentClient() &&
           GetContentClient()->browser()->ShouldDisableSiteIsolation(
               SiteIsolationMode::kPartialSiteIsolation));
}

}  // namespace

// static
bool SiteIsolationPolicy::UseDedicatedProcessesForAllSites() {
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kSitePerProcess)) {
    return true;
  }

  if (IsSiteIsolationDisabled(SiteIsolationMode::kStrictSiteIsolation))
    return false;

  // The switches above needs to be checked first, because if the
  // ContentBrowserClient consults a base::Feature, then it will activate the
  // field trial and assigns the client either to a control or an experiment
  // group - such assignment should be final.
  return GetContentClient() &&
         GetContentClient()->browser()->ShouldEnableStrictSiteIsolation();
}

// static
bool SiteIsolationPolicy::UseDedicatedProcessesForAllSitesExceptAds() {
  // Full site isolation always wins, whatever enabled it (the
  // --site-per-process switch, enterprise policy, field trials, or Advanced
  // Protection). This mode is only an upgrade from partial site isolation.
  // This also keeps the mode off on platforms that enable full site isolation
  // by default (e.g., desktop platforms and desktop Android), so no separate
  // platform check is needed.
  if (UseDedicatedProcessesForAllSites()) {
    return false;
  }

  if (IsStrictOriginIsolationEnabled()) {
    return false;
  }

  // This mode uses more processes than partial site isolation, so apply the
  // memory threshold for full site isolation instead of the lower threshold for
  // partial site isolation. As a result, devices can end up in a spectrum of
  // modes based on their memory. For example, with Chrome's default thresholds
  // on Android: no site isolation below 2GB, partial site isolation from
  // 2GB-4GB, site isolation with ads exclusion after 4GB.
  if (IsSiteIsolationDisabled(SiteIsolationMode::kStrictSiteIsolation)) {
    return false;
  }

  // Excluded ads are placed in the default SiteInstanceGroup. This matches
  // content::ShouldUseDefaultSiteInstanceGroup(), which content/public can't
  // include.
  if (!GetContentClient() ||
      !GetContentClient()->ShouldAllowDefaultSiteInstanceGroup() ||
      !base::FeatureList::IsEnabled(features::kDefaultSiteInstanceGroups)) {
    return false;
  }

  return base::FeatureList::IsEnabled(features::kExcludeAdsFromSiteIsolation);
}

// static
bool SiteIsolationPolicy::AreIsolatedSandboxedIframesEnabled(
    const BrowserContext& browser_context) {
  // This feature is controlled by kIsolateSandboxedIframes, and depends on
  // partial Site Isolation being enabled.
  return base::FeatureList::IsEnabled(
             blink::features::kIsolateSandboxedIframes) &&
         AreDynamicIsolatedOriginsEnabled(browser_context);
}

// static
bool SiteIsolationPolicy::IsSitePerProcessOrStricter() {
  // !UseDedicatedProcessesForAllSites() guarantees
  // !AreOriginKeyedProcessesEnabledByDefault() (as that causes an early
  // return). If UseDedicatedProcessesForAllSites() is true, this function will
  // early return true, so AreOriginKeyedProcessesEnabledByDefault() doesn't
  // need to be checked here.
  //
  // UseDedicatedProcessesForAllSitesExceptAds() is less strict than
  // site-per-process, so it is not included here.
  return UseDedicatedProcessesForAllSites() || IsStrictOriginIsolationEnabled();
}

// static
SiteIsolationDisabledReason
SiteIsolationPolicy::GetSiteIsolationDisabledReason() {
  if (IsSitePerProcessOrStricter()) {
    return SiteIsolationDisabledReason::kNotDisabled;
  }

  if (UseDedicatedProcessesForAllSitesExceptAds()) {
    return SiteIsolationDisabledReason::kAdsExcludedFromSiteIsolation;
  }

  if (IsDisableSiteIsolationFlagPresent()) {
    return SiteIsolationDisabledReason::kDisabledBySwitch;
  }

#if BUILDFLAG(IS_ANDROID)
  // Desktop platforms no longer support disabling Site Isolation by policy.
  if (IsDisableSiteIsolationForPolicyFlagPresent()) {
    return SiteIsolationDisabledReason::kDisabledByPolicy;
  }
#endif

  if (GetContentClient() &&
      GetContentClient()->browser()->ShouldDisableSiteIsolation(
          SiteIsolationMode::kStrictSiteIsolation)) {
    return SiteIsolationDisabledReason::kDisabledByEmbedder;
  }

  if (GetContentClient() &&
      !GetContentClient()->browser()->ShouldEnableStrictSiteIsolation()) {
    return SiteIsolationDisabledReason::kNotEnabledByDefault;
  }

  // If we get here, site isolation is not enabled, but we don't know why.
  return SiteIsolationDisabledReason::kUnknownReason;
}

// static
bool SiteIsolationPolicy::AreIsolatedOriginsEnabled() {
  // NOTE: Because it is possible for --isolate-origins to be isolating origins
  // at a finer-than-site granularity, we do not suppress --isolate-origins when
  // --site-per-process is also enabled.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kIsolateOrigins)) {
    return true;
  }

  if (IsSiteIsolationDisabled(SiteIsolationMode::kPartialSiteIsolation))
    return false;

  // The feature needs to be checked last, because checking the feature
  // activates the field trial and assigns the client either to a control or an
  // experiment group - such assignment should be final.
  return base::FeatureList::IsEnabled(features::kIsolateOrigins);
}

// static
bool SiteIsolationPolicy::IsStrictOriginIsolationEnabled() {
  // If the feature is explicitly enabled by the user (e.g., from
  // chrome://flags), honor this regardless of checks to disable site isolation
  // below.  This means this takes precedence over memory thresholds or
  // switches to disable site isolation.
  if (base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
          features::kStrictOriginIsolation.name,
          base::FeatureList::OVERRIDE_ENABLE_FEATURE)) {
    return true;
  }

  // TODO(wjmaclean): Figure out what should happen when this feature is
  // combined with --isolate-origins.
  //
  // TODO(alexmos): For now, use the same memory threshold for strict origin
  // isolation and strict site isolation.  In the future, strict origin
  // isolation may need its own memory threshold.
  if (IsSiteIsolationDisabled(SiteIsolationMode::kStrictSiteIsolation))
    return false;

  // The feature needs to be checked last, because checking the feature
  // activates the field trial and assigns the client either to a control or an
  // experiment group - such assignment should be final.
  return base::FeatureList::IsEnabled(features::kStrictOriginIsolation);
}

// static
bool SiteIsolationPolicy::IsErrorPageIsolationEnabled(bool in_main_frame) {
  // Isolating subframe error pages requires out-of-process iframes, so treat it
  // like other partial site isolation modes and turn it off when those are
  // disabled, e.g. on Android when the device is below a memory threshold. If
  // the user has explicitly enabled subframe error page isolation from the
  // command line or chrome://flags, honor this regardless of these checks.
  // Note that main frame error page isolation does not require out-of-process
  // iframes and isn't affected by these checks.
  if (!in_main_frame &&
      IsSiteIsolationDisabled(SiteIsolationMode::kPartialSiteIsolation) &&
      !base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
          features::kIsolateSubframeErrorPages.name,
          base::FeatureList::OVERRIDE_ENABLE_FEATURE)) {
    return false;
  }

  return GetContentClient()->browser()->ShouldIsolateErrorPage(in_main_frame);
}

// static
bool SiteIsolationPolicy::AreDynamicIsolatedOriginsEnabled(
    const BrowserContext& browser_context) {
  return IsPartialSiteIsolationEnabledForBrowserContext(browser_context);
}

// static
bool SiteIsolationPolicy::IsPartialSiteIsolationEnabledGlobally() {
  return !IsSiteIsolationDisabled(SiteIsolationMode::kPartialSiteIsolation);
}

// static
bool SiteIsolationPolicy::ArePreloadedIsolatedOriginsEnabled() {
  if (IsSiteIsolationDisabled(SiteIsolationMode::kPartialSiteIsolation))
    return false;

  // Currently, preloaded isolated origins are redundant when full site
  // isolation is enabled.  This may be true on Android if full site isolation
  // is enabled manually or via field trials.
  if (UseDedicatedProcessesForAllSites())
    return false;

  return true;
}

// static
bool SiteIsolationPolicy::IsProcessIsolationForOriginAgentClusterEnabled() {
  // If strict site isolation is in use (either by default on desktop or via a
  // user opt-in on Android), unconditionally enable opt-in origin isolation.
  if (UseDedicatedProcessesForAllSites())
    return true;

  // Otherwise, if site isolation is disabled (e.g., on Android due to being
  // under a memory threshold), turn off opt-in origin isolation.
  if (IsSiteIsolationDisabled(SiteIsolationMode::kPartialSiteIsolation))
    return false;

  return IsOriginAgentClusterEnabled();
}

// static
bool SiteIsolationPolicy::IsOriginAgentClusterEnabled() {
  return base::FeatureList::IsEnabled(features::kOriginIsolationHeader);
}

// static
bool SiteIsolationPolicy::AreOriginKeyedProcessesEnabledByDefault(
    BrowserContext* browser_context) {
  if (!UseDedicatedProcessesForAllSites()) {
    return false;
  }

  if (browser_context &&
      GetContentClient()->browser()->ShouldDisableOriginAgentClusterDefault(
          browser_context)) {
    return false;
  }

  // Check if the feature is explicitly overridden by the user or enterprise
  // policy. This will ignore memory limits.
  std::optional<bool> overridden_value = GetOriginKeyedProcessesOverride();
  if (overridden_value.has_value()) {
    return overridden_value.value();
  }

  // Note: This function and GetOverrideValueForOriginKeyedProcesses() are
  // expected to be the only places features::kOriginKeyedProcessesByDefault is
  // checked outside of tests.
  return base::FeatureList::IsEnabled(
             features::kOriginKeyedProcessesByDefault) &&
         !GetContentClient()->browser()->ShouldDisableOriginIsolation();
}

// static
bool SiteIsolationPolicy::AreOriginAgentClustersEnabledByDefault(
    BrowserContext* browser_context) {
  // OriginAgentClusters are enabled by default if OriginAgentCluster and
  // kOriginAgentClusterDefaultEnabled are enabled, and if there is no
  // enterprise policy forbidding it.
  // This also returns true if kOriginKeyedProcessesByDefault is enabled,
  // because it depends on having OriginAgentClusters by default. This can be
  // handled here because this function is the only place that
  // kOriginAgentClusterDefaultEnabled is directly checked.
  return IsOriginAgentClusterEnabled() &&
         (base::FeatureList::IsEnabled(
              blink::features::kOriginAgentClusterDefaultEnabled) ||
          AreOriginKeyedProcessesEnabledByDefault(browser_context)) &&
         !GetContentClient()->browser()->ShouldDisableOriginAgentClusterDefault(
             browser_context);
}

// static
bool SiteIsolationPolicy::AreAdsExcludedFromOriginKeyedProcesses(
    BrowserContext* browser_context) {
  if (!AreOriginKeyedProcessesEnabledByDefault(browser_context) ||
      !AreOriginAgentClustersEnabledByDefault(browser_context)) {
    return false;
  }

  // Any user or enterprise override for origin-keyed processes means we honor
  // that override without applying the ads exclusion, unless the ads exclusion
  // itself is overridden from the command line.
  if (GetOriginKeyedProcessesOverride().has_value() &&
      !base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
          features::kExcludeAdsFromOriginIsolation.name)) {
    return false;
  }

  // Check the feature last, since it activates the field trial.
  return base::FeatureList::IsEnabled(features::kExcludeAdsFromOriginIsolation);
}

// static
bool SiteIsolationPolicy::IsSiteIsolationForCOOPEnabled() {
  // If the user has explicitly enabled site isolation for COOP sites from the
  // command line, honor this regardless of policies that may disable site
  // isolation.
  if (base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
          features::kSiteIsolationForCrossOriginOpenerPolicy.name,
          base::FeatureList::OVERRIDE_ENABLE_FEATURE)) {
    return true;
  }

  // Don't apply COOP isolation if site isolation has been disabled (e.g., due
  // to memory thresholds).
  // TODO(crbug.com/580955938): Stays process-global because WebView doesn't
  // support COOP yet (`kCrossOriginOpenerPolicy` is disabled there) and would
  // need to become per-BrowserContext if that changes.
  if (!IsPartialSiteIsolationEnabledGlobally()) {
    return false;
  }

  // COOP isolation is only needed on platforms where strict site isolation is
  // not used.
  if (UseDedicatedProcessesForAllSites())
    return false;

  // The feature needs to be checked last, because checking the feature
  // activates the field trial and assigns the client either to a control or an
  // experiment group - such assignment should be final.
  return base::FeatureList::IsEnabled(
      features::kSiteIsolationForCrossOriginOpenerPolicy);
}

// static
bool SiteIsolationPolicy::ShouldPersistIsolatedCOOPSites() {
  if (!IsSiteIsolationForCOOPEnabled())
    return false;

  return features::kSiteIsolationForCrossOriginOpenerPolicyShouldPersistParam
      .Get();
}

// static
std::string SiteIsolationPolicy::GetIsolatedOriginsFromCommandLine() {
  std::string cmdline_arg =
      base::CommandLine::ForCurrentProcess()->GetSwitchValueASCII(
          switches::kIsolateOrigins);

  return cmdline_arg;
}

std::string SiteIsolationPolicy::GetIsolatedOriginsFromFieldTrial() {
  std::string origins;

  // Check if site isolation modes are turned off (e.g., due to an opt-out
  // flag).
  if (IsSiteIsolationDisabled(SiteIsolationMode::kPartialSiteIsolation))
    return origins;

  // The feature needs to be checked after the opt-out, because checking the
  // feature activates the field trial and assigns the client either to a
  // control or an experiment group - such assignment should be final.
  if (base::FeatureList::IsEnabled(features::kIsolateOrigins)) {
    origins = base::GetFieldTrialParamValueByFeature(
        features::kIsolateOrigins,
        features::kIsolateOriginsFieldTrialParamName);
  }

  return origins;
}

void SiteIsolationPolicy::ApplyGlobalIsolatedOrigins() {
  ChildProcessSecurityPolicy* policy =
      ChildProcessSecurityPolicy::GetInstance();

  std::string from_cmdline = GetIsolatedOriginsFromCommandLine();
  policy->AddFutureIsolatedOrigins(
      from_cmdline,
      ChildProcessSecurityPolicy::IsolatedOriginSource::COMMAND_LINE);

  std::string from_trial = GetIsolatedOriginsFromFieldTrial();
  policy->AddFutureIsolatedOrigins(
      from_trial,
      ChildProcessSecurityPolicy::IsolatedOriginSource::FIELD_TRIAL);

  std::vector<url::Origin> from_embedder =
      GetContentClient()->browser()->GetOriginsRequiringDedicatedProcess();
  policy->AddFutureIsolatedOrigins(
      from_embedder,
      ChildProcessSecurityPolicy::IsolatedOriginSource::BUILT_IN);
}

// static
bool SiteIsolationPolicy::ShouldUrlUseApplicationIsolationLevel(
    BrowserContext* browser_context,
    const GURL& url) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  return GetContentClient()->browser()->ShouldUrlUseApplicationIsolationLevel(
      browser_context, url);
}

// static
void SiteIsolationPolicy::DisableFlagCachingForTesting() {
  g_disable_flag_caching_for_tests = true;
}

// static
void SiteIsolationPolicy::IgnoreOriginKeyedProcessOverridesForTesting() {
  g_ignore_origin_keyed_process_overrides_for_testing = true;
}

// static
bool SiteIsolationPolicy::IsProcessIsolationForFencedFramesEnabled() {
  // If the user has explicitly enabled process isolation for fenced frames from
  // the command line, honor this regardless of policies that may disable site
  // isolation.
  if (base::FeatureList::GetInstance()->IsFeatureOverriddenFromCommandLine(
          features::kIsolateFencedFrames.name,
          base::FeatureList::OVERRIDE_ENABLE_FEATURE)) {
    return true;
  }
  return UseDedicatedProcessesForAllSites() &&
         base::FeatureList::IsEnabled(features::kIsolateFencedFrames);
}

}  // namespace content
