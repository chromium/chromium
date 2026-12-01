// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/peerconnection/sframe_encryptor_adapter.h"

#include <utility>

#include "base/check.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/webrtc/api/sframe/sframe_encryptor_interface.h"

namespace blink {

SframeEncryptorAdapter::SframeEncryptorAdapter(
    scoped_refptr<base::SingleThreadTaskRunner> main_task_runner,
    scoped_refptr<base::SingleThreadTaskRunner> signaling_task_runner,
    scoped_refptr<webrtc::SframeEncryptorInterface> encryptor)
    : main_task_runner_(std::move(main_task_runner)),
      signaling_task_runner_(std::move(signaling_task_runner)),
      encryptor_(std::move(encryptor)) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  DCHECK(encryptor_);
}

SframeEncryptorAdapter::~SframeEncryptorAdapter() {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  signaling_task_runner_->ReleaseSoon(FROM_HERE, std::move(encryptor_));
}

void SframeEncryptorAdapter::SetEncryptionKey(
    uint64_t key_id,
    base::span<const uint8_t> key_material,
    KeyUpdateCallback callback) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  const uint64_t request_id = next_request_id_++;
  pending_callbacks_.insert(request_id, std::move(callback));

  // WebRTC copies `key_material` and reports the result on the signaling
  // thread, from where it is posted back to this adapter.
  encryptor_->SetEncryptionKey(
      key_id, key_material,
      [main_task_runner = main_task_runner_,
       weak_this = weak_factory_.GetWeakPtr(),
       request_id](webrtc::RTCError error) {
        PostCrossThreadTask(
            *main_task_runner, FROM_HERE,
            CrossThreadBindOnce(&SframeEncryptorAdapter::OnKeyUpdated,
                                weak_this, request_id, std::move(error)));
      });
}

void SframeEncryptorAdapter::OnKeyUpdated(uint64_t request_id,
                                          webrtc::RTCError error) {
  DCHECK(main_task_runner_->BelongsToCurrentThread());
  KeyUpdateCallback callback = pending_callbacks_.Take(request_id);

  DCHECK(callback);
  std::move(callback).Run(std::move(error));
}

}  // namespace blink
