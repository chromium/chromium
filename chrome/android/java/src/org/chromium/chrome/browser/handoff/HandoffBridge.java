// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.handoff;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;

/** JNI bridge for extracting Handoff {@code PageContext} form-field data on the sending device. */
@NullMarked
@JNINamespace("handoff")
public class HandoffBridge {
    /**
     * Extracts form field data from the given web contents into serialized PageContext protobuf
     * bytes.
     *
     * @param webContents The web contents to extract form field data from.
     * @return The serialized PageContext protobuf bytes, or null if the tab is in Incognito mode,
     *     has a non-HTTP/HTTPS or uncommitted URL, has no user-edited form fields, or exceeds 4 KB.
     */
    public static byte @Nullable [] extractPageContext(@Nullable WebContents webContents) {
        if (webContents == null || webContents.isDestroyed()) return null;
        byte[] serialized = HandoffBridgeJni.get().extractPageContext(webContents);
        return (serialized != null && serialized.length > 0) ? serialized : null;
    }

    @NativeMethods
    interface Natives {
        @JniType("std::vector<uint8_t>")
        byte[] extractPageContext(@JniType("content::WebContents*") WebContents webContents);
    }
}
