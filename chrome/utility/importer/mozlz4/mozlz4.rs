// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Decoder for the mozlz4 files in which Firefox keeps some of its profile
//! data, such as its search engines in `search.json.mozlz4`.

#![forbid(unsafe_code)]

/// The magic number that a mozlz4 file starts with.
const MAGIC: &[u8; 8] = b"mozLz40\0";

/// Decompresses a mozlz4 file: the magic number, the decompressed size as a
/// little-endian `u32`, and a single LZ4 block holding the data. Returns
/// `None` if `input` isn't valid, or decompresses to more than `max_size`
/// bytes.
pub fn decompress(input: &[u8], max_size: usize) -> Option<Vec<u8>> {
    let input = input.strip_prefix(MAGIC)?;
    let (size, block) = input.split_first_chunk::<4>()?;
    let size = usize::try_from(u32::from_le_bytes(*size)).ok()?;
    if size > max_size {
        return None;
    }
    // Like Firefox, ignore whatever follows the header when the size is 0,
    // even if it isn't a valid LZ4 block. Firefox writes no block at all for
    // empty data, which isn't a valid LZ4 block either.
    if size == 0 {
        return Some(Vec::new());
    }
    // Fails if the block holds more than `size` bytes, but not if it holds
    // fewer.
    let decompressed = lz4_flex::block::decompress(block, size).ok()?;
    (decompressed.len() == size).then_some(decompressed)
}
