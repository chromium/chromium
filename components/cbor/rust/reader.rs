// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

use alloc::vec::Vec;

use crate::constants::*;
use crate::values::{Map, MapEntry, MapKey, Value};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    UnsupportedMajorType,
    UnknownAdditionalInfo,
    IncompleteCborData,
    IncorrectMapKeyType,
    TooMuchNesting,
    InvalidUtf8,
    ExtraneousData,
    NonMinimalCborEncoding,
    UnsupportedSimpleValue,
    UnsupportedFloatingPointValue,
    OutOfRangeIntegerValue,
    UnknownError,
    OutOfOrderOrDuplicateKey,
}

impl Error {
    pub const fn to_str(self) -> &'static str {
        match self {
            Self::UnsupportedMajorType => "Unsupported major type.",
            Self::UnknownAdditionalInfo => {
                "Unknown additional info format in the first byte."
            }
            Self::IncompleteCborData => {
                "Prematurely terminated CBOR data byte array."
            }
            Self::IncorrectMapKeyType => {
                "Specified map key type is not supported by the current implementation."
            }
            Self::TooMuchNesting => "Too much nesting.",
            Self::InvalidUtf8 => {
                "String encodings other than UTF-8 are not allowed."
            }
            Self::ExtraneousData => "Trailing data bytes are not allowed.",
            Self::NonMinimalCborEncoding => {
                "Unsigned integers must be encoded with minimum number of bytes."
            }
            Self::UnsupportedSimpleValue => {
                "Unsupported or unassigned simple value."
            }
            Self::UnsupportedFloatingPointValue => {
                "Floating point numbers are not supported."
            }
            Self::OutOfRangeIntegerValue => {
                "Integer values must be between INT64_MIN and INT64_MAX."
            }
            Self::UnknownError => "An unknown error occured.",
            Self::OutOfOrderOrDuplicateKey => {
                "Map keys must be strictly monotonically increasing based on major type, byte length and then by byte-wise lexical order."
            }
        }
    }
}

impl core::fmt::Display for Error {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str(self.to_str())
    }
}

#[derive(Clone, Copy)]
pub struct Config {
    pub allow_invalid_utf8: bool,
    /// Maximum nesting depth of arrays and maps to permit. Defaults to
    /// `MAX_DEPTH`.
    ///
    /// Values greater than `MAX_DEPTH` are rejected immediately with
    /// `Error::TooMuchNesting` without inspecting the input.
    pub max_nesting_level: usize,
}

impl Default for Config {
    fn default() -> Self {
        Self { allow_invalid_utf8: false, max_nesting_level: MAX_DEPTH }
    }
}

impl Config {
    /// Parses `input` as a single complete CBOR value using this configuration
    /// and a `ValueVisitor`, failing with `Error::ExtraneousData` if trailing
    /// bytes remain.
    ///
    /// Fails immediately with `Error::TooMuchNesting` without inspecting
    /// `input` if `self.max_nesting_level > MAX_DEPTH`.
    pub fn parse_with_visitor<'a, V: ValueVisitor<'a>>(
        self,
        mut input: &'a [u8],
        visitor: V,
    ) -> Result<(), Error> {
        self.parse_prefix_with_visitor(&mut input, visitor)?;
        if input.is_empty() {
            Ok(())
        } else {
            Err(Error::ExtraneousData)
        }
    }

    /// Parses a single CBOR value from the start of `data` using this
    /// configuration and a `ValueVisitor`, advancing `data` past the consumed
    /// bytes. Leaves `data` unconsumed on error.
    ///
    /// Fails immediately with `Error::TooMuchNesting` without inspecting `data`
    /// if `self.max_nesting_level > MAX_DEPTH`.
    pub fn parse_prefix_with_visitor<'a, V: ValueVisitor<'a>>(
        self,
        data: &mut &'a [u8],
        visitor: V,
    ) -> Result<(), Error> {
        if self.max_nesting_level > MAX_DEPTH {
            return Err(Error::TooMuchNesting);
        }
        let mut remaining = *data;
        let decoder = Decoder { allow_invalid_utf8: self.allow_invalid_utf8 };
        decoder.parse_value_with_visitor(&mut remaining, self.max_nesting_level, visitor)?;
        *data = remaining;
        Ok(())
    }

