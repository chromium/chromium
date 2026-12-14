// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_CERT_PRELOADED_STRONG_KEYS_SOURCE_H_
#define NET_CERT_PRELOADED_STRONG_KEYS_SOURCE_H_

// Note that this include list also includes all the headers for types used in
// the generated output of preloaded_strong_keys_static.template.

#include <string_view>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/map_util.h"
#include "base/memory/raw_ptr_exclusion.h"

namespace net {

// Abstraction over the compiled-in preloaded strong public key list, populated
// from generated static data headers (see
// preloaded_strong_keys_static.template).
struct PreloadedStrongKeysSource {
  struct Entry {
    bool include_subdomains;
  };

  // Looks up `hostname` (already normalized to lowercase without a trailing
  // dot) in the preloaded list and returns a pointer to its static `Entry`, or
  // `nullptr` if `hostname` is not present.
  // RAW_PTR_EXCLUSION: find_host always points to static data.
  RAW_PTR_EXCLUSION const Entry* (*const find_host)(std::string_view hostname);
};

}  // namespace net

#endif  // NET_CERT_PRELOADED_STRONG_KEYS_SOURCE_H_
