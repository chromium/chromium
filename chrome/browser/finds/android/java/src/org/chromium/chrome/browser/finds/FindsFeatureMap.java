// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.finds;

import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.FeatureMap;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Map;

/** Maps native finds features to java. */
@JNINamespace("finds::android")
@NullMarked
public class FindsFeatureMap extends FeatureMap {
    private static @Nullable FindsFeatureMap sInstance;

    // Not directly instantiable.
    private FindsFeatureMap() {
        super();
    }

    /**
     * @return the singleton FindsFeatureMap.
     */
    public static FindsFeatureMap getInstance() {
        if (sInstance == null) sInstance = new FindsFeatureMap();
        return sInstance;
    }

    @Override
    protected long getNativeMap() {
        return FindsFeatureMapJni.get().getNativeMap();
    }

    @Override
    public @Nullable Map<String, Boolean> getFlagsDefaultValuesInTests() {
        return FindsFeaturesClass.FLAGS_DEFAULT_VALUES_IN_TESTS;
    }

    @Override
    public @Nullable Map<String, Map<String, String>> getParamsDefaultValuesInTests() {
        return FindsFeaturesClass.PARAMS_DEFAULT_VALUES_IN_TESTS;
    }

    @NativeMethods
    protected interface Natives {
        long getNativeMap();
    }
}
