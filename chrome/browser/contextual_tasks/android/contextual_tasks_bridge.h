// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_BRIDGE_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_BRIDGE_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/uuid.h"
#include "chrome/browser/contextual_tasks/jni_headers/ContextualTasksBridge_shared_jni.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/user_data_factory.h"

class BrowserWindowInterface;
class GURL;
class Profile;

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace contextual_tasks {

class ActiveTaskContextProvider;
class ContextualTasksPanelController;
class ContextualTasksUiService;
class EntryPointEligibilityManager;

// Native counterpart of ContextualTasksBridge.java.
// Owned by the Java ContextualTasksBridge.
class ContextualTasksBridge {
 public:
  DECLARE_USER_DATA(ContextualTasksBridge);

  ContextualTasksBridge(jni_zero::JavaRef<JContextualTasksBridge> obj,
                        BrowserWindowInterface* window,
                        Profile* profile);
  ~ContextualTasksBridge();

  // Disallow copy/assign.
  ContextualTasksBridge(const ContextualTasksBridge&) = delete;
  ContextualTasksBridge& operator=(const ContextualTasksBridge&) = delete;

  // Returns the ContextualTasksBridge for the given |window|, if one exists.
  static ContextualTasksBridge* From(BrowserWindowInterface* window);

  // Asynchronously requests the task title associated with the given tab.
  static void GetTaskTitleForTab(
      content::WebContents* web_contents,
      base::OnceCallback<void(std::string)> callback);

  // Returns true if the "Ask Google" entry points should be shown for the
  // given `web_contents`.
  static bool ShouldShowAskGoogleEntryPoints(
      content::WebContents* web_contents);

  // Opens the Contextual Tasks side panel for the given `web_contents` if the
  // "Ask Google" entry points are eligible for it.
  static void OpenAskGoogleAboutThisPage(
      content::WebContents* web_contents,
      lens::LensOverlayInvocationSource invocation_source);

  // Toggles the Contextual Tasks side panel for the given `web_contents`:
  // closes the panel if it is currently open for a contextual task, otherwise
  // opens it via `OpenAskGoogleAboutThisPage()`.
  static void ToggleAskGoogleSidePanel(
      content::WebContents* web_contents,
      lens::LensOverlayInvocationSource invocation_source);

  // Opens the Contextual Tasks side panel for the given `web_contents` and
  // attaches the context menu image node from `render_frame_host` (alongside
  // the active tab) as context in the composebox.
  static void OpenAskGoogleAboutThisImage(
      content::WebContents* web_contents,
      content::RenderFrameHost* render_frame_host,
      const std::string& image_title);

  void Destroy();

  // Called from Java via JNI to undo the closure of the sheet.
  void UndoClose();

  // Called from Java via JNI to start the Android system voice recognition.
  void StartPlatformVoiceRecognition();

  // Called from Java via JNI to send voice search results to WebUI.
  void OnVoiceTranscribed(const std::string& query);

  void NotifyShowUndoSnackbar();
  void NotifyOpenFeedbackUi(const GURL& page_url);

  // Shows the Android Page Info dialog for `web_contents`. No-op if null; does
  // not retain `web_contents`.
  void ShowPageInfo(content::WebContents* web_contents);

 private:
  // Factory to emulate browser_window_features.cc's functionality for browser-
  // scoped feature on Android. Once there is an implementation of
  // browser_window_features for Android, move the instantiation of features
  // owned by this factory to that.
  static ui::UserDataFactoryWithOwner<BrowserWindowInterface>&
  GetUserDataFactory();

  // Non-owning reference to the profile. This is passed from the Java code so
  // the object should not be owned by this bridge.
  raw_ptr<Profile> profile_ = nullptr;

  // Cached reference to the UI service for this profile. Used to route
  // events (like voice transcription) back to the service.
  raw_ptr<ContextualTasksUiService> contextual_tasks_ui_service_ = nullptr;

  // The provider that tracks the task associated with the active tab.
  std::unique_ptr<ActiveTaskContextProvider> active_task_context_provider_;

  // The manager that determines whether the entry points are eligible to be
  // shown.
  std::unique_ptr<contextual_tasks::EntryPointEligibilityManager>
      entry_point_eligibility_manager_;

  // The interface to interact with the bottom sheet ContextualTasks panel.
  std::unique_ptr<ContextualTasksPanelController> controller_;

  jni_zero::ScopedJavaGlobalRef<JContextualTasksBridge> java_obj_;

  // Handles the registration and discovery of this bridge via the window's
  // UnownedUserDataHost.
  ui::ScopedUnownedUserData<ContextualTasksBridge> scoped_unowned_user_data_;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_ANDROID_CONTEXTUAL_TASKS_BRIDGE_H_
