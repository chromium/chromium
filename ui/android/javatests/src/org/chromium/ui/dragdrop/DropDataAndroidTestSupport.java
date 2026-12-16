// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.dragdrop;

import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Test-only JNI helpers for inspecting {@link DropDataAndroid} from native unit tests without raw
 * JNI reflection.
 */
@JNINamespace("ui")
@NullMarked
public final class DropDataAndroidTestSupport {
    private DropDataAndroidTestSupport() {}

    @CalledByNativeForTesting
    private static @Nullable String getCustomData(DropDataAndroid dropData) {
        return dropData.customData;
    }

    @CalledByNativeForTesting
    private static boolean hasCustomData(DropDataAndroid dropData) {
        return dropData.hasCustomData();
    }

    @CalledByNativeForTesting
    private static @Nullable String getDragId(DropDataAndroid dropData) {
        return dropData.dragId;
    }
}
