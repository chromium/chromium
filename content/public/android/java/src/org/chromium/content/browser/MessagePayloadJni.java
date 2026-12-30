// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser;

import android.system.ErrnoException;

import org.jni_zero.CalledByNative;
import org.jni_zero.CalledByNativeForTesting;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.MessagePayload;
import org.chromium.content_public.browser.MessagePayloadType;
import org.chromium.content_public.browser.SharedArrayBuffer;

/** Helper class to call MessagePayload methods from native. */
@JNINamespace("content")
@NullMarked
final class MessagePayloadJni {
    private MessagePayloadJni() {}

    @MessagePayloadType
    @CalledByNative
    private static int getType(MessagePayload payload) {
        return payload.getType();
    }

    @CalledByNative
    private static MessagePayload createFromString(@JniType("std::u16string") String string) {
        return new MessagePayload(string);
    }

    @CalledByNative
    private static @JniType("std::u16string") @Nullable String getAsString(MessagePayload payload) {
        return payload.getAsString();
    }

    @CalledByNative
    private static MessagePayload createFromArrayBuffer(
            @JniType("base::span<const uint8_t>") byte[] arrayBuffer) {
        return new MessagePayload(arrayBuffer);
    }

    @CalledByNative
    private static byte[] getAsArrayBuffer(MessagePayload payload) {
        return payload.getAsArrayBuffer();
    }

    @CalledByNativeForTesting
    private static MessagePayload createFromSharedArrayBufferForTesting(
            @JniType("base::span<const uint8_t>") byte[] arrayBuffer) throws ErrnoException {
        SharedArrayBuffer sab = SharedArrayBuffer.allocate(null, arrayBuffer.length);
        sab.mapAndCreateByteBuffer().put(arrayBuffer);
        return new MessagePayload(sab);
    }

    @CalledByNative
    private static SharedArrayBuffer getAsSharedArrayBuffer(MessagePayload payload) {
        return payload.getAsSharedArrayBuffer();
    }
}
