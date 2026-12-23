// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.metrics;

import androidx.annotation.VisibleForTesting;

import org.chromium.android_webview.common.Lifetime;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.autofill.AutofillProviderUMA;

import java.util.function.BiConsumer;

/**
 * Registers the {@code WebViewAutofillProvider} UMA synthetic field trial reflecting the device's
 * active Android OS Autofill provider using four coarse buckets.
 */
// TODO(crbug.com/587038560): Remove after 2027-08.
@Lifetime.Singleton
@NullMarked
public final class AwAutofillProviderSyntheticTrial {
    @VisibleForTesting public static final String TRIAL_NAME = "WebViewAutofillProvider";
    @VisibleForTesting public static final String GROUP_GOOGLE = "Google";
    @VisibleForTesting public static final String GROUP_SAMSUNG_PASS = "SamsungPass";
    @VisibleForTesting public static final String GROUP_THIRD_PARTY = "ThirdParty";
    @VisibleForTesting public static final String GROUP_NONE = "None";

    private static @Nullable String sLastRegisteredGroup;
    private static @Nullable BiConsumer<String, String> sRegistrarForTesting;

    private AwAutofillProviderSyntheticTrial() {}

    /** Maps an Android OS Autofill service package name to one of the four coarse trial groups. */
    @VisibleForTesting
    public static String mapPackageNameToGroup(String packageName) {
        if (packageName.isEmpty()) {
            return GROUP_NONE;
        }
        switch (AutofillProviderUMA.getCurrentProvider(packageName)) {
            case AutofillProviderUMA.Provider.AWG:
                return GROUP_GOOGLE;
            case AutofillProviderUMA.Provider.SAMSUNG_PASS:
                return GROUP_SAMSUNG_PASS;
            default:
                return GROUP_THIRD_PARTY;
        }
    }

    /**
     * Registers or updates the {@code WebViewAutofillProvider} synthetic field trial when the
     * coarse provider group changes.
     */
    public static void registerForPackageName(String packageName) {
        ThreadUtils.assertOnUiThread();
        String group = mapPackageNameToGroup(packageName);
        if (group.equals(sLastRegisteredGroup)) {
            return;
        }
        if (sLastRegisteredGroup == null) {
            ResettersForTesting.register(() -> sLastRegisteredGroup = null);
        }
        sLastRegisteredGroup = group;
        if (sRegistrarForTesting != null) {
            sRegistrarForTesting.accept(TRIAL_NAME, group);
        } else {
            AwMetricsServiceClient.registerSyntheticFieldTrial(TRIAL_NAME, group);
        }
    }

    public static void setRegistrarForTesting(BiConsumer<String, String> registrar) {
        BiConsumer<String, String> oldRegistrar = sRegistrarForTesting;
        sRegistrarForTesting = registrar;
        ResettersForTesting.register(() -> sRegistrarForTesting = oldRegistrar);
    }
}
