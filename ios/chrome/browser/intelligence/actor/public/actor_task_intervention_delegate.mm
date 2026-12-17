// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/public/actor_task_intervention_delegate.h"

#import "base/check.h"
#import "base/check_op.h"

namespace actor {

TakeoverPrompt::TakeoverPrompt(NSString* message,
                               ProceduralBlock start_callback)
    : message_([message copy]), start_callback_([start_callback copy]) {
  CHECK_GT(message_.length, 0u);
  CHECK(start_callback_);
}

TakeoverPrompt::TakeoverPrompt(const TakeoverPrompt&) = default;
TakeoverPrompt& TakeoverPrompt::operator=(const TakeoverPrompt&) = default;
TakeoverPrompt::TakeoverPrompt(TakeoverPrompt&&) noexcept = default;
TakeoverPrompt& TakeoverPrompt::operator=(TakeoverPrompt&&) noexcept = default;
TakeoverPrompt::~TakeoverPrompt() = default;

}  // namespace actor
