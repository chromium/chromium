// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_TFLITE_SHIMS_TFLITE_MINIMAL_LOGGING_H_
#define THIRD_PARTY_TFLITE_SHIMS_TFLITE_MINIMAL_LOGGING_H_

#include "build/buildflag.h"
#include "third_party/tflite/buildflags.h"

#if BUILDFLAG(USE_LITERT_TFLITE)
#include "third_party/litert/src/tflite/minimal_logging.h"
#else
#include "tensorflow/lite/minimal_logging.h"
#endif

#endif  // THIRD_PARTY_TFLITE_SHIMS_TFLITE_MINIMAL_LOGGING_H_
