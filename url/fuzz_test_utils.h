// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef URL_FUZZ_TEST_UTILS_H_
#define URL_FUZZ_TEST_UTILS_H_

// Shared scheme registration, invariant helpers, and FuzzTest domains for
// //url fuzz tests.

#include <stdint.h>

#include <string>

#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "url/url_util.h"

namespace url {

class Origin;
class SchemeHostPort;

// Asserts that `tuple` is valid and that it upholds its invariants.
void ExpectValidSchemeHostPortInvariants(const SchemeHostPort& tuple);

// Asserts that `origin` is non-opaque and that it upholds its invariants.
void ExpectNonOpaqueOriginInvariants(const Origin& origin);

// Asserts that `origin` is opaque and that it upholds its invariants.
void ExpectOpaqueOriginInvariants(const Origin& origin);

// Scopes the global scheme registry and registers a representative set of
// custom schemes covering the `SchemeType`s not already represented by built-in
// schemes (such as `http`/`https`, which use
// `SCHEME_WITH_HOST_PORT_AND_USER_INFORMATION`), plus local and no-access
// combinations used in Chromium.
class ScopedFuzzTestSchemes {
 public:
  ScopedFuzzTestSchemes();
  ScopedFuzzTestSchemes(const ScopedFuzzTestSchemes&) = delete;
  ScopedFuzzTestSchemes& operator=(const ScopedFuzzTestSchemes&) = delete;
  ~ScopedFuzzTestSchemes();

 private:
  ScopedSchemeRegistryForTests scoped_registry_;
};

// Returns a FuzzTest domain of URL schemes biased toward built-in schemes and
// those registered by `ScopedFuzzTestSchemes`.
fuzztest::Domain<std::string> FuzzSchemeDomain();

// Returns a FuzzTest domain of host strings biased toward canonical and
// edge-case host forms (IPv4, IPv6, IDN, percent-encoding, and delimiters).
fuzztest::Domain<std::string> FuzzHostDomain();

// Returns a FuzzTest domain of ports biased toward common default and boundary
// values.
fuzztest::Domain<uint16_t> FuzzPortDomain();

// Returns a FuzzTest domain of URL strings with a dictionary covering built-in
// schemes, schemes registered by `ScopedFuzzTestSchemes`, and common URL
// tokens.
fuzztest::Domain<std::string> FuzzUrlDomain();

}  // namespace url

#endif  // URL_FUZZ_TEST_UTILS_H_
