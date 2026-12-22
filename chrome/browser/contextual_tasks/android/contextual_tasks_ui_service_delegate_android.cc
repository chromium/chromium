// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/android/contextual_tasks_ui_service_delegate_android.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/contextual_tasks/android/contextual_tasks_bridge.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"

namespace contextual_tasks {

namespace {

bool RequiresAsyncWindowNavigation(const NavigateParams& params) {
  return params.disposition == ui::mojom::WindowOpenDisposition::kNewWindow ||
         params.disposition == ui::mojom::WindowOpenDisposition::kNewPopup ||
         (params.disposition ==
              ui::mojom::WindowOpenDisposition::kOffTheRecord &&
          (!params.initiating_profile ||
           !params.initiating_profile->IsOffTheRecord()));
}

// Holds the caller's completion callback (which owns `nav_params`) alongside
// the `WeakPtr<WebContents>` captured synchronously when async `Navigate()`
// returns. Clears `nav_params` before `done` runs or is destroyed so it never
// dangles.
struct AsyncNavigationTracker {
  AsyncNavigationTracker(
      ContextualTasksUiServiceDelegate::NavigateCompleteCallback done,
      NavigateParams* nav_params)
      : done(std::move(done)), nav_params(nav_params) {}

  ~AsyncNavigationTracker() { nav_params = nullptr; }

  ContextualTasksUiServiceDelegate::NavigateCompleteCallback done;
  raw_ptr<NavigateParams> nav_params;
  base::WeakPtr<content::WebContents> created_contents;
  base::WeakPtrFactory<AsyncNavigationTracker> weak_ptr_factory{this};
};

}  // namespace

ContextualTasksUiServiceDelegateAndroid::
    ContextualTasksUiServiceDelegateAndroid(Profile* profile)
    : ContextualTasksUiServiceDelegate(), profile_(profile) {}

ContextualTasksUiServiceDelegateAndroid::
    ~ContextualTasksUiServiceDelegateAndroid() = default;

void ContextualTasksUiServiceDelegateAndroid::OpenFeedbackUi(
    BrowserWindowInterface* browser_window_interface,
    const GURL& page_url) {
  auto* bridge = ContextualTasksBridge::From(browser_window_interface);
  if (!bridge) {
    return;
  }
  bridge->NotifyOpenFeedbackUi(page_url);
}

void ContextualTasksUiServiceDelegateAndroid::OpenDogfoodFeedbackUi(
    BrowserWindowInterface* browser_window_interface,
    const GURL& page_url) {
  // The dogfood feedback form is only available on desktop.
}

void ContextualTasksUiServiceDelegateAndroid::ShowUndoSnackbar(
    BrowserWindowInterface* browser_window_interface) {
  // The undo snackbar is only shown for the phone/tablet bottom sheet.
  if (IsAndroidDesktopFormFactor()) {
    return;
  }

  auto* bridge = ContextualTasksBridge::From(browser_window_interface);
  if (!bridge) {
    return;
  }
  bridge->NotifyShowUndoSnackbar();
}

void ContextualTasksUiServiceDelegateAndroid::StartPlatformVoiceRecognition(
    BrowserWindowInterface* browser_window_interface) {
  auto* bridge = ContextualTasksBridge::From(browser_window_interface);
  if (!bridge) {
    return;
  }
  bridge->StartPlatformVoiceRecognition();
}

void ContextualTasksUiServiceDelegateAndroid::Navigate(
    NavigateParams* params,
    NavigateCompleteCallback callback) {
  // Keep tab-only dispositions on synchronous `::Navigate()` so raw `browser`,
  // `source_contents`, and `initiating_profile` pointers are not posted across
  // a `PostTask()` in `browser_navigator_android.cc`. Only window-creating
  // dispositions (`kNewWindow`, `kNewPopup`, `kOffTheRecord` from a non-OTR
  // profile) require async Activity creation over JNI and are rejected with
  // `nullptr` by the sync overload.
  if (!RequiresAsyncWindowNavigation(*params)) {
    base::WeakPtr<content::NavigationHandle> handle = ::Navigate(params);
    if (handle || params->navigated_or_inserted_contents ||
        !RequiresAsyncWindowNavigation(*params)) {
      content::WebContents* contents =
          handle ? handle->GetWebContents()
                 : params->navigated_or_inserted_contents.get();
      std::move(callback).Run(contents);
      return;
    }
    // `AdjustNavigateParams()` coerced a tab-only disposition (e.g.
    // `kNewForegroundTab` with no fallback tabbed browser) into a
    // window-creating disposition and returned null; fall through to async
    // `::Navigate()`.
  }

  auto tracker =
      std::make_unique<AsyncNavigationTracker>(std::move(callback), params);
  base::WeakPtr<AsyncNavigationTracker> tracker_weak =
      tracker->weak_ptr_factory.GetWeakPtr();

  auto on_async_complete = base::BindOnce(
      [](std::unique_ptr<AsyncNavigationTracker> tracker,
         base::WeakPtr<content::NavigationHandle> navigation_handle) {
        if (tracker->done.IsCancelled()) {
          return;
        }
        // Check `navigated_or_inserted_contents` first (without dereferencing)
        // so a null reset from `OnBrowserWindowCreated()` on window-creation
        // failure takes precedence even if `navigation_handle` is still alive.
        // When non-null, resolve via `navigation_handle` if alive, or fall back
        // to `created_contents` captured when `::Navigate()` returned if the
        // navigation already finished before the posted callback ran.
        content::WebContents* contents = nullptr;
        if (tracker->nav_params->navigated_or_inserted_contents) {
          contents = navigation_handle ? navigation_handle->GetWebContents()
                                       : tracker->created_contents.get();
        }
        tracker->nav_params = nullptr;
        std::move(tracker->done).Run(contents);
      },
      std::move(tracker));

  ::Navigate(params, std::move(on_async_complete));

  // For window-creating dispositions (with `contents_to_insert == nullptr`),
  // `CreateBrowserWindowAndNavigate()` sets `navigated_or_inserted_contents`
  // synchronously before `::Navigate()` returns. Capture a `WeakPtr` while
  // `tracker_weak` is still alive (i.e. callback neither ran synchronously nor
  // was dropped).
  if (tracker_weak && params->navigated_or_inserted_contents) {
    tracker_weak->created_contents =
        params->navigated_or_inserted_contents->GetWeakPtr();
  }
}

}  // namespace contextual_tasks
