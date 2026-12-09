// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/base32/base32.h"

#include <stdint.h>

#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/containers/span_rust.h"
#include "base/notreached.h"
#include "base/strings/string_view_rust.h"
#include "components/base32/base32.rs.h"

namespace base32 {

namespace {

rust::Base32EncodePolicy ToRustEncodePolicy(Base32EncodePolicy policy) {
  switch (policy) {
    case Base32EncodePolicy::INCLUDE_PADDING:
      return rust::Base32EncodePolicy::IncludePadding;
    case Base32EncodePolicy::OMIT_PADDING:
      return rust::Base32EncodePolicy::OmitPadding;
  }
  NOTREACHED();
}

}  // namespace

std::string Base32Encode(base::span<const uint8_t> input,
                         Base32EncodePolicy policy) {
  std::string ret;
  rust::base32_encode(base::SpanToRustSlice(input), ToRustEncodePolicy(policy),
                      ret);
  return ret;
}

std::vector<uint8_t> Base32Decode(std::string_view input) {
  std::vector<uint8_t> ret;
  if (!rust::base32_decode(base::StringViewToRustSlice(input), ret)) {
    return {};
  }
  return ret;
}

}  // namespace base32
