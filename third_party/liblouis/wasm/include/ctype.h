// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_CTYPE_H_
#define THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_CTYPE_H_

static inline int isspace(int c) {
  return c == ' ' || (c >= '\t' && c <= '\r');
}

static inline int isdigit(int c) {
  return c >= '0' && c <= '9';
}

static inline int isalpha(int c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static inline int isalnum(int c) {
  return isalpha(c) || isdigit(c);
}

static inline int isxdigit(int c) {
  return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static inline int tolower(int c) {
  return (c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c;
}

static inline int toupper(int c) {
  return (c >= 'a' && c <= 'z') ? (c - ('a' - 'A')) : c;
}

#endif  // THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_CTYPE_H_
