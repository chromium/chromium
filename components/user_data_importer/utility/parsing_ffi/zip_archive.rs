// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use crate::ffi;
use crate::history;
use crate::json::{self, ZipEntryBufReader};
use crate::models::PaymentCardJSONEntry;
use crate::utils::should_process_file;

use anyhow::{anyhow, Error, Result};
use cxx::{CxxString, CxxVector};
use std::borrow::Cow;
use std::collections::HashSet;
use std::fs;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::pin::Pin;
use std::str;

// Attempts to parse the payment cards file. Returns whether parsing was
// successful.
fn parse_payment_cards_file<'a, R: Read>(
    stream_reader: ZipEntryBufReader<'a, R>,
    callback: impl FnMut(PaymentCardJSONEntry) + 'a,
) -> bool {
    json::deserialize_top_level(
        stream_reader.inner,
        ffi::FileType::PaymentCards,
        callback,
        /* metadata_only= */ false,
    )
    .is_ok()
}

// Returns whether the file used by the stream reader is a payment cards file.
fn is_payment_cards_file<'a, R: Read>(stream_reader: ZipEntryBufReader<'a, R>) -> bool {
    json::deserialize_top_level::<PaymentCardJSONEntry, zip::read::ZipFile<'a, R>>(
        stream_reader.inner,
        ffi::FileType::PaymentCards,
        |_| {},
        /* metadata_only= */ true,
    )
    .is_ok()
}

/// FFI-friendly wrapper around `Result<T, E>` (`cxx` can't handle arbitrary
/// generics, so we manually monomorphize here, but still expose a minimal,
/// somewhat tweaked API of the original type).
pub struct ResultOfZipFileArchive(Result<ZipFileArchive, Error>);

impl ResultOfZipFileArchive {
    pub fn err(&self) -> bool {
        self.0.as_ref().is_err()
    }

    pub fn unwrap(&mut self) -> Box<ZipFileArchive> {
        // Leaving `self` in a C++-friendly "moved-away" state.
        let mut result = Err(anyhow!("Failed to get archive!"));
        std::mem::swap(&mut self.0, &mut result);
        Box::new(result.unwrap())
    }
}

fn create_archive(zip_filename: &[u8]) -> Result<ZipFileArchive> {
    let path = str::from_utf8(zip_filename)?;
    let file = fs::File::open(path)?;
    let archive = zip::ZipArchive::new(file)?;
    Ok(ZipFileArchive { archive, default_history_profile_only: false })
}

pub fn new_archive(zip_filename: &[u8]) -> Box<ResultOfZipFileArchive> {
    Box::new(ResultOfZipFileArchive(create_archive(zip_filename)))
}

/// FFI-friendly wrapper around `zip::ZipArchive` (`cxx` can't handle arbitrary
/// generics, so we manually monomorphize here, but still expose a minimal,
/// somewhat tweaked API of the original type).
pub struct ZipFileArchive {
    archive: zip::ZipArchive<std::fs::File>,

    // Whether history is only read from the default Safari profile. See
    // `non_default_profile_history_files`.
    default_history_profile_only: bool,
}

// Separates the name of a non-default Safari profile from the rest of the file
// name in a history file, e.g. "History - Work.json".
const PROFILE_NAME_SEPARATOR: &str = " - ";

// The directory and the name, without its extension, of a history file.
type HistoryFileName<'a> = (Option<&'a Path>, Cow<'a, str>);

// Returns the `HistoryFileName` of `path`, if it has a file name.
fn history_file_name(path: &Path) -> Option<HistoryFileName<'_>> {
    Some((path.parent(), path.file_stem()?.to_string_lossy()))
}

// Returns whether `path` names the history file of a non-default Safari
// profile, given the `history_file_names` of all the history files in the same
// archive. This is the case if the name of `path` is the name of another
// history file in the same directory, followed by a profile name.
fn is_non_default_profile_history_file(
    path: &Path,
    history_file_names: &HashSet<HistoryFileName<'_>>,
) -> bool {
    let Some((parent, stem)) = history_file_name(path) else {
        return false;
    };
    // The name of the default profile's file may itself hold the separator, so
    // the part of `stem` before each separator is looked up.
    stem.char_indices().any(|(index, _)| {
        let default_stem = &stem[..index];
        stem[index..].strip_prefix(PROFILE_NAME_SEPARATOR).is_some_and(|profile_name| {
            !default_stem.is_empty()
                && !profile_name.is_empty()
                && history_file_names.contains(&(parent, Cow::Borrowed(default_stem)))
        })
    })
}

impl ZipFileArchive {
    // Sets whether history is only read from the default Safari profile. By
    // default, history is read from every profile in the archive.
    pub fn set_default_history_profile_only(&mut self, default_history_profile_only: bool) {
        self.default_history_profile_only = default_history_profile_only;
    }

