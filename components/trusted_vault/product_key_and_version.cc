// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/product_key_and_version.h"

#include <cstdint>
#include <utility>
#include <vector>

namespace trusted_vault {

ProductKeyAndVersion::ProductKeyAndVersion(std::vector<uint8_t> key,
                                           int version)
    : key(std::move(key)), version(version) {}

ProductKeyAndVersion::ProductKeyAndVersion(const ProductKeyAndVersion& other) =
    default;

ProductKeyAndVersion& ProductKeyAndVersion::operator=(
    const ProductKeyAndVersion& other) = default;

ProductKeyAndVersion::ProductKeyAndVersion(
    ProductKeyAndVersion&& other) noexcept = default;

ProductKeyAndVersion& ProductKeyAndVersion::operator=(
    ProductKeyAndVersion&& other) noexcept = default;

ProductKeyAndVersion::~ProductKeyAndVersion() = default;

}  // namespace trusted_vault
