// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_keychain_store_mac.h"

#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include <optional>
#include <utility>
#include <vector>

#include "base/apple/bridging.h"
#include "base/apple/foundation_util.h"
#include "base/apple/osstatus_logging.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/logging.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/lazy_thread_pool_task_runner.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/threading/scoped_blocking_call.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "crypto/apple/keychain_v2.h"

using base::apple::CFToNSPtrCast;
using base::apple::NSToCFPtrCast;

namespace browser_actuator {

namespace {

// Returns the attributes common to every registry query and item.
NSMutableDictionary* BaseQuery() {
  return [@{
    CFToNSPtrCast(kSecClass) : CFToNSPtrCast(kSecClassGenericPassword),
    CFToNSPtrCast(kSecAttrAccessGroup) :
        base::SysUTF8ToNSString(kLocalActuationKeychainAccessGroup),
    CFToNSPtrCast(kSecAttrService) :
        base::SysUTF8ToNSString(kProfileRegistryKeychainService),
    // Only the Data Protection keychain enforces access groups.
    CFToNSPtrCast(kSecUseDataProtectionKeychain) : @YES,
  } mutableCopy];
}

// Returns a query that matches the registry item for `key`, or nil if `key`
// is not valid UTF-8.
NSMutableDictionary* ItemQuery(std::string_view key) {
  NSString* ns_key = base::SysUTF8ToNSString(key);
  if (!ns_key) {
    return nil;
  }
  NSMutableDictionary* query = BaseQuery();
  query[CFToNSPtrCast(kSecAttrAccount)] = ns_key;
  return query;
}

// One sequence for all profile registry Keychain operations. Queued tasks
// outlive the caller that posted them, so separate sequences could reorder
// writes and deletes.
base::LazyThreadPoolSequencedTaskRunner g_keychain_task_runner =
    LAZY_THREAD_POOL_SEQUENCED_TASK_RUNNER_INITIALIZER(
        base::TaskTraits({base::MayBlock(), base::TaskPriority::BEST_EFFORT,
                          base::TaskShutdownBehavior::BLOCK_SHUTDOWN}));

}  // namespace

ProfileRegistryKeychainItem::ProfileRegistryKeychainItem() = default;
ProfileRegistryKeychainItem::ProfileRegistryKeychainItem(
    std::string key,
    std::vector<uint8_t> entry_bytes)
    : key(std::move(key)), entry_bytes(std::move(entry_bytes)) {}
ProfileRegistryKeychainItem::ProfileRegistryKeychainItem(
    const ProfileRegistryKeychainItem&) = default;
ProfileRegistryKeychainItem& ProfileRegistryKeychainItem::operator=(
    const ProfileRegistryKeychainItem&) = default;
ProfileRegistryKeychainItem::ProfileRegistryKeychainItem(
    ProfileRegistryKeychainItem&&) noexcept = default;
ProfileRegistryKeychainItem& ProfileRegistryKeychainItem::operator=(
    ProfileRegistryKeychainItem&&) noexcept = default;
ProfileRegistryKeychainItem::~ProfileRegistryKeychainItem() = default;

bool WriteProfileRegistryEntryToKeychain(
    std::string_view key,
    base::span<const uint8_t> entry_bytes) {
  CHECK(!key.empty());
  NSMutableDictionary* query = ItemQuery(key);
  if (!query) {
    DLOG(ERROR) << "Profile registry key is not valid UTF-8";
    return false;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  crypto::apple::KeychainV2& keychain =
      crypto::apple::KeychainV2::GetInstance();
  NSData* data = [NSData dataWithBytes:entry_bytes.data()
                                length:entry_bytes.size()];

  // Update in place if the item exists, so readers never observe a gap.
  NSDictionary* update = @{CFToNSPtrCast(kSecValueData) : data};
  OSStatus status =
      keychain.ItemUpdate(NSToCFPtrCast(query), NSToCFPtrCast(update));
  if (status == errSecSuccess) {
    RecordProfileRegistryKeychainWriteStatus(status);
    return true;
  }
  if (status != errSecItemNotFound) {
    RecordProfileRegistryKeychainWriteStatus(status);
    OSSTATUS_DLOG(ERROR, status) << "Updating profile registry entry failed";
    return false;
  }

  [query addEntriesFromDictionary:@{
    CFToNSPtrCast(kSecAttrSynchronizable) : @NO,
    CFToNSPtrCast(kSecAttrAccessible) :
        CFToNSPtrCast(kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly),
    CFToNSPtrCast(kSecValueData) : data,
  }];
  status = keychain.ItemAdd(NSToCFPtrCast(query), /*result=*/nullptr);
  RecordProfileRegistryKeychainWriteStatus(status);
  if (status != errSecSuccess) {
    OSSTATUS_DLOG(ERROR, status) << "Adding profile registry entry failed";
    return false;
  }
  return true;
}

ProfileRegistryKeychainDeleteResult DeleteProfileRegistryEntryFromKeychain(
    std::string_view key) {
  CHECK(!key.empty());
  NSMutableDictionary* query = ItemQuery(key);
  if (!query) {
    DLOG(ERROR) << "Profile registry key is not valid UTF-8";
    return ProfileRegistryKeychainDeleteResult::kFailed;
  }
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  OSStatus status =
      crypto::apple::KeychainV2::GetInstance().ItemDelete(NSToCFPtrCast(query));
  RecordProfileRegistryKeychainDeleteStatus(status);
  if (status == errSecSuccess) {
    return ProfileRegistryKeychainDeleteResult::kDeleted;
  }
  if (status == errSecItemNotFound) {
    return ProfileRegistryKeychainDeleteResult::kNotFound;
  }
  OSSTATUS_DLOG(ERROR, status) << "Deleting profile registry entry failed";
  return ProfileRegistryKeychainDeleteResult::kFailed;
}

std::optional<std::vector<ProfileRegistryKeychainItem>>
ReadAllProfileRegistryEntriesFromKeychain() {
  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  NSMutableDictionary* query = BaseQuery();
  [query addEntriesFromDictionary:@{
    CFToNSPtrCast(kSecMatchLimit) : CFToNSPtrCast(kSecMatchLimitAll),
    CFToNSPtrCast(kSecReturnAttributes) : @YES,
    CFToNSPtrCast(kSecReturnData) : @YES,
  }];

  base::apple::ScopedCFTypeRef<CFTypeRef> result;
  OSStatus status = crypto::apple::KeychainV2::GetInstance().ItemCopyMatching(
      NSToCFPtrCast(query), result.InitializeInto());
  RecordProfileRegistryKeychainReadAllStatus(status);
  if (status == errSecItemNotFound) {
    return std::vector<ProfileRegistryKeychainItem>{};
  }
  if (status != errSecSuccess) {
    OSSTATUS_DLOG(ERROR, status) << "Listing profile registry entries failed";
    return std::nullopt;
  }

  std::vector<ProfileRegistryKeychainItem> items;
  CFArrayRef array = base::apple::CFCast<CFArrayRef>(result.get());
  if (!array) {
    return items;
  }
  for (CFIndex i = 0; i < CFArrayGetCount(array); ++i) {
    CFDictionaryRef item =
        base::apple::CFCast<CFDictionaryRef>(CFArrayGetValueAtIndex(array, i));
    if (!item) {
      continue;
    }
    CFStringRef account =
        base::apple::GetValueFromDictionary<CFStringRef>(item, kSecAttrAccount);
    CFDataRef data =
        base::apple::GetValueFromDictionary<CFDataRef>(item, kSecValueData);
    if (!account || !data) {
      continue;
    }
    items.emplace_back(base::SysCFStringRefToUTF8(account),
                       base::ToVector(base::apple::CFDataToSpan(data)));
  }
  return items;
}

scoped_refptr<base::SequencedTaskRunner>
GetProfileRegistryKeychainTaskRunner() {
  return g_keychain_task_runner.Get();
}

}  // namespace browser_actuator
