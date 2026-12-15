// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#[path = "translit/custom_transliterator.rs"]
mod custom_transliterator;

use custom_transliterator::TransliteratorChain;

#[cxx::bridge(namespace = "base::i18n::translit_ffi")]
mod ffi {
    extern "Rust" {
        type TransliteratorWrapper;
        fn create_from_id(id: &[u8]) -> Box<TransliteratorWrapper>;
        fn is_valid(t: &TransliteratorWrapper) -> bool;
        fn transliterate_utf16(t: &TransliteratorWrapper, text: &[u16]) -> String;
    }
}

struct TransliteratorWrapper(Option<TransliteratorChain>);

fn create_from_id(id: &[u8]) -> Box<TransliteratorWrapper> {
    let inner = std::str::from_utf8(id).ok().and_then(TransliteratorChain::try_from_id);
    Box::new(TransliteratorWrapper(inner))
}

fn is_valid(t: &TransliteratorWrapper) -> bool {
    t.0.is_some()
}

/// Decodes a UTF-16 slice to a UTF-8 `String`, replacing any unpaired
/// surrogates with U+FFFD and fast-pathing any contiguous ASCII prefix.
fn utf16_to_string(text: &[u16]) -> String {
    let mut out = String::with_capacity(text.len());
    let non_ascii_pos = text.iter().position(|&u| u >= 0x80).unwrap_or(text.len());
    let (ascii_prefix, rest) = text.split_at(non_ascii_pos);
    out.extend(ascii_prefix.iter().map(|&u| u as u8 as char));
    if !rest.is_empty() {
        out.extend(
            char::decode_utf16(rest.iter().copied())
                .map(|r| r.unwrap_or(char::REPLACEMENT_CHARACTER)),
        );
    }
    out
}

fn transliterate_utf16(t: &TransliteratorWrapper, text: &[u16]) -> String {
    let input = utf16_to_string(text);
    match &t.0 {
        Some(chain) => chain.transliterate(input),
        None => input,
    }
}
