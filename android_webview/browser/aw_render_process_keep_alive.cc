// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_render_process_keep_alive.h"

#include <memory>
#include <utility>

#include "android_webview/browser/aw_render_process.h"
#include "android_webview/common/aw_features.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_process_host.h"

namespace android_webview {

namespace {

const void* const kAwRenderProcessKeepAliveKey = &kAwRenderProcessKeepAliveKey;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(RendererKeepAliveEvent)
enum class RendererKeepAliveEvent {
  kReused = 0,
  // kTimedOut = 1,  // Obsolete: renderers are now kept alive indefinitely.
  kPendingReuse = 2,
  kMaxValue = kPendingReuse,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/android/enums.xml:WebViewRendererKeepAliveEvent)

void RecordKeepAliveEvent(RendererKeepAliveEvent event) {
  base::UmaHistogramEnumeration("Android.WebView.RendererKeepAlive.Event",
                                event);
}

}  // namespace

// static
AwRenderProcessKeepAlive*
AwRenderProcessKeepAlive::GetInstanceForRenderProcessHost(
    content::RenderProcessHost* host) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  AwRenderProcessKeepAlive* instance = static_cast<AwRenderProcessKeepAlive*>(
      host->GetUserData(kAwRenderProcessKeepAliveKey));
  if (!instance) {
    auto created_instance =
        base::WrapUnique(new AwRenderProcessKeepAlive(host));
    instance = created_instance.get();
    host->SetUserData(kAwRenderProcessKeepAliveKey,
                      std::move(created_instance));
  }
  return instance;
}

// static
bool AwRenderProcessKeepAlive::MarkUnusedHostAsDefaultShardIfNeeded(
    content::RenderProcessHost* render_process_host,
    bool has_shards) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!has_shards ||
      !base::FeatureList::IsEnabled(
          features::kWebViewReuseIsolatedSiteRenderer) ||
      !render_process_host || !render_process_host->IsUnused()) {
    return false;
  }
  content::BrowserContext* browser_context =
      render_process_host->GetBrowserContext();
  for (content::RenderProcessHost::iterator it =
           content::RenderProcessHost::AllHostsIterator();
       !it.IsAtEnd(); it.Advance()) {
    content::RenderProcessHost* host = it.GetCurrentValue();
    if (host != render_process_host &&
        host->GetBrowserContext() == browser_context && !host->IsSpare() &&
        !host->IsUnused()) {
      render_process_host->SetIsUsed();
      return true;
    }
  }
  return false;
}

AwRenderProcessKeepAlive::AwRenderProcessKeepAlive(
    content::RenderProcessHost* render_process_host)
    : render_process_host_(render_process_host) {}

AwRenderProcessKeepAlive::~AwRenderProcessKeepAlive() = default;

void AwRenderProcessKeepAlive::AddAwContents(bool has_shards) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // A renderer that is kept alive without any AwContents is pending reuse.
  if (kept_alive_ && aw_contents_count_ == 0) {
    RecordKeepAliveEvent(RendererKeepAliveEvent::kReused);
    base::UmaHistogramLongTimes100(
        "Android.WebView.RendererKeepAlive.TimeToReuse",
        base::TimeTicks::Now() - keep_alive_start_time_);
    if (base::FeatureList::IsEnabled(features::kWebViewPrefetchNativeLibrary)) {
      AwRenderProcess* aw_render_process =
          AwRenderProcess::GetInstanceForRenderProcessHost(
              render_process_host_);
      if (aw_render_process) {
        aw_render_process->PrefetchNativeLibrary();
      }
    }
  }
  aw_contents_count_++;
  if (MarkUnusedHostAsDefaultShardIfNeeded(render_process_host_, has_shards)) {
    marked_used_for_default_shard_ = true;
  }
  if (!kept_alive_) {
    render_process_host_->IncrementPendingReuseRefCount();
    kept_alive_ = true;
  }
}

void AwRenderProcessKeepAlive::RemoveAwContents() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK_GT(aw_contents_count_, 0);
  aw_contents_count_--;
  if (aw_contents_count_ == 0 && kept_alive_) {
    // An unused host without a running process isn't worth keeping. The next
    // WebView would pick it and start it, even if its first navigation then
    // moves to another renderer, and it would count towards the process limit
    // of every shard. The same goes for a host that was only marked as used
    // for the default shard.
    if ((render_process_host_->IsUnused() || marked_used_for_default_shard_) &&
        !render_process_host_->IsInitializedAndNotDead() &&
        !render_process_host_->AreRefCountsDisabled()) {
      kept_alive_ = false;
      render_process_host_->DecrementPendingReuseRefCount();
      return;
    }
    RecordKeepAliveEvent(RendererKeepAliveEvent::kPendingReuse);
    keep_alive_start_time_ = base::TimeTicks::Now();
  }
}

}  // namespace android_webview
