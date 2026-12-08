// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/permission_prompt_observer.h"

#include "base/check_op.h"
#include "base/functional/bind.h"

namespace permissions {

PermissionPromptObserver::PermissionPromptObserver(
    content::WebContents* contents)
    : content::WebContentsUserData<PermissionPromptObserver>(*contents) {}

PermissionPromptObserver::~PermissionPromptObserver() = default;

void PermissionPromptObserver::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void PermissionPromptObserver::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void PermissionPromptObserver::NotifyPermissionPromptChanged(
    bool is_showing,
    const gfx::Size& prompt_size) {
  const bool was_showing = this->is_showing();
  const gfx::Size prev_size = this->prompt_size();
  direct_prompt_showing_ = is_showing;
  direct_prompt_size_ = is_showing ? prompt_size : gfx::Size();
  MaybeDispatchChanged(was_showing, prev_size);
}

base::ScopedClosureRunner PermissionPromptObserver::CreatePromptShowingScope() {
  base::ScopedClosureRunner runner(
      base::BindOnce(&PermissionPromptObserver::OnPromptShowingScopeEnded,
                     weak_factory_.GetWeakPtr()));
  const bool was_showing = is_showing();
  const gfx::Size prev_size = prompt_size();
  ++prompt_showing_scope_count_;
  MaybeDispatchChanged(was_showing, prev_size);
  return runner;
}

void PermissionPromptObserver::OnPromptShowingScopeEnded() {
  CHECK_GT(prompt_showing_scope_count_, 0u);
  const bool was_showing = is_showing();
  const gfx::Size prev_size = prompt_size();
  --prompt_showing_scope_count_;
  MaybeDispatchChanged(was_showing, prev_size);
}

void PermissionPromptObserver::MaybeDispatchChanged(
    bool was_showing,
    const gfx::Size& prev_size) {
  const bool now_showing = is_showing();
  const gfx::Size now_size = prompt_size();
  if (now_showing == was_showing && now_size == prev_size) {
    return;
  }
  for (Observer& observer : observers_) {
    observer.OnPermissionPromptChanged(now_showing, now_size);
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(PermissionPromptObserver);

}  // namespace permissions
