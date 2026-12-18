// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/renderer_host/script_tools/script_tool_change_service.h"

#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/memory/ptr_util.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/script_tools/tool_observation_manager.h"
#include "content/browser/site_instance_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"

namespace content {

namespace {

const void* const kScriptToolChangeServiceKey = &kScriptToolChangeServiceKey;

BrowsingInstanceId GetBrowsingInstanceId(ToolObservationManager& observer) {
  return observer.observer_document()
      .GetSiteInstance()
      ->GetBrowsingInstanceId();
}

}  // namespace

// static
ScriptToolChangeService& ScriptToolChangeService::For(
    RenderFrameHostImpl& rfh) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  if (auto* service = ForIfExists(rfh)) {
    return *service;
  }
  auto new_service = base::WrapUnique(new ScriptToolChangeService());
  ScriptToolChangeService* service = new_service.get();
  CHECK_DEREF(rfh.GetBrowserContext())
      .SetUserData(kScriptToolChangeServiceKey, std::move(new_service));
  return *service;
}

// static
ScriptToolChangeService* ScriptToolChangeService::ForIfExists(
    RenderFrameHostImpl& rfh) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  // A live RenderFrameHost always has a BrowserContext.
  return static_cast<ScriptToolChangeService*>(
      CHECK_DEREF(rfh.GetBrowserContext())
          .GetUserData(kScriptToolChangeServiceKey));
}

ScriptToolChangeService::ScriptToolChangeService() = default;

// Each `ObserverList` checks that it's empty when destroyed.
ScriptToolChangeService::~ScriptToolChangeService() = default;

void ScriptToolChangeService::AddObserver(ToolObservationManager* observer) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(!is_notifying_);
  observers_[GetBrowsingInstanceId(*observer)].AddObserver(observer);
}

void ScriptToolChangeService::RemoveObserver(ToolObservationManager* observer) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(!is_notifying_);
  auto it = observers_.find(GetBrowsingInstanceId(*observer));
  CHECK(it != observers_.end());
  it->second.RemoveObserver(observer);
  if (it->second.empty()) {
    observers_.erase(it);
  }
}

void ScriptToolChangeService::NotifyToolsChanged(RenderFrameHostImpl& rfh) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  auto it = observers_.find(rfh.GetSiteInstance()->GetBrowsingInstanceId());
  if (it == observers_.end()) {
    return;
  }
  base::AutoReset<bool> notifying(&is_notifying_, true);
  for (ToolObservationManager& observer : it->second) {
    observer.OnToolsChanged(rfh);
  }
}

}  // namespace content
