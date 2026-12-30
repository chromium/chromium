// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.variations;

import androidx.annotation.VisibleForTesting;

import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;

import java.util.HashMap;

/** Wrapper for variations. */
@JNINamespace("variations::android")
@NullMarked
public final class VariationsAssociatedData {

    private VariationsAssociatedData() {}

    /**
     * @param trialName The name of the trial to get the param value for.
     * @param paramName The name of the param for which to get the value.
     * @return The parameter value. Empty string if the field trial does not exist or the specified
     *     parameter does not exist.
     */
    public static String getVariationParamValue(String trialName, String paramName) {
        return VariationsAssociatedDataJni.get().getVariationParamValue(trialName, paramName);
    }

    /**
     * Get a HashMap with the value of a space-separated string containing the list of current
     * active variations (as would be reported in the |variation_id| repeated field of the
     * ClientVariations proto) for a given ID collection. See more at
     * `VariationsIdsProvider::GetVariationsString()`.
     *
     * @return A HashMap with value containing the current active variations.
     */
    public static HashMap<String, String> getFeedbackMap() {
        HashMap<String, String> map = new HashMap<String, String>();
        map.put("Chrome Variations", VariationsAssociatedDataJni.get().getFeedbackVariations());
        return map;
    }

    /**
     * Get the encrypted variations state. Variations state is the commandline variations that a
     * person can pass in to Chrome, which specifies Chrome features' on or off states. See more at
     * `VariationsCommandLine::EncryptToString()`
     *
     * @return A HashMap containing the encrypted variations state, or an empty map if unavailable.
     */
    public static HashMap<String, String> getVariationsStateFeedbackMap() {
        HashMap<String, String> map = new HashMap<String, String>();
        String state = VariationsAssociatedDataJni.get().getVariationsState();
        // Empty indicates the state is disabled or encryption failed.
        if (!state.isEmpty()) {
            map.put("Chrome Variations State", state);
        }
        return map;
    }

    /**
     * Returns the list of Google App variations from active finch field trials.
     *
     * @return A space separated list of ids with leading and trailing space. e.g. " 123 456 ".
     *     IMPORTANT: This string is only approved for integrations with the Android Google App and
     *     must receive a privacy review before extending to other apps.
     */
    public static String getGoogleAppVariations() {
        String variations = VariationsAssociatedDataJni.get().getGoogleAppVariations();
        return variations;
    }

    @NativeMethods
    @VisibleForTesting(otherwise = VisibleForTesting.PACKAGE_PRIVATE)
    public interface Natives {
        @JniType("std::string")
        String getVariationParamValue(
                @JniType("std::string") String trialName, @JniType("std::string") String paramName);

        @JniType("std::string")
        String getFeedbackVariations();

        @JniType("std::string")
        String getVariationsState();

        @JniType("std::string")
        String getGoogleAppVariations();
    }
}
