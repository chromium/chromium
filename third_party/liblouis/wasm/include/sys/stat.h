// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_SYS_STAT_H_
#define THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_SYS_STAT_H_

#include <stddef.h>

struct stat {
  unsigned int st_mode;
  size_t st_size;
};

#define S_IFDIR 0040000
#define S_IFREG 0100000

#define S_ISDIR(m) (((m) & 0170000) == S_IFDIR)
#define S_ISREG(m) (((m) & 0170000) == S_IFREG)

int stat(const char *pathname, struct stat *statbuf);

#endif  // THIRD_PARTY_LIBLOUIS_WASM_INCLUDE_SYS_STAT_H_
