// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_NETWORK_PUBLIC_CPP_CONTENT_SECURITY_POLICY_CONTENT_SECURITY_POLICY_H_
#define SERVICES_NETWORK_PUBLIC_CPP_CONTENT_SECURITY_POLICY_CONTENT_SECURITY_POLICY_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/component_export.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "services/network/public/mojom/origin_or_wildcard_header_value.mojom.h"

class GURL;

namespace url {
class Origin;
}

namespace net {
class HttpResponseHeaders;
}

namespace network {
class CSPContext;

// The field |allowed_if_wildcard_does_not_match_ws| is the result assuming '*'
// doesn't match ws or wss. It is only for logging.
class COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM) CSPCheckResult {
 public:
  explicit CSPCheckResult(bool);

  CSPCheckResult& operator&=(const CSPCheckResult&);

  bool operator==(const CSPCheckResult&) const;

  explicit operator bool() const;

  static CSPCheckResult Allowed();
  static CSPCheckResult Blocked();
  static CSPCheckResult AllowedOnlyIfWildcardMatchesWs();

  bool WouldBlockIfWildcardDoesNotMatchWs() const;

  bool IsAllowed() const;

 private:
  CSPCheckResult(bool allowed,
                 bool allowed_if_wildcard_does_not_match_ws);

  bool allowed_;
  bool allowed_if_wildcard_does_not_match_ws_;
};

// Return the next Content Security Policy directive after |directive| in
// |original_directive|'s fallback list:
// https://w3c.github.io/webappsec-csp/#directive-fallback-list.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
mojom::CSPDirectiveName CSPFallbackDirective(
    mojom::CSPDirectiveName directive,
    mojom::CSPDirectiveName original_directive);

// Parses the Content-Security-Policy headers specified in |headers| and appends
// the results into |out|.
//
// The |base_url| is used for resolving the URLs in the 'report-uri' directives.
// See https://w3c.github.io/webappsec-csp/#report-violation.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
void AddContentSecurityPolicyFromHeaders(
    const net::HttpResponseHeaders& headers,
    const GURL& base_url,
    std::vector<mojom::ContentSecurityPolicyPtr>* out);

COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
std::vector<mojom::ContentSecurityPolicyPtr> ParseContentSecurityPolicies(
    std::string_view header,
    mojom::ContentSecurityPolicyType type,
    mojom::ContentSecurityPolicySource source,
    const GURL& base_url);

// Parse and return the Allow-CSP-From header value from |headers|.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
mojom::OriginOrWildcardHeaderValuePtr ParseAllowCSPFromHeader(
    const net::HttpResponseHeaders& headers);

// Parses a CSP source expression.
// https://w3c.github.io/webappsec-csp/#source-lists
//
// Return false on errors.
// Adds parsing error messages to |parsing_errors|.
// Notice that this can return true and still add some parsing error message
// (for example, if there is a url with a non-empty query part).
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
bool ParseSource(mojom::CSPDirectiveName directive_name,
                 std::string_view expression,
                 mojom::CSPSource* csp_source,
                 std::vector<std::string>& parsing_errors);

// Parse source-list grammar.
// https://www.w3.org/TR/CSP3/#grammardef-serialized-source-list
// Append parsing errors to |parsing_errors|.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
mojom::CSPSourceListPtr ParseSourceList(
    mojom::CSPDirectiveName directive_name,
    std::string_view directive_value,
    std::vector<std::string>& parsing_errors);

// Return a CSPCheckResult that allows when the |policy| allows a request to the
// |url| in relation to the |directive| for a given |context|.
// Note: Any policy violation are reported to the |context|.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
CSPCheckResult CheckContentSecurityPolicy(
    const mojom::ContentSecurityPolicyPtr& policy,
    mojom::CSPDirectiveName directive,
    const GURL& url,
    const GURL& url_before_redirects,
    bool has_followed_redirect,
    CSPContext* context,
    const mojom::SourceLocationPtr& source_location,
    bool is_opaque_fenced_frame);

// Return true if the set of |policies| contains one "Upgrade-Insecure-request"
// directive.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
bool ShouldUpgradeInsecureRequest(
    const std::vector<mojom::ContentSecurityPolicyPtr>& policies);

// Upgrade scheme of the |url| from HTTP to HTTPS and its port from 80 to 433
// (if needed). This is a no-op on non-HTTP and on potentially trustworthy URL.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
void UpgradeInsecureRequest(GURL* url);

// Selects which Trusted Types directives in the required policy participate in
// subsumption. Source-list checks are independent of these settings.
struct CSPTrustedTypesSubsumption {
  bool require_trusted_types_for = false;
  bool trusted_types = false;
};

// Checks whether |policy| is a valid required CSP attribute according to
// https://w3c.github.io/webappsec-cspee/#iframe-csp-valid-attribute-value.
// |policy| must be a vector containing exactly one entry.
// The context can be null. `trusted_types_checks` is forwarded to `Subsumes()`
// when checking `policy` against `context`.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
bool IsValidRequiredCSPAttr(
    const std::vector<mojom::ContentSecurityPolicyPtr>& policy,
    const mojom::ContentSecurityPolicy* context,
    CSPTrustedTypesSubsumption trusted_types_checks,
    std::string& error_message);

// Checks whether |policy_a| subsumes the policy list |policies_b| according to
// the algorithm https://w3c.github.io/webappsec-cspee/#subsume-policy-list.
//
// `trusted_types_checks` selects which Trusted Types directives of `policy_a`
// are checked. See https://github.com/w3c/webappsec-cspee/pull/36.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
bool Subsumes(const mojom::ContentSecurityPolicy& policy_a,
              const std::vector<mojom::ContentSecurityPolicyPtr>& policies_b,
              CSPTrustedTypesSubsumption trusted_types_checks);

COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
std::string ToString(mojom::CSPDirectiveName name);

COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
std::string_view ToStringView(mojom::CSPDirectiveName name);

// Return true if |request_origin| is allowed by Allow-CSP-From header. Note
// that |allow_csp_from| can be a null pointer.
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
bool AllowCspFromAllowOrigin(
    const url::Origin& request_origin,
    const network::mojom::OriginOrWildcardHeaderValue* allow_csp_from);

// Return true if the response allows the embedder to enforce arbitrary policy
// on its behalf. |required_csp| is modified so that its self_origin matches the
// correct origin. Specification:
// https://w3c.github.io/webappsec-cspee/#origin-allowed
COMPONENT_EXPORT(NETWORK_CPP_WEB_PLATFORM)
bool AllowsBlanketEnforcementOfRequiredCSP(
    const url::Origin& request_origin,
    const GURL& response_url,
    const network::mojom::OriginOrWildcardHeaderValue* allow_csp_from,
    network::mojom::ContentSecurityPolicyPtr& required_csp);

}  // namespace network

#endif  // SERVICES_NETWORK_PUBLIC_CPP_CONTENT_SECURITY_POLICY_CONTENT_SECURITY_POLICY_H_
