// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_FIDO_LARGE_BLOB_COMPRESSION_H_
#define DEVICE_FIDO_LARGE_BLOB_COMPRESSION_H_

#include <stdint.h>

#include <optional>
#include <vector>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"

namespace data_decoder {
class DataDecoder;
}

namespace device {

struct LargeBlob;

// TODO(https://crbug.com/465787215): Clean up these rollout wrappers:
// - When `kWebAuthnLargeBlobRustCompression` is removed, remove the
//   `*WithDataDecoder` helpers (and `DataDecoder::{Deflate,Inflate}` if no
//   other callers remain).
// - Once the `WebAuthentication.LargeBlob.{Deflate,Inflate}.*` rollout
//   histograms are retired, remove the `*Sync` helpers (and this file) so
//   callers use `compression::{Deflate,Inflate}` directly.

// Synchronously compresses `data` using raw DEFLATE via
// `//components/compression` and records WebAuthentication.LargeBlob.Deflate.*
// histograms. Callers should only invoke this when
// `kWebAuthnLargeBlobRustCompression` is enabled.
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<std::vector<uint8_t>> DeflateLargeBlobSync(
    base::span<const uint8_t> data);

// Synchronously decompresses `large_blob` using raw DEFLATE via
// `//components/compression` and records WebAuthentication.LargeBlob.Inflate.*
// histograms. `large_blob.original_size` must not exceed
// `kMaxLargeBlobReadSize`. Callers should only invoke this when
// `kWebAuthnLargeBlobRustCompression` is enabled.
COMPONENT_EXPORT(DEVICE_FIDO)
std::optional<std::vector<uint8_t>> InflateLargeBlobSync(
    const LargeBlob& large_blob);

// Asynchronously compresses `data` via `data_decoder` and records the same
// WebAuthentication.LargeBlob.Deflate.* histograms as `DeflateLargeBlobSync`.
// `callback` is not invoked if `data_decoder` is destroyed before completion.
COMPONENT_EXPORT(DEVICE_FIDO)
void DeflateLargeBlobWithDataDecoder(
    base::span<const uint8_t> data,
    data_decoder::DataDecoder& data_decoder,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)> callback);

// Asynchronously decompresses `large_blob` via `data_decoder` and records the
// same WebAuthentication.LargeBlob.Inflate.* histograms as
// `InflateLargeBlobSync`. `large_blob.original_size` must not exceed
// `kMaxLargeBlobReadSize`. `callback` is not invoked if `data_decoder` is
// destroyed before completion.
COMPONENT_EXPORT(DEVICE_FIDO)
void InflateLargeBlobWithDataDecoder(
    const LargeBlob& large_blob,
    data_decoder::DataDecoder& data_decoder,
    base::OnceCallback<void(std::optional<std::vector<uint8_t>>)> callback);

}  // namespace device

#endif  // DEVICE_FIDO_LARGE_BLOB_COMPRESSION_H_
