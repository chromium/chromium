// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DOWNLOAD_ANDROID_POLICY_WARNING_DOWNLOAD_DIALOG_BRIDGE_H_
#define CHROME_BROWSER_DOWNLOAD_ANDROID_POLICY_WARNING_DOWNLOAD_DIALOG_BRIDGE_H_

#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/scoped_multi_source_observation.h"
#include "chrome/browser/download/android/jni_headers/PolicyWarningDownloadDialogBridge_shared_jni.h"
#include "components/download/public/common/download_item.h"
#include "third_party/jni_zero/jni_zero.h"

namespace ui {
class WindowAndroid;
}

// Class for showing a dialog to warn the user about a download that has
// sensitive content, based on enterprise policies. This class is
// self-destructive.
class PolicyWarningDownloadDialogBridge
    : public download::DownloadItem::Observer {
 public:
  PolicyWarningDownloadDialogBridge();
  PolicyWarningDownloadDialogBridge(const PolicyWarningDownloadDialogBridge&) =
      delete;
  PolicyWarningDownloadDialogBridge& operator=(
      const PolicyWarningDownloadDialogBridge&) = delete;
  ~PolicyWarningDownloadDialogBridge() override;

  // Called to create and show a dialog for a sensitive download.
  void Show(download::DownloadItem* download_item,
            ui::WindowAndroid* window_android);

  // Called from Java via JNI.
  void Accepted(const std::string& download_guid);

  // Called from Java via JNI.
  void Cancelled(const std::string& download_guid);

  // download::DownloadItem::Observer:
  void OnDownloadDestroyed(download::DownloadItem* download_item) override;

 private:
  // Download items that are requesting the dialog. Could get deleted while
  // the dialog is showing.
  std::vector<raw_ptr<download::DownloadItem>> download_items_;

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JPolicyWarningDownloadDialogBridge>
      java_object_;

  base::ScopedMultiSourceObservation<download::DownloadItem,
                                     download::DownloadItem::Observer>
      download_observations_{this};
};

#endif  // CHROME_BROWSER_DOWNLOAD_ANDROID_POLICY_WARNING_DOWNLOAD_DIALOG_BRIDGE_H_