    /// Parses `input` as a single complete CBOR value using this configuration,
    /// failing with `Error::ExtraneousData` if trailing bytes remain.
    ///
    /// Fails immediately with `Error::TooMuchNesting` without inspecting
    /// `input` if `self.max_nesting_level > MAX_DEPTH`.
    pub fn parse<'a>(self, input: &'a [u8]) -> Result<Value<'a>, Error> {
        let mut value = Value::Null;
        self.parse_with_visitor(input, &mut value)?;
        Ok(value)
    }

    /// Parses a single CBOR value from the start of `data` using this
    /// configuration, advancing `data` past the consumed bytes. Leaves `data`
    /// unconsumed on error.
    ///
    /// Fails immediately with `Error::TooMuchNesting` without inspecting `data`
    /// if `self.max_nesting_level > MAX_DEPTH`.
    pub fn parse_prefix<'a>(self, data: &mut &'a [u8]) -> Result<Value<'a>, Error> {
        let mut value = Value::Null;
        self.parse_prefix_with_visitor(data, &mut value)?;
        Ok(value)
    }
}

pub trait ValueVisitor<'a>: Sized {
    type ArrayVisitor: ArrayVisitor<'a>;
    type MapVisitor: MapVisitor<'a>;

    fn visit_int(self, val: i64);
    fn visit_bytestring(self, val: &'a [u8]);
    fn visit_string(self, val: &'a str);
    fn visit_invalid_utf8(self, val: &'a [u8]);
    fn visit_bool(self, val: bool);
    fn visit_null(self);
    fn visit_undefined(self);
    fn visit_array(self) -> Self::ArrayVisitor;
    fn visit_map(self) -> Self::MapVisitor;
}

pub trait ArrayVisitor<'a>: Sized {
    type ElementVisitor<'b>: ValueVisitor<'a>
    where
        Self: 'b;

    fn visit_element(&mut self) -> Self::ElementVisitor<'_>;
}

pub trait MapVisitor<'a>: Sized {
    type ValueVisitor<'b>: ValueVisitor<'a>
    where
        Self: 'b;

    fn visit_entry(&mut self, key: MapKey<'a>) -> Self::ValueVisitor<'_>;
    fn finish(self);
}

pub struct ValueMapVisitor<'b, 'a> {
    target: &'b mut Value<'a>,
    entries: Vec<MapEntry<'a>>,
}

impl<'b, 'a> ValueVisitor<'a> for &'b mut Value<'a> {
    type ArrayVisitor = &'b mut Vec<Value<'a>>;
    type MapVisitor = ValueMapVisitor<'b, 'a>;

    fn visit_int(self, val: i64) {
        *self = Value::Int(val);
    }
    fn visit_bytestring(self, val: &'a [u8]) {
        *self = Value::Bytestring(val);
    }
    fn visit_string(self, val: &'a str) {
        *self = Value::String(val);
    }
    fn visit_invalid_utf8(self, val: &'a [u8]) {
        *self = Value::InvalidUtf8(val);
    }
    fn visit_bool(self, val: bool) {
        *self = Value::Boolean(val);
    }
    fn visit_null(self) {
        *self = Value::Null;
    }
    fn visit_undefined(self) {
        *self = Value::Undefined;
    }
    fn visit_array(self) -> Self::ArrayVisitor {
        *self = Value::Array(Vec::new());
        let Value::Array(vec) = self else {
            unreachable!();
        };
        vec
    }
    fn visit_map(self) -> Self::MapVisitor {
        ValueMapVisitor { target: self, entries: Vec::new() }
    }
}

