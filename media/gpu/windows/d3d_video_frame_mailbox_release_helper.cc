// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/gpu/windows/d3d_video_frame_mailbox_release_helper.h"

#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/common/scheduling_priority.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "gpu/command_buffer/service/scheduler.h"
#include "media/base/media_log.h"

namespace media {

D3DVideoFrameMailboxReleaseHelper::D3DVideoFrameMailboxReleaseHelper(
    std::unique_ptr<MediaLog> media_log,
    scoped_refptr<base::SingleThreadTaskRunner> gpu_task_runner,
    gpu::Scheduler* gpu_scheduler)
    : media_log_(std::move(media_log)),
      gpu_task_runner_(std::move(gpu_task_runner)),
      gpu_scheduler_(gpu_scheduler) {
  // May be called from any thread.
  CHECK(gpu_task_runner_);
  DETACH_FROM_THREAD(thread_checker_);
}

D3DVideoFrameMailboxReleaseHelper::~D3DVideoFrameMailboxReleaseHelper() {
  if (!wait_sequence_id_.is_null()) {
    gpu_scheduler_->DestroySequence(wait_sequence_id_);
  }
}

void D3DVideoFrameMailboxReleaseHelper::Initialize(InitCB init_cb) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

  if (!gpu_scheduler_) {
    if (media_log_) {
      MEDIA_LOG(ERROR, media_log_) << "Failed to get GPU scheduler.";
    }

    std::move(init_cb).Run(false, ReleaseMailboxCB());
    return;
  }

  CHECK(wait_sequence_id_.is_null());
  wait_sequence_id_ = gpu_scheduler_->CreateSequence(
      gpu::SchedulingPriority::kNormal, gpu_task_runner_);

  // Note: Since this is a RefCounted class it can't own any callbacks that are
  // bound to itself or the ref count will never reach zero and thus leak.
  std::move(init_cb).Run(
      true, base::BindPostTaskToCurrentDefault(base::BindRepeating(
                &D3DVideoFrameMailboxReleaseHelper::OnMailboxReleased, this)));
}

void D3DVideoFrameMailboxReleaseHelper::OnMailboxReleased(
    base::OnceClosure wait_complete_cb,
    scoped_refptr<gpu::ClientSharedImage> shared_image,
    const gpu::SyncToken& sync_token) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  CHECK(gpu_scheduler_);
  CHECK(!wait_sequence_id_.is_null());
  gpu_scheduler_->ScheduleTask(gpu::Scheduler::Task(
      wait_sequence_id_,
      base::BindOnce(&D3DVideoFrameMailboxReleaseHelper::OnSyncTokenReleased,
                     this, std::move(wait_complete_cb)),
      shared_image->GetSyncTokensForVideoFrame(sync_token)));
}

void D3DVideoFrameMailboxReleaseHelper::OnSyncTokenReleased(
    base::OnceClosure wait_complete_cb) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);

  std::move(wait_complete_cb).Run();
}

}  // namespace media
