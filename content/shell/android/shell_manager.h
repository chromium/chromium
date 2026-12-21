// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_SHELL_ANDROID_SHELL_MANAGER_H_
#define CONTENT_SHELL_ANDROID_SHELL_MANAGER_H_

#include <jni.h>

#include "content/shell/android/content_shell_jni_headers/ShellManager_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class Shell;

namespace content {

// Creates an Android specific shell view, which is our version of a shell
// window.  This view holds the controls and content views necessary to
// render a shell window.  Returns the java object representing the shell view.
// object.
jni_zero::ScopedJavaLocalRef<JShell> CreateShellView(Shell* shell);

// Removes a previously created shell view.
void RemoveShellView(jni_zero::JavaRef<JShell> shell_view);

// Destroys the ShellManager on app exit. Must not use the above functions
// after this is called.
void DestroyShellManager();

}  // namespace content

#endif  // CONTENT_SHELL_ANDROID_SHELL_MANAGER_H_
