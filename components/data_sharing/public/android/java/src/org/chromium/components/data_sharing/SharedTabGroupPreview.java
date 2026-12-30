// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.data_sharing;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Collections;
import java.util.List;

/** Preview about a shared tab group. */
@JNINamespace("data_sharing")
@NullMarked
public class SharedTabGroupPreview {
    public final String title;
    public final @Nullable List<TabPreview> tabs;

    private static final String TAG = "SharedEntity";

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public SharedTabGroupPreview(String title, @Nullable List<TabPreview> tabs) {
        this.title = title;
        this.tabs = tabs;
    }

    @CalledByNative
    private static SharedTabGroupPreview createSharedTabGroupPreview(
            @JniType("std::string") String title, @JniType("std::vector") List<TabPreview> tabs) {
        // Preserve null for empty previews since @JniType("std::vector") never passes null.
        return new SharedTabGroupPreview(
                title, tabs.isEmpty() ? null : Collections.unmodifiableList(tabs));
    }
}
