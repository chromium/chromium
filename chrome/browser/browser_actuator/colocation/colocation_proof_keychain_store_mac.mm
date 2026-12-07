// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_keychain_store_mac.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include "base/apple/bridging.h"
#include "base/apple/osstatus_logging.h"
#include "base/check.h"
#include "base/logging.h"
#include "base/strings/sys_string_conversions.h"
#include "base/threading/scoped_blocking_call.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "crypto/apple/keychain_v2.h"

using base::apple::CFToNSPtrCast;
using base::apple::NSToCFPtrCast;

namespace browser_actuator {

const char kColocationProofKeychainService[] =
    "com.google.common.gemini-chrome-local-actuation.colocation-proof";

namespace {

// Identifies the proof item stored under `account`, or returns nil if `account`
// is not valid UTF-8. Access groups are only enforced in the Data Protection
// Keychain, so every query opts into it.
NSMutableDictionary* ItemQuery(std::string_view account) {
  NSString* ns_account = base::SysUTF8ToNSString(account);
  if (!ns_account) {
    return nil;
  }
  return [NSMutableDictionary dictionaryWithDictionary:@{
    CFToNSPtrCast(kSecClass) : CFToNSPtrCast(kSecClassGenericPassword),
    CFToNSPtrCast(kSecAttrAccessGroup) :
        base::SysUTF8ToNSString(kLocalActuationKeychainAccessGroup),
    CFToNSPtrCast(kSecAttrService) :
        base::SysUTF8ToNSString(kColocationProofKeychainService),
    CFToNSPtrCast(kSecAttrAccount) : ns_account,
    CFToNSPtrCast(kSecUseDataProtectionKeychain) : @YES,
  }];
}

}  // namespace

bool WriteColocationProofToKeychain(std::string_view account,
                                    base::span<const uint8_t> proof) {
  CHECK(!account.empty());
  NSMutableDictionary* query = ItemQuery(account);
  if (!query) {
    DLOG(ERROR) << "Co-location proof account is not valid UTF-8";
    return false;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  crypto::apple::KeychainV2& keychain =
      crypto::apple::KeychainV2::GetInstance();
  NSData* data = [NSData dataWithBytes:proof.data() length:proof.size()];

  // Update in place if the item exists, so readers never observe a gap.
  NSDictionary* update = @{CFToNSPtrCast(kSecValueData) : data};
  OSStatus status =
      keychain.ItemUpdate(NSToCFPtrCast(query), NSToCFPtrCast(update));
  if (status == errSecSuccess) {
    return true;
  }
  if (status != errSecItemNotFound) {
    OSSTATUS_DLOG(ERROR, status) << "Updating co-location proof failed";
    return false;
  }

  [query addEntriesFromDictionary:@{
    CFToNSPtrCast(kSecAttrSynchronizable) : @NO,
    CFToNSPtrCast(kSecAttrAccessible) :
        CFToNSPtrCast(kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly),
    CFToNSPtrCast(kSecValueData) : data,
  }];
  status = keychain.ItemAdd(NSToCFPtrCast(query), /*result=*/nullptr);
  if (status != errSecSuccess) {
    OSSTATUS_DLOG(ERROR, status) << "Adding co-location proof failed";
    return false;
  }
  return true;
}

bool DeleteColocationProofFromKeychain(std::string_view account) {
  CHECK(!account.empty());
  NSMutableDictionary* query = ItemQuery(account);
  if (!query) {
    DLOG(ERROR) << "Co-location proof account is not valid UTF-8";
    return false;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  OSStatus status =
      crypto::apple::KeychainV2::GetInstance().ItemDelete(NSToCFPtrCast(query));
  if (status != errSecSuccess && status != errSecItemNotFound) {
    OSSTATUS_DLOG(ERROR, status) << "Deleting co-location proof failed";
    return false;
  }
  return true;
}

}  // namespace browser_actuator
