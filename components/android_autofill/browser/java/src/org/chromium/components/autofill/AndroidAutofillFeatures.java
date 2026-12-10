// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.autofill;

import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.Features;
import org.chromium.build.annotations.NullMarked;

/**
 * Java accessor for base/feature_list.h state.
 *
 * <p>This class provides methods to access values of feature flags registered in
 * `kFeaturesExposedToJava` in components/android_autofill/browser/android_autofill_features.cc.
 */
@JNINamespace("autofill::features")
@NullMarked
public class AndroidAutofillFeatures extends Features {
    public static final String ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER_NAME =
            "AndroidAutofillLazyFrameworkWrapper";
    public static final String ANDROID_AUTOFILL_IMPROVED_VISIBILITY_DETECTION_NAME =
            "AndroidAutofillImprovedVisibilityDetection";
    public static final String ANDROID_AUTOFILL_FIELDS_UPDATED_ON_SELECT_NAME =
            "AndroidAutofillFieldsUpdatedOnSelect";
    public static final String ANDROID_AUTOFILL_SUPPRESS_OFFSCREEN_DATALIST_NAME =
            "AndroidAutofillSuppressOffscreenDatalist";
    public static final String ANDROID_AUTOFILL_INCLUDE_ADDRESS_SELECT_OPTION_VALUES_NAME =
            "AndroidAutofillIncludeAddressSelectOptionValues";
    public static final String ANDROID_AUTOFILL_REFETCH_MANAGER_IF_DISABLED_NAME =
            "AndroidAutofillRefetchManagerIfDisabled";
    public static final String ANDROID_AUTOFILL_FETCH_SERVICE_INFO_ASYNC_NAME =
            "AndroidAutofillFetchServiceInfoAsync";

    public static final AndroidAutofillFeatures ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER =
            new AndroidAutofillFeatures(0, ANDROID_AUTOFILL_LAZY_FRAMEWORK_WRAPPER_NAME);
    public static final AndroidAutofillFeatures ANDROID_AUTOFILL_IMPROVED_VISIBILITY_DETECTION =
            new AndroidAutofillFeatures(1, ANDROID_AUTOFILL_IMPROVED_VISIBILITY_DETECTION_NAME);
    public static final AndroidAutofillFeatures ANDROID_AUTOFILL_FIELDS_UPDATED_ON_SELECT =
            new AndroidAutofillFeatures(2, ANDROID_AUTOFILL_FIELDS_UPDATED_ON_SELECT_NAME);
    public static final AndroidAutofillFeatures ANDROID_AUTOFILL_SUPPRESS_OFFSCREEN_DATALIST =
            new AndroidAutofillFeatures(3, ANDROID_AUTOFILL_SUPPRESS_OFFSCREEN_DATALIST_NAME);
    public static final AndroidAutofillFeatures
            ANDROID_AUTOFILL_INCLUDE_ADDRESS_SELECT_OPTION_VALUES =
                    new AndroidAutofillFeatures(
                            4, ANDROID_AUTOFILL_INCLUDE_ADDRESS_SELECT_OPTION_VALUES_NAME);
    public static final AndroidAutofillFeatures ANDROID_AUTOFILL_REFETCH_MANAGER_IF_DISABLED =
            new AndroidAutofillFeatures(5, ANDROID_AUTOFILL_REFETCH_MANAGER_IF_DISABLED_NAME);
    public static final AndroidAutofillFeatures ANDROID_AUTOFILL_FETCH_SERVICE_INFO_ASYNC =
            new AndroidAutofillFeatures(6, ANDROID_AUTOFILL_FETCH_SERVICE_INFO_ASYNC_NAME);

    private final int mOrdinal;

    private AndroidAutofillFeatures(int ordinal, String name) {
        super(name);
        mOrdinal = ordinal;
    }

    @Override
    protected long getFeaturePointer() {
        return AndroidAutofillFeaturesJni.get().getFeature(mOrdinal);
    }

    @NativeMethods
    interface Natives {
        long getFeature(int ordinal);
    }
}
