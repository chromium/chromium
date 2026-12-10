// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_GLIC_INSTANCE_H_
#define CHROME_BROWSER_GLIC_PUBLIC_GLIC_INSTANCE_H_

#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/glic_instance_id.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "mojo/public/cpp/bindings/pending_remote.h"

class BrowserWindowInterface;
namespace views {
class Widget;
}  // namespace views

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

class GlicActorTaskManager;
class GlicExperimentalTriggeringManager;
class Host;
class GlicSharingManager;

struct ConversationInfo {
  ConversationInfo();
  ConversationInfo(InstanceId instance_id, std::string title);
  ~ConversationInfo();
  ConversationInfo(const ConversationInfo&);
  ConversationInfo& operator=(const ConversationInfo&);

  InstanceId instance_id;
  std::string title;
};

// Public interface for one instance of the glic web client.
class GlicInstance {
 public:
  virtual ~GlicInstance();

  virtual bool IsShowing() const = 0;
  virtual bool IsActive() = 0;

  // Returns the current panel state.
  virtual ObservableValueView<mojom::PanelState>& GetPanelState() const = 0;

  // TODO(b/501233062): Remove from the public interface once the existing
  // user has migrated away from the API.
  using DestructionCallback = base::OnceCallback<void(GlicInstance*)>;
  virtual base::CallbackListSubscription RegisterWillBeDestroyed(
      DestructionCallback callback) = 0;

  // Delivers additional context to the web client of an instance that already
  // exists, without starting an invocation. If the client isn't connected yet
  // the context is queued, keeping only the latest value per
  // `AdditionalContextSource`.
  //
  // Use this for passive context updates to an instance that is already
  // showing (e.g. keeping the panel's selection chip in sync with the page).
  // Anything that needs to show or target a surface, resolve a conversation,
  // or carry a prompt must go through the invoke API instead; invoke also
  // records the invocation as a user journey in metrics, which a background
  // context update is not.
  virtual void SendAdditionalContext(mojom::AdditionalContextPtr context) = 0;

  // Sends a blocked data-transfer action notice to this instance's web client
  // if one exists.
  virtual void NotifyDataTransferActionsBlocked(
      mojom::DataTransferActionsBlockedNoticePtr notice) = 0;

  // Focuses the instance if it is active.
  // More specifically, it will focus the active embedder.
  virtual void FocusIfActive() = 0;

  // Returns true if the web client last reported audio (live) mode. The mode
  // is sticky once reported, so combine with IsShowing() to decide whether a
  // live conversation is actually in front of the user.
  virtual bool IsLiveMode() const = 0;

  // Notifies the instance that a row in the actor task list bubble was clicked.
  // TODO(b/512866173): Look into migrating this usage to the invoke API.
  virtual void NotifyActorTaskListRowClicked(int32_t task_id) = 0;

  // Gets the window size of the active embedder.
  virtual gfx::Size GetPanelSize() = 0;

  // Gets the invoke target that points at the currently active embedder for the
  // instance. If there is no active embedder, uses fallback_surface.
  virtual Target GetInvokeTarget(Target::Surface fallback_surface) = 0;

  // Get this instance's unique identifier.
  virtual const InstanceId& id() const = 0;

  // Get the current conversation ID for this instance.
  virtual std::optional<std::string> conversation_id() const = 0;

  // Get the current conversation title for this instance.
  virtual std::string conversation_title() const = 0;

  // Returns the timestamp when the instance last became active.
  virtual base::Time GetLastActivationTimestamp() const = 0;

  // Returns the duration since the instance was last active.
  // Returns base::TimeDelta() if the instance is currently active.
  virtual base::TimeDelta GetTimeSinceLastActive() const = 0;

  // Returns the duration since the user last submitted a prompt to a
  // conversation in this instance. Returns base::TimeDelta::Max() if no prompt
  // has been submitted yet.
  virtual base::TimeDelta GetTimeSinceLastPromptSubmission() const = 0;

  // Returns the initial invocation source for this instance if one was set.
  virtual std::optional<mojom::InvocationSource> GetInitialInvocationSource()
      const = 0;

  virtual GlicActorTaskManager* GetActorTaskManager() = 0;
  virtual GlicExperimentalTriggeringManager*
  GetExperimentalTriggeringManager() = 0;

  // Returns true if the instance is currently performing an actuation task.
  virtual bool IsActuating() const = 0;

  // Returns true if the instance has a surface (a bound tab or a floating
  // panel) that a `LastActiveOrNew` invoke target can resolve to.
  virtual bool HasLiveSurface() const = 0;

  // Cancels ongoing actuation task if one exists.
  virtual void CancelTask() = 0;

  // Returns true if an invocation that sends an invoke to the web client is in
  // progress on the instance. Invocations that only show the UI don't count.
  virtual bool IsInvoking() const = 0;

  // Cancels any ongoing invocation if one exists.
  virtual void CancelInvoke() = 0;

  // Exposes basic pinning controls to external Chrome consumers.
  virtual GlicSharingManager* GetSharingManager() = 0;

  // Returns true if the instance is currently hibernated (its WebContents are
  // not loaded).
  virtual bool IsHibernated() const = 0;

  // Triggers sending skill previews to the web client.
  virtual void UpdateSkillPreviews(
      std::optional<tabs::TabInterface*> updated_tab) = 0;
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_PUBLIC_GLIC_INSTANCE_H_
