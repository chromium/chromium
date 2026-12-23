// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_MEDIA_WEBRTC_DESKTOP_MEDIA_PICKER_MANAGER_H_
#define CHROME_BROWSER_MEDIA_WEBRTC_DESKTOP_MEDIA_PICKER_MANAGER_H_

#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "chrome/browser/media/webrtc/desktop_media_picker.h"
#include "content/public/browser/desktop_media_id.h"

namespace content {
class WebContents;
}  // namespace content

// A singleton that acts as a rendezvous for dialog observers to register and
// the dialog managers/delegates to post their activities.
// TODO(crbug.com/41453310): Merge this into DesktopMediaPickerFactoryImpl.
class DesktopMediaPickerManager {
 public:
  class DialogObserver : public base::CheckedObserver {
   public:
    // Called when a media dialog is opened/shown.
    virtual void OnDialogOpened(const DesktopMediaPicker::Params&) = 0;

    // Called when a media dialog is closed/hidden.
    virtual void OnDialogClosed() = 0;
  };

  static DesktopMediaPickerManager* Get();

  DesktopMediaPickerManager(const DesktopMediaPickerManager&) = delete;
  DesktopMediaPickerManager& operator=(const DesktopMediaPickerManager&) =
      delete;

  // For the observers
  void AddObserver(DialogObserver* observer);
  void RemoveObserver(DialogObserver* observer);

  // For the notifiers
  void OnShowDialog(const DesktopMediaPicker::Params&);
  void OnHideDialog();

  // Called by the picker when the user accepts `media_id` for a capture
  // requested by `web_contents` while the picker, or the browser window that
  // hosts `web_contents`, is the active window.
  //
  // TODO(crbug.com/587032957): Replace this singleton record with explicit
  // plumbing from the picker's Accept() through DisplayMediaAccessHandler,
  // GetDevicesForDesktopCapture() and RegisterMediaStream() into
  // MediaStreamFocusDelegate. The record is keyed by the picker's
  // WebContents, so it misses Document Picture-in-Picture captures, where the
  // picker is hosted on the PiP WebContents but the stream is registered on
  // the opener.
  void OnDialogAcceptedWhileActive(content::WebContents* web_contents,
                                   const content::DesktopMediaID& media_id);

  // Returns true if the last picker accepted for `web_contents` picked
  // `media_id` while active (see OnDialogAcceptedWhileActive()). Clears the
  // record either way, so it applies to at most one capture.
  bool TakeDialogAcceptedWhileActive(content::WebContents* web_contents,
                                     const content::DesktopMediaID& media_id);

 private:
  friend base::NoDestructor<DesktopMediaPickerManager>;

  DesktopMediaPickerManager();
  ~DesktopMediaPickerManager();  // Never called.

  base::ObserverList<DesktopMediaPickerManager::DialogObserver> observers_;

  // Set by OnDialogAcceptedWhileActive(), cleared when taken or when another
  // picker is shown.
  base::WeakPtr<content::WebContents> accepted_while_active_web_contents_;
  content::DesktopMediaID accepted_while_active_media_id_;
};

#endif  // CHROME_BROWSER_MEDIA_WEBRTC_DESKTOP_MEDIA_PICKER_MANAGER_H_
