// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_SIMDUTF_SIMDUTF_H_
#define THIRD_PARTY_SIMDUTF_SIMDUTF_H_

// Forwarding header for the old path. PDFium includes
// "third_party/simdutf/simdutf.h" and checks out this directory in its
// standalone build, so it cannot switch paths in the same change.
// TODO(crbug.com/502790966): Remove once PDFium includes the new path.
#include "third_party/simdutf/src/simdutf.h"  // IWYU pragma: export

#endif  // THIRD_PARTY_SIMDUTF_SIMDUTF_H_
