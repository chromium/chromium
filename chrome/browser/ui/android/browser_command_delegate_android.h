// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_BROWSER_COMMAND_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_BROWSER_COMMAND_DELEGATE_ANDROID_H_

#include "chrome/android/chrome_jni_headers/BrowserCommandDelegate_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

// Native bridge to a Java BrowserCommandDelegate, used by
// BrowserShortcutManagerAndroid to execute matched IDC_* browser commands.
class BrowserCommandDelegateAndroid {
 public:
  explicit BrowserCommandDelegateAndroid(
      jni_zero::JavaRef<JBrowserCommandDelegate> java_delegate);
  BrowserCommandDelegateAndroid(const BrowserCommandDelegateAndroid&) = delete;
  BrowserCommandDelegateAndroid& operator=(
      const BrowserCommandDelegateAndroid&) = delete;
  ~BrowserCommandDelegateAndroid();

  bool IsTabbedBrowserCommandSupported() const;

  // Returns whether |command_id| is reserved by the browser before the web
  // page. Assumes the window supports tabbed browser commands.
  bool IsReservedCommand(int command_id) const;
  bool ExecuteCommand(int command_id);

 private:
  jni_zero::ScopedJavaGlobalRef<JBrowserCommandDelegate> java_delegate_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_BROWSER_COMMAND_DELEGATE_ANDROID_H_
