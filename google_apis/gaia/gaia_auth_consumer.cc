// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "google_apis/gaia/gaia_auth_consumer.h"

#include <optional>
#include <string>
#include <utility>

#include "google_apis/gaia/gaia_id.h"

GaiaAuthConsumer::ClientOAuthResult::ClientOAuthResult(
    const std::string& new_refresh_token,
    const std::string& new_access_token,
    int new_expires_in_secs,
    bool new_is_under_advanced_protection,
    bool new_is_bound_to_key,
    std::optional<GaiaId> new_gaia_id)
    : refresh_token(new_refresh_token),
      access_token(new_access_token),
      expires_in_secs(new_expires_in_secs),
      is_under_advanced_protection(new_is_under_advanced_protection),
      is_bound_to_key(new_is_bound_to_key),
      gaia_id(std::move(new_gaia_id)) {}

GaiaAuthConsumer::ClientOAuthResult::ClientOAuthResult(
    const ClientOAuthResult& other) = default;
GaiaAuthConsumer::ClientOAuthResult&
GaiaAuthConsumer::ClientOAuthResult::operator=(const ClientOAuthResult& other) =
    default;

GaiaAuthConsumer::ClientOAuthResult::~ClientOAuthResult() = default;
