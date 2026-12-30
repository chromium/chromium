// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.mojo.bindings;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.Nullable;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

/**
 * Utility class for testing message validation. The file format used to describe a message is
 * described in The format is described in
 * mojo/public/cpp/bindings/tests/validation_test_input_parser.h
 */
@JNINamespace("mojo::android")
public class ValidationTestUtil {
    /** Content of a '.data' file. */
    public static class Data {
        private final ByteBuffer mData;
        private final int mHandlesCount;
        private final String mErrorMessage;

        public ByteBuffer getData() {
            return mData;
        }

        public int getHandlesCount() {
            return mHandlesCount;
        }

        public String getErrorMessage() {
            return mErrorMessage;
        }

        private Data(ByteBuffer data, int handlesCount, String errorMessage) {
            this.mData = data;
            this.mHandlesCount = handlesCount;
            this.mErrorMessage = errorMessage;
        }
    }

    /** Parse a '.data' file. */
    public static Data parseData(String dataAsString) {
        return ValidationTestUtilJni.get().parseData(dataAsString);
    }

    @CalledByNative
    private static Data buildData(
            ByteBuffer data,
            int handlesCount,
            @JniType("std::optional<std::string_view>") @Nullable String errorMessage) {
        if (data != null) {
            data.order(ByteOrder.LITTLE_ENDIAN);
        }
        return new Data(data, handlesCount, errorMessage);
    }

    @NativeMethods
    interface Natives {
        Data parseData(@JniType("std::string") String dataAsString);
    }
}
