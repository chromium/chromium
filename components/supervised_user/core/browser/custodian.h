// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SUPERVISED_USER_CORE_BROWSER_CUSTODIAN_H_
#define COMPONENTS_SUPERVISED_USER_CORE_BROWSER_CUSTODIAN_H_

#include <string>
#include <string_view>

#include "google_apis/gaia/gaia_id.h"

namespace supervised_user {

// Represents custodian data - who is responsible for managing the supervised
// user's settings.
class Custodian {
 public:
  Custodian(std::string_view name,
            std::string_view email_address,
            std::string_view profile_image_url);
  Custodian(std::string_view name,
            std::string_view email_address,
            GaiaId obfuscated_gaia_id,
            std::string_view profile_image_url);
  Custodian(const Custodian& other);
  Custodian& operator=(const Custodian& other);
  Custodian(Custodian&& other) noexcept;
  Custodian& operator=(Custodian&& other) noexcept;
  ~Custodian();

  friend bool operator==(const Custodian&, const Custodian&) = default;

  const std::string& name() const { return name_; }
  const std::string& email_address() const { return email_address_; }
  const GaiaId& obfuscated_gaia_id() const { return obfuscated_gaia_id_; }
  const std::string& profile_image_url() const { return profile_image_url_; }

 private:
  std::string name_;
  std::string email_address_;
  GaiaId obfuscated_gaia_id_;
  std::string profile_image_url_;
};

}  // namespace supervised_user

#endif  // COMPONENTS_SUPERVISED_USER_CORE_BROWSER_CUSTODIAN_H_
