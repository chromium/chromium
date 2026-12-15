// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_POLICY_CONTAINER_HOST_H_
#define CONTENT_BROWSER_RENDERER_HOST_POLICY_CONTAINER_HOST_H_

#include <iosfwd>
#include <memory>
#include <vector>

#include "base/memory/ref_counted.h"
#include "base/types/pass_key.h"
#include "content/browser/agent_cluster_key.h"
#include "content/common/content_export.h"
#include "content/public/browser/child_process_host.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "services/network/public/cpp/connection_allowlist.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/cross_origin_opener_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/integrity_policy.h"
#include "services/network/public/cpp/web_sandbox_flags.h"
#include "services/network/public/mojom/content_security_policy.mojom-forward.h"
#include "services/network/public/mojom/ip_address_space.mojom-shared.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "services/network/public/mojom/url_response_head.mojom-forward.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-shared.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/frame/policy_container.mojom.h"
#include "url/gurl.h"

namespace content {

class ContentBrowserClient;
class NavigationPolicyContainerBuilder;
class RenderFrameHostImpl;

// The contents of a PolicyContainerHost.
struct CONTENT_EXPORT PolicyContainerPolicies {
  PolicyContainerPolicies();

  PolicyContainerPolicies(
      network::mojom::ReferrerPolicy referrer_policy,
      network::mojom::IPAddressSpace ip_address_space,
      bool is_web_secure_context,
      network::ConnectionAllowlists connection_allowlists,
      std::vector<network::mojom::ContentSecurityPolicyPtr>
          content_security_policies,
      const network::CrossOriginOpenerPolicy& cross_origin_opener_policy,
      const network::CrossOriginEmbedderPolicy& cross_origin_embedder_policy,
      const network::DocumentIsolationPolicy& document_isolation_policy,
      network::IntegrityPolicy integrity_policy,
      network::IntegrityPolicy integrity_policy_report_only,
      network::mojom::WebSandboxFlags sandbox_flags,
      bool is_credentialless,
      bool can_navigate_top_without_user_gesture,
      bool cross_origin_isolation_enabled_by_dip,
      const std::optional<AgentClusterKey::CrossOriginIsolationKey>& coi_key);

  explicit PolicyContainerPolicies(
      const blink::mojom::PolicyContainerPolicies& policies,
      bool is_web_secure_context);

  // Used when loading workers from network schemes.
  // WARNING: This does not populate referrer policy.
  PolicyContainerPolicies(const GURL& url,
                          network::mojom::URLResponseHead* response_head,
                          ContentBrowserClient* client);

  // Instances of this type are move-only.
  PolicyContainerPolicies(const PolicyContainerPolicies&) = delete;
  PolicyContainerPolicies& operator=(const PolicyContainerPolicies&) = delete;
  PolicyContainerPolicies(PolicyContainerPolicies&&);
  PolicyContainerPolicies& operator=(PolicyContainerPolicies&&);

  ~PolicyContainerPolicies();

  // Returns an identical copy of this instance.
  PolicyContainerPolicies Clone() const;

  // Returns the result of `Clone()` stored on the heap.
  std::unique_ptr<PolicyContainerPolicies> ClonePtr() const;

  // Helper function to append items to `content_security_policies`.
  void AddContentSecurityPolicies(
      std::vector<network::mojom::ContentSecurityPolicyPtr> policies);

  blink::mojom::PolicyContainerPoliciesPtr ToMojoPolicyContainerPolicies()
      const;

  // PolicyContainerPolicies structs are comparable for equality.
  CONTENT_EXPORT friend bool operator==(const PolicyContainerPolicies&,
                                        const PolicyContainerPolicies&) =
      default;

  // The referrer policy for the associated document. If not overwritten via a
  // call to SetReferrerPolicy (for example after parsing the Referrer-Policy
  // header or a meta tag), the default referrer policy will be applied to the
  // document.
  network::mojom::ReferrerPolicy referrer_policy =
      network::mojom::ReferrerPolicy::kDefault;

  // The IPAddressSpace associated with the document. In all non-network pages
  // (srcdoc, data urls, etc.) where we don't have an IP address to work with,
  // it is inherited following the general rules of the PolicyContainerHost.
  network::mojom::IPAddressSpace ip_address_space =
      network::mojom::IPAddressSpace::kUnknown;

