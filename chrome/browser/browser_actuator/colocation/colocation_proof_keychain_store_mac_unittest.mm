// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_keychain_store_mac.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/containers/to_vector.h"
#include "base/strings/sys_string_conversions.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "crypto/apple/fake_keychain_v2.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"

namespace browser_actuator {
namespace {

using ::base::apple::CFToNSPtrCast;
using ::testing::ElementsAreArray;
using ::testing::Optional;

constexpr std::string_view kAccount = "account-1";
constexpr std::string_view kOtherAccount = "account-2";
constexpr std::string_view kInvalidUtf8Account = "\xff\xfe";
constexpr auto kProof = std::to_array<uint8_t>({0x0a, 0x01, 0x02, 0x03});
constexpr auto kNewerProof = std::to_array<uint8_t>({0x0a, 0x04, 0x05});

class ColocationProofKeychainStoreTest : public testing::Test {
 protected:
  crypto::apple::FakeKeychainV2& keychain() {
    return *fake_keychain_.keychain();
  }

  // Returns the attributes of the proof item stored under `account`, or nil.
  NSDictionary* FindItem(std::string_view account) {
    NSString* ns_account = base::SysUTF8ToNSString(account);
    NSString* service =
        base::SysUTF8ToNSString(kColocationProofKeychainService);
    for (const auto& item : keychain().items()) {
      NSDictionary* attributes = CFToNSPtrCast(item.get());
      if ([attributes[CFToNSPtrCast(kSecAttrAccount)] isEqual:ns_account] &&
          [attributes[CFToNSPtrCast(kSecAttrService)] isEqual:service]) {
        return attributes;
      }
    }
    return nil;
  }

  // Returns the proof bytes stored under `account`, if any.
  std::optional<std::vector<uint8_t>> ReadProof(std::string_view account) {
    NSDictionary* item = FindItem(account);
    if (!item) {
      return std::nullopt;
    }
    NSData* data =
        base::apple::ObjCCast<NSData>(item[CFToNSPtrCast(kSecValueData)]);
    return base::ToVector(base::apple::NSDataToSpan(data));
  }

 private:
  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{
      kLocalActuationKeychainAccessGroup};
};

TEST_F(ColocationProofKeychainStoreTest, WriteStoresProof) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_THAT(ReadProof(kAccount), Optional(ElementsAreArray(kProof)));
}

TEST_F(ColocationProofKeychainStoreTest, SecondWriteReplacesProof) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kNewerProof));

  EXPECT_THAT(ReadProof(kAccount), Optional(ElementsAreArray(kNewerProof)));
}

TEST_F(ColocationProofKeychainStoreTest, SecondWriteKeepsOneItem) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kNewerProof));

  EXPECT_EQ(keychain().items().size(), 1u);
}

TEST_F(ColocationProofKeychainStoreTest, AccountsAreStoredSeparately) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  ASSERT_TRUE(WriteColocationProofToKeychain(kOtherAccount, kNewerProof));

  EXPECT_THAT(ReadProof(kAccount), Optional(ElementsAreArray(kProof)));
}

TEST_F(ColocationProofKeychainStoreTest, DeleteRemovesProof) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  ASSERT_TRUE(DeleteColocationProofFromKeychain(kAccount));

  EXPECT_EQ(ReadProof(kAccount), std::nullopt);
}

TEST_F(ColocationProofKeychainStoreTest, DeleteLeavesOtherAccounts) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));
  ASSERT_TRUE(WriteColocationProofToKeychain(kOtherAccount, kNewerProof));

  ASSERT_TRUE(DeleteColocationProofFromKeychain(kAccount));

  EXPECT_THAT(ReadProof(kOtherAccount),
              Optional(ElementsAreArray(kNewerProof)));
}

TEST_F(ColocationProofKeychainStoreTest, DeleteMissingProofSucceeds) {
  EXPECT_TRUE(DeleteColocationProofFromKeychain(kAccount));
}

TEST_F(ColocationProofKeychainStoreTest, WriteFailsWhenUpdateFails) {
  keychain().set_item_update_result(errSecInteractionNotAllowed);

  EXPECT_FALSE(WriteColocationProofToKeychain(kAccount, kProof));
}

TEST_F(ColocationProofKeychainStoreTest, WriteFailsWhenAddFails) {
  keychain().set_item_add_result(errSecMissingEntitlement);

  EXPECT_FALSE(WriteColocationProofToKeychain(kAccount, kProof));
}

TEST_F(ColocationProofKeychainStoreTest,
       WriteRejectsInvalidUtf8AccountWithoutTouchingExistingItems) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_FALSE(
      WriteColocationProofToKeychain(kInvalidUtf8Account, kNewerProof));

  EXPECT_EQ(keychain().items().size(), 1u);
  EXPECT_THAT(ReadProof(kAccount), Optional(ElementsAreArray(kProof)));
}

TEST_F(ColocationProofKeychainStoreTest,
       DeleteRejectsInvalidUtf8AccountWithoutDeletingExistingItems) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_FALSE(DeleteColocationProofFromKeychain(kInvalidUtf8Account));

  EXPECT_THAT(ReadProof(kAccount), Optional(ElementsAreArray(kProof)));
}

TEST_F(ColocationProofKeychainStoreTest, WriteUsesSharedAccessGroup) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_NSEQ(FindItem(kAccount)[CFToNSPtrCast(kSecAttrAccessGroup)],
              base::SysUTF8ToNSString(kLocalActuationKeychainAccessGroup));
}

TEST_F(ColocationProofKeychainStoreTest, WriteUsesDataProtectionKeychain) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_NSEQ(FindItem(kAccount)[CFToNSPtrCast(kSecUseDataProtectionKeychain)],
              @YES);
}

TEST_F(ColocationProofKeychainStoreTest, WriteDoesNotSyncToICloud) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_NSEQ(FindItem(kAccount)[CFToNSPtrCast(kSecAttrSynchronizable)], @NO);
}

TEST_F(ColocationProofKeychainStoreTest,
       WriteIsReadableAfterFirstUnlockOnThisDeviceOnly) {
  ASSERT_TRUE(WriteColocationProofToKeychain(kAccount, kProof));

  EXPECT_NSEQ(FindItem(kAccount)[CFToNSPtrCast(kSecAttrAccessible)],
              CFToNSPtrCast(kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly));
}

}  // namespace
}  // namespace browser_actuator
