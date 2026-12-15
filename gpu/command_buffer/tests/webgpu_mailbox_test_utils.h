// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_COMMAND_BUFFER_TESTS_WEBGPU_MAILBOX_TEST_UTILS_H_
#define GPU_COMMAND_BUFFER_TESTS_WEBGPU_MAILBOX_TEST_UTILS_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <vector>

namespace viz {
class TestGpuServiceHolder;
}

namespace gpu {

struct Mailbox;

// Helpers for webgpu_mailbox_unittest.cc that need GPU service headers. Those
// can't be included together with the Dawn wire client headers that the tests
// use. All of these have to be called on the GPU main thread, and `holder`
// must not be null.

// Returns whether Skia renders with GL in the shared context. Returns nullopt
// if there is no shared context, e.g. because Skia couldn't be initialized.
std::optional<bool> SharedContextUsesGLForSkia(
    viz::TestGpuServiceHolder* holder);

// Creates `count` GL textures in the shared GL context and returns their names.
std::vector<uint32_t> CreateGLTexturesInSharedContext(
    viz::TestGpuServiceHolder* holder,
    size_t count);

void DeleteGLTexturesInSharedContext(viz::TestGpuServiceHolder* holder,
                                     const std::vector<uint32_t>& textures);

struct SharedContextGLTextureInfo {
  uint32_t service_id = 0;
  // Whether `service_id` names a texture in the shared GL context.
  bool exists = false;
};

// Returns information about the GL passthrough texture of `mailbox`, as seen
// from the shared GL context. Returns nullopt if there is no such texture.
std::optional<SharedContextGLTextureInfo> GetGLTextureInSharedContext(
    viz::TestGpuServiceHolder* holder,
    const Mailbox& mailbox);

}  // namespace gpu

#endif  // GPU_COMMAND_BUFFER_TESTS_WEBGPU_MAILBOX_TEST_UTILS_H_