  // Whether the document is a secure context.
  //
  // See: https://html.spec.whatwg.org/C/#secure-contexts.
  //
  // See also:
  //  - |network::IsUrlPotentiallyTrustworthy()|
  //  - |network::IsOriginPotentiallyTrustworthy()|
  bool is_web_secure_context = false;

  // The set of connection allowlists for the associated context.
  // https://github.com/mikewest/anti-exfil
  network::ConnectionAllowlists connection_allowlists;

  // The content security policies of the associated document.
  std::vector<network::mojom::ContentSecurityPolicyPtr>
      content_security_policies;

  // The cross-origin-opener-policy (COOP) of the document
  // See:
  // https://html.spec.whatwg.org/multipage/origin.html#cross-origin-opener-policies
  network::CrossOriginOpenerPolicy cross_origin_opener_policy;

  // The cross-origin-embedder-policy (COEP) of the document
  // See:
  // https://html.spec.whatwg.org/multipage/origin.html#coep
  network::CrossOriginEmbedderPolicy cross_origin_embedder_policy;

  // The document isolation policy for the document.
  // See:
  // https://github.com/explainers-by-googlers/document-isolation-policy
  network::DocumentIsolationPolicy document_isolation_policy;

  // This is used on Android WebView, as Android WebView currently does not
  // support any kind of SiteInstance switching. So we cannot rely on the
  // AgentClusterKey in the SiteInstance to properly track the cross-origin
  // isolation state, and instead rely on an override stored in the
  // PolicyContainer.
  // TODO(crbug.com/419595581): Remove this once default SiteInstanceGroups
  // ships on Android WebView.
  std::optional<AgentClusterKey::CrossOriginIsolationKey>
      cross_origin_isolation_key_override;

  network::IntegrityPolicy integrity_policy;
  network::IntegrityPolicy integrity_policy_report_only;

  // Tracks the sandbox flags which are in effect on this document. This
  // includes any flags which have been set by a Content-Security-Policy header,
  // in addition to those which are set by the embedding frame.
  network::mojom::WebSandboxFlags sandbox_flags =
      network::mojom::WebSandboxFlags::kNone;

  // https://wicg.github.io/anonymous-iframe/#spec-window-attribute
  // True for window framed inside credentialless iframe, directly or indirectly
  // by one of its ancestors
  bool is_credentialless = false;

  // Tracks if a document is allowed to navigate the top-level frame without
  // sticky user activation. A document loses this ability when it is
  // cross-origin with the top-level frame. An exception is made if the parent
  // embeds the child with sandbox="allow-top-navigation", as opposed to not
  // using sandboxing. A document that is same-origin to the top-level frame
  // will always have this value set to true.
  bool can_navigate_top_without_user_gesture = true;

