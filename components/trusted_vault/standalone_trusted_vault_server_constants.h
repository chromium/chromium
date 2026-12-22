// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_SERVER_CONSTANTS_H_
#define COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_SERVER_CONSTANTS_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "url/gurl.h"

namespace trusted_vault {

inline constexpr int kUnknownConstantKeyVersion = 0;

inline constexpr char kSecurityDomainPathPrefix[] = "users/me/securitydomains/";
inline constexpr char kSecurityDomainMemberNamePrefix[] = "users/me/members/";
inline constexpr char kProductKeysPath[] = "users/me/productKeys";
inline constexpr char kJoinSecurityDomainsErrorDetailTypeURL[] =
    "type.googleapis.com/"
    "google.internal.identity.securitydomain.v1.JoinSecurityDomainErrorDetail";

inline constexpr char kQueryParameterAlternateOutputKey[] = "alt";
inline constexpr char kQueryParameterAlternateOutputProto[] = "proto";

std::vector<uint8_t> GetConstantTrustedVaultKey();
GURL GetListSecurityDomainMembersURL(
    const GURL& server_url,
    const std::set<SecurityDomainId>& security_domain_filter,
    const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>&
        member_filter,
    std::optional<std::string_view> next_page_token,
    bool force_strong_read);
GURL GetGetSecurityDomainMemberURL(const GURL& server_url,
                                   base::span<const uint8_t> public_key);
GURL GetGetSecurityDomainURL(const GURL& server_url,
                             SecurityDomainId security_domain);
GURL GetJoinSecurityDomainURL(const GURL& server_url,
                              SecurityDomainId security_domain);
GURL GetDownloadGaiaPasswordPublicKeyURL(const GURL& server_url);
GURL GetRotateSharedKeyURL(const GURL& server_url,
                           SecurityDomainId security_domain);
// If `product_name` is set, it must be non-empty.
GURL GetListProductKeysURL(const GURL& server_url,
                           std::optional<std::string_view> product_name);
GURL GetStoreProductKeyURL(const GURL& server_url);

// Computes full URL, including alternate proto param.
GURL GetFullListSecurityDomainMembersURLForTesting(
    const GURL& server_url,
    const std::set<SecurityDomainId>& security_domain_filter,
    const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>&
        member_filter,
    std::optional<std::string_view> next_page_token,
    bool force_strong_read);
GURL GetFullJoinSecurityDomainsURLForTesting(const GURL& server_url,
                                             SecurityDomainId security_domain);
GURL GetFullGetSecurityDomainMemberURLForTesting(
    const GURL& server_url,
    base::span<const uint8_t> public_key);
GURL GetFullGetSecurityDomainURLForTesting(const GURL& server_url,
                                           SecurityDomainId security_domain);
GURL GetFullDownloadGaiaPasswordPublicKeyURLForTesting(const GURL& server_url);
GURL GetFullRotateSharedKeyURLForTesting(const GURL& server_url,
                                         SecurityDomainId security_domain);
GURL GetFullListProductKeysURLForTesting(
    const GURL& server_url,
    std::optional<std::string_view> product_name);
GURL GetFullStoreProductKeyURLForTesting(const GURL& server_url);

std::string GetSecurityDomainPath(SecurityDomainId domain);

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_STANDALONE_TRUSTED_VAULT_SERVER_CONSTANTS_H_
