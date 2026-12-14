// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromecast/base/hash_util.h"

#include <limits.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <vector>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/logging.h"
#include "base/numerics/byte_conversions.h"
#include "base/stl_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "chromecast/base/legacy_app_id_mapper.h"
#include "chromecast/base/version.h"
#include "crypto/obsolete/sha1.h"

namespace chromecast {

std::array<uint8_t, crypto::obsolete::kSha1Size> Sha1ForHashUtil(
    std::string_view value) {
  return crypto::obsolete::Sha1::Hash(value);
}

namespace {

const size_t kAppIdV2StrLen = 8;

}  // namespace

uint64_t HashToUInt64(std::string_view value) {
  const std::array<uint8_t, crypto::obsolete::kSha1Size> sha1hash =
      Sha1ForHashUtil(value);
  return base::U64FromLittleEndian(
      base::span(sha1hash).first<sizeof(uint64_t)>());
}

uint32_t HashToUInt32(std::string_view value) {
  const std::array<uint8_t, crypto::obsolete::kSha1Size> sha1hash =
      Sha1ForHashUtil(value);
  return base::U32FromLittleEndian(
      base::span(sha1hash).first<sizeof(uint32_t)>());
}

uint64_t HashGUID64(std::string_view guid) {
  std::string hex;
  base::RemoveChars(guid, "-", &hex);
  uint64_t output = 0;
  if (hex.size() == 32u &&
      std::ranges::all_of(hex, [](char c) { return base::IsHexDigit(c); }) &&
      base::HexStringToUInt64(std::string_view(hex).substr(0, 16), &output)) {
    return output;
  }
  return 0;
}

uint32_t HashAppId32(std::string_view app_id) {
  uint32_t output;
  if (app_id.size() == kAppIdV2StrLen &&
      base::HexStringToUInt(app_id, &output)) {
    return output;
  }

  return MapLegacyAppId(app_id);
}

uint64_t HashCastBuildNumber64(std::string_view build_number) {
  uint64_t return_value = 0;
  std::vector<std::string_view> tokens = base::SplitStringPiece(
      build_number, ".", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  const size_t tsize = tokens.size();
  if (tsize < 1 || tsize > 4)
    return static_cast<uint64_t>(-1);

  int bits = 64 / tsize;
  // special case for 3-tuple to make hex look nicer.
  if (tsize == 3)
    bits = 16;

  for (size_t i = 0; i < tsize; ++i) {
    // special case for the last token of 3-tuple.
    if (tsize == 3 && i == 2)
      bits = 32;
    return_value <<= bits;
    unsigned value = 0;
    if (!base::StringToUint(tokens[i], &value))
      return static_cast<uint64_t>(-1);
    if (bits != 64)  // avoid overflow
      value &= (static_cast<uint64_t>(1) << bits) - 1;
    return_value |= value;
  }
  return return_value;
}

uint64_t HashSessionId64(std::string_view session_id) {
  return HashGUID64(session_id);
}

uint64_t HashSdkVersion64(std::string_view sdk_version) {
  if (sdk_version.empty())
    return 0;

  // Sdk version is usually in "X.Y.Z(.minor)" format.
  // Following code is a little bit relaxed to accept all sub-fields optional.
  uint64_t return_value = 0;
  std::vector<std::string_view> tokens = base::SplitStringPiece(
      sdk_version, ".", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  for (size_t i = 0; i < 4; ++i) {
    return_value <<= 16;
    if (tokens.size() > i) {
      unsigned value = 0;
      if (base::StringToUint(tokens[i], &value)) {
        return_value |= value & 0xFFFF;
      } else {
        LOG_IF(ERROR, !CAST_IS_DEBUG_BUILD())
            << "Sdk version " << sdk_version << " is not in correct format.";
        return static_cast<uint64_t>(-1);
      }
    }
  }
  return return_value;
}

uint32_t HashSocketId32(std::string_view socket_id) {
  uint32_t output;
  // socket id is usually just numerical.
  if (base::StringToUint(socket_id, &output)) {
    return output;
  } else {  // CastControlSocket and unittests.
    return HashToUInt32(socket_id);
  }
}

uint32_t HashConnectionId32(std::string_view connection_id) {
  return HashToUInt32(connection_id);
}

uint64_t HashAndroidBuildNumber64(std::string_view build_id) {
  if (build_id.length() == 0) {
    return static_cast<uint64_t>(-1);
  }

  uint64_t value = 0;
  for (const char& c : build_id.substr(0, sizeof(value) / sizeof(char))) {
    value <<= CHAR_BIT;
    value += c;
  }
  return value;
}

}  // namespace chromecast
