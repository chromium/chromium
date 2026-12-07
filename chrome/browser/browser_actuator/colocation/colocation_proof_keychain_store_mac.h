// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_KEYCHAIN_STORE_MAC_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_KEYCHAIN_STORE_MAC_H_

#include <cstdint>
#include <string_view>

#include "base/containers/span.h"

namespace browser_actuator {

// `kSecAttrService` of every co-location proof item. `kSecAttrAccount`
// identifies the profile and is chosen by the caller. Items live in
// `kLocalActuationKeychainAccessGroup` (local_actuation_names.h).
extern const char kColocationProofKeychainService[];

// Stores `proof` (a serialized `google.protobuf.Any`) as the co-location proof
// under `account`, replacing any existing one. `account` must not be empty.
// The item never syncs to iCloud and stays readable after first unlock while
// Chrome is closed. Returns false if `account` is not valid UTF-8 or the
// Keychain rejects the write.
//
// Blocks on Keychain I/O: call on a sequence that allows blocking.
bool WriteColocationProofToKeychain(std::string_view account,
                                    base::span<const uint8_t> proof);

// Removes the co-location proof stored under `account`, which must not be
// empty. Returns true if the item was removed or didn't exist, or false if
// `account` is not valid UTF-8 or the Keychain rejects the delete.
//
// Blocks on Keychain I/O: call on a sequence that allows blocking.
bool DeleteColocationProofFromKeychain(std::string_view account);

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_COLOCATION_COLOCATION_PROOF_KEYCHAIN_STORE_MAC_H_
