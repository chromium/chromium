// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_TAB_CONTEXT_BUILD_CONTAINER_ACCESS_TOKEN_H_
#define COMPONENTS_SYNC_TAB_CONTEXT_BUILD_CONTAINER_ACCESS_TOKEN_H_

#include <string>

#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/ephemeral_key_fetcher.h"

class GaiaId;

namespace crypto::tink {
class KeysetHandle;
}  // namespace crypto::tink

namespace sync_tab_context {

// Builds a serialized `sync_pb::TabContextContainerAccessToken` by encrypting a
// `Payload` containing `container_key_set`, `gaia_id`, and `container_id` with
// `ephemeral_key_result.ephemeral_key`. `container_key_set` must be a valid
// keyset, `gaia_id` must be non-empty, `container_id` must be valid, and
// `ephemeral_key_result.ephemeral_key` must be non-null.
std::string BuildContainerAccessToken(
    const crypto::tink::KeysetHandle& container_key_set,
    const GaiaId& gaia_id,
    const ContainerId& container_id,
    EphemeralKeyFetcher::Result ephemeral_key_result);

}  // namespace sync_tab_context

#endif  // COMPONENTS_SYNC_TAB_CONTEXT_BUILD_CONTAINER_ACCESS_TOKEN_H_
