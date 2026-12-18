// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_GPU_WINDOWS_D3D_VIDEO_FRAME_MAILBOX_RELEASE_HELPER_H_
#define MEDIA_GPU_WINDOWS_D3D_VIDEO_FRAME_MAILBOX_RELEASE_HELPER_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/threading/thread_checker.h"
#include "gpu/command_buffer/service/sequence_id.h"
#include "media/gpu/media_gpu_export.h"

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace gpu {
class ClientSharedImage;
class Scheduler;
struct SyncToken;
}  // namespace gpu

namespace media {

class MediaLog;

// Waits for SyncTokens during mailbox release for D3DVideoDecoder frames. May
// only be used on the GPU main thread. May destruct on any thread.
class MEDIA_GPU_EXPORT D3DVideoFrameMailboxReleaseHelper
    : public base::RefCountedThreadSafe<D3DVideoFrameMailboxReleaseHelper> {
 public:
  REQUIRE_ADOPTION_FOR_REFCOUNTED_TYPE();

  // May be constructed on any thread.
  D3DVideoFrameMailboxReleaseHelper(
      std::unique_ptr<MediaLog> media_log,
      scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
      gpu::Scheduler* gpu_scheduler);

  D3DVideoFrameMailboxReleaseHelper(const D3DVideoFrameMailboxReleaseHelper&) =
      delete;
  D3DVideoFrameMailboxReleaseHelper& operator=(
      const D3DVideoFrameMailboxReleaseHelper&) = delete;

  // Callback to us to wait for a sync token, then call a closure.
  using ReleaseMailboxCB =
      base::RepeatingCallback<void(base::OnceClosure,
                                   scoped_refptr<gpu::ClientSharedImage>,
                                   const gpu::SyncToken&)>;
  using InitCB = base::OnceCallback<void(bool success, ReleaseMailboxCB)>;

  // We will call back |init_cb| with the init status.
  void Initialize(InitCB init_cb);

 private:
  friend class base::RefCountedThreadSafe<D3DVideoFrameMailboxReleaseHelper>;
  ~D3DVideoFrameMailboxReleaseHelper();

  // Called to wait on |sync_token|, and call |wait_complete_cb| when done.
  void OnMailboxReleased(base::OnceClosure wait_complete_cb,
                         scoped_refptr<gpu::ClientSharedImage> shared_image,
                         const gpu::SyncToken& sync_token);

  void OnSyncTokenReleased(base::OnceClosure);

  std::unique_ptr<MediaLog> media_log_;

  const scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner_;
  const raw_ptr<gpu::Scheduler> gpu_scheduler_;
  gpu::SequenceId wait_sequence_id_;

  // Has thread affinity -- must be run on the gpu main thread.
  THREAD_CHECKER(thread_checker_);
};

}  // namespace media

#endif  // MEDIA_GPU_WINDOWS_D3D_VIDEO_FRAME_MAILBOX_RELEASE_HELPER_H_
