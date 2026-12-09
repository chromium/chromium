// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/supervised_user/core/browser/custodian.h"

#include <string>
#include <string_view>
#include <utility>

#include "google_apis/gaia/gaia_id.h"

namespace supervised_user {

Custodian::Custodian(std::string_view name,
                     std::string_view email_address,
                     GaiaId obfuscated_gaia_id,
                     std::string_view profile_image_url)
    : name_(name),
      email_address_(email_address),
      obfuscated_gaia_id_(std::move(obfuscated_gaia_id)),
      profile_image_url_(profile_image_url) {}
Custodian::Custodian(std::string_view name,
                     std::string_view email_address,
                     std::string_view profile_image_url)
    : Custodian(name, email_address, GaiaId(), profile_image_url) {}

Custodian::Custodian(const Custodian& other) = default;
Custodian& Custodian::operator=(const Custodian& other) = default;
Custodian::Custodian(Custodian&& other) noexcept = default;
Custodian& Custodian::operator=(Custodian&& other) noexcept = default;
Custodian::~Custodian() = default;

}  // namespace supervised_user
