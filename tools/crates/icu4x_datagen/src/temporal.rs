// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Temporal IANA identifier normalizer data generator
//! (`//third_party/rust/icu4x_data:temporal`).
//!
//! Temporary bridge (https://crbug.com/594760142) until
//! https://github.com/boa-dev/temporal/pull/778 lands and rolls into Chromium,
//! mirroring upstream `bakeddata` (`BakedDataProvider for
//! IanaIdentifierNormalizer`):
//! https://github.com/boa-dev/temporal/blob/main/tools/bakeddata/src/main.rs
//!
//! Downloads raw IANA TZDB (`tzdata{tag}.tar.gz`) matching Chromium's
//! `//third_party/icu/source/data/misc/zoneinfo64.txt` `TZVersion` (unless
//! overridden via `--tzdb-tag`), builds
//! `timezone_provider::IanaIdentifierNormalizer`,
//! bakes `iana_normalizer_singleton!` via `databake`, and formats the generated
//! files with Chromium's `rustfmt`.

use crate::overlay::TempDir;
use crate::{
    format_rust_with_chromium_rustfmt, parse_tzdb_tag_key, read_zoneinfo64_tzdb_tag,
    ZONEINFO64_TXT_REL_PATH,
};
use anyhow::{Context, Result};
use databake::{Bake, CrateEnv};
use flate2::read::GzDecoder;
use std::fs::File;
use std::io::BufReader;
use std::path::{Path, PathBuf};
use std::time::Duration;
use tar::Archive;
use timezone_provider::IanaIdentifierNormalizer;

const IANA_TZDATA_URL_PREFIX: &str = "https://www.iana.org/time-zones/repository/releases";
const DOWNLOAD_MAX_ATTEMPTS: usize = 3;

/// Resolve the TZDB cache file path for `tag`, matching `icu_provider_source`'s
/// `$ICU4X_SOURCE_CACHE/www.iana.org/time-zones/repository/releases/
/// tzdata{tag}.tar.gz` layout.
fn tzdata_cache_path(tag: &str) -> PathBuf {
    let cache_root = std::env::var_os("ICU4X_SOURCE_CACHE")
        .filter(|v| !v.is_empty())
        .map(PathBuf::from)
        .unwrap_or_else(|| std::env::temp_dir().join("icu4x-source-cache"));
    cache_root
        .join("www.iana.org")
        .join("time-zones")
        .join("repository")
        .join("releases")
        .join(format!("tzdata{tag}.tar.gz"))
}

/// Ensure `tzdata{tag}.tar.gz` is present in the local source cache,
/// downloading it with retries and atomic rename if missing.
fn fetch_tzdata_archive(tag: &str) -> Result<PathBuf> {
    let cache_path = tzdata_cache_path(tag);
    if cache_path.is_file() {
        log::info!("Using cached TZDB archive {}", cache_path.display());
        return Ok(cache_path);
    }

    if let Some(parent) = cache_path.parent() {
        std::fs::create_dir_all(parent)
            .with_context(|| format!("Failed to create cache directory {}", parent.display()))?;
    }

    let url = format!("{IANA_TZDATA_URL_PREFIX}/tzdata{tag}.tar.gz");
    let tmp_path = cache_path.with_extension(format!("gz.tmp.{}", std::process::id()));

    let mut last_err = None;
    for attempt in 1..=DOWNLOAD_MAX_ATTEMPTS {
        log::info!(
            "Downloading {url} (attempt {attempt}/{DOWNLOAD_MAX_ATTEMPTS}) -> {}",
            cache_path.display()
        );
        match download_to_file(&url, &tmp_path) {
            Ok(()) => {
                std::fs::rename(&tmp_path, &cache_path).with_context(|| {
                    format!("Failed to rename {} to {}", tmp_path.display(), cache_path.display())
                })?;
                return Ok(cache_path);
            }
            Err(err) => {
                let _ = std::fs::remove_file(&tmp_path);
                log::warn!("Download attempt {attempt} for {url} failed: {err:#}");
                last_err = Some(err);
                if attempt < DOWNLOAD_MAX_ATTEMPTS {
                    std::thread::sleep(Duration::from_secs(attempt as u64));
                }
            }
        }
    }

    Err(last_err.unwrap()).with_context(|| format!("Failed to download {url}"))
}

