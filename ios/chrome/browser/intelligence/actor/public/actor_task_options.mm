// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/public/actor_task_options.h"

#import <string>
#import <utility>

namespace actor {

ActorTaskOptions::ActorTaskOptions(
    std::string title,
    TaskSourceInfo source_info,
    base::WeakPtr<EnterprisePolicyChecker> policy_checker)
    : title(std::move(title)),
      source_info(std::move(source_info)),
      policy_checker(std::move(policy_checker)) {}

ActorTaskOptions::ActorTaskOptions(ActorTaskOptions&& other) noexcept = default;

ActorTaskOptions& ActorTaskOptions::operator=(
    ActorTaskOptions&& other) noexcept = default;

ActorTaskOptions::~ActorTaskOptions() = default;

}  // namespace actor
