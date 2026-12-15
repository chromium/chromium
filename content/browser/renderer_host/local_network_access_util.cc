// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/local_network_access_util.h"

#include "base/command_line.h"
#include "base/feature_list.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/common/features.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/url_constants.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/ip_address_space_util.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"

namespace content {
namespace {

using Policy = network::mojom::LocalNetworkAccessRequestPolicy;
using AddressSpace = network::mojom::IPAddressSpace;
using RequestContext = LocalNetworkAccessRequestContext;

// Represents the state of feature flags for a given `RequestContext`.
enum class FeatureState {
  kDisabled,
  kWarningOnly,
  kEnabled,
};

FeatureState FeatureStateForContext(RequestContext request_context) {
  if (base::FeatureList::IsEnabled(
          network::features::kLocalNetworkAccessChecks)) {
    switch (request_context) {
      case RequestContext::kSubresource:
        return FeatureState::kEnabled;

      case RequestContext::kWorker:
        if (!base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForWorkers)) {
          return FeatureState::kDisabled;
        }
        if (base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForWorkersWarningOnly)) {
          return FeatureState::kWarningOnly;
        }
        return FeatureState::kEnabled;

      case RequestContext::kSubframeNavigation:
        if (!base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForSubframeNavigations)) {
          return FeatureState::kDisabled;
        }
        if (base::FeatureList::IsEnabled(
                features::
                    kLocalNetworkAccessForSubframeNavigationsWarningOnly)) {
          return FeatureState::kWarningOnly;
        }
        return FeatureState::kEnabled;

      case RequestContext::kFencedFrameNavigation:
        if (!base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForFencedFrameNavigations)) {
          return FeatureState::kDisabled;
        }
        if (base::FeatureList::IsEnabled(
                features::
                    kLocalNetworkAccessForFencedFrameNavigationsWarningOnly)) {
          return FeatureState::kWarningOnly;
        }
        return FeatureState::kEnabled;

      case RequestContext::kMainFrameNavigation:
        if (!base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForNavigations)) {
          return FeatureState::kDisabled;
        }
        if (base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForNavigationsWarningOnly)) {
          return FeatureState::kWarningOnly;
        }
        return FeatureState::kEnabled;

      case RequestContext::kNoStatePrefetch:
        return FeatureState::kEnabled;

      case RequestContext::kNavigationalPreloading:
        if (!base::FeatureList::IsEnabled(
                features::kLocalNetworkAccessForNavigationalPreloading)) {
          return FeatureState::kDisabled;
        }
        return FeatureState::kEnabled;
    }
  } else {
    // TODO(crbug.com/394636065): clean this up once we remove the
    // kLocalNetworkAccessChecks feature flag.
    switch (request_context) {
      case RequestContext::kSubresource:
      case RequestContext::kWorker:
        return FeatureState::kEnabled;
      case RequestContext::kMainFrameNavigation:
      case RequestContext::kSubframeNavigation:
      case RequestContext::kFencedFrameNavigation:
      case RequestContext::kNoStatePrefetch:
      case RequestContext::kNavigationalPreloading:
        return FeatureState::kDisabled;
    }
  }
}

}  // namespace

Policy DerivePolicyForNonSecureContext(
    AddressSpace ip_address_space,
    bool local_network_access_checks_enabled) {
  if (local_network_access_checks_enabled) {
    // LNA blocks all local network access requests coming from non-secure
    // contexts.
    // See: https://wicg.github.io/local-network-access/
    if (network::features::kLocalNetworkAccessChecksWarn.Get()) {
      return Policy::kPermissionWarn;
    }
    return Policy::kBlock;
  }

  switch (ip_address_space) {
    case AddressSpace::kUnknown:
      // Requests from the `unknown` address space are controlled separately
      // because it is unclear why they happen in the first place. The goal is
      // to reduce instances of this happening before enabling this feature.
      return Policy::kAllow;
    case AddressSpace::kLocal:
      // Requests from the non secure contexts in the `local` address space
      // to localhost are blocked only if the right feature is enabled.
      // This is controlled separately because private network websites face
      // additional hurdles compared to public websites. See crbug.com/1234044.
      return Policy::kWarn;
    case AddressSpace::kPublic:
    case AddressSpace::kLoopback:
      // Private network requests from non secure contexts are blocked if the
      // secure context restriction is enabled in general.
      //
      // NOTE: We also set this when `ip_address_space` is `kLoopback`, but that
      // has no effect. Indeed, requests initiated from the local address space
      // are never considered private network requests - they cannot target
      // more-private address spaces.
      return Policy::kWarn;
  }
}