fn download_to_file(url: &str, dest: &Path) -> Result<()> {
    let mut response =
        ureq::get(url).call().with_context(|| format!("HTTP GET failed for {url}"))?;
    let mut reader = response.body_mut().as_reader();
    let mut file = File::create(dest)
        .with_context(|| format!("Failed to create temporary file {}", dest.display()))?;
    std::io::copy(&mut reader, &mut file)
        .with_context(|| format!("Failed to write response body to {}", dest.display()))?;
    file.sync_all()?;
    Ok(())
}

/// Resolve the TZDB tag for Temporal normalizer generation: explicit
/// `--tzdb-tag` if supplied, otherwise the exact `TZVersion` from
/// `third_party/icu/source/data/misc/zoneinfo64.txt` (keeping
/// `IanaIdentifierNormalizer` lock-step with Chromium's runtime
/// `zoneinfo64.res`).
pub(crate) fn resolve_temporal_tzdb_tag(
    src_root: &Path,
    explicit_tzdb_tag: Option<&str>,
) -> Result<String> {
    if let Some(tag) = explicit_tzdb_tag {
        parse_tzdb_tag_key(tag)?;
        log::info!("Using explicit --tzdb-tag `{tag}` for Temporal IanaIdentifierNormalizer");
        return Ok(tag.to_string());
    }
    let tag = read_zoneinfo64_tzdb_tag(src_root)?;
    log::info!(
        "Using exact TZVersion `{tag}` from {ZONEINFO64_TXT_REL_PATH} for Temporal \
         IanaIdentifierNormalizer"
    );
    Ok(tag)
}

