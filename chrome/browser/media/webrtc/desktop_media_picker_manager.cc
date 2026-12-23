// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/webrtc/desktop_media_picker_manager.h"

#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "content/public/browser/web_contents.h"

// static
DesktopMediaPickerManager* DesktopMediaPickerManager::Get() {
  static base::NoDestructor<DesktopMediaPickerManager> instance;
  return instance.get();
}

DesktopMediaPickerManager::DesktopMediaPickerManager() = default;
DesktopMediaPickerManager::~DesktopMediaPickerManager() = default;

void DesktopMediaPickerManager::AddObserver(DialogObserver* observer) {
  observers_.AddObserver(observer);
}

void DesktopMediaPickerManager::RemoveObserver(DialogObserver* observer) {
  observers_.RemoveObserver(observer);
}

void DesktopMediaPickerManager::OnShowDialog(
    const DesktopMediaPicker::Params& params) {
  accepted_while_active_web_contents_.reset();
  for (auto& observer : observers_) {
    observer.OnDialogOpened(params);
  }
}

void DesktopMediaPickerManager::OnHideDialog() {
  for (auto& observer : observers_)
    observer.OnDialogClosed();
}

void DesktopMediaPickerManager::OnDialogAcceptedWhileActive(
    content::WebContents* web_contents,
    const content::DesktopMediaID& media_id) {
  CHECK(web_contents);
  accepted_while_active_web_contents_ = web_contents->GetWeakPtr();
  accepted_while_active_media_id_ = media_id;
}

bool DesktopMediaPickerManager::TakeDialogAcceptedWhileActive(
    content::WebContents* web_contents,
    const content::DesktopMediaID& media_id) {
  const content::DesktopMediaID& accepted = accepted_while_active_media_id_;
  // Compare only the fields that identify the captured surface. The access
  // handler may adjust others (e.g. audio) after the picker returns.
  const bool matches =
      web_contents &&
      accepted_while_active_web_contents_.get() == web_contents &&
      accepted.type == media_id.type && accepted.id == media_id.id &&
      accepted.window_id == media_id.window_id &&
      accepted.web_contents_id == media_id.web_contents_id;
  accepted_while_active_web_contents_.reset();
  return matches;
}