impl<'a> ArrayVisitor<'a> for &mut Vec<Value<'a>> {
    type ElementVisitor<'b>
        = &'b mut Value<'a>
    where
        Self: 'b;

    fn visit_element(&mut self) -> Self::ElementVisitor<'_> {
        self.push_mut(Value::Null)
    }
}

impl<'a> MapVisitor<'a> for ValueMapVisitor<'_, 'a> {
    type ValueVisitor<'b>
        = &'b mut Value<'a>
    where
        Self: 'b;

    fn visit_entry(&mut self, key: MapKey<'a>) -> Self::ValueVisitor<'_> {
        &mut self.entries.push_mut(MapEntry { key, value: Value::Null }).value
    }

    fn finish(self) {
        *self.target = Value::Map(Map::from_sorted_vec_unchecked(self.entries));
    }
}

/// Parses `input` as a single complete CBOR value using the default
/// configuration, failing with `Error::ExtraneousData` if trailing bytes
/// remain.
pub fn parse<'a>(input: &'a [u8]) -> Result<Value<'a>, Error> {
    Config::default().parse(input)
}

/// Parses a single CBOR value from the start of `data` using the default
/// configuration, advancing `data` past the consumed bytes. Leaves `data`
/// unconsumed on error.
pub fn parse_prefix<'a>(data: &mut &'a [u8]) -> Result<Value<'a>, Error> {
    Config::default().parse_prefix(data)
}

// N should really be an associated const, or even replaced with `const {
// core::mem::size_of::<Self>() }`, but those can't be used in generic
// expressions: https://github.com/rust-lang/rust/issues/76560.
trait FromBytes<const N: usize>: Into<u64> {
    fn from_be_bytes(bytes: [u8; N]) -> Self;
}

impl FromBytes<1> for u8 {
    fn from_be_bytes(bytes: [u8; 1]) -> Self {
        Self::from_be_bytes(bytes)
    }
}

impl FromBytes<2> for u16 {
    fn from_be_bytes(bytes: [u8; 2]) -> Self {
        Self::from_be_bytes(bytes)
    }
}

impl FromBytes<4> for u32 {
    fn from_be_bytes(bytes: [u8; 4]) -> Self {
        Self::from_be_bytes(bytes)
    }
}

impl FromBytes<8> for u64 {
    fn from_be_bytes(bytes: [u8; 8]) -> Self {
        Self::from_be_bytes(bytes)
    }
}

trait SliceExt<'a> {
    fn read_array<const N: usize>(&mut self) -> Option<&'a [u8; N]>;
    fn read_bytes(&mut self, len: usize) -> Option<&'a [u8]>;
    fn read_u8(&mut self) -> Option<u8>;
}

impl<'a> SliceExt<'a> for &'a [u8] {
    fn read_array<const N: usize>(&mut self) -> Option<&'a [u8; N]> {
        let (head, tail) = self.split_first_chunk::<N>()?;
        *self = tail;
        Some(head)
    }

    fn read_bytes(&mut self, len: usize) -> Option<&'a [u8]> {
        self.split_off(..len)
    }

    fn read_u8(&mut self) -> Option<u8> {
        self.split_off_first().copied()
    }
}

enum Header {
    Int(i64),
    ByteString(u64),
    TextString(u64),
    Array(u64),
    Map(u64),
    SimpleValue(u8),
}

struct Decoder {
    allow_invalid_utf8: bool,
}

