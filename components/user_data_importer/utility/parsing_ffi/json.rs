// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use crate::ffi;
use crate::models::Metadata;
use serde::{de, de::Deserializer, de::Error as DeserializerError};
use std::fmt;
use std::io::{BufReader, Read};

pub const STREAM_BUFFER_SIZE: usize = 4096;

pub(crate) const MAX_PAYMENT_CARDS_FILE_SIZE_BYTES: u64 = 1024 * 1024;
pub(crate) const MAX_HISTORY_FILE_SIZE_BYTES: u64 = 100 * 1024 * 1024;
const MAX_METADATA_PROBE_BYTES: u64 = 64 * 1024;
const MAX_PAYMENT_CARDS_COUNT: usize = 1000;
const MAX_HISTORY_ENTRIES: usize = 500_000;

// Returns `(max_bytes, max_elements)` limits for the given JSON `file_type`.
fn limits_for_file_type(file_type: ffi::FileType, metadata_only: bool) -> (u64, Option<usize>) {
    if metadata_only {
        return (MAX_METADATA_PROBE_BYTES, None);
    }
    match file_type {
        ffi::FileType::PaymentCards => {
            (MAX_PAYMENT_CARDS_FILE_SIZE_BYTES, Some(MAX_PAYMENT_CARDS_COUNT))
        }
        ffi::FileType::SafariHistory | ffi::FileType::StablePortabilityHistory => {
            (MAX_HISTORY_FILE_SIZE_BYTES, Some(MAX_HISTORY_ENTRIES))
        }
        _ => (u64::MAX, None),
    }
}

// Returns the expected data type for the provided file type.
fn expected_data_type(file_type: ffi::FileType) -> Result<&'static str, &'static str> {
    match file_type {
        ffi::FileType::SafariHistory => Ok("history"),
        ffi::FileType::StablePortabilityHistory => Ok("history_visits"),
        ffi::FileType::PaymentCards => Ok("payment_cards"),
        _ => Err("No data type for this file type"),
    }
}

// Returns the expected array token for the provided file type.
fn array_token_for_data_type(file_type: ffi::FileType) -> Result<&'static str, &'static str> {
    match file_type {
        ffi::FileType::SafariHistory => Ok("history"),
        ffi::FileType::StablePortabilityHistory => Ok("history_visits"),
        ffi::FileType::PaymentCards => Ok("payment_cards"),
        _ => Err("No array token for this file type"),
    }
}

/// A custom reader that wraps a `zip::read::ZipFile` to implement
/// `io::BufRead`. This allows `serde_json_lenient` to efficiently read from the
/// zip entry without loading the entire entry into memory.
pub struct ZipEntryBufReader<'a, R: Read> {
    pub inner: BufReader<zip::read::ZipFile<'a, R>>,
}

impl<'a, R: Read> ZipEntryBufReader<'a, R> {
    pub fn new(zip_file: zip::read::ZipFile<'a, R>) -> Self {
        ZipEntryBufReader { inner: BufReader::with_capacity(STREAM_BUFFER_SIZE, zip_file) }
    }
}

struct ArrayDeserializerSeed<'de, T>(Box<dyn FnMut(T) + 'de>, Option<usize>)
where
    T: de::DeserializeOwned;

impl<'de, T> de::DeserializeSeed<'de> for ArrayDeserializerSeed<'de, T>
where
    T: de::DeserializeOwned,
{
    // The return type of the `deserialize` method. This implementation
    // passes elements into `callback` but does not create any new data
    // structure, so the return type is ().
    type Value = ();

    fn deserialize<D>(self, deserializer: D) -> Result<(), D::Error>
    where
        D: de::Deserializer<'de>,
    {
        struct SeqVisitor<'de, T>(Box<dyn FnMut(T) + 'de>, Option<usize>);

        impl<'de, T> de::Visitor<'de> for SeqVisitor<'de, T>
        where
            T: de::DeserializeOwned,
        {
            type Value = ();

            fn expecting(&self, formatter: &mut fmt::Formatter) -> fmt::Result {
                formatter.write_str("array")
            }

            fn visit_seq<S>(mut self, mut seq: S) -> Result<(), S::Error>
            where
                S: de::SeqAccess<'de>,
            {
                let mut count: usize = 0;
                while let Some(value) = seq.next_element::<serde_json_lenient::Value>()? {
                    count = count.saturating_add(1);
                    if self.1.is_some_and(|max| count > max) {
                        return Err(DeserializerError::custom(
                            "Array exceeds maximum element count",
                        ));
                    }
                    if let Ok(t) = serde_json_lenient::from_value(value) {
                        self.0(t);
                    }
                }
                Ok(())
            }
        }

        deserializer.deserialize_seq(SeqVisitor(self.0, self.1))
    }
}

