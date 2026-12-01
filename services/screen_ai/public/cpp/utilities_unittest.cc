// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/screen_ai/public/cpp/utilities.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

TEST(ScreenAIUtilitiesTest, IsVulnerableToTlsDtvCrash) {
  // `dlinfo(handle, RTLD_DI_TLS_DATA, &tls_block)` returns a pointer to the TLS
  // block if Static TLS was allocated, or nullptr if pool was exhausted.
  // The vulnerability check only verifies whether `tls_block != nullptr` and
  // never dereferences the address. Any non-null stack variable address (such
  // as
  // `&mock_tls_block`) is a valid and safe mock representation of a non-null
  // TLS block allocation.
  int mock_tls_block = 42;

  // Safe: glibc >= 2.35 regardless of tls_block.
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting("2.35", nullptr));
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting("2.35", &mock_tls_block));
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting("2.39", nullptr));
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting("3.0", nullptr));

  // Safe: glibc between 2.32 and 2.34 with Static TLS allocated successfully
  // (valid mock address).
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting("2.34", &mock_tls_block));
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting("2.32", &mock_tls_block));

  // Vulnerable: glibc between 2.32 and 2.34 AND Static TLS exhausted (tls_block
  // is nullptr).
  EXPECT_TRUE(IsVulnerableToTlsDtvCrash_ForTesting("2.34", nullptr));
  EXPECT_TRUE(IsVulnerableToTlsDtvCrash_ForTesting("2.32", nullptr));

  // Vulnerable: glibc < 2.32 regardless of tls_block.
  EXPECT_TRUE(IsVulnerableToTlsDtvCrash_ForTesting("2.31", &mock_tls_block));
  EXPECT_TRUE(IsVulnerableToTlsDtvCrash_ForTesting("2.31", nullptr));

  // When glibc version is unknown or not parseable, rely on tls_block.
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash_ForTesting(nullptr, &mock_tls_block));
  EXPECT_TRUE(IsVulnerableToTlsDtvCrash_ForTesting(nullptr, nullptr));
  EXPECT_FALSE(
      IsVulnerableToTlsDtvCrash_ForTesting("invalid", &mock_tls_block));
  EXPECT_TRUE(IsVulnerableToTlsDtvCrash_ForTesting("invalid", nullptr));

  // Handle is null: should return false.
  EXPECT_FALSE(IsVulnerableToTlsDtvCrash(nullptr));
}

}  // namespace screen_ai
