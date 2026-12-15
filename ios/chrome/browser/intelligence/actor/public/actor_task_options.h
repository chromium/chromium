// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_OPTIONS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_OPTIONS_H_

#import <string>
#import <vector>

#import "base/memory/weak_ptr.h"
#import "components/actor/core/task_source_info.h"

namespace actor {

class EnterprisePolicyChecker;

// Configuration options passed to `ActorService::CreateTask()`.
struct ActorTaskOptions {
  ActorTaskOptions(std::string title,
                   TaskSourceInfo source_info,
                   base::WeakPtr<EnterprisePolicyChecker> policy_checker);
  ActorTaskOptions(const ActorTaskOptions&) = delete;
  ActorTaskOptions& operator=(const ActorTaskOptions&) = delete;
  ActorTaskOptions(ActorTaskOptions&& other) noexcept;
  ActorTaskOptions& operator=(ActorTaskOptions&& other) noexcept;
  ~ActorTaskOptions();

  // Human-readable title for the task.
  std::string title;

  // Identifies the client requesting the task.
  TaskSourceInfo source_info;

  // Gates web actuation and URL origin checks for this task; null or
  // invalidated checkers fail closed.
  base::WeakPtr<EnterprisePolicyChecker> policy_checker;

  // Whether the task is permitted to act on incognito WebStates.
  bool allow_incognito_web_states = false;

  // Normalized, lowercase, `www.`-stripped host suffixes of pre-approved
  // sensitive sites.
  std::vector<std::string> preapproved_sensitive_sites;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_OPTIONS_H_
