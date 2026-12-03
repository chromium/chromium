// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use base64::engine::general_purpose::{GeneralPurposeConfig, NO_PAD, PAD};
use base64::Engine as _;

#[cxx::bridge(namespace = "base::internal")]
mod ffi {
    struct Base64DecodeResult {
        ok: bool,
        written: usize,
    }

    extern "Rust" {
        fn base64_simd_encoded_length(length: usize) -> usize;
        fn base64_simd_encode(input: &[u8], output: &mut [u8]) -> usize;
        fn base64_simd_decoded_len_estimate(length: usize) -> usize;
        fn base64_simd_decode(input: &[u8], output: &mut [u8], strict: bool) -> Base64DecodeResult;
    }
}

const CANONICAL_CONFIG: GeneralPurposeConfig = PAD.with_decode_allow_trailing_bits(true);
const NO_PAD_CONFIG: GeneralPurposeConfig = NO_PAD.with_decode_allow_trailing_bits(true);

#[cfg(any(target_arch = "x86_64", all(target_arch = "aarch64", target_feature = "neon")))]
fn canonical_engine() -> &'static base64::engine::Simd {
    use base64::engine::Simd;
    use std::sync::LazyLock;

    static ENGINE: LazyLock<Simd> = LazyLock::new(|| Simd::standard(CANONICAL_CONFIG));
    &ENGINE
}

#[cfg(not(any(target_arch = "x86_64", all(target_arch = "aarch64", target_feature = "neon"))))]
fn canonical_engine() -> &'static base64::engine::GeneralPurpose {
    use base64::alphabet::STANDARD;
    use base64::engine::GeneralPurpose;

    static ENGINE: GeneralPurpose = GeneralPurpose::new(&STANDARD, CANONICAL_CONFIG);
    &ENGINE
}

#[cfg(any(target_arch = "x86_64", all(target_arch = "aarch64", target_feature = "neon")))]
fn no_pad_engine() -> &'static base64::engine::Simd {
    use base64::engine::Simd;
    use std::sync::LazyLock;

    static ENGINE: LazyLock<Simd> = LazyLock::new(|| Simd::standard(NO_PAD_CONFIG));
    &ENGINE
}

#[cfg(not(any(target_arch = "x86_64", all(target_arch = "aarch64", target_feature = "neon"))))]
fn no_pad_engine() -> &'static base64::engine::GeneralPurpose {
    use base64::alphabet::STANDARD;
    use base64::engine::GeneralPurpose;

    static ENGINE: GeneralPurpose = GeneralPurpose::new(&STANDARD, NO_PAD_CONFIG);
    &ENGINE
}

fn base64_simd_encoded_length(length: usize) -> usize {
    base64::encoded_len(length, /* padding= */ true).unwrap()
}

fn base64_simd_encode(input: &[u8], output: &mut [u8]) -> usize {
    canonical_engine().encode_slice(input, output).unwrap()
}

fn base64_simd_decoded_len_estimate(length: usize) -> usize {
    base64::decoded_len_estimate(length)
}

fn base64_simd_decode(input: &[u8], output: &mut [u8], strict: bool) -> ffi::Base64DecodeResult {
    // For `kForgiving` (WHATWG forgiving-base64), padding is only allowed when
    // `input.len()` is a multiple of 4; otherwise no padding characters are
    // permitted. `kStrict` always requires canonical padding.
    let result = if strict || input.len().is_multiple_of(4) {
        canonical_engine().decode_slice_unchecked(input, output)
    } else {
        no_pad_engine().decode_slice_unchecked(input, output)
    };
    match result {
        Ok(written) => ffi::Base64DecodeResult { ok: true, written },
        Err(_) => ffi::Base64DecodeResult { ok: false, written: 0 },
    }
}
