// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_connection.h"

#include <cstdint>
#include <utility>
#include <vector>

#include "components/trusted_vault/securebox.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::AllOf;
using testing::ElementsAre;
using testing::Eq;
using testing::Field;

TEST(TrustedVaultConnectionTest, VaultMemberSortsMemberKeysByVersion) {
  std::vector<MemberKeys> member_keys;
  member_keys.emplace_back(/*version=*/102, std::vector<uint8_t>{3},
                           std::vector<uint8_t>{30});
  member_keys.emplace_back(/*version=*/100, std::vector<uint8_t>{1},
                           std::vector<uint8_t>{10});
  member_keys.emplace_back(/*version=*/101, std::vector<uint8_t>{2},
                           std::vector<uint8_t>{20});

  VaultMember member(/*public_key=*/nullptr, std::move(member_keys));
  EXPECT_THAT(member.member_keys,
              ElementsAre(AllOf(Field(&MemberKeys::version, Eq(100)),
                                Field(&MemberKeys::wrapped_key, ElementsAre(1)),
                                Field(&MemberKeys::proof, ElementsAre(10))),
                          AllOf(Field(&MemberKeys::version, Eq(101)),
                                Field(&MemberKeys::wrapped_key, ElementsAre(2)),
                                Field(&MemberKeys::proof, ElementsAre(20))),
                          AllOf(Field(&MemberKeys::version, Eq(102)),
                                Field(&MemberKeys::wrapped_key, ElementsAre(3)),
                                Field(&MemberKeys::proof, ElementsAre(30)))));
}

}  // namespace
}  // namespace trusted_vault
