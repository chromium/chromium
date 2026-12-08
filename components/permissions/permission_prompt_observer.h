// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERMISSIONS_PERMISSION_PROMPT_OBSERVER_H_
#define COMPONENTS_PERMISSIONS_PERMISSION_PROMPT_OBSERVER_H_

#include <cstddef>

#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "content/public/browser/web_contents_user_data.h"
#include "ui/gfx/geometry/size.h"

namespace permissions {

// Notifies observers when a visible blocking permission prompt UI (such as a
// desktop prompt bubble, chip bubble, or Android modal/reprompt flow) is shown,
// hidden, or resized. Prefer this over `PermissionRequestManager::Observer`
// when tracking visible prompt UI bounds or Android OS reprompts outside
// `PermissionRequestManager` (rather than the full request lifecycle, which
// also includes non-blocking quiet chips/icons and hidden-tab queued requests).
class PermissionPromptObserver
    : public content::WebContentsUserData<PermissionPromptObserver> {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when a permission prompt is shown, hidden (via out of focus or
    // choosing an option), or resized. `prompt_size` represents the size bounds
    // (width/height) of the prompt bubble, which is only valid and non-empty if
    // `is_showing` is true.
    virtual void OnPermissionPromptChanged(bool is_showing,
                                           const gfx::Size& prompt_size) = 0;
  };

  ~PermissionPromptObserver() override;

  void AddObserver(Observer* observer);

  void RemoveObserver(Observer* observer);

  void NotifyPermissionPromptChanged(bool is_showing,
                                     const gfx::Size& prompt_size);

  // Marks a permission prompt flow as active until the returned runner runs or
  // is destroyed. Multiple active prompt sources are combined so observers are
  // only notified `is_showing = false` once all active sources have finished.
  [[nodiscard]] base::ScopedClosureRunner CreatePromptShowingScope();

  bool is_showing() const {
    return direct_prompt_showing_ || prompt_showing_scope_count_ > 0;
  }

  gfx::Size prompt_size() const {
    return direct_prompt_showing_ ? direct_prompt_size_ : gfx::Size();
  }

 private:
  friend class content::WebContentsUserData<PermissionPromptObserver>;

  explicit PermissionPromptObserver(content::WebContents* contents);

  void OnPromptShowingScopeEnded();
  void MaybeDispatchChanged(bool was_showing, const gfx::Size& prev_size);

  base::ObserverList<Observer> observers_;
  bool direct_prompt_showing_ = false;
  gfx::Size direct_prompt_size_;
  size_t prompt_showing_scope_count_ = 0;

  base::WeakPtrFactory<PermissionPromptObserver> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace permissions

#endif  // COMPONENTS_PERMISSIONS_PERMISSION_PROMPT_OBSERVER_H_
