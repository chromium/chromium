// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.accessibility;

import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;

import org.chromium.build.annotations.NullMarked;

@NullMarked
@JniType("::ui::AXTreeUpdate")
public interface NativeAXTreeUpdate extends JniTypeToken {}
