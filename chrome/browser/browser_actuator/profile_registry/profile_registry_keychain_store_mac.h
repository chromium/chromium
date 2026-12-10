// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_KEYCHAIN_STORE_MAC_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_KEYCHAIN_STORE_MAC_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace browser_actuator {

// `kSecAttrService` of every profile registry item. `kSecAttrAccount` is the
// profile's `GetLocalActuationProfileKey()`. Items live in
// `kLocalActuationKeychainAccessGroup` (local_actuation_names.h).
inline constexpr char kProfileRegistryKeychainService[] =
    "com.google.common.gemini-chrome-local-actuation.profile-registry";

// One registry item as read back from the Keychain.
struct ProfileRegistryKeychainItem {
  ProfileRegistryKeychainItem();
  ProfileRegistryKeychainItem(std::string key,
                              std::vector<uint8_t> entry_bytes);
  ProfileRegistryKeychainItem(const ProfileRegistryKeychainItem&);
  ProfileRegistryKeychainItem& operator=(const ProfileRegistryKeychainItem&);
  ProfileRegistryKeychainItem(ProfileRegistryKeychainItem&&) noexcept;
  ProfileRegistryKeychainItem& operator=(
      ProfileRegistryKeychainItem&&) noexcept;
  ~ProfileRegistryKeychainItem();

  friend bool operator==(const ProfileRegistryKeychainItem&,
                         const ProfileRegistryKeychainItem&) = default;

  // The item's `kSecAttrAccount`.
  std::string key;
  // The item's `kSecValueData`, unvalidated. Chrome writes a serialized
  // `google.protobuf.Any` wrapping a `ChromeProfileRegistryEntry`.
  std::vector<uint8_t> entry_bytes;
};

// Result of removing a profile registry item from the Keychain.
enum class ProfileRegistryKeychainDeleteResult {
  kDeleted,
  kNotFound,
  kFailed,
};

// Stores `entry_bytes` (a serialized `google.protobuf.Any`) as the registry
// entry for `key`, replacing any existing one. `key` must not be empty. The
// item stays on this device and is readable after first unlock. Returns false
// if `key` is not valid UTF-8 or the Keychain rejects the write.
//
// Blocks on Keychain I/O: call on a sequence that allows blocking.
bool WriteProfileRegistryEntryToKeychain(std::string_view key,
                                         base::span<const uint8_t> entry_bytes);

// Removes the registry entry for `key`, which must not be empty. Returns
// `kDeleted` if the item was removed, `kNotFound` if it did not exist, or
// `kFailed` if `key` is not valid UTF-8 or the Keychain rejects the delete.
//
// Blocks on Keychain I/O: call on a sequence that allows blocking.
ProfileRegistryKeychainDeleteResult DeleteProfileRegistryEntryFromKeychain(
    std::string_view key);

// Returns every registry item in no particular order, or `std::nullopt` if
// the Keychain query fails. The result includes items written by other Chrome
// channels and user data directories: before deleting, filter on the parsed
// entry's `bundle_id` and `mach_service_name`.
//
// Blocks on Keychain I/O: call on a sequence that allows blocking.
std::optional<std::vector<ProfileRegistryKeychainItem>>
ReadAllProfileRegistryEntriesFromKeychain();

// Returns the shared blocking sequence for profile registry Keychain I/O.
// Queued tasks block browser shutdown until they finish.
scoped_refptr<base::SequencedTaskRunner> GetProfileRegistryKeychainTaskRunner();

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_KEYCHAIN_STORE_MAC_H_
