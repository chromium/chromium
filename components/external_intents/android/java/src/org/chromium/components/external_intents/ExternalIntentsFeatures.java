// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.external_intents;

import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.FeatureList;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.Features;
import org.chromium.build.annotations.NullMarked;

/**
 * Java accessor for base/feature_list.h state.
 *
 * <p>This class provides methods to access values of feature flags registered in
 * |kFeaturesExposedToJava| in components/external_intents/android/external_intents_features.cc.
 */
@JNINamespace("external_intents")
@NullMarked
public class ExternalIntentsFeatures {
    public static final String EXTERNAL_NAVIGATION_DEBUG_LOGS_NAME = "ExternalNavigationDebugLogs";
    public static final String DONT_CLOBBER_TABS_WITH_CHROME_APP_ID_NAME =
            "DontClobberTabsWithChromeAppId";
    public static final String WEBAPK_SELF_OWNED_RENDERER_NAV_LAUNCH_NAME =
            "WebApkSelfOwnedRendererNavLaunch";
    public static final String EXTERNAL_INTENT_FILTER_NAME = "ExternalIntentFilter";
    public static final String MAKE_REDIRECTS_RENDERER_INITIATED_NAME =
            "MakeRedirectsRendererInitiated";
    public static final String BLOCK_SLOW_SUBFRAME_REDIRECTS_NAME = "BlockSlowSubframeRedirects";

    public static final ExternalIntentsFeature EXTERNAL_NAVIGATION_DEBUG_LOGS =
            new ExternalIntentsFeature(0, EXTERNAL_NAVIGATION_DEBUG_LOGS_NAME);

    public static final ExternalIntentsFeature DONT_CLOBBER_TABS_WITH_CHROME_APP_ID =
            new ExternalIntentsFeature(1, DONT_CLOBBER_TABS_WITH_CHROME_APP_ID_NAME);

    public static final ExternalIntentsFeature WEBAPK_SELF_OWNED_RENDERER_NAV_LAUNCH =
            new ExternalIntentsFeature(2, WEBAPK_SELF_OWNED_RENDERER_NAV_LAUNCH_NAME);

    public static final ExternalIntentsFeature EXTERNAL_INTENT_FILTER =
            new ExternalIntentsFeature(3, EXTERNAL_INTENT_FILTER_NAME);

    public static final ExternalIntentsFeature MAKE_REDIRECTS_RENDERER_INITIATED =
            new ExternalIntentsFeature(4, MAKE_REDIRECTS_RENDERER_INITIATED_NAME);

    public static final ExternalIntentsFeature BLOCK_SLOW_SUBFRAME_REDIRECTS =
            new ExternalIntentsFeature(5, BLOCK_SLOW_SUBFRAME_REDIRECTS_NAME);

    public static class ExternalIntentsFeature extends Features {
        private final int mOrdinal;

        private ExternalIntentsFeature(int ordinal, String name) {
            super(name);
            mOrdinal = ordinal;
        }

        @Override
        protected long getFeaturePointer() {
            return ExternalIntentsFeaturesJni.get().getFeature(mOrdinal);
        }

        @Override
        public String getFieldTrialParamByFeatureAsString(String paramName) {
            String testValue =
                    FeatureOverrides.getTestValueForFieldTrialParam(getName(), paramName);
            if (testValue != null) return testValue;
            if (!FeatureList.isNativeInitialized()) return "";
            return super.getFieldTrialParamByFeatureAsString(paramName);
        }
    }

    @NativeMethods
    interface Natives {
        long getFeature(int ordinal);
    }
}
