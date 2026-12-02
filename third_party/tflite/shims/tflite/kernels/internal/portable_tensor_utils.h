// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_TFLITE_SHIMS_TFLITE_KERNELS_INTERNAL_PORTABLE_TENSOR_UTILS_H_
#define THIRD_PARTY_TFLITE_SHIMS_TFLITE_KERNELS_INTERNAL_PORTABLE_TENSOR_UTILS_H_

#include "build/buildflag.h"
#include "third_party/tflite/buildflags.h"

#if BUILDFLAG(USE_LITERT_TFLITE)
#include "third_party/litert/src/tflite/kernels/internal/portable_tensor_utils.h"
#else
#include "tensorflow/lite/kernels/internal/portable_tensor_utils.h"
#endif

#endif  // THIRD_PARTY_TFLITE_SHIMS_TFLITE_KERNELS_INTERNAL_PORTABLE_TENSOR_UTILS_H_