impl Decoder {
    fn parse_value_with_visitor<'a, V: ValueVisitor<'a>>(
        &self,
        data: &mut &'a [u8],
        remaining_depth: usize,
        visitor: V,
    ) -> Result<(), Error> {
        match Self::read_header(data)? {
            Header::Int(val) => {
                visitor.visit_int(val);
                Ok(())
            }
            Header::ByteString(len) => {
                let bytes = Self::read_complete_bytestring(data, len)?;
                visitor.visit_bytestring(bytes);
                Ok(())
            }
            Header::TextString(len) => {
                let bytes = Self::read_complete_bytestring(data, len)?;
                match core::str::from_utf8(bytes) {
                    Ok(s) => {
                        visitor.visit_string(s);
                        Ok(())
                    }
                    Err(_) if self.allow_invalid_utf8 => {
                        visitor.visit_invalid_utf8(bytes);
                        Ok(())
                    }
                    Err(_) => Err(Error::InvalidUtf8),
                }
            }
            Header::Array(num_elements) => {
                self.parse_array(data, num_elements, remaining_depth, visitor.visit_array())
            }
            Header::Map(num_elements) => {
                self.parse_map(data, num_elements, remaining_depth, visitor.visit_map())
            }
            Header::SimpleValue(info) => match info {
                SIMPLE_VALUE_FALSE => {
                    visitor.visit_bool(false);
                    Ok(())
                }
                SIMPLE_VALUE_TRUE => {
                    visitor.visit_bool(true);
                    Ok(())
                }
                SIMPLE_VALUE_NULL => {
                    visitor.visit_null();
                    Ok(())
                }
                SIMPLE_VALUE_UNDEFINED => {
                    visitor.visit_undefined();
                    Ok(())
                }
                SIMPLE_VALUE_FLOAT_16..=SIMPLE_VALUE_FLOAT_64 => {
                    Err(Error::UnsupportedFloatingPointValue)
                }
                _ => Err(Error::UnsupportedSimpleValue),
            },
        }
    }

    fn parse_array<'a, V: ArrayVisitor<'a>>(
        &self,
        data: &mut &'a [u8],
        num_elements: u64,
        remaining_depth: usize,
        mut visitor: V,
    ) -> Result<(), Error> {
        if num_elements == 0 {
            return Ok(());
        }
        let Some(child_depth) = remaining_depth.checked_sub(1) else {
            return Err(Error::TooMuchNesting);
        };
        for _ in 0..num_elements {
            let elem_visitor = visitor.visit_element();
            self.parse_value_with_visitor(data, child_depth, elem_visitor)?;
        }
        Ok(())
    }

    fn parse_map<'a, V: MapVisitor<'a>>(
        &self,
        data: &mut &'a [u8],
        num_elements: u64,
        remaining_depth: usize,
        mut visitor: V,
    ) -> Result<(), Error> {
        if num_elements == 0 {
            visitor.finish();
            return Ok(());
        }
        let Some(child_depth) = remaining_depth.checked_sub(1) else {
            return Err(Error::TooMuchNesting);
        };
        let mut prev_key: Option<MapKey<'a>> = None;

        for _ in 0..num_elements {
            let key = Self::parse_map_key(data)?;

            if let Some(previous) = prev_key
                && previous >= key
            {
                return Err(Error::OutOfOrderOrDuplicateKey);
            }
            prev_key = Some(key);

            let value_visitor = visitor.visit_entry(key);
            self.parse_value_with_visitor(data, child_depth, value_visitor)?;
        }

        visitor.finish();
        Ok(())
    }

