// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use cxx::{CxxString, CxxVector};
use std::io::{Cursor, Read};
use std::pin::Pin;

#[cxx::bridge(namespace = "rust_zip")]
mod ffi {
    #[derive(Debug)]
    #[repr(i32)]
    enum UnzipResult {
        Success = 0,
        ErrorOpenArchive = 1,
        ErrorReadFile = 2,
        ErrorLimitExceeded = 3,
    }

    struct RustFileData {
        data: Vec<u8>,
    }

    extern "Rust" {
        fn unzip_archive_in_memory(
            zip_archive_bytes: &[u8],
            max_bytes: u64,
            out_file_contents: Pin<&mut CxxVector<RustFileData>>,
            out_error_string: Pin<&mut CxxString>,
        ) -> UnzipResult;
    }
}

/// Resource limits enforced while unzipping an archive in memory.
#[derive(Debug, Clone, Copy)]
pub struct UnzipLimits {
    pub max_archive_bytes: usize,
    pub max_total_uncompressed_bytes: u64,
    pub max_file_count: usize,
    pub max_archive_entries: usize,
}

// Default file/entry caps accommodate Apple Wallet bundles of up to 10 passes
// alongside macOS Finder `__MACOSX/` AppleDouble and `.DS_Store` metadata.
const DEFAULT_MAX_FILE_COUNT: usize = 32;
const DEFAULT_MAX_ARCHIVE_ENTRIES: usize = 64;

/// Builds `UnzipLimits` for `max_bytes` (`0` disables size and entry caps).
pub fn limits_for_max_bytes(max_bytes: u64) -> UnzipLimits {
    if max_bytes == 0 {
        return UnzipLimits {
            max_archive_bytes: usize::MAX,
            max_total_uncompressed_bytes: u64::MAX,
            max_file_count: usize::MAX,
            max_archive_entries: usize::MAX,
        };
    }
    UnzipLimits {
        max_archive_bytes: usize::try_from(max_bytes).unwrap_or(usize::MAX),
        max_total_uncompressed_bytes: max_bytes,
        max_file_count: DEFAULT_MAX_FILE_COUNT,
        max_archive_entries: DEFAULT_MAX_ARCHIVE_ENTRIES,
    }
}

/// Failure categories returned by `unzip_bytes()`; each variant carries a
/// diagnostic error string forwarded alongside the matching `ffi::UnzipResult`.
#[derive(Debug, PartialEq, Eq)]
pub enum UnzipError {
    /// Failed to parse or open the ZIP archive structure
    /// (`ffi::UnzipResult::ErrorOpenArchive`).
    OpenArchive(String),
    /// Failed while reading or verifying an entry stream, such as a CRC32
    /// mismatch (`ffi::UnzipResult::ErrorReadFile`).
    ReadFile(String),
    /// Rejected because the archive or an entry exceeded `UnzipLimits`
    /// (`ffi::UnzipResult::ErrorLimitExceeded`).
    LimitExceeded(String),
}

pub fn unzip_bytes(
    zip_archive_bytes: &[u8],
    limits: &UnzipLimits,
) -> Result<Vec<Vec<u8>>, UnzipError> {
    let limit_err = |msg: &str| UnzipError::LimitExceeded(msg.to_string());
    if zip_archive_bytes.len() > limits.max_archive_bytes {
        return Err(limit_err("Archive size exceeds limit"));
    }

    let mut archive = zip::ZipArchive::new(Cursor::new(zip_archive_bytes))
        .map_err(|e| UnzipError::OpenArchive(e.to_string()))?;
    if archive.len() > limits.max_archive_entries {
        return Err(limit_err("Archive entry count exceeds limit"));
    }

    let mut all_files = Vec::new();
    let mut total_inflated_bytes: u64 = 0;

    for i in 0..archive.len() {
        let Ok(mut file_in_zip) = archive.by_index(i) else {
            continue;
        };
        if file_in_zip.is_dir() {
            continue;
        }
        if all_files.len() >= limits.max_file_count {
            return Err(limit_err("Archive file count exceeds limit"));
        }

        let remaining_bytes = limits.max_total_uncompressed_bytes - total_inflated_bytes;
        let declared_size = file_in_zip.size();
        if declared_size > remaining_bytes {
            return Err(limit_err("Uncompressed entry size exceeds limit"));
        }

        // Bound reads by `declared_size` (already checked `<= remaining_bytes`)
        // without pre-allocating from declared header sizes. Reading
        // `declared_size + 1` lets `Crc32Reader` reach EOF on valid entries
        // while aborting streams whose inflated output exceeds the declared
        // size.
        let Some(read_limit) = declared_size.checked_add(1) else {
            return Err(limit_err("Uncompressed entry size overflow"));
        };
        let mut file_bytes = Vec::new();
        let bytes_read = (&mut file_in_zip)
            .take(read_limit)
            .read_to_end(&mut file_bytes)
            .map_err(|e| UnzipError::ReadFile(e.to_string()))?;
        if bytes_read as u64 > declared_size {
            return Err(limit_err("Inflated entry size exceeds limit"));
        }

        total_inflated_bytes += bytes_read as u64;
        all_files.push(file_bytes);
    }

    Ok(all_files)
}

pub fn unzip_archive_in_memory(
    zip_archive_bytes: &[u8],
    max_bytes: u64,
    mut out_file_contents: Pin<&mut CxxVector<ffi::RustFileData>>,
    mut out_error_string: Pin<&mut CxxString>,
) -> ffi::UnzipResult {
    out_error_string.as_mut().clear();

    let limits = limits_for_max_bytes(max_bytes);
    match unzip_bytes(zip_archive_bytes, &limits) {
        Ok(files) => {
            for data in files {
                out_file_contents.as_mut().push(ffi::RustFileData { data });
            }
            ffi::UnzipResult::Success
        }
        Err(e) => {
            let (code, msg) = match e {
                UnzipError::OpenArchive(m) => (ffi::UnzipResult::ErrorOpenArchive, m),
                UnzipError::ReadFile(m) => (ffi::UnzipResult::ErrorReadFile, m),
                UnzipError::LimitExceeded(m) => (ffi::UnzipResult::ErrorLimitExceeded, m),
            };
            out_error_string.as_mut().push_str(&msg);
            code
        }
    }
}
