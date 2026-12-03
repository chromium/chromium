// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_UNDO_CLOSE_TAB_TOOL_H_
#define CHROME_BROWSER_ACTOR_TOOLS_UNDO_CLOSE_TAB_TOOL_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "chrome/browser/actor/tools/tool.h"
#include "chrome/browser/actor/tools/tool_callbacks.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/tab_restore_service_observer.h"

class Profile;

namespace sessions {
class LiveTabContext;
class TabRestoreService;
}  // namespace sessions

namespace actor {

// Reopens the most recently closed tab in the target window. Closed windows,
// tab groups and split views are skipped.
class UndoCloseTabTool : public Tool,
                         public sessions::TabRestoreServiceObserver {
 public:
  // Returns the window to restore into, falling back to the last active one, or
  // null if the profile has none. The result must not be used after the
  // restore.
  using LiveTabContextResolver =
      base::RepeatingCallback<sessions::LiveTabContext*(Profile&, SessionID)>;

  static LiveTabContextResolver DefaultLiveTabContextResolver();

  UndoCloseTabTool(TaskId task_id,
                   ToolDelegate& tool_delegate,
                   SessionID window_id,
                   LiveTabContextResolver live_tab_context_resolver);
  ~UndoCloseTabTool() override;

  UndoCloseTabTool(const UndoCloseTabTool&) = delete;
  UndoCloseTabTool& operator=(const UndoCloseTabTool&) = delete;

  // Tool:
  void Validate(DeprecatedToolCallback callback) override;
  void Invoke(ToolResultCallback callback) override;
  void Cancel() override;
  std::string DebugString() const override;
  std::string JournalEvent() const override;
  std::unique_ptr<ObservationDelayController> GetObservationDelayer(
      ObservationDelayController::PageStabilityConfig page_stability_config)
      override;
  ActorSurfaceHandle GetTargetActorSurface() const override;

  // sessions::TabRestoreServiceObserver:
  void TabRestoreServiceChanged(sessions::TabRestoreService* service) override;
  void TabRestoreServiceDestroyed(
      sessions::TabRestoreService* service) override;
  void TabRestoreServiceLoaded(sessions::TabRestoreService* service) override;

 private:
  void FinishValidation(const sessions::TabRestoreService& service,
                        DeprecatedToolCallback callback);

  const SessionID window_id_;
  LiveTabContextResolver live_tab_context_resolver_;
  DeprecatedToolCallback validate_callback_;
  base::ScopedObservation<sessions::TabRestoreService,
                          sessions::TabRestoreServiceObserver>
      tab_restore_observation_{this};
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_UNDO_CLOSE_TAB_TOOL_H_
