// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_PLATFORM_WIDGET_DELAYED_LAYER_TREE_VIEW_RELEASER_H_
#define THIRD_PARTY_BLINK_RENDERER_PLATFORM_WIDGET_DELAYED_LAYER_TREE_VIEW_RELEASER_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "third_party/blink/renderer/platform/platform_export.h"

namespace base {
class SingleThreadTaskRunner;
}  // namespace base

namespace blink {

class LayerTreeView;
class WidgetInputHandlerManager;

namespace scheduler {
class WidgetScheduler;
}  // namespace scheduler

// Schedules teardown of a detached widget's compositor and scheduler on
// `cleanup_runner`. When `delay_release` is true and post-FCP deferral is
// enabled on an eligible device, defers teardown past the initial delay until
// visible ordinary main frames finish First Contentful Paint presentation or a
// fallback/eviction trigger fires.
PLATFORM_EXPORT void ScheduleLayerTreeViewRelease(
    scoped_refptr<base::SingleThreadTaskRunner> cleanup_runner,
    scoped_refptr<scheduler::WidgetScheduler> scheduler,
    scoped_refptr<WidgetInputHandlerManager> manager,
    std::unique_ptr<LayerTreeView> view,
    bool delay_release);

// Prompts any currently deferred `LayerTreeView` releaser to recheck deferral
// conditions immediately instead of waiting for its next retry tick.
PLATFORM_EXPORT void NotifyPendingDelayedLayerTreeViewReleaser();

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_PLATFORM_WIDGET_DELAYED_LAYER_TREE_VIEW_RELEASER_H_
