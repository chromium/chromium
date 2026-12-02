// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_TFLITE_SHIMS_TFLITE_C_C_API_TYPES_H_
#define THIRD_PARTY_TFLITE_SHIMS_TFLITE_C_C_API_TYPES_H_

#include "build/buildflag.h"
#include "third_party/tflite/buildflags.h"

#if BUILDFLAG(USE_LITERT_TFLITE)
#include "third_party/litert/src/tflite/c/c_api_types.h"
#else
#include "tensorflow/lite/c/c_api_types.h"
#endif

#endif  // THIRD_PARTY_TFLITE_SHIMS_TFLITE_C_C_API_TYPES_H_
