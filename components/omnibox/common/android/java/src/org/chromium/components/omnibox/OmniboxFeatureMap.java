// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.omnibox;

import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.FeatureMap;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

import java.util.Map;

/** Java accessor for state of Omnibox feature flags. */
@JNINamespace("omnibox::android")
@NullMarked
public class OmniboxFeatureMap extends FeatureMap {
    private static @Nullable OmniboxFeatureMap sInstance;

    // Not directly instantiable.
    private OmniboxFeatureMap() {
        super();
    }

    /**
     * @return the singleton OmniboxFeatureMap.
     */
    public static OmniboxFeatureMap getInstance() {
        if (sInstance == null) sInstance = new OmniboxFeatureMap();
        return sInstance;
    }

    @Override
    protected long getNativeMap() {
        return OmniboxFeatureMapJni.get().getNativeMap();
    }

    @Override
    public @Nullable Map<String, Boolean> getFlagsDefaultValuesInTests() {
        return OmniboxFeaturesClass.FLAGS_DEFAULT_VALUES_IN_TESTS;
    }

    @Override
    public @Nullable Map<String, Map<String, String>> getParamsDefaultValuesInTests() {
        return OmniboxFeaturesClass.PARAMS_DEFAULT_VALUES_IN_TESTS;
    }

    @NativeMethods
    protected interface Natives {
        long getNativeMap();
    }
}
