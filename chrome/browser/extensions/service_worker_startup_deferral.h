// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_SERVICE_WORKER_STARTUP_DEFERRAL_H_
#define CHROME_BROWSER_EXTENSIONS_SERVICE_WORKER_STARTUP_DEFERRAL_H_

#include <memory>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "content/public/browser/web_contents_observer.h"

namespace content {
class WebContents;
}  // namespace content

namespace extensions {

// Tracks one-shot deferral of non-blocking extension service worker starts
// during initial browser startup. Deferral ends when the monitored initial
// `WebContents` completes its first visually non-empty paint, is destroyed,
// or when the failsafe timeout expires. Completion callbacks are dispatched
// asynchronously on the UI thread.
class ServiceWorkerStartupDeferral : public content::WebContentsObserver {
 public:
  explicit ServiceWorkerStartupDeferral(base::TimeDelta timeout);
  ServiceWorkerStartupDeferral(const ServiceWorkerStartupDeferral&) = delete;
  ServiceWorkerStartupDeferral& operator=(const ServiceWorkerStartupDeferral&) =
      delete;
  ~ServiceWorkerStartupDeferral() override;

  bool is_deferring() const { return is_deferring_; }

  // Registers `callback` to run asynchronously on the UI thread when deferral
  // completes. Must only be called while `is_deferring()` is true (enforced
  // with CHECK). Registered callbacks are silently dropped without running if
  // this object is destroyed before notification runs.
  [[nodiscard]] base::CallbackListSubscription RegisterCallback(
      base::OnceClosure callback);

  // Observes `contents` (may be null) until its first visually non-empty
  // paint, destruction, or `timeout_`. Passing nullptr or an already-painted
  // or being-destroyed `contents` completes deferral immediately. No-op if
  // deferral is no longer active or already monitoring a `WebContents`.
  void MonitorWebContents(content::WebContents* contents);

 private:
  void StartTimer();
  void Complete();
  void NotifyCallbacks();

  // content::WebContentsObserver:
  void DidFirstVisuallyNonEmptyPaint() override;
  void WebContentsDestroyed() override;

  const base::TimeDelta timeout_;
  bool is_deferring_ = true;
  base::OneShotTimer timer_;
  std::unique_ptr<base::OnceClosureList> callbacks_ =
      std::make_unique<base::OnceClosureList>();
  base::WeakPtrFactory<ServiceWorkerStartupDeferral> weak_factory_{this};
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_SERVICE_WORKER_STARTUP_DEFERRAL_H_
