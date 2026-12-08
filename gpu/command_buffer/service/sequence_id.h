// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_COMMAND_BUFFER_SERVICE_SEQUENCE_ID_H_
#define GPU_COMMAND_BUFFER_SERVICE_SEQUENCE_ID_H_

#include "base/types/id_type.h"

namespace gpu {

class SyncPointOrderData;
using SequenceId = base::IdTypeU32<SyncPointOrderData>;

// Distinct identifier for wait-only gpu::Scheduler sequences created via
// Scheduler::CreateWaitSequence(), preventing misuse with full sequence APIs.
class WaitSequenceTag;
using WaitSequenceId = base::IdTypeU32<WaitSequenceTag>;

}  // namespace gpu

#endif  // GPU_COMMAND_BUFFER_SERVICE_SEQUENCE_ID_H_
