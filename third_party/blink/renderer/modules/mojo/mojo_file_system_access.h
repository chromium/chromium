// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_MOJO_MOJO_FILE_SYSTEM_ACCESS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_MOJO_MOJO_FILE_SYSTEM_ACCESS_H_

#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

class FileSystemFileHandle;
class MojoHandle;

class MojoFileSystemAccess final {
  STATIC_ONLY(MojoFileSystemAccess);

 public:
  // IDL interface methods:
  static MojoHandle* getFileSystemAccessTransferToken(
      FileSystemFileHandle* fs_handle);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_MOJO_MOJO_FILE_SYSTEM_ACCESS_H_
