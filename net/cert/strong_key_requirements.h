// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_STRONG_KEY_REQUIREMENTS_H_
#define NET_CERT_STRONG_KEY_REQUIREMENTS_H_

#include <string_view>

#include "base/time/time.h"
#include "net/base/net_export.h"
#include "third_party/boringssl/src/include/openssl/base.h"

namespace net {

struct PreloadedStrongKeysSource;
class X509Certificate;

// Returns true if `public_key` satisfies the strong public key requirement:
//   * ECDSA on P-384 or P-521,
//   * RSA with a modulus of at least 3072 bits, or
//   * ML-DSA-44, ML-DSA-65, or ML-DSA-87.
// Returns false for null keys and all other key types/sizes.
NET_EXPORT bool IsStrongPublicKey(const EVP_PKEY* public_key);

// Returns true if every certificate in `chain` (leaf and all intermediates /
// root carried by `chain`) has a public key that satisfies
// IsStrongPublicKey().
NET_EXPORT bool HasOnlyStrongPublicKeys(const X509Certificate& chain);

// Returns true if `host` is covered by an entry in the preloaded strong public
// key list and the build is still timely at `current_time`.
NET_EXPORT bool RequiresStrongKey(std::string_view host,
                                  base::Time current_time);

// Returns false iff `host` requires strong keys at `current_time` (see
// RequiresStrongKey()) and `cert_chain` is null or fails
// HasOnlyStrongPublicKeys().
NET_EXPORT bool CheckStrongKeyRequirement(std::string_view host,
                                          const X509Certificate* cert_chain,
                                          base::Time current_time);

// Do not call this directly in tests; use ScopedPreloadedStrongKeysSource
// instead.
//
// Overrides the preloaded strong keys data source and build-timeliness check
// for testing. Pass `nullptr` for `source` to restore the compiled-in default.
//
// `source` is stored in a global atomic pointer and may be read concurrently
// on worker threads (e.g., during certificate verification), which grab a copy
// of the pointer and continue accessing it for the duration of the lookup. Any
// non-null `source` must remain alive (and overrides should not be cleared)
// until all in-progress verifications and lookups have finished.
NET_EXPORT_PRIVATE void SetPreloadedStrongKeysSourceForTesting(
    const PreloadedStrongKeysSource* source,
    bool always_timely_for_testing);

}  // namespace net

#endif  // NET_CERT_STRONG_KEY_REQUIREMENTS_H_