Policy DerivePolicyForSecureContext(AddressSpace ip_address_space,
                                    bool local_network_access_checks_enabled) {
  if (local_network_access_checks_enabled) {
    // See: https://wicg.github.io/local-network-access/
    return network::features::kLocalNetworkAccessChecksWarn.Get()
               ? Policy::kPermissionWarn
               : Policy::kPermissionBlock;
  }

  // The goal is to eliminate occurrences of this case as much as possible,
  // before removing this special case.
  // TODO(crbug.com/395895368): Decide if we need this exception for LNA.
  if (ip_address_space == AddressSpace::kUnknown) {
    return Policy::kAllow;
  }

  return Policy::kAllow;
}

Policy ApplyFeatureStateToPolicy(FeatureState feature_state,
                                 bool local_network_access_checks_enabled,
                                 Policy policy) {
  switch (feature_state) {
    // Feature disabled: allow all requests.
    case FeatureState::kDisabled:
      return Policy::kAllow;

    // Feature enabled in warning-only mode. Downgrade `k*Block` to `k*Warn`.
    case FeatureState::kWarningOnly:
      switch (policy) {
        case Policy::kBlock:
          return local_network_access_checks_enabled ? Policy::kPermissionWarn
                                                     : Policy::kWarn;
        case Policy::kPermissionBlock:
          return Policy::kPermissionWarn;
        default:
          return policy;
      }

    // Fully enabled. Use `policy` as is.
    case FeatureState::kEnabled:
      return policy;
  }
}

Policy DeriveLocalNetworkAccessRequestPolicy(
    AddressSpace ip_address_space,
    bool is_web_secure_context,
    RequestContext local_network_request_context) {
  // Disable LNA checks entirely when running with `--disable-web-security`.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableWebSecurity)) {
    return Policy::kAllow;
  }

  bool local_network_access_checks_enabled = base::FeatureList::IsEnabled(
      network::features::kLocalNetworkAccessChecks);

  FeatureState feature_state =
      FeatureStateForContext(local_network_request_context);

  // Requests made on behalf of a no-state prefetch or navigational preloading
  // are never needed for the page to work: if they are blocked, the navigation
  // makes its own request. Block them outright, without a prompt or a warning.
  if (local_network_request_context == RequestContext::kNoStatePrefetch ||
      local_network_request_context ==
          RequestContext::kNavigationalPreloading) {
    return ApplyFeatureStateToPolicy(
        feature_state, local_network_access_checks_enabled, Policy::kBlock);
  }

  Policy policy =
      is_web_secure_context
          ? DerivePolicyForSecureContext(ip_address_space,
                                         local_network_access_checks_enabled)
          : DerivePolicyForNonSecureContext(
                ip_address_space, local_network_access_checks_enabled);

  return ApplyFeatureStateToPolicy(feature_state,
                                   local_network_access_checks_enabled, policy);
}

Policy DeriveLocalNetworkAccessRequestPolicy(
    const PolicyContainerPolicies& policies,
    RequestContext local_network_request_context) {
  return DeriveLocalNetworkAccessRequestPolicy(
      policies.ip_address_space, policies.is_web_secure_context,
      local_network_request_context);
}

network::mojom::ClientSecurityStatePtr DeriveClientSecurityState(
    const PolicyContainerPolicies& policies,
    LocalNetworkAccessRequestContext local_network_request_context) {
  return network::mojom::ClientSecurityState::New(
      policies.cross_origin_embedder_policy, policies.is_web_secure_context,
      policies.ip_address_space,
      DeriveLocalNetworkAccessRequestPolicy(policies,
                                            local_network_request_context),
      policies.document_isolation_policy);
}

network::mojom::ClientSecurityStatePtr
DeriveClientSecurityStateForRendererInitiatedNavigation(
    const PolicyContainerPolicies& initiator_policies,
    LocalNetworkAccessRequestContext local_network_request_context) {
  CHECK(local_network_request_context ==
            LocalNetworkAccessRequestContext::kMainFrameNavigation ||
        local_network_request_context ==
            LocalNetworkAccessRequestContext::kSubframeNavigation ||
        local_network_request_context ==
            LocalNetworkAccessRequestContext::kNoStatePrefetch ||
        local_network_request_context ==
            LocalNetworkAccessRequestContext::kNavigationalPreloading);
  // COEP and DocumentIsolationPolicy get default values below because COEP and
  // DocumentIsolationPolicy are not checked by Fetch during navigations.  COEP
  // will be checked in NavigationRequest::EnforceCOEP.  DocumentIsolationPolicy
  // does not apply to navigations.
  return network::mojom::ClientSecurityState::New(
      network::CrossOriginEmbedderPolicy(),
      initiator_policies.is_web_secure_context,
      initiator_policies.ip_address_space,
      DeriveLocalNetworkAccessRequestPolicy(initiator_policies,
                                            local_network_request_context),
      network::DocumentIsolationPolicy());
}

