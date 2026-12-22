// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"

#include <optional>
#include <string_view>

#include "base/base64url.h"
#include "base/check.h"
#include "base/containers/fixed_flat_map.h"
#include "base/containers/span.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "net/base/url_util.h"
#include "url/gurl.h"

namespace trusted_vault {

std::vector<uint8_t> GetConstantTrustedVaultKey() {
  return std::vector<uint8_t>(16, 0);
}

GURL GetListSecurityDomainMembersURL(
    const GURL& server_url,
    const std::set<SecurityDomainId>& security_domain_filter,
    const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>&
        member_filter,
    std::optional<std::string_view> next_page_token,
    bool force_strong_read) {
  // View three is `SECURITY_DOMAIN_MEMBER_METADATA`.
  GURL request_url = GURL(base::StrCat(
      {server_url.spec(), kSecurityDomainMemberNamePrefix, "?view=3"}));

  if (force_strong_read) {
    // Requests a strong (consistent) read from the backend database to ensure
    // the returned membership list is up-to-date, bypassing potential read
    // replicas or stale caches.
    request_url = net::AppendQueryParameter(
        request_url, "request_header.force_master_read", "true");
  }

  for (const auto& security_domain : security_domain_filter) {
    request_url =
        net::AppendQueryParameter(request_url, "include_security_domains",
                                  GetSecurityDomainPath(security_domain));
  }
  for (const auto& member_type : member_filter) {
    request_url = net::AppendQueryParameter(request_url, "include_member_types",
                                            base::NumberToString(member_type));
  }
  if (next_page_token) {
    request_url =
        net::AppendQueryParameter(request_url, "page_token", *next_page_token);
  }

  return request_url;
}

GURL GetGetSecurityDomainMemberURL(const GURL& server_url,
                                   base::span<const uint8_t> public_key) {
  std::string encoded_public_key = base::Base64UrlEncode(
      public_key, base::Base64UrlEncodePolicy::OMIT_PADDING);
  return GURL(base::StrCat({server_url.spec(), kSecurityDomainMemberNamePrefix,
                            encoded_public_key,
                            "?view=2&request_header.force_master_read=true"}));
}

GURL GetGetSecurityDomainURL(const GURL& server_url,
                             SecurityDomainId security_domain) {
  return GURL(base::StrCat(
      {server_url.spec(), GetSecurityDomainPath(security_domain), "?view=2"}));
}

GURL GetJoinSecurityDomainURL(const GURL& server_url,
                              SecurityDomainId security_domain) {
  return GURL(base::StrCat(
      {server_url.spec(), GetSecurityDomainPath(security_domain), ":join"}));
}

GURL GetDownloadGaiaPasswordPublicKeyURL(const GURL& server_url) {
  std::string service_url_spec = server_url.spec();
  CHECK(service_url_spec.back() == '/');
  service_url_spec.pop_back();
  CHECK(!service_url_spec.empty());
  return GURL(base::StrCat(
      {service_url_spec, ":getCurrentGaiaPasswordEncryptionKeyData"}));
}

GURL GetRotateSharedKeyURL(const GURL& server_url,
                           SecurityDomainId security_domain) {
  return GURL(
      base::StrCat({server_url.spec(), GetSecurityDomainPath(security_domain),
                    ":rotateSharedKey"}));
}

GURL GetListProductKeysURL(const GURL& server_url,
                           std::optional<std::string_view> product_name) {
  CHECK(!product_name.has_value() || !product_name->empty());
  GURL request_url(base::StrCat({server_url.spec(), kProductKeysPath}));
  if (product_name.has_value()) {
    request_url = net::AppendQueryParameter(
        request_url, "key_filter.product_name", *product_name);
  }
  return request_url;
}

GURL GetStoreProductKeyURL(const GURL& server_url) {
  return GURL(base::StrCat({server_url.spec(), kProductKeysPath, ":store"}));
}

GURL GetFullListSecurityDomainMembersURLForTesting(
    const GURL& server_url,
    const std::set<SecurityDomainId>& security_domain_filter,
    const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>&
        member_filter,
    std::optional<std::string_view> next_page_token,
    bool force_strong_read) {
  return net::AppendQueryParameter(
      GetListSecurityDomainMembersURL(server_url, security_domain_filter,
                                      member_filter, next_page_token,
                                      force_strong_read),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullJoinSecurityDomainsURLForTesting(const GURL& server_url,
                                             SecurityDomainId security_domain) {
  return net::AppendQueryParameter(
      GetJoinSecurityDomainURL(server_url, security_domain),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullGetSecurityDomainMemberURLForTesting(
    const GURL& server_url,
    base::span<const uint8_t> public_key) {
  return net::AppendQueryParameter(
      GetGetSecurityDomainMemberURL(server_url, public_key),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullGetSecurityDomainURLForTesting(const GURL& server_url,
                                           SecurityDomainId security_domain) {
  return net::AppendQueryParameter(
      GetGetSecurityDomainURL(server_url, security_domain),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullDownloadGaiaPasswordPublicKeyURLForTesting(const GURL& server_url) {
  return net::AppendQueryParameter(
      GetDownloadGaiaPasswordPublicKeyURL(server_url),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullRotateSharedKeyURLForTesting(const GURL& server_url,
                                         SecurityDomainId security_domain) {
  return net::AppendQueryParameter(
      GetRotateSharedKeyURL(server_url, security_domain),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullListProductKeysURLForTesting(
    const GURL& server_url,
    std::optional<std::string_view> product_name) {
  return net::AppendQueryParameter(
      GetListProductKeysURL(server_url, product_name),
      kQueryParameterAlternateOutputKey, kQueryParameterAlternateOutputProto);
}

GURL GetFullStoreProductKeyURLForTesting(const GURL& server_url) {
  return net::AppendQueryParameter(GetStoreProductKeyURL(server_url),
                                   kQueryParameterAlternateOutputKey,
                                   kQueryParameterAlternateOutputProto);
}

std::string GetSecurityDomainPath(SecurityDomainId domain) {
  switch (domain) {
    case SecurityDomainId::kChromeSync:
      return base::StrCat({kSecurityDomainPathPrefix, kSyncSecurityDomainName});
    case SecurityDomainId::kPasskeys:
      return base::StrCat(
          {kSecurityDomainPathPrefix, kPasskeysSecurityDomainName});
  }
}

}  // namespace trusted_vault
