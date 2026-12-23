// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mojo/mojo_file_system_access.h"

#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/system/handle.h"
#include "third_party/blink/renderer/core/mojo/mojo_handle.h"
#include "third_party/blink/renderer/modules/file_system_access/file_system_file_handle.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

// static
MojoHandle* MojoFileSystemAccess::getFileSystemAccessTransferToken(
    FileSystemFileHandle* fs_handle) {
  return MakeGarbageCollected<MojoHandle>(
      mojo::ScopedHandleBase<mojo::Handle>::From(
          fs_handle->Transfer().PassPipe()));
}

}  // namespace blink
