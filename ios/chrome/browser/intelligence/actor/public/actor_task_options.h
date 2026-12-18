// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_OPTIONS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_OPTIONS_H_

#import <string>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/actor/core/task_source_info.h"
#import "ios/chrome/browser/intelligence/actor/public/host_suffix.h"

namespace web {
class WebState;
}  // namespace web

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

  // Pre-approved sensitive site host suffixes confirmed by the user.
  std::vector<HostSuffix> preapproved_sensitive_sites;

  // Optional initial WebState attached and observed synchronously on
  // activation. Leave null for a task with no initial tab; if non-null and
  // destroyed or not in an allowed browser for the service's profile when
  // creation runs, creation fails closed.
  raw_ptr<web::WebState> initial_web_state = nullptr;
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_PUBLIC_ACTOR_TASK_OPTIONS_H_
