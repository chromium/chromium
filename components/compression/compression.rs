// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#![forbid(unsafe_code)]

use flate2::bufread::{DeflateDecoder, DeflateEncoder};
use flate2::Compression;
use std::io::Read;

pub fn deflate(input: &[u8]) -> Option<Vec<u8>> {
    let mut output = Vec::new();
    DeflateEncoder::new(input, Compression::default()).read_to_end(&mut output).ok()?;
    Some(output)
}

pub fn inflate(input: &[u8], max_uncompressed_size: usize) -> Option<Vec<u8>> {
    let mut decoder = DeflateDecoder::new(input);
    let mut output = Vec::new();
    let limit = u64::try_from(max_uncompressed_size).unwrap_or(u64::MAX);
    let mut limited = decoder.by_ref().take(limit);
    limited.read_to_end(&mut output).ok()?;
    if limited.limit() == 0 {
        // `take` stopped at `limit`; verify the stream has actually reached
        // EOF.
        let mut extra = [0u8; 1];
        if decoder.read(&mut extra).ok()? != 0 {
            return None;
        }
    }
    if !decoder.into_inner().is_empty() {
        return None;
    }
    Some(output)
}
