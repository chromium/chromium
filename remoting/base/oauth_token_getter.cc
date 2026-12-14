// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/oauth_token_getter.h"

#include <utility>

namespace remoting {

// OAuthAuthorizationCredentials implementation.

OAuthTokenGetter::OAuthAuthorizationCredentials::OAuthAuthorizationCredentials(
    std::string_view login,
    std::string_view refresh_token,
    bool is_service_account,
    std::vector<std::string> scopes)
    : login(login),
      refresh_token(refresh_token),
      is_service_account(is_service_account),
      scopes(std::move(scopes)) {}

OAuthTokenGetter::OAuthAuthorizationCredentials::
    ~OAuthAuthorizationCredentials() = default;

}  // namespace remoting