    fn parse_map_key<'a>(data: &mut &'a [u8]) -> Result<MapKey<'a>, Error> {
        match Self::read_header(data)? {
            Header::Int(val) => Ok(MapKey::Int(val)),
            Header::ByteString(len) => {
                Self::read_complete_bytestring(data, len).map(MapKey::Bytestring)
            }
            Header::TextString(len) => {
                let bytes = Self::read_complete_bytestring(data, len)?;
                core::str::from_utf8(bytes).map(MapKey::String).map_err(|_| Error::InvalidUtf8)
            }
            Header::Array(_) | Header::Map(_) | Header::SimpleValue(_) => {
                Err(Error::IncorrectMapKeyType)
            }
        }
    }

    fn read_complete_bytestring<'a>(data: &mut &'a [u8], len: u64) -> Result<&'a [u8], Error> {
        let len = usize::try_from(len).map_err(|_| Error::IncompleteCborData)?;
        data.read_bytes(len).ok_or(Error::IncompleteCborData)
    }

    fn read_arg<const N: usize, T: FromBytes<N>>(data: &mut &[u8]) -> Result<u64, Error> {
        let arr = data.read_array::<N>().ok_or(Error::IncompleteCborData)?;
        let v = T::from_be_bytes(*arr).into();
        let (_, expected_num_bytes) = crate::writer::low_bits_and_length(v);
        if N != expected_num_bytes {
            Err(Error::NonMinimalCborEncoding)
        } else {
            Ok(v)
        }
    }

    fn read_header(data: &mut &[u8]) -> Result<Header, Error> {
        let b = data.read_u8().ok_or(Error::IncompleteCborData)?;
        let major_type = b >> 5;
        let info = b & 0x1f;
        let arg = match info {
            0..=ADDL_INFO_DIRECT_MAX => info as u64,
            ADDL_INFO_1_BYTE => Self::read_arg::<1, u8>(data)?,
            ADDL_INFO_2_BYTES => Self::read_arg::<2, u16>(data)?,
            ADDL_INFO_4_BYTES => Self::read_arg::<4, u32>(data)?,
            ADDL_INFO_8_BYTES => Self::read_arg::<8, u64>(data)?,
            _ => return Err(Error::UnknownAdditionalInfo),
        };
        match major_type {
            MAJOR_TYPE_UNSIGNED_INT => {
                i64::try_from(arg).map(Header::Int).map_err(|_| Error::OutOfRangeIntegerValue)
            }
            MAJOR_TYPE_NEGATIVE_INT => i64::try_from(arg)
                .map(|val| Header::Int(!val))
                .map_err(|_| Error::OutOfRangeIntegerValue),
            MAJOR_TYPE_BYTE_STRING => Ok(Header::ByteString(arg)),
            MAJOR_TYPE_TEXT_STRING => Ok(Header::TextString(arg)),
            MAJOR_TYPE_ARRAY => Ok(Header::Array(arg)),
            MAJOR_TYPE_MAP => Ok(Header::Map(arg)),
            MAJOR_TYPE_SIMPLE_VALUE => Ok(Header::SimpleValue(info)),
            _ => Err(Error::UnsupportedMajorType),
        }
    }
}

/// Reads a CBOR array header (major type 4) and returns the number of elements
/// in the array. Leaves `data` unconsumed on error.
pub fn read_array_header(data: &mut &[u8]) -> Result<u64, Error> {
    let mut remaining = *data;
    match Decoder::read_header(&mut remaining)? {
        Header::Array(len) => {
            *data = remaining;
            Ok(len)
        }
        _ => Err(Error::UnsupportedMajorType),
    }
}

/// Reads a CBOR byte string header (major type 2) and returns the byte length.
/// Leaves `data` unconsumed on error.
pub fn read_bytestring_header(data: &mut &[u8]) -> Result<u64, Error> {
    let mut remaining = *data;
    match Decoder::read_header(&mut remaining)? {
        Header::ByteString(len) => {
            *data = remaining;
            Ok(len)
        }
        _ => Err(Error::UnsupportedMajorType),
    }
}

/// Reads `len` payload bytes of a CBOR byte string after its header has been
/// consumed. Leaves `data` unconsumed on error.
pub fn read_complete_bytestring<'a>(data: &mut &'a [u8], len: u64) -> Result<&'a [u8], Error> {
    Decoder::read_complete_bytestring(data, len)
}

/// Reads a complete CBOR byte string (major type 2), including its header and
/// payload bytes. Leaves `data` unconsumed on error.
pub fn read_bytestring<'a>(data: &mut &'a [u8]) -> Result<&'a [u8], Error> {
    let mut remaining = *data;
    let len = read_bytestring_header(&mut remaining)?;
    let bytes = read_complete_bytestring(&mut remaining, len)?;
    *data = remaining;
    Ok(bytes)
}
