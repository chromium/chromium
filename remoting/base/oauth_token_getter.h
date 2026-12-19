// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_BASE_OAUTH_TOKEN_GETTER_H_
#define REMOTING_BASE_OAUTH_TOKEN_GETTER_H_

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "remoting/base/oauth_token_info.h"

namespace remoting {

// OAuthTokenGetter caches OAuth access tokens and refreshes them as needed.
class OAuthTokenGetter {
 public:
  // Status of the refresh token attempt.
  enum Status {
    // Success, credentials in user_email/access_token.
    SUCCESS,
    // Network failure (caller may retry).
    NETWORK_ERROR,
    // Authentication failure (permanent).
    AUTH_ERROR,
  };

  typedef base::OnceCallback<void(Status status,
                                  const OAuthTokenInfo& token_info)>
      TokenCallback;

  OAuthTokenGetter() = default;

  OAuthTokenGetter(const OAuthTokenGetter&) = delete;
  OAuthTokenGetter& operator=(const OAuthTokenGetter&) = delete;

  virtual ~OAuthTokenGetter() = default;

  // Call |on_access_token| with an access token, or the failure status.
  virtual void CallWithToken(
      OAuthTokenGetter::TokenCallback on_access_token) = 0;

  // Invalidates the cache, so the next CallWithToken() will get a fresh access
  // token.
  virtual void InvalidateCache() = 0;

  // Returns a WeakPtr to this instance.
  virtual base::WeakPtr<OAuthTokenGetter> GetWeakPtr() = 0;
};

}  // namespace remoting

#endif  // REMOTING_BASE_OAUTH_TOKEN_GETTER_H_