  // Whether crossOriginIsolation was enabled by DocumentIsolationPolicy. We
  // pass this to the renderer process, because crossOriginIsolation enabled by
  // DocumentIsolationPolicy is not subject to the CrossOriginIoslation
  // Permission Policy (computed in the renderer process).
  // TODO(crbug.com/393522283): Ensure the COI status of a context is properly
  // computed in the browser process and just pass it instead of passing several
  // booleans to the renderer process and having it do the computation.
  bool cross_origin_isolation_enabled_by_dip = false;
};

// Returns true if `policies` sandbox the execution context into an opaque
// origin (e.g., via a `Content-Security-Policy: sandbox` directive without
// `allow-same-origin`).
inline bool IsSandboxedToOpaqueOrigin(const PolicyContainerPolicies& policies) {
  return (policies.sandbox_flags & network::mojom::WebSandboxFlags::kOrigin) ==
         network::mojom::WebSandboxFlags::kOrigin;
}

// Streams a human-readable string representation of |policies| to |out|.
CONTENT_EXPORT std::ostream& operator<<(
    std::ostream& out,
    const PolicyContainerPolicies& policies);

// PolicyContainerHost serves as a container for several security policies. It
// should be owned by a RenderFrameHost. It keep tracks of the policies assigned
// to a document. When a document creates/opens another document with a local
// scheme (about:blank, about:srcdoc, data, blob, filesystem), the
// PolicyContainerHost of the opener is cloned and a copy is attached to the new
// document, so that the same security policies are applied to it. It implements
// a mojo interface that allows updates coming from Blink.
//
// Although it is owned through a scoped_refptr, a PolicyContainerHost should
// not be shared between different owners. A RenderFrameHost gets a
// PolicyContainerHost at creation time, and it gets a new one from the
// NavigationRequest every time a NavigationRequest commits.
// While a navigation is in flight, it is kept alive by
// NavigationStateKeepAlive, which means it can outlive its RenderFrameHost.
// At that point, it can be accessed through
// RenderFrameHostImpl::GetPolicyContainerHost.
class CONTENT_EXPORT PolicyContainerHost
    : public base::RefCounted<PolicyContainerHost>,
      public blink::mojom::PolicyContainerHost {
 public:
  // Constructs a PolicyContainerHost containing default policies and an unbound
  // mojo receiver.
  PolicyContainerHost();

  // Constructs a PolicyContainerHost containing the given |policies|.
  explicit PolicyContainerHost(PolicyContainerPolicies policies);

  // PolicyContainerHost instances are neither copyable nor movable.
  PolicyContainerHost(const PolicyContainerHost&) = delete;
  PolicyContainerHost& operator=(const PolicyContainerHost&) = delete;

  const PolicyContainerPolicies& policies() const { return policies_; }

  const PolicyContainerPolicies* policies_ptr() const { return &policies_; }

  // Getters for the policies in `policies`.
  network::mojom::ReferrerPolicy referrer_policy() const {
    return policies_.referrer_policy;
  }

  network::mojom::IPAddressSpace ip_address_space() const {
    return policies_.ip_address_space;
  }

  const network::ConnectionAllowlists& connection_allowlists() const {
    return policies_.connection_allowlists;
  }

  const network::CrossOriginOpenerPolicy& cross_origin_opener_policy() const {
    return policies_.cross_origin_opener_policy;
  }

  const network::CrossOriginEmbedderPolicy& cross_origin_embedder_policy()
      const {
    return policies_.cross_origin_embedder_policy;
  }

  const network::DocumentIsolationPolicy& document_isolation_policy() const {
    return policies_.document_isolation_policy;
  }

  const network::IntegrityPolicy& integrity_policy() const {
    return policies_.integrity_policy;
  }
  const network::IntegrityPolicy& integrity_policy_report_only() const {
    return policies_.integrity_policy_report_only;
  }

  network::mojom::WebSandboxFlags sandbox_flags() const {
    return policies_.sandbox_flags;
  }

  // Setters for the policies. Policies on the PolicyContainerHost should not be
  // changed once a client has been assigned to the PolicyContainerHost, as
  // doing so will not allow policies to be properly replicated (in the renderer
  // process, in the InitiatorNavigationState). To avoid such issues, we limit
  // access to the setters to NavigationPolicyContainerBuilder and
  // RenderFrameHostImpl.

  // The following setters can only be used from RenderFrameHostImpl. They are
  // called from RenderFrameHostImpl::InitializePolicyContainerHost, where a
  // newly created frame initializes its PolicyContainerHost. This is safe to do
  // because this is just before we associate the PolicyContainerHost with the
  // RenderFameHostimpl.

  // Merges the provided sandbox flags with the existing flags.
  void set_sandbox_flags(network::mojom::WebSandboxFlags sandbox_flags,
                         base::PassKey<RenderFrameHostImpl> pass_key) {
    CHECK(!client_);
    policies_.sandbox_flags = sandbox_flags;
  }

  void SetIsCredentialless(base::PassKey<RenderFrameHostImpl> pass_key) {
    CHECK(!client_);
    policies_.is_credentialless = true;
  }

  // The following setters can only be used from
  // NavigationPolicyContainerBuilder. NavigationPolicyContainerBuilder is the
  // object that creates the PolicyContainerHost during the navigation before
  // passing it to RenderFrameHostImpl. Therefore, it is safe for
  // NavigationPolicyContainerBuilder to modify the policies because the
  // PolicyContainerHost is not yet associated with a RenderFrameHostImpl.
  void SetCanNavigateTopWithoutUserGesture(
      bool value,
      base::PassKey<NavigationPolicyContainerBuilder> pass_key) {
    policies_.can_navigate_top_without_user_gesture = value;
  }

  void set_cross_origin_opener_policy(
      const network::CrossOriginOpenerPolicy& policy,
      base::PassKey<NavigationPolicyContainerBuilder> pass_key) {
    policies_.cross_origin_opener_policy = policy;
  }

  void SetCrossOriginIsolationEnabledByDIP(
      base::PassKey<NavigationPolicyContainerBuilder> pass_key) {
    policies_.cross_origin_isolation_enabled_by_dip = true;
  }

  // TODO(crbug.com/419595581): Remove this once default SiteInstanceGroups
  // ships on Android WebView.
  void set_cross_origin_isolation_key_override(
      const AgentClusterKey::CrossOriginIsolationKey& coi_key,
      base::PassKey<NavigationPolicyContainerBuilder> pass_key) {
    policies_.cross_origin_isolation_key_override = coi_key;
  }

  // Test-only setters for policies. When used on a PolicyContainerHost
  // associated with a RenderFrameHostImpl, this may prevent proper
  // synchronization of policies with the renderer process and the
  // InitiatorNavigationState.
  void AddContentSecurityPoliciesForTesting(
      std::vector<network::mojom::ContentSecurityPolicyPtr>
          content_security_policies);
  void set_cross_origin_embedder_policy_for_testing(
      const network::CrossOriginEmbedderPolicy& policy) {
    policies_.cross_origin_embedder_policy = policy;
  }

  // This is used in tests to change the referrer policy without changing the
  // `initiator_state_token` and updating the client.
  void SetReferrerPolicyForTesting(
      network::mojom::ReferrerPolicy referrer_policy);

  // Return a PolicyContainer containing copies of the policies and a pending
  // mojo remote that can be used to update policies in this object. If called a
  // second time, it resets the receiver and creates a new PolicyContainer,
  // invalidating the remote of the previous one.
  blink::mojom::PolicyContainerPtr CreatePolicyContainerForBlink();

  // Create a new PolicyContainerHost with the same policies (i.e. a deep copy),
  // but with a new, unbound mojo receiver.
  scoped_refptr<PolicyContainerHost> Clone() const;

  // Bind this PolicyContainerHost with the given mojo receiver, so that it can
  // handle mojo messages coming from the corresponding remote.
  void Bind(
      blink::mojom::PolicyContainerBindParamsPtr policy_container_bind_params);

  // The PolicyContainerHost::Client will be notified when the policies of the
  // PolicyContainerHost change because of the renderer process.
  class CONTENT_EXPORT Client {
   private:
    friend PolicyContainerHost;
    // Called when Referrer policy is changed by the renderer process.
    virtual void DidChangeReferrerPolicy(
        network::mojom::ReferrerPolicy referrer_policy) = 0;

    // Called to inform the Client that the initiator state token in the
    // renderer process changed due to the PolicyContainerPolicies being
    // updated.
    virtual void DidUpdateInitiatorStateToken(
        const blink::InitiatorStateToken& new_initiator_state_token) = 0;
  };

  // This should be called as soon as the PolicyContainerHost gets owned by a
  // RenderFrameHost so that the RenderFrameHost can be notified about changes
  // in the PolicyContainerPolicies.
  void SetClient(Client* client);

 private:
  friend class base::RefCounted<PolicyContainerHost>;
  ~PolicyContainerHost() override;

  // blink::mojom::PolicyContainerHost:
  // Note: these do not require a PassKey unlike setters above because they
  // handle updates originating from the renderer process for policies the
  // renderer is allowed to dynamically change (referrer policy and CSP via
  // <meta> tags).
  void SetReferrerPolicy(
      network::mojom::ReferrerPolicy referrer_policy,
      const blink::InitiatorStateToken& new_initiator_state_token) final;
  void AddContentSecurityPolicies(
      std::vector<network::mojom::ContentSecurityPolicyPtr>
          content_security_policies,
      const blink::InitiatorStateToken& new_initiator_state_token) final;

  // The policies of this PolicyContainerHost.
  PolicyContainerPolicies policies_;

  mojo::AssociatedReceiver<blink::mojom::PolicyContainerHost>
      policy_container_host_receiver_{this};

  // Client to notify of updates in the policies. This is the RenderFrameHost
  // that owns the PolicyContainer, if any.
  raw_ptr<Client> client_ = nullptr;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_POLICY_CONTAINER_HOST_H_
