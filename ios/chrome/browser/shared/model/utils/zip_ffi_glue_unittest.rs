// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

chromium::import! {
    "//ios/chrome/browser/shared/model/utils:zip_ffi_glue";
}

use rust_gtest_interop::prelude::*;
use std::io::{Cursor, Write};
use zip::write::SimpleFileOptions;
use zip::CompressionMethod::{Deflated, Stored};
use zip::{CompressionMethod, ZipWriter};
use zip_ffi_glue::{limits_for_max_bytes, unzip_bytes, UnzipError, UnzipLimits};

const LIMITS: UnzipLimits = UnzipLimits {
    max_archive_bytes: 64 * 1024,
    max_total_uncompressed_bytes: 1024,
    max_file_count: 3,
    max_archive_entries: 6,
};

fn build_zip(entries: &[(&str, &[u8])], method: CompressionMethod) -> Vec<u8> {
    let mut cur = Cursor::new(Vec::new());
    let opts = SimpleFileOptions::default().compression_method(method);
    let mut w = ZipWriter::new(&mut cur);
    for &(name, bytes) in entries {
        if name.ends_with('/') {
            w.add_directory(name, opts).unwrap();
        } else {
            w.start_file(name, opts).unwrap();
            w.write_all(bytes).unwrap();
        }
    }
    w.finish().unwrap();
    cur.into_inner()
}

fn limit_err(zip: &[u8], limits: &UnzipLimits) -> bool {
    matches!(unzip_bytes(zip, limits), Err(UnzipError::LimitExceeded(_)))
}

// Tests that `unzip_bytes()` extracts all file entries while skipping
// directories when total inflated bytes and file count match `LIMITS` exactly.
#[gtest(ZipFfiGlueTest, ExtractsValidArchiveAtExactLimits)]
fn test() {
    let (a, b) = (vec![b'a'; 512], vec![b'b'; 512]);
    let zip = build_zip(&[("d/", b""), ("a", &a), ("b", &b), ("c", b"")], Deflated);
    expect_eq!(unzip_bytes(&zip, &LIMITS).unwrap(), vec![a, b, Vec::new()]);
}

// Tests that `unzip_bytes()` rejects over-limit inflated entries, mismatched
// declared entry sizes, cumulative size/file/entry count caps, oversized
// archive inputs, malformed archives, and CRC32 payload mismatches with the
// expected `UnzipError` variants.
#[gtest(ZipFfiGlueTest, RejectsOverLimitEntriesCountCapsAndCorruptInput)]
fn test() {
    let zip = build_zip(&[("b", &vec![0u8; 64 * 1024])], Deflated);
    expect_lt!(zip.len(), LIMITS.max_archive_bytes);
    expect_true!(limit_err(&zip, &LIMITS));

    // Set declared uncompressed_size to 16 while stream inflates to 4096.
    let mut mismatched = build_zip(&[("s", &vec![0u8; 4096])], Deflated);
    for (sig, off) in [(b"PK\x03\x04", 22), (b"PK\x01\x02", 24)] {
        let pos = mismatched.windows(4).position(|w| w == sig).unwrap();
        mismatched[pos + off..pos + off + 4].copy_from_slice(&16u32.to_le_bytes());
    }
    let big = UnzipLimits { max_total_uncompressed_bytes: 8192, ..LIMITS };
    expect_true!(limit_err(&mismatched, &big));

    let chunk = vec![b'x'; 600];
    expect_true!(limit_err(&build_zip(&[("1", &chunk), ("2", &chunk)], Stored), &LIMITS));
    let four = [("1", &b"a"[..]), ("2", b"b"), ("3", b"c"), ("4", b"d")];
    expect_true!(limit_err(&build_zip(&four, Stored), &LIMITS));
    let dirs = ["1/", "2/", "3/", "4/", "5/", "6/", "7/"].map(|d| (d, &b""[..]));
    expect_true!(limit_err(&build_zip(&dirs, Stored), &LIMITS));
    expect_true!(limit_err(&[0u8; 17], &UnzipLimits { max_archive_bytes: 16, ..LIMITS }));
    expect_true!(matches!(unzip_bytes(b"bad", &LIMITS), Err(UnzipError::OpenArchive(_))));

    // Flip a payload byte while keeping length equal to `declared_size` so
    // `Read::take(declared_size + 1)` reaches EOF and triggers CRC32 mismatch.
    let mut bad_crc = build_zip(&[("c", b"hello")], Stored);
    let payload_pos = bad_crc.windows(5).position(|w| w == b"hello").unwrap();
    bad_crc[payload_pos] ^= 0xff;
    expect_true!(matches!(unzip_bytes(&bad_crc, &LIMITS), Err(UnzipError::ReadFile(_))));

    // `limits_for_max_bytes(0)` disables size and entry caps, while positive
    // values enforce the configured byte cap and default entry caps.
    let many_files: Vec<(String, &[u8])> = (0..33).map(|i| (format!("f{i}"), &b"a"[..])).collect();
    let many_refs: Vec<(&str, &[u8])> = many_files.iter().map(|(k, v)| (k.as_str(), *v)).collect();
    let many_zip = build_zip(&many_refs, Stored);
    expect_true!(limit_err(&many_zip, &limits_for_max_bytes(64 * 1024)));
    expect_eq!(unzip_bytes(&many_zip, &limits_for_max_bytes(0)).unwrap().len(), 33);
}