// Special chrome schemes cannot directly be categorized in
// public/private/loopback address spaces using information from the network or
// the PolicyContainer. We have to classify them manually. In its default state
// an unhandled scheme will have an IPAddressSpace of kUnknown, which is
// equivalent to public.
// This means a couple of things:
// - They cannot embed anything private or loopback without being secure
// contexts
//   and triggering a permission prompt.
// - Local Network Access does not prevent them being embedded by less private
//   content.
// - It pollutes metrics since kUnknown could also mean a missed edge case.
// To address these issues we list here a number of schemes that should be
// considered loopback.
//
// Note that chrome-untrusted:// is deliberately not listed. It exists to
// render untrustworthy content in an ordinary, unprivileged renderer and is
// not default-granted capabilities beyond those of a regular web page, so it
// keeps the default kUnknown classification and is subject to Local Network
// Access checks like any web page.
// TODO(titouan): It might be better to have these schemes (and in general
// other schemes such as data: or blob:) handled directly by the URLLoaders.
// Investigate on whether this is worth doing.
AddressSpace IPAddressSpaceForSpecialScheme(const GURL& url,
                                            ContentBrowserClient* client) {
  // This only handles schemes that are known to the content/ layer.
  // List here: content/public/common/url_constants.cc.
  const char* special_content_schemes[] = {
      kChromeDevToolsScheme,
      kChromeUIScheme,
#if BUILDFLAG(IS_CHROMEOS)
      kExternalFileScheme,
#endif
  };

  for (auto* scheme : special_content_schemes) {
    if (url.SchemeIs(scheme)) {
      return AddressSpace::kLoopback;
    }
  }

  // Some of these schemes are only known to the embedder. Query the embedder
  // for these.
  if (!client) {
    return AddressSpace::kUnknown;
  }

  return client->DetermineAddressSpaceFromURL(url);
}

AddressSpace CalculateIPAddressSpace(
    const GURL& url,
    network::mojom::URLResponseHead* response_head,
    ContentBrowserClient* client) {
  // Determine the IPAddressSpace, based on the IP address and the response
  // headers received.
  std::optional<network::CalculateClientAddressSpaceParams> params =
      std::nullopt;
  if (response_head) {
    std::optional<network::mojom::IPAddressSpace> client_address_space;
    if (response_head->was_fetched_via_service_worker &&
        response_head->client_address_space !=
            network::mojom::IPAddressSpace::kUnknown) {
      client_address_space = response_head->client_address_space;
    }
    params.emplace<network::CalculateClientAddressSpaceParams>({
        .client_address_space_inherited_from_service_worker =
            client_address_space,
        .remote_endpoint = &response_head->remote_endpoint,
    });
  }
  AddressSpace computed_ip_address_space =
      network::CalculateClientAddressSpace(url, params);

  if (computed_ip_address_space != AddressSpace::kUnknown) {
    return computed_ip_address_space;
  }

  return IPAddressSpaceForSpecialScheme(url, client);
}

Policy OverrideToBlockInsteadOfWarn(Policy policy) {
  switch (policy) {
    case Policy::kWarn:
      return Policy::kBlock;
    case Policy::kPermissionWarn:
      return Policy::kPermissionBlock;
    case Policy::kAllow:
    case Policy::kBlock:
    case Policy::kPermissionBlock:
      return policy;
  }
}

Policy OverrideToWarnInsteadOfBlock(Policy policy) {
  switch (policy) {
    case Policy::kBlock:
      return Policy::kWarn;
    case Policy::kPermissionBlock:
      return Policy::kPermissionWarn;
    case Policy::kAllow:
    case Policy::kWarn:
    case Policy::kPermissionWarn:
      return policy;
  }
}

Policy OverrideLocalNetworkAccessPolicy(
    Policy policy,
    ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride
        policy_override) {
  switch (policy_override) {
    case ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride::
        kDefault:
      return policy;
    case ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride::
        kForceAllow:
      return Policy::kAllow;
    case ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride::
        kBlockInsteadOfWarn:
      return OverrideToBlockInsteadOfWarn(policy);
    case content::ContentBrowserClient::
        LocalNetworkAccessRequestPolicyOverride::kWarnInsteadOfBlock:
      return OverrideToWarnInsteadOfBlock(policy);
  }
}

}  // namespace content
