// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/features.h"

#include "base/feature_list.h"

namespace features {

BASE_FEATURE(kAILanguageModelOverrideConfiguration,
             base::FEATURE_ENABLED_BY_DEFAULT);

// The number of tokens to use as a buffer for generating output. At least this
// many tokens will be available between the language model token limit and the
// max model tokens.
const base::FeatureParam<int> kAILanguageModelOverrideConfigurationOutputBuffer{
    &features::kAILanguageModelOverrideConfiguration,
    "ai_language_model_output_buffer", 1024};

// Guards Prompt API responses against repetition loops by checking a bounded
// trailing suffix with `optimization_guide::HasRepeatingSuffix()`. Enabled by
// default for detection-only telemetry; set `halt` to true via Finch to cancel
// repeating responses.
// TODO(crbug.com/512149280): Move repetition checker to manifest config.
BASE_FEATURE(kAILanguageModelRepetitionGuard, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool,
                   kAILanguageModelRepetitionGuardHalt,
                   &kAILanguageModelRepetitionGuard,
                   "halt",
                   false);

// Detects responses ending with a unit of at least `min_repeat_bytes` UTF-8
// bytes repeated `min_consecutive_repeats` times (100+ bytes by default), which
// is more conservative than OnDeviceExecution's 16 x 2.
BASE_FEATURE_PARAM(int,
                   kAILanguageModelRepetitionGuardMinRepeatBytes,
                   &kAILanguageModelRepetitionGuard,
                   "min_repeat_bytes",
                   20);

BASE_FEATURE_PARAM(int,
                   kAILanguageModelRepetitionGuardMinConsecutiveRepeats,
                   &kAILanguageModelRepetitionGuard,
                   "min_consecutive_repeats",
                   5);

}  // namespace features
