// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DATE_TIME_CHOOSER_ANDROID_DATE_TIME_CHOOSER_ANDROID_H_
#define CONTENT_BROWSER_DATE_TIME_CHOOSER_ANDROID_DATE_TIME_CHOOSER_ANDROID_H_

#include "base/gtest_prod_util.h"
#include "content/browser/date_time_chooser/date_time_chooser.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/DateTimeChooserAndroid_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/ime/text_input_type.h"

namespace content {

// Android implementation for DateTimeChooser dialogs.
class CONTENT_EXPORT DateTimeChooserAndroid : public DateTimeChooser {
 public:
  explicit DateTimeChooserAndroid(WebContents* web_contents);
  ~DateTimeChooserAndroid() override;

  DateTimeChooserAndroid(const DateTimeChooserAndroid&) = delete;
  DateTimeChooserAndroid& operator=(const DateTimeChooserAndroid&) = delete;

  // Replaces the current value.
  void ReplaceDateTime(JNIEnv* env, double value);

  // Closes the dialog without propagating any changes.
  void CancelDialog(JNIEnv* env);

 protected:
  // DateTimeChooser:
  void OpenPlatformDialog(blink::mojom::DateTimeDialogValuePtr value,
                          OpenDateTimeDialogCallback callback) override;
  void ClosePlatformDialog() override;

 private:
  FRIEND_TEST_ALL_PREFIXES(DateTimeChooserBrowserTest,
                           ResetResponseCallbackViaDisconnectionHandler);
  FRIEND_TEST_ALL_PREFIXES(DateTimeChooserBrowserTest, DisallowSystemUiPopups);
  FRIEND_TEST_ALL_PREFIXES(DateTimeChooserBrowserTest, ReleaseDialogOnceDone);

  void DismissAndDestroyJavaObject();

  jni_zero::ScopedJavaGlobalRef<JDateTimeChooserAndroid> j_date_time_chooser_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_DATE_TIME_CHOOSER_ANDROID_DATE_TIME_CHOOSER_ANDROID_H_
