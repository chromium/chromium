// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_TOOLS_FUZZERS_MOJO_PARSE_MESSAGE_FUZZER_COMMON_H_
#define MOJO_PUBLIC_TOOLS_FUZZERS_MOJO_PARSE_MESSAGE_FUZZER_COMMON_H_

#include <stdint.h>

#include "base/containers/span.h"
#include "base/functional/callback_forward.h"

namespace mojo_parse_message_fuzzer {

// Wraps `data` in a Mojo message and runs it through header validation,
// payload validation and dispatch to a fuzz::mojom::FuzzInterface impl, and
// then performs the supplied callback after running. Must be called on a
// task runner with Mojo core initialized. Shared by mojo_parse_message_fuzzer
// and mojo_parse_message_fuzztests.
void FuzzMessage(base::span<const uint8_t> data,
                 base::OnceClosure quit_closure);

}  // namespace mojo_parse_message_fuzzer

#endif  // MOJO_PUBLIC_TOOLS_FUZZERS_MOJO_PARSE_MESSAGE_FUZZER_COMMON_H_
