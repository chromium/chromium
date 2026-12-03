// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/base64.h"

#include <stddef.h>

#include <string_view>
#include <utility>

#include "base/base64_rust_shim.rs.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/span_rust.h"
#include "base/features.h"
#include "base/numerics/checked_math.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "third_party/modp_b64/modp_b64.h"
#include "third_party/rust/cxx/v1/cxx.h"

namespace base {

namespace {

ModpDecodePolicy GetModpPolicy(Base64DecodePolicy policy) {
  switch (policy) {
    case Base64DecodePolicy::kStrict:
      return ModpDecodePolicy::kStrict;
    case Base64DecodePolicy::kForgiving:
      return ModpDecodePolicy::kForgiving;
  }
}

void Base64EncodeAppendModpB64(span<const uint8_t> input, std::string* output) {
  // Ensure `modp_b64_encode_data_len` will not overflow.
  CHECK_LE(input.size(), MODP_B64_MAX_INPUT_LEN);

  size_t encode_data_len = modp_b64_encode_data_len(input.size());

  const size_t after_size =
      CheckAdd(encode_data_len, output->size()).ValueOrDie();
  output->resize(after_size);

  span<const char> read = as_chars(input);
  span<char> write = span(*output).last(encode_data_len);

  const size_t written_size = modp_b64_encode_data(
      write.data(),  // This must point to `encode_data_len` many chars.
      read.data(), read.size());
  // If this failed, it would indicate modp_b64_encode_data() wrote OOB or left
  // bytes uninitialized. It's possible for this to be elided by the compiler,
  // since writing OOB is UB.
  CHECK_EQ(written_size, write.size());
}

void Base64EncodeAppendBase64Simd(span<const uint8_t> input,
                                  std::string* output) {
  // Ensure `modp_b64_encode_data_len` will not overflow.
  // For now, use this with Rust base64 as well for consistency.
  CHECK_LE(input.size(), MODP_B64_MAX_INPUT_LEN);

  size_t encode_data_len = internal::base64_simd_encoded_length(input.size());

  const size_t after_size =
      CheckAdd(encode_data_len, output->size()).ValueOrDie();
  output->resize(after_size);

  span<uint8_t> write = as_writable_bytes(span(*output).last(encode_data_len));

  const size_t written_size = internal::base64_simd_encode(
      SpanToRustSlice(input), rust::Slice<uint8_t>(write));
  CHECK_EQ(written_size, write.size());
}

bool Base64DecodeModpB64(std::string_view input,
                         std::string* output,
                         Base64DecodePolicy policy) {
  std::string decode_buf;
  decode_buf.resize(modp_b64_decode_len(input.size()));

  // Does not NUL-terminate result since result is binary data!
  size_t written_size = modp_b64_decode(decode_buf.data(), input.data(),
                                        input.size(), GetModpPolicy(policy));

  // Forgiving mode requires whitespace to be stripped prior to decoding.
  // We don't do that in the above code to ensure that the "happy path" of
  // input without whitespace is as fast as possible. Since whitespace in input
  // will always cause `modp_b64_decode` to fail, just handle whitespace
  // stripping on failure. This is not much slower than just scanning for
  // whitespace first, even for input with whitespace.
  if (written_size == MODP_B64_ERROR &&
      policy == Base64DecodePolicy::kForgiving) {
    // We could use `output` here to avoid an allocation when decoding is done
    // in-place, but it violates the API contract that `output` is only modified
    // on success.
    std::string input_without_whitespace;
    RemoveChars(input, base::as_string_view(kInfraAsciiWhitespace),
                &input_without_whitespace);
    // This means that the required size to decode is at most what was needed
    // above, which means `decode_buf` will fit the decoded bytes at its current
    // size and we don't need to call `modp_b64_decode_len()` again.
    CHECK_LE(input_without_whitespace.size(), input.size());
    written_size =
        modp_b64_decode(decode_buf.data(), input_without_whitespace.data(),
                        input_without_whitespace.size(), GetModpPolicy(policy));
  }

  if (written_size == MODP_B64_ERROR) {
    return false;
  }

  // If this failed it would indicate we wrote OOB. It's possible for this to be
  // elided by the compiler, since writing OOB is UB.
  CHECK_LE(written_size, decode_buf.size());

  // Shrinks the buffer and makes it NUL-terminated.
  decode_buf.resize(written_size);
  *output = std::move(decode_buf);
  return true;
}

bool Base64DecodeBase64Simd(std::string_view input,
                            std::string* output,
                            Base64DecodePolicy policy) {
  const bool strict = policy == Base64DecodePolicy::kStrict;
  std::string decode_buf;
  decode_buf.resize(internal::base64_simd_decoded_len_estimate(input.size()));

  span<uint8_t> write = as_writable_byte_span(decode_buf);
  rust::Slice<uint8_t> write_slice(write);
  internal::Base64DecodeResult result = internal::base64_simd_decode(
      SpanToRustSlice(as_byte_span(input)), write_slice, strict);

  // Forgiving mode requires whitespace to be stripped prior to decoding. That
  // is skipped above to keep the "happy path" of input without whitespace as
  // fast as possible. Since whitespace in `input` will always cause
  // `base64_simd_decode` to fail, strip whitespace on failure instead. This is
  // not much slower than scanning for whitespace first, even for input with
  // whitespace.
  if (!result.ok && policy == Base64DecodePolicy::kForgiving) {
    // Using `output` here could avoid an allocation when decoding is done
    // in-place, but doing so violates the API contract that `output` is only
    // modified on success.
    std::string input_without_whitespace;
    RemoveChars(input, as_string_view(kInfraAsciiWhitespace),
                &input_without_whitespace);
    // The required decoded size is at most what was computed above, so
    // `decode_buf` fits the decoded bytes at its current size without calling
    // base64_simd_decoded_len_estimate() again.
    CHECK_LE(input_without_whitespace.size(), input.size());
    result = internal::base64_simd_decode(
        SpanToRustSlice(as_byte_span(input_without_whitespace)), write_slice,
        strict);
  }

  if (!result.ok) {
    return false;
  }

  CHECK_LE(result.written, decode_buf.size());

  // Shrinks the buffer and makes it NUL-terminated.
  decode_buf.resize(result.written);
  *output = std::move(decode_buf);
  return true;
}

std::optional<std::vector<uint8_t>> Base64DecodeModpB64(
    std::string_view input) {
  std::vector<uint8_t> write_buf(modp_b64_decode_len(input.size()));
  span<char> write = base::as_writable_chars(base::span(write_buf));

  size_t written_size =
      modp_b64_decode(write.data(), input.data(), input.size());
  if (written_size == MODP_B64_ERROR) {
    return std::nullopt;
  }

  // If this failed it would indicate we wrote OOB. It's possible for this to be
  // elided by the compiler, since writing OOB is UB.
  CHECK_LE(written_size, write.size());

  write_buf.resize(written_size);
  return write_buf;
}

std::optional<std::vector<uint8_t>> Base64DecodeBase64Simd(
    std::string_view input) {
  std::vector<uint8_t> write_buf(
      internal::base64_simd_decoded_len_estimate(input.size()));
  const internal::Base64DecodeResult result = internal::base64_simd_decode(
      SpanToRustSlice(as_byte_span(input)), rust::Slice<uint8_t>(write_buf),
      /*strict=*/true);
  if (!result.ok) {
    return std::nullopt;
  }

  CHECK_LE(result.written, write_buf.size());

  write_buf.resize(result.written);
  return write_buf;
}

}  // namespace

std::string Base64Encode(span<const uint8_t> input) {
  std::string output;
  Base64EncodeAppend(input, &output);
  return output;
}

void Base64EncodeAppend(span<const uint8_t> input, std::string* output) {
  if (FeatureList::IsEnabled(features::kBase64SimdBase64Encode)) {
    Base64EncodeAppendBase64Simd(input, output);
    return;
  }

  Base64EncodeAppendModpB64(input, output);
}

void Base64EncodeAppendModpB64ForTesting(span<const uint8_t> input,
                                         std::string* output) {
  Base64EncodeAppendModpB64(input, output);
}

void Base64EncodeAppendBase64SimdForTesting(span<const uint8_t> input,
                                            std::string* output) {
  Base64EncodeAppendBase64Simd(input, output);
}

std::string Base64Encode(std::string_view input) {
  return Base64Encode(as_byte_span(input));
}

BASE_EXPORT std::string Base64EncodeEarlyStartup(span<const uint8_t> input) {
  std::string output;
  Base64EncodeAppendModpB64(input, &output);
  return output;
}

bool Base64Decode(std::string_view input,
                  std::string* output,
                  Base64DecodePolicy policy) {
  if (FeatureList::IsEnabled(features::kBase64SimdBase64Decode)) {
    return Base64DecodeBase64Simd(input, output, policy);
  }

  return Base64DecodeModpB64(input, output, policy);
}

bool Base64DecodeModpB64ForTesting(std::string_view input,
                                   std::string* output,
                                   Base64DecodePolicy policy) {
  return Base64DecodeModpB64(input, output, policy);
}

bool Base64DecodeBase64SimdForTesting(std::string_view input,
                                      std::string* output,
                                      Base64DecodePolicy policy) {
  return Base64DecodeBase64Simd(input, output, policy);
}

std::optional<std::vector<uint8_t>> Base64Decode(std::string_view input) {
  if (FeatureList::IsEnabled(features::kBase64SimdBase64Decode)) {
    return Base64DecodeBase64Simd(input);
  }

  return Base64DecodeModpB64(input);
}

std::optional<std::vector<uint8_t>> Base64DecodeEarlyStartup(
    std::string_view input) {
  return Base64DecodeModpB64(input);
}

}  // namespace base
