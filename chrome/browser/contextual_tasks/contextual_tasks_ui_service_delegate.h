// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_SERVICE_DELEGATE_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_SERVICE_DELEGATE_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/uuid.h"
#include "url/gurl.h"

class BrowserWindowInterface;
struct NavigateParams;

namespace content {
class WebContents;
}  // namespace content

namespace contextual_tasks {

// An interface to handle platform specific implementations of
// ContextualTasksUiService.
class ContextualTasksUiServiceDelegate {
 public:
  virtual ~ContextualTasksUiServiceDelegate() = default;

  // Called to open the feedback page UI, which files reports to "cobrowse"
  // (`kFeedbackSourceAI`).
  virtual void OpenFeedbackUi(BrowserWindowInterface* browser,
                              const GURL& page_url) = 0;

  // Called to open the dogfood feedback form, which files reports to
  // "contextual_tasks_rearch" (`kFeedbackSourceContextualTasks`).
  virtual void OpenDogfoodFeedbackUi(BrowserWindowInterface* browser,
                                     const GURL& page_url) = 0;

  // Called to show the undo closure snackbar.
  virtual void ShowUndoSnackbar(
      BrowserWindowInterface* browser_window_interface) = 0;

  // Called to invoke the platform's native voice recognition system.
  virtual void StartPlatformVoiceRecognition(
      BrowserWindowInterface* browser_window_interface) = 0;

  using NavigateCompleteCallback =
      base::OnceCallback<void(content::WebContents* navigated_contents)>;

  // Executes `params` and invokes `callback` (synchronously or asynchronously)
  // with the resulting `WebContents*` (or nullptr if navigation failed or the
  // `WebContents` was destroyed). The caller keeps `params` alive until
  // `callback` is invoked or destroyed.
  virtual void Navigate(NavigateParams* params,
                        NavigateCompleteCallback callback) = 0;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_UI_SERVICE_DELEGATE_H_
