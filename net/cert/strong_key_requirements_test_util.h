// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_STRONG_KEY_REQUIREMENTS_TEST_UTIL_H_
#define NET_CERT_STRONG_KEY_REQUIREMENTS_TEST_UTIL_H_

#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"

namespace net {

class X509Certificate;

// Sets the global preloaded strong keys source to the unittest default while
// alive, and restores the production source and normal build-timeliness check
// on destruction.
//
// When `always_timely_for_testing` is true (the default), the build-timeliness
// check is bypassed so tests do not fail on old builds. Pass false in tests
// that specifically exercise staleness behavior.
//
// Lifetime / threading: the global override may be read concurrently on worker
// threads (e.g., during certificate verification), which copy the atomic
// pointer and continue dereferencing it for the duration of the lookup. This
// scoper should be constructed before starting verifications that depend on it,
// must outlive all in-progress verifications, and must not be nested.
class ScopedPreloadedStrongKeysSource {
 public:
  explicit ScopedPreloadedStrongKeysSource(
      bool always_timely_for_testing = true);

  ScopedPreloadedStrongKeysSource(const ScopedPreloadedStrongKeysSource&) =
      delete;
  ScopedPreloadedStrongKeysSource& operator=(
      const ScopedPreloadedStrongKeysSource&) = delete;

  ~ScopedPreloadedStrongKeysSource();
};

// Returns a certificate chain (leaf valid for `dns_names`, intermediate, root)
// where every certificate has an ECDSA P-384 key, satisfying the strong public
// key requirement.
scoped_refptr<X509Certificate> CreateStrongKeyCertChainForTesting(
    const std::vector<std::string>& dns_names);

// Returns a certificate chain (leaf valid for `dns_names`, intermediate, root)
// where every certificate has an ECDSA P-256 key, failing the strong public key
// requirement.
scoped_refptr<X509Certificate> CreateWeakKeyCertChainForTesting(
    const std::vector<std::string>& dns_names);

}  // namespace net

#endif  // NET_CERT_STRONG_KEY_REQUIREMENTS_TEST_UTIL_H_
