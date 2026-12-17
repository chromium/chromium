// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#![deny(unsafe_code)]

chromium::import! {
    "//components/cbor:cbor_rs_api" as cbor_cpp;
    "//components/cbor/rust:cbor";
    "//components/cbor/rust/wrapper:wrapper_functions_rs_api" as functions;
}

use cbor::{ArrayVisitor, MapKey, MapVisitor, ValueVisitor};
use core::pin::Pin;
use cref::CMut;

fn to_decoder_error(err: cbor::Error) -> cbor_cpp::reader::DecoderError {
    use cbor_cpp::reader::DecoderError;
    match err {
        cbor::Error::UnsupportedMajorType => DecoderError::UNSUPPORTED_MAJOR_TYPE,
        cbor::Error::UnknownAdditionalInfo => DecoderError::UNKNOWN_ADDITIONAL_INFO,
        cbor::Error::IncompleteCborData => DecoderError::INCOMPLETE_CBOR_DATA,
        cbor::Error::IncorrectMapKeyType => DecoderError::INCORRECT_MAP_KEY_TYPE,
        cbor::Error::TooMuchNesting => DecoderError::TOO_MUCH_NESTING,
        cbor::Error::InvalidUtf8 => DecoderError::INVALID_UTF8,
        cbor::Error::ExtraneousData => DecoderError::EXTRANEOUS_DATA,
        cbor::Error::NonMinimalCborEncoding => DecoderError::NON_MINIMAL_CBOR_ENCODING,
        cbor::Error::UnsupportedSimpleValue => DecoderError::UNSUPPORTED_SIMPLE_VALUE,
        cbor::Error::UnsupportedFloatingPointValue => {
            DecoderError::UNSUPPORTED_FLOATING_POINT_VALUE
        }
        cbor::Error::OutOfRangeIntegerValue => DecoderError::OUT_OF_RANGE_INTEGER_VALUE,
        cbor::Error::UnknownError => DecoderError::UNKNOWN_ERROR,
        cbor::Error::OutOfOrderOrDuplicateKey => DecoderError::OUT_OF_ORDER_OR_DUPLICATE_KEY,
    }
}

struct CppValueVisitor<'c>(Pin<&'c mut cbor_cpp::Value>);

struct CppArrayVisitor<'c>(Pin<&'c mut cbor_cpp::Value>);

struct CppMapVisitor<'c> {
    out: Pin<&'c mut cbor_cpp::Value>,
    builder: functions::MapBuilder,
}

impl<'c, 'a> ValueVisitor<'a> for CppValueVisitor<'c> {
    type ArrayVisitor = CppArrayVisitor<'c>;
    type MapVisitor = CppMapVisitor<'c>;

    fn visit_int(self, val: i64) {
        functions::set_int(self.0, val);
    }

    fn visit_bytestring(self, val: &'a [u8]) {
        functions::set_bytestring(self.0, val.into());
    }

    fn visit_string(self, val: &'a str) {
        functions::set_string(self.0, val.into());
    }

    fn visit_invalid_utf8(self, val: &'a [u8]) {
        cbor_cpp::rust::set_invalid_utf8(self.0, val.into());
    }

    fn visit_bool(self, val: bool) {
        functions::set_bool(self.0, val);
    }

    fn visit_null(self) {
        functions::set_null(self.0);
    }

    fn visit_undefined(self) {
        functions::set_undefined(self.0);
    }

    fn visit_array(mut self) -> Self::ArrayVisitor {
        functions::init_array(self.0.as_mut());
        CppArrayVisitor(self.0)
    }

    fn visit_map(self) -> Self::MapVisitor {
        CppMapVisitor { out: self.0, builder: functions::MapBuilder::default() }
    }
}

impl<'a> ArrayVisitor<'a> for CppArrayVisitor<'_> {
    type ElementVisitor<'b>
        = CppValueVisitor<'b>
    where
        Self: 'b;

    fn visit_element(&mut self) -> Self::ElementVisitor<'_> {
        let elem = functions::array_append(self.0.as_mut());
        #[allow(unsafe_code)]
        // SAFETY: `array_append` returns a reference to the newly-appended
        // element of `self.0` tied to the exclusive `&mut self` borrow, so no
        // other pointer or reference can access it for the lifetime of the
        // returned visitor.
        let elem = unsafe { CMut::unique(elem) };
        CppValueVisitor(elem)
    }
}

impl<'a> MapVisitor<'a> for CppMapVisitor<'_> {
    type ValueVisitor<'b>
        = CppValueVisitor<'b>
    where
        Self: 'b;

    fn visit_entry(&mut self, key: MapKey<'a>) -> Self::ValueVisitor<'_> {
        let val = match key {
            MapKey::Int(v) => self.builder.InsertInt(v),
            MapKey::Bytestring(b) => self.builder.InsertBytestring(b.into()),
            MapKey::String(s) => self.builder.InsertString(s.into()),
        };
        #[allow(unsafe_code)]
        // SAFETY: `Insert*` returns a reference to the newly-emplaced entry's
        // value inside `self.builder` tied to the exclusive `&mut self` borrow,
        // so no other pointer or reference can access it for the lifetime of
        // the returned visitor.
        let val = unsafe { CMut::unique(val) };
        CppValueVisitor(val)
    }

    fn finish(mut self) {
        self.builder.FinishInto(self.out);
    }
}

pub const MAX_DEPTH: usize = cbor::MAX_DEPTH;

pub fn decode_cbor(
    input: &[u8],
    allow_invalid_utf8: bool,
    max_nesting_level: usize,
    out: Pin<&mut cbor_cpp::Value>,
) -> Result<(), cbor_cpp::reader::DecoderError> {
    let config = cbor::Config { allow_invalid_utf8, max_nesting_level };
    config.parse_with_visitor(input, CppValueVisitor(out)).map_err(to_decoder_error)
}

pub fn decode_cbor_prefix(
    data: &mut &[u8],
    allow_invalid_utf8: bool,
    max_nesting_level: usize,
    out: Pin<&mut cbor_cpp::Value>,
) -> Result<(), cbor_cpp::reader::DecoderError> {
    let config = cbor::Config { allow_invalid_utf8, max_nesting_level };
    config.parse_prefix_with_visitor(data, CppValueVisitor(out)).map_err(to_decoder_error)
}

pub fn encode_int(out: &mut Vec<u8>, val: i64) {
    cbor::encode_int(out, val);
}

pub fn encode_bytestring(out: &mut Vec<u8>, bytes: &[u8]) {
    cbor::encode_bytestring(out, bytes);
}

pub fn encode_string(out: &mut Vec<u8>, s: &str) {
    cbor::encode_string(out, s);
}

pub fn encode_invalid_utf8(out: &mut Vec<u8>, bytes: &[u8]) {
    cbor::encode_invalid_utf8(out, bytes);
}

pub fn encode_array_header(out: &mut Vec<u8>, len: usize) {
    cbor::encode_array_header(out, len);
}

pub fn encode_map_header(out: &mut Vec<u8>, len: usize) {
    cbor::encode_map_header(out, len);
}

pub fn encode_bool(out: &mut Vec<u8>, val: bool) {
    cbor::encode_bool(out, val);
}

pub fn encode_null(out: &mut Vec<u8>) {
    cbor::encode_null(out);
}

pub fn encode_undefined(out: &mut Vec<u8>) {
    cbor::encode_undefined(out);
}
