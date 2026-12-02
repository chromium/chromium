// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_STDLIB_H_
#define THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_STDLIB_H_

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t nmemb, size_t size);
void *realloc(void *ptr, size_t size);
void free(void *ptr);

void exit(int status);
char *getenv(const char *name);

static inline int abs(int x) {
  return x < 0 ? -x : x;
}

#endif  // THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_STDLIB_H_
