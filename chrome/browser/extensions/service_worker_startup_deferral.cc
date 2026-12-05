// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/service_worker_startup_deferral.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/web_contents.h"

namespace extensions {

ServiceWorkerStartupDeferral::ServiceWorkerStartupDeferral(
    base::TimeDelta timeout)
    : timeout_(timeout) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(timeout_.is_positive());
  StartTimer();
}

ServiceWorkerStartupDeferral::~ServiceWorkerStartupDeferral() = default;

base::CallbackListSubscription ServiceWorkerStartupDeferral::RegisterCallback(
    base::OnceClosure callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(is_deferring_);
  CHECK(callbacks_);
  return callbacks_->Add(std::move(callback));
}

void ServiceWorkerStartupDeferral::MonitorWebContents(
    content::WebContents* contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!is_deferring_ || web_contents()) {
    return;
  }

  if (!contents || contents->IsBeingDestroyed() ||
      contents->CompletedFirstVisuallyNonEmptyPaint()) {
    Complete();
    return;
  }

  Observe(contents);
  StartTimer();
}

void ServiceWorkerStartupDeferral::StartTimer() {
  timer_.Start(FROM_HERE, timeout_,
               base::BindOnce(&ServiceWorkerStartupDeferral::Complete,
                              weak_factory_.GetWeakPtr()));
}

void ServiceWorkerStartupDeferral::Complete() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(is_deferring_);
  is_deferring_ = false;
  timer_.Stop();
  Observe(nullptr);

  if (!callbacks_ || callbacks_->empty()) {
    callbacks_.reset();
    return;
  }

  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&ServiceWorkerStartupDeferral::NotifyCallbacks,
                                weak_factory_.GetWeakPtr()));
}

void ServiceWorkerStartupDeferral::NotifyCallbacks() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // Move `callbacks_` onto the stack before notifying so re-entrant teardown
  // (e.g. `StartTearDown()` destroying `this` mid-callback) never destroys a
  // `CallbackListBase` while `Notify()` is iterating.
  if (std::unique_ptr<base::OnceClosureList> callbacks =
          std::move(callbacks_)) {
    callbacks->Notify();
  }
}

void ServiceWorkerStartupDeferral::DidFirstVisuallyNonEmptyPaint() {
  Complete();
}

void ServiceWorkerStartupDeferral::WebContentsDestroyed() {
  Complete();
}

}  // namespace extensions
