// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/open_from_clipboard/clipboard_async_wrapper_ios.h"

#import <utility>

#import "base/functional/bind.h"
#import "base/location.h"
#import "base/task/lazy_thread_pool_task_runner.h"
#import "base/task/sequenced_task_runner.h"

namespace {

// Shared sequenced task runner so consecutive `GetGeneralPasteboard()` calls
// from the same sequence complete and post their replies in FIFO order.
base::LazyThreadPoolSequencedTaskRunner g_pasteboard_task_runner =
    LAZY_THREAD_POOL_SEQUENCED_TASK_RUNNER_INITIALIZER(
        base::TaskTraits(base::MayBlock()));

}  // namespace

void GetGeneralPasteboard(PasteboardCallback callback) {
  g_pasteboard_task_runner.Get()->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(^{
        return UIPasteboard.generalPasteboard;
      }),
      std::move(callback));
}
