// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_READER_MODE_READER_MODE_UI_HANDLE_ANDROID_H_
#define CHROME_BROWSER_READER_MODE_READER_MODE_UI_HANDLE_ANDROID_H_

#include "components/web_distiller/core/distiller_ui_handle.h"

namespace reader_mode::android {

class ReaderModeUIHandleAndroid : public web_distiller::DistillerUIHandle {
 public:
  ReaderModeUIHandleAndroid() = default;

  ReaderModeUIHandleAndroid(const ReaderModeUIHandleAndroid&) = delete;
  ReaderModeUIHandleAndroid& operator=(const ReaderModeUIHandleAndroid&) =
      delete;

  ~ReaderModeUIHandleAndroid() override = default;

  void OpenSettings() override;
};

}  // namespace reader_mode::android

#endif  // CHROME_BROWSER_READER_MODE_READER_MODE_UI_HANDLE_ANDROID_H_
