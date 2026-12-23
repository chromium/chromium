// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_PRODUCT_KEY_AND_VERSION_H_
#define COMPONENTS_TRUSTED_VAULT_PRODUCT_KEY_AND_VERSION_H_

#include <cstdint>
#include <vector>

namespace trusted_vault {

// Holds a per-product symmetric key together with its version (also referred to
// as product key epoch on the server).
struct ProductKeyAndVersion {
  ProductKeyAndVersion(std::vector<uint8_t> key, int version);
  ProductKeyAndVersion(const ProductKeyAndVersion& other);
  ProductKeyAndVersion& operator=(const ProductKeyAndVersion& other);
  ProductKeyAndVersion(ProductKeyAndVersion&& other) noexcept;
  ProductKeyAndVersion& operator=(ProductKeyAndVersion&& other) noexcept;
  ~ProductKeyAndVersion();

  friend bool operator==(const ProductKeyAndVersion&,
                         const ProductKeyAndVersion&) = default;

  // Raw product key bytes.
  std::vector<uint8_t> key;

  // Key version (epoch) assigned by the security domain service.
  int version = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_PRODUCT_KEY_AND_VERSION_H_
