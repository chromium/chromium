// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GOOGLE_APIS_GAIA_OAUTH2_ID_TOKEN_DECODER_H_
#define GOOGLE_APIS_GAIA_OAUTH2_ID_TOKEN_DECODER_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/component_export.h"
#include "google_apis/gaia/gaia_id.h"

// This file holds methods that decode the id token received from the OAuth2
// token endpoint and derive useful information from it, such as service flags
// and the authenticated Gaia ID (`sub`).

namespace gaia {

// Service flags extracted from ID token.
struct COMPONENT_EXPORT(GOOGLE_APIS) TokenServiceFlags {
  bool is_child_account = false;
  bool is_under_advanced_protection = false;
};

// Claims extracted from an OAuth2 JWT ID token.
struct COMPONENT_EXPORT(GOOGLE_APIS) IdTokenClaims {
  TokenServiceFlags service_flags;
  std::optional<GaiaId> gaia_id;
};

// Parses service flag from ID token.
COMPONENT_EXPORT(GOOGLE_APIS)
TokenServiceFlags ParseServiceFlags(const std::string& id_token);

// Parses service flags and the subject (`sub`) Gaia ID from an ID token.
COMPONENT_EXPORT(GOOGLE_APIS)
IdTokenClaims ParseIdTokenClaims(std::string_view id_token);

}  // namespace gaia

#endif  // GOOGLE_APIS_GAIA_OAUTH2_ID_TOKEN_DECODER_H_
