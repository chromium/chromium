// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_OAUTH_TOKEN_MANAGER_H_
#define REMOTING_BASE_OAUTH_TOKEN_MANAGER_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "remoting/base/oauth_token_getter.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace remoting {

// Owns a single set of OAuth refresh credentials and manages per-scope access
// token caches and refreshes. Callers obtain lightweight scoped views via
// CreateTokenGetter(), keeping the OAuthTokenGetter consumer interface
// unchanged while sharing cached tokens across callers requesting the same
// scope set.
//
// OAuthTokenManager and all OAuthTokenGetter views it returns must be used and
// destroyed on the manager's sequence. Callers on other sequences should wrap
// a view's GetWeakPtr() in OAuthTokenGetterProxy.
class OAuthTokenManager {
 public:
  struct Credentials {
    Credentials(std::string_view login,
                std::string_view refresh_token,
                bool is_service_account);
    Credentials(const Credentials&);
    Credentials& operator=(const Credentials&);
    Credentials(Credentials&&) noexcept;
    Credentials& operator=(Credentials&&);
    ~Credentials();

    std::string login;
    std::string refresh_token;
    bool is_service_account;
  };

  // `url_loader_factory` must be non-null, and `credentials.login` and
  // `credentials.refresh_token` must be non-empty.
  OAuthTokenManager(
      Credentials credentials,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory);
  OAuthTokenManager(const OAuthTokenManager&) = delete;
  OAuthTokenManager& operator=(const OAuthTokenManager&) = delete;
  ~OAuthTokenManager();

  // Returns a lightweight OAuthTokenGetter bound to `scopes` (canonicalized by
  // sorting and deduplicating). Empty `scopes` uses the grant's full scope set.
  // All elements of `scopes` must be non-empty.
  //
  // Non-service-account credentials require empty `scopes` so user email
  // verification has access to userinfo.email.
  //
  // Destroying a returned view cancels any of its pending callbacks without
  // affecting other views sharing the same scope. If this manager is destroyed,
  // pending and subsequent calls on returned views are silently dropped.
  std::unique_ptr<OAuthTokenGetter> CreateTokenGetter(
      std::vector<std::string> scopes = {});

 private:
  class ScopeState;
  class ScopedTokenGetter;

  using ScopeKey = std::vector<std::string>;

  static ScopeKey CanonicalizeScopes(std::vector<std::string> scopes);

  ScopeState& GetOrCreateScopeState(const ScopeKey& scopes);
  void CallWithToken(const ScopeKey& scopes,
                     OAuthTokenGetter::TokenCallback on_access_token);
  void InvalidateCache(const ScopeKey& scopes);

  Credentials credentials_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  base::flat_map<ScopeKey, std::unique_ptr<ScopeState>> scope_states_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<OAuthTokenManager> weak_factory_{this};
};

// Temporary compatibility adapter delegating to an internal OAuthTokenManager
// while callers are migrated across follow-up CLs.
// TODO(crbug.com/596033833): Remove once all callers use OAuthTokenManager.
class OAuthTokenGetterImpl : public OAuthTokenGetter {
 public:
  // `auto_refresh` is ignored because OAuthTokenManager refreshes tokens on
  // demand.
  OAuthTokenGetterImpl(
      std::unique_ptr<OAuthAuthorizationCredentials> authorization_credentials,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      bool auto_refresh);
  ~OAuthTokenGetterImpl() override;

  // OAuthTokenGetter interface.
  void CallWithToken(OAuthTokenGetter::TokenCallback on_access_token) override;
  void InvalidateCache() override;
  base::WeakPtr<OAuthTokenGetter> GetWeakPtr() override;

 private:
  std::unique_ptr<OAuthTokenManager> manager_;
  std::unique_ptr<OAuthTokenGetter> token_getter_;
  base::WeakPtrFactory<OAuthTokenGetterImpl> weak_factory_{this};
};

}  // namespace remoting

#endif  // REMOTING_BASE_OAUTH_TOKEN_MANAGER_H_