pub fn deserialize_top_level<'de, T, R>(
    stream_reader: BufReader<R>,
    file_type: ffi::FileType,
    callback: impl FnMut(T) + 'de,
    metadata_only: bool,
) -> Result<(), String>
where
    T: de::DeserializeOwned + 'de,
    R: std::io::Read,
{
    const VALID_PARTIAL_DESERIALIZATION: &str = "Valid partial deserialization";

    struct MapVisitor<'de, T>
    where
        T: de::DeserializeOwned,
    {
        file_type: ffi::FileType,
        callback: Box<dyn FnMut(T) + 'de>,
        metadata_only: bool,
        max_elements: Option<usize>,
    }

    impl<'de, T> de::Visitor<'de> for MapVisitor<'de, T>
    where
        T: de::DeserializeOwned + 'de,
    {
        type Value = ();

        fn expecting(&self, formatter: &mut fmt::Formatter) -> fmt::Result {
            formatter.write_str("map/object")
        }

        fn visit_map<M>(self, mut map: M) -> Result<(), M::Error>
        where
            M: de::MapAccess<'de>,
        {
            const METADATA_TOKEN: &str = "metadata";
            let Ok(data_type) = expected_data_type(self.file_type) else {
                return Err(DeserializerError::custom("File type has no associated data type"));
            };
            let Ok(expected_key) = array_token_for_data_type(self.file_type) else {
                return Err(DeserializerError::custom("File type has no associated array token"));
            };
            let mut has_expected_data_type = false;

            while let Some(actual_key) = map.next_key::<String>()? {
                if actual_key == METADATA_TOKEN {
                    if has_expected_data_type {
                        return Err(DeserializerError::custom("Multiple metadata tokens"));
                    }
                    let metadata = map.next_value::<Metadata>()?;
                    has_expected_data_type = metadata.data_type == data_type;
                    if !has_expected_data_type {
                        return Err(DeserializerError::custom("Unexpected data type"));
                    } else if self.metadata_only {
                        // If only the data type check is required, it has been performed
                        // successfully, so no further deserialization is required. To prevent
                        // deserialize_map from generating an error caused by the deserialization
                        // being incomplete, a valid partial deserialization error is returned here
                        // and will be interpreted as a valid result below.
                        return Err(DeserializerError::custom(VALID_PARTIAL_DESERIALIZATION));
                    }
                } else if actual_key == expected_key {
                    if !has_expected_data_type {
                        return Err(DeserializerError::custom("Found array before metadata"));
                    }
                    map.next_value_seed(ArrayDeserializerSeed(
                        Box::new(self.callback),
                        self.max_elements,
                    ))?;
                    // At this point, the user data array has been parsed successfully, so no
                    // further deserialization is required. To prevent deserialize_map from
                    // generating an error caused by the deserialization being incomplete, a valid
                    // partial deserialization error is returned here and will be interpreted as a
                    // valid result below.
                    return Err(DeserializerError::custom(VALID_PARTIAL_DESERIALIZATION));
                } else {
                    let de::IgnoredAny = map.next_value()?;
                }
            }

            Err(DeserializerError::custom("Array not found"))
        }
    }

    let (max_bytes, max_elements) = limits_for_file_type(file_type, metadata_only);
    let mut bounded_reader = stream_reader.take(max_bytes);
    let callback = Box::new(callback);
    let mut d = serde_json_lenient::Deserializer::from_reader(&mut bounded_reader);
    match d.deserialize_map(MapVisitor { file_type, callback, metadata_only, max_elements }) {
        Ok(_) => Ok(()),
        Err(e) => {
            // If the error is a valid partial deserialization error, then all the required
            // tasks have been completed successfully and deserialization was stopped early
            // to prevent any further unnecessary work, so Ok(()) can be returned in this
            // case.
            if e.to_string().starts_with(VALID_PARTIAL_DESERIALIZATION) {
                return Ok(());
            }
            Err(e.to_string())
        }
    }
}
