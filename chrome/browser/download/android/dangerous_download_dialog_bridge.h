// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DOWNLOAD_ANDROID_DANGEROUS_DOWNLOAD_DIALOG_BRIDGE_H_
#define CHROME_BROWSER_DOWNLOAD_ANDROID_DANGEROUS_DOWNLOAD_DIALOG_BRIDGE_H_

#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "chrome/browser/download/android/jni_headers/DangerousDownloadDialogBridge_shared_jni.h"
#include "components/download/public/common/download_item.h"
#include "third_party/jni_zero/jni_zero.h"

namespace ui {
class WindowAndroid;
}

// Class for showing dialogs to asks whether user wants to download a dangerous
// file.
class DangerousDownloadDialogBridge : public download::DownloadItem::Observer {
 public:
  DangerousDownloadDialogBridge();
  DangerousDownloadDialogBridge(const DangerousDownloadDialogBridge&) = delete;
  DangerousDownloadDialogBridge& operator=(
      const DangerousDownloadDialogBridge&) = delete;

  ~DangerousDownloadDialogBridge() override;

  // Called to create and show a dialog for a download. `window_android` may
  // be null, in which case the dialog is queued until a valid Activity is
  // resumed.
  virtual void Show(download::DownloadItem* download_item,
                    ui::WindowAndroid* window_android);

  // Called from Java via JNI.
  void Accepted(const std::string& download_guid);

  // Called from Java via JNI.
  void Cancelled(const std::string& download_guid);

  // download::DownloadItem::Observer:
  void OnDownloadUpdated(download::DownloadItem* download_item) override;
  void OnDownloadDestroyed(download::DownloadItem* download_item) override;

 private:
  // Stops observing `download_item`, removes it from `download_items_`, and
  // dismisses any associated Java dialog.
  void DismissDialog(download::DownloadItem* download_item);

  // Download items that are requesting the dialog. Could get deleted while
  // the dialog is showing.
  std::vector<raw_ptr<download::DownloadItem>> download_items_;

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JDangerousDownloadDialogBridge> java_object_;

  base::ScopedMultiSourceObservation<download::DownloadItem,
                                     download::DownloadItem::Observer>
      download_observations_{this};
};

#endif  // CHROME_BROWSER_DOWNLOAD_ANDROID_DANGEROUS_DOWNLOAD_DIALOG_BRIDGE_H_
