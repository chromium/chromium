// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/cast/test/fake_video_encode_accelerator_factory.h"

#include <utility>

#include "base/task/single_thread_task_runner.h"

namespace media::cast {

FakeVideoEncodeAcceleratorFactory::FakeVideoEncodeAcceleratorFactory(
    const scoped_refptr<base::SingleThreadTaskRunner>& task_runner)
    : task_runner_(task_runner) {}

FakeVideoEncodeAcceleratorFactory::~FakeVideoEncodeAcceleratorFactory() =
    default;

void FakeVideoEncodeAcceleratorFactory::SetInitializationWillSucceed(
    bool will_init_succeed) {
  will_init_succeed_ = will_init_succeed;
}

std::unique_ptr<media::VideoEncodeAccelerator>
FakeVideoEncodeAcceleratorFactory::CreateVideoEncodeAcceleratorSync() {
  FakeVideoEncodeAccelerator* const vea =
      new FakeVideoEncodeAccelerator(task_runner_);
  vea->SetWillInitializationSucceed(will_init_succeed_);
  ++vea_response_count_;

  return std::unique_ptr<media::VideoEncodeAccelerator>(std::move(vea));
}

}  // namespace media::cast