    // Returns the paths of the history files which must be skipped because they
    // belong to a non-default Safari profile. Always empty unless history is
    // only read from the default profile.
    //
    // An export of all Safari profiles holds one history file per profile. The
    // files don't identify their profile, but Safari names the default
    // profile's file with a bare name (e.g. "History.json") and appends the
    // profile name to the others (e.g. "History - Work.json"). A history file
    // is therefore skipped if its name is the name of another history file
    // followed by a profile name. File names are localized, so they can only be
    // compared to each other.
    pub(crate) fn non_default_profile_history_files(&mut self) -> Vec<PathBuf> {
        if !self.default_history_profile_only {
            return Vec::new();
        }

        let file_type = ffi::FileType::SafariHistory;
        let history_files = self.fold_files(Vec::new(), |mut history_files, file, outpath| {
            if should_process_file(outpath, file_type)
                && history::is_safari_history_file(ZipEntryBufReader::new(file))
            {
                history_files.push(outpath.to_path_buf());
            }
            history_files
        });

        let history_file_names: HashSet<HistoryFileName<'_>> =
            history_files.iter().filter_map(|path| history_file_name(path)).collect();
        history_files
            .iter()
            .filter(|path| is_non_default_profile_history_file(path, &history_file_names))
            .cloned()
            .collect()
    }

    // Iterates over files archived in `self` and return results of `f` for the
    // first file where `f` returns `Some` rather than `None`.
    fn find_and_map_file<F, R>(&mut self, mut f: F) -> Option<R>
    where
        F: FnMut(zip::read::ZipFile<std::fs::File>, &Path) -> Option<R>,
    {
        for i in 0..self.archive.len() {
            if let Ok(file) = self.archive.by_index(i)
                && let Some(outpath) = file.enclosed_name()
                && let Some(r) = f(file, &outpath)
            {
                return Some(r);
            }
        }
        None
    }

    // Iterates over all files archived in `self` and accumulates a single result by
    // applying `f`.
    pub fn fold_files<F, B>(&mut self, init: B, mut f: F) -> B
    where
        F: FnMut(B, zip::read::ZipFile<std::fs::File>, &Path) -> B,
    {
        let mut acc = init;
        for i in 0..self.archive.len() {
            if let Ok(file) = self.archive.by_index(i)
                && let Some(outpath) = file.enclosed_name()
            {
                acc = f(acc, file, &outpath);
            }
        }
        acc
    }

    pub fn get_file_size_bytes(&mut self, file_type: ffi::FileType) -> u64 {
        // Since there can be multiple history files, we need to sum the sizes of all of
        // them.
        if file_type == ffi::FileType::SafariHistory {
            let skipped_files = self.non_default_profile_history_files();
            return self.fold_files(0u64, |mut total_file_size_bytes, file, outpath| {
                if should_process_file(outpath, file_type)
                    && !skipped_files.iter().any(|skipped| skipped == outpath)
                {
                    let file_size_bytes = file.size();
                    let stream_reader = ZipEntryBufReader::new(file);
                    if history::is_safari_history_file(stream_reader) {
                        total_file_size_bytes += file_size_bytes;
                    }
                }
                total_file_size_bytes
            });
        }

        // All other types are find operations with a size check after file
        // selection.
        let size = self.find_and_map_file(|file, outpath| {
            if should_process_file(outpath, file_type) {
                if file_type == ffi::FileType::Bookmarks || file_type == ffi::FileType::Passwords {
                    return Some(file.size());
                } else if file_type == ffi::FileType::PaymentCards {
                    let file_size = file.size();
                    if is_payment_cards_file(ZipEntryBufReader::new(file)) {
                        return Some(file_size);
                    }
                }
            }
            None
        });

        size.unwrap_or(0)
    }

    pub fn unzip(
        self: &mut ZipFileArchive,
        file_type: ffi::FileType,
        mut output_bytes: Pin<&mut CxxString>,
    ) -> bool {
        // Only Bookmarks and Passwords unzip the file as raw data. Other types use JSON
        // parsing.
        if file_type != ffi::FileType::Bookmarks && file_type != ffi::FileType::Passwords {
            return false;
        }

        let result = self.find_and_map_file(|mut file, outpath| {
            if should_process_file(outpath, file_type) {
                // Read the first file matching the requested type found within the zip file.
                let mut file_contents = String::new();
                if file.read_to_string(&mut file_contents).is_err() {
                    return Some(false);
                };

                // Copy the contents of the file to the output.
                if !file_contents.is_empty() {
                    output_bytes.as_mut().reserve(file_contents.len());
                    output_bytes.as_mut().push_str(&file_contents);
                }
                return Some(true);
            }
            None
        });
        result.unwrap_or(false)
    }

    pub fn parse_safari_history(
        self: &mut ZipFileArchive,
        history_callback: cxx::UniquePtr<ffi::SafariHistoryCallbackFromRust>,
        history_size_threshold: usize,
    ) {
        history::parse_safari_history(self, history_callback, history_size_threshold);
    }

    pub fn parse_payment_cards(
        self: &mut ZipFileArchive,
        mut payment_cards: Pin<&mut CxxVector<ffi::PaymentCardEntry>>,
    ) -> bool {
        let result = self.find_and_map_file(|file, outpath| {
            if should_process_file(outpath, ffi::FileType::PaymentCards) {
                let stream_reader = ZipEntryBufReader::new(file);
                if parse_payment_cards_file(stream_reader, |payment_card_item| {
                    payment_cards.as_mut().push(payment_card_item.into());
                }) {
                    return Some(true);
                }
            }
            None
        });
        result.unwrap_or(false)
    }
}