/// Generate `third_party/rust/icu4x_data/temporal/lib.rs` and
/// `third_party/rust/icu4x_data/temporal/iana_normalizer.rs.data`.
pub(crate) fn generate_temporal_data(
    src_root: &Path,
    icu4x_data_dir: &Path,
    explicit_tzdb_tag: Option<&str>,
) -> Result<()> {
    let tag = resolve_temporal_tzdb_tag(src_root, explicit_tzdb_tag)?;
    let archive_path = fetch_tzdata_archive(&tag)?;

    let extract_dir = TempDir::new("icu4x_datagen_tzdata")?;
    let file = File::open(&archive_path)
        .with_context(|| format!("Failed to open {}", archive_path.display()))?;
    let gz = GzDecoder::new(BufReader::new(file));
    let mut archive = Archive::new(gz);
    archive.unpack(extract_dir.path()).with_context(|| {
        format!("Failed to unpack {} into {}", archive_path.display(), extract_dir.path().display())
    })?;

    let normalizer = IanaIdentifierNormalizer::build(extract_dir.path()).map_err(|e| {
        anyhow::anyhow!("Failed to build IanaIdentifierNormalizer for TZDB `{tag}`: {e:?}")
    })?;

    let env = CrateEnv::default();
    let baked = normalizer.bake(&env);
    // Format the baked `const` item first so `rustfmt` normalizes token spacing
    // inside the `macro_rules!` body, then wrap in `macro_rules!` and run
    // `rustfmt` once more so `git cl format` / `rustfmt --check` is a no-op.
    let raw_const = format!(
        "pub const __PLACEHOLDER__: &'static timezone_provider::IanaIdentifierNormalizer = \
         &{baked};\n"
    );
    let formatted_const = format_rust_with_chromium_rustfmt(src_root, &raw_const)?;
    let indented_body: String = formatted_const
        .lines()
        .map(|line| if line.is_empty() { String::new() } else { format!("        {line}") })
        .collect::<Vec<_>>()
        .join("\n");
    let indented_body = indented_body.replace("__PLACEHOLDER__", "$providername");
    let raw_data = format!(
        "// Copyright 2026 The Chromium Authors\n\
         // Use of this source code is governed by a BSD-style license that can be\n\
         // found in the LICENSE file.\n\
         //\n\
         // @generated by //tools/crates/run_icu4x_datagen.py. DO NOT EDIT.\n\n\
         #[macro_export]\n\
         macro_rules! iana_normalizer_singleton {{\n\
             ($providername:ident) => {{\n\
         {indented_body}\n\
             }};\n\
         }}\n"
    );
    let formatted_data = format_rust_with_chromium_rustfmt(src_root, &raw_data)?;

    let raw_lib_rs = "\
// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Pre-built Temporal IANA identifier normalizer data for Chromium
//! (`//third_party/rust/icu4x_data:temporal`).
//!
//! Generated by `//tools/crates/run_icu4x_datagen.py`.

#![no_std]
#![doc(html_no_source)]

include!(\"iana_normalizer.rs.data\");
";
    let formatted_lib_rs = format_rust_with_chromium_rustfmt(src_root, raw_lib_rs)?;

    let temporal_dir = icu4x_data_dir.join("temporal");
    std::fs::create_dir_all(&temporal_dir)?;
    let data_path = temporal_dir.join("iana_normalizer.rs.data");
    let lib_path = temporal_dir.join("lib.rs");
    std::fs::write(&data_path, formatted_data)
        .with_context(|| format!("Failed to write {}", data_path.display()))?;
    std::fs::write(&lib_path, formatted_lib_rs)
        .with_context(|| format!("Failed to write {}", lib_path.display()))?;

    log::info!("Generated Temporal IANA normalizer data (TZDB {tag}) at {}", data_path.display());
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chromium_src_root;

    #[test]
    fn test_checked_in_temporal_iana_normalizer_matches_zoneinfo64() {
        let root = chromium_src_root();
        let expected_tag = read_zoneinfo64_tzdb_tag(&root).unwrap();
        let data_path = root.join("third_party/rust/icu4x_data/temporal/iana_normalizer.rs.data");
        let data = std::fs::read_to_string(&data_path)
            .unwrap_or_else(|e| panic!("Failed to read {}: {e}", data_path.display()));

        let expected_version = format!("Cow::Borrowed(\"{expected_tag}\")");
        assert!(
            data.contains(&expected_version),
            "Expected `{expected_version}` in {} (matching zoneinfo64.txt TZVersion `{expected_tag}`)",
            data_path.display()
        );
        // Verify 2025a+ and 2026d+ identifiers are present in the baked data.
        assert!(
            data.contains("America/Coyhaique"),
            "Expected `America/Coyhaique` in {}",
            data_path.display()
        );
        assert!(data.contains("PST8PDT"), "Expected `PST8PDT` in {}", data_path.display());

        // Verify `third_party/rust/icu4x_data/temporal/lib.rs` compiles
        // cleanly.
        let rustc = std::env::var("RUSTC").unwrap_or_else(|_| {
            root.join("third_party/rust-toolchain/bin/rustc")
                .with_extension(std::env::consts::EXE_EXTENSION)
                .to_string_lossy()
                .to_string()
        });
        let tmp_dir = TempDir::new("icu4x_temporal_data_test").unwrap();
        let tmp_rmeta = tmp_dir.path().join("libicu4x_temporal_data.rmeta");
        let status = std::process::Command::new(&rustc)
            .arg("--crate-name=icu4x_temporal_data")
            .arg("--crate-type=rlib")
            .arg("--edition=2024")
            .arg("--emit=metadata")
            .arg("-o")
            .arg(&tmp_rmeta)
            .arg(root.join("third_party/rust/icu4x_data/temporal/lib.rs"))
            .status()
            .expect("Failed to invoke rustc");
        assert!(
            status.success(),
            "rustc failed to compile third_party/rust/icu4x_data/temporal/lib.rs"
        );
    }
}
