// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.base;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;

/** Java mirror of ui/base/text/bytes_formatting.h. */
@JNINamespace("ui")
@NullMarked
public class BytesFormatting {

    /**
     * Simple call to return a byte quantity as a string in human-readable format.
     *
     * <p>For example: formatBytes(512) => "512 B"; formatBytes(101479) => "99.1 kB"
     */
    public static String formatBytes(long bytes) {
        return BytesFormattingJni.get().formatBytes(bytes);
    }

    /**
     * Simple call to return a speed as a string in human-readable format.
     *
     * <p>For example: formatSpeed(512) => "512 B/s"; formatSpeed(101479) => "99.1 kB/s"
     */
    public static String formatSpeed(long bytes) {
        return BytesFormattingJni.get().formatSpeed(bytes);
    }

    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    @NativeMethods
    public interface Natives {
        @JniType("std::u16string")
        String formatBytes(long bytes);

        @JniType("std::u16string")
        String formatSpeed(long bytes);
    }
}
