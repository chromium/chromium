// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

//! Rust implementation of `net::ParseWebSocketExtensions` (RFC 6455 Section
//! 9.1).

chromium::import! {
    "//net:websocket_extension_parser_ffi_rs_api" as ffi;
}

use ffi::Extensions;

// Return true if the byte is HTTP "linear white space" (SP | HT).
#[must_use]
fn is_lws(c: u8) -> bool {
    c == b' ' || c == b'\t'
}

// Whether the byte is a valid `tchar` as defined in RFC 7230 Section 3.2.6.
#[must_use]
fn is_token_char(c: u8) -> bool {
    matches!(
        c,
        b'!' | b'#' | b'$' | b'%' | b'&' | b'\'' | b'*' | b'+' | b'-' | b'.'
            | b'0'..=b'9' | b'A'..=b'Z' | b'^' | b'_' | b'`' | b'a'..=b'z' | b'|' | b'~'
    )
}

struct WebSocketExtensionParser<'a> {
    // Unprocessed part of the input string.
    remaining: &'a [u8],
}

impl<'a> WebSocketExtensionParser<'a> {
    fn new(data: &'a [u8]) -> Self {
        Self { remaining: data }
    }

    #[must_use]
    fn parse(mut self, extensions: &mut Extensions<'_>) -> bool {
        loop {
            if !self.consume_extension(extensions) {
                return false;
            }
            if !self.consume_spaces_then_consume_if_match(b',') {
                break;
            }
        }

        self.remaining.is_empty()
    }

    #[must_use]
    fn consume_extension(&mut self, extensions: &mut Extensions<'_>) -> bool {
        let Some(name) = self.consume_token() else {
            return false;
        };
        extensions.AddExtension(name.into());

        while self.consume_spaces_then_consume_if_match(b';') {
            if !self.consume_extension_parameter(extensions) {
                return false;
            }
        }

        true
    }

    #[must_use]
    fn consume_extension_parameter(&mut self, extensions: &mut Extensions<'_>) -> bool {
        let Some(name) = self.consume_token() else {
            return false;
        };

        if !self.consume_spaces_then_consume_if_match(b'=') {
            extensions.AddParameter(name.into());
            return true;
        }

        if self.consume_spaces_then_consume_if_match(b'"') {
            let Some(value) = self.consume_rest_of_quoted_token() else {
                return false;
            };
            extensions.AddParameterWithValue(name.into(), value.as_slice().into());
        } else {
            let Some(value) = self.consume_token() else {
                return false;
            };
            extensions.AddParameterWithValue(name.into(), value.into());
        }
        true
    }

    fn consume_token(&mut self) -> Option<&'a [u8]> {
        self.consume_spaces();
        let count = self.remaining.iter().take_while(|&&c| is_token_char(c)).count();
        if count == 0 {
            return None;
        }
        let (token, rest) = self.remaining.split_at(count);
        self.remaining = rest;
        Some(token)
    }

    // Consumes the remainder of a quoted-string parameter value after the
    // opening '"' has been consumed. Per RFC 6455 Section 9.1, the unescaped
    // value must be a valid non-empty token.
    fn consume_rest_of_quoted_token(&mut self) -> Option<Vec<u8>> {
        let mut token = Vec::new();
        while let Some((&first, rest)) = self.remaining.split_first() {
            self.remaining = rest;
            let mut c = first;
            if c == b'"' {
                if token.is_empty() {
                    return None;
                }
                return Some(token);
            }
            if c == b'\\' {
                let (&escaped, rest) = self.remaining.split_first()?;
                self.remaining = rest;
                c = escaped;
            }
            if !is_token_char(c) {
                return None;
            }
            token.push(c);
        }
        None
    }

    fn consume_spaces(&mut self) {
        while let Some((&c, rest)) = self.remaining.split_first() {
            if !is_lws(c) {
                break;
            }
            self.remaining = rest;
        }
    }

    #[must_use]
    fn consume_spaces_then_consume_if_match(&mut self, c: u8) -> bool {
        self.consume_spaces();
        let Some(rest) = self.remaining.strip_prefix(&[c]) else {
            return false;
        };
        self.remaining = rest;
        true
    }
}

/// Parses a `Sec-WebSocket-Extensions` header value per RFC 6455 Section 9.1,
/// appending parsed extensions and parameters to `extensions`.
///
/// Returns `true` if the entire input is valid. Returns `false` on syntax
/// error, in which case `extensions` may contain partially parsed entries that
/// the caller should discard.
#[must_use]
pub fn parse_websocket_extensions(data: &[u8], mut extensions: Extensions<'_>) -> bool {
    WebSocketExtensionParser::new(data).parse(&mut extensions)
}
