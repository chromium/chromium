// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/critical_action_url_resolver.h"

#include <cstdint>
#include <optional>

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/task_id.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"

namespace enterprise_connectors {

CriticalActionPageUrl ResolveCriticalActionPageUrl(
    actor::ActorKeyedService* actor_service,
    const critical_actions::CriticalActionEntry& entry,
    std::optional<int64_t> navigation_id) {
  // The actor logs the task ID as a decimal number, and as an empty string if
  // the ID is null.
  int task_id_value = 0;
  if (!base::StringToInt(entry.actor_task_id, &task_id_value) ||
      actor::TaskId(task_id_value).is_null()) {
    return {CriticalActionUrlResolution::kNoTaskId, GURL()};
  }

  // Only active tasks can be looked up: a task that has stopped is not found.
  const actor::ActorTask* task =
      actor_service ? actor_service->GetTask(actor::TaskId(task_id_value))
                    : nullptr;
  if (!task) {
    return {CriticalActionUrlResolution::kTaskNotFound, GURL()};
  }

  // The surface is resolved through the profile's registry, the same way the
  // actor resolves it for the navigation ID it logs the action with. That
  // covers a headless page as well as a tab.
  const actor::ActorSurface* surface = actor_service->GetSurfaceRegistry().Get(
      task->GetLastActuatedActorSurface());
  content::WebContents* contents =
      surface ? surface->GetWebContents() : nullptr;
  if (!contents) {
    return {CriticalActionUrlResolution::kNoSurface, GURL()};
  }

  const CriticalActionUrlResolution resolution = ClassifyUrlResolution(
      navigation_id, contents->GetPrimaryMainFrame()->GetNavigationId());
  if (resolution != CriticalActionUrlResolution::kResolved) {
    return {resolution, GURL()};
  }
  return {resolution, contents->GetLastCommittedURL()};
}

CriticalActionUrlResolution ClassifyUrlResolution(
    std::optional<int64_t> entry_navigation_id,
    int64_t surface_navigation_id) {
  // 0 is not a real navigation ID: the caller that logged the action had none.
  if (!entry_navigation_id.has_value() || *entry_navigation_id == 0) {
    return CriticalActionUrlResolution::kUnverified;
  }
  return *entry_navigation_id == surface_navigation_id
             ? CriticalActionUrlResolution::kResolved
             : CriticalActionUrlResolution::kNavigationMismatch;
}

}  // namespace enterprise_connectors
