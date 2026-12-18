// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_SCRIPT_TOOL_CHANGE_SERVICE_H_
#define CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_SCRIPT_TOOL_CHANGE_SERVICE_H_

#include <map>

#include "base/observer_list.h"
#include "base/supports_user_data.h"
#include "content/common/content_export.h"
#include "content/public/browser/browsing_instance_id.h"

namespace content {

class RenderFrameHostImpl;
class ToolObservationManager;

// Publishes changes to the script tools of each RenderFrameHost. This class is
// 1:1 with a `BrowserContext` and lives on the UI thread.
class CONTENT_EXPORT ScriptToolChangeService final
    : public base::SupportsUserData::Data {
 public:
  // Returns the `ScriptToolChangeService` for `rfh`, creating it if needed.
  static ScriptToolChangeService& For(RenderFrameHostImpl& rfh);
  // Returns null if it hasn't been created.
  static ScriptToolChangeService* ForIfExists(RenderFrameHostImpl& rfh);

  ScriptToolChangeService(const ScriptToolChangeService&) = delete;
  ScriptToolChangeService& operator=(const ScriptToolChangeService&) = delete;
  ~ScriptToolChangeService() override;

  // Invoked when script tools associated with `rfh` have changed.
  void NotifyToolsChanged(RenderFrameHostImpl& rfh);

  void AddObserver(ToolObservationManager* observer);
  void RemoveObserver(ToolObservationManager* observer);

 private:
  ScriptToolChangeService();

  using ObserverList =
      base::ObserverList<ToolObservationManager, /*check_empty=*/true>;

  // Observers keyed by the BrowsingInstance of their observer document, since
  // a document's tools are only accessible to documents in its own
  // BrowsingInstance. Empty lists are erased. This is a `std::map` because
  // `base::ObserverList` isn't movable.
  std::map<BrowsingInstanceId, ObserverList> observers_;

  // True while `NotifyToolsChanged()` iterates a list in `observers_`.
  // `RemoveObserver()` erases a list that becomes empty, which must not happen
  // to the list being iterated, so adding and removing observers is forbidden
  // meanwhile (a CHECK, not a DCHECK, since it guards a use-after-free).
  // Observers only post IPCs when notified, so they never do.
  bool is_notifying_ = false;
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_SCRIPT_TOOLS_SCRIPT_TOOL_CHANGE_SERVICE_H_
