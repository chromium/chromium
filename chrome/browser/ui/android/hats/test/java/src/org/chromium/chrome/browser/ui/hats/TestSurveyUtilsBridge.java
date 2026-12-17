// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hats;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

/**
 * Helper class that C++ can setup the survey testing environment. Java tests should instead use the
 * {@link TestSurveyUtils.TestSurveyComponentRule}.
 */
@JNINamespace("hats")
public class TestSurveyUtilsBridge {
    private static TestSurveyUtils.TestSurveyFactory sTestSurveyFactory;

    @CalledByNative
    private static void setupTestSurveyFactory() {
        TestSurveyUtils.forceShowSurveyForTesting(true);
        sTestSurveyFactory = TestSurveyUtils.setUpTestSurveyFactory();
    }

    // Reset methods
    @CalledByNative
    private static void reset() {
        TestSurveyUtils.forceShowSurveyForTesting(null);
        if (sTestSurveyFactory != null) {
            sTestSurveyFactory.clearMetadata();
            sTestSurveyFactory = null;
        }
        SurveyMetadata.setDateForTesting(null);
        SurveyClientFactory.setInstanceForTesting(null);
    }

    @CalledByNative
    private static @JniType("std::string") String getLastShownTriggerId() {
        SurveyClientFactory instance = SurveyClientFactory.getInstance();

        assert instance instanceof TestSurveyUtils.TestSurveyFactory;
        return ((TestSurveyUtils.TestSurveyFactory) instance).getLastShownTriggerId();
    }
}
