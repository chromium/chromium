// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.robolectric.metrics;

import static org.junit.Assert.assertEquals;

import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.android_webview.metrics.AwAutofillProviderSyntheticTrial;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;

import java.util.ArrayList;
import java.util.List;

/** Unit tests for {@link AwAutofillProviderSyntheticTrial}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AwAutofillProviderSyntheticTrialTest {
    private final List<String> mRegisteredTrials = new ArrayList<>();

    @Before
    public void setUp() {
        AwAutofillProviderSyntheticTrial.setRegistrarForTesting(
                (trialName, groupName) -> mRegisteredTrials.add(trialName + ":" + groupName));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testMapPackageNameToGroup() {
        assertEquals(
                AwAutofillProviderSyntheticTrial.GROUP_GOOGLE,
                AwAutofillProviderSyntheticTrial.mapPackageNameToGroup("com.google.android.gms"));
        assertEquals(
                AwAutofillProviderSyntheticTrial.GROUP_SAMSUNG_PASS,
                AwAutofillProviderSyntheticTrial.mapPackageNameToGroup(
                        "com.samsung.android.samsungpassautofill"));
        assertEquals(
                AwAutofillProviderSyntheticTrial.GROUP_THIRD_PARTY,
                AwAutofillProviderSyntheticTrial.mapPackageNameToGroup("com.lastpass.lpandroid"));
        assertEquals(
                AwAutofillProviderSyntheticTrial.GROUP_THIRD_PARTY,
                AwAutofillProviderSyntheticTrial.mapPackageNameToGroup("com.onepassword.android"));
        assertEquals(
                AwAutofillProviderSyntheticTrial.GROUP_THIRD_PARTY,
                AwAutofillProviderSyntheticTrial.mapPackageNameToGroup("com.example.other"));
        assertEquals(
                AwAutofillProviderSyntheticTrial.GROUP_NONE,
                AwAutofillProviderSyntheticTrial.mapPackageNameToGroup(""));
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testRegisterForPackageName_deduplicatesSameGroup() {
        AwAutofillProviderSyntheticTrial.registerForPackageName("com.google.android.gms");
        AwAutofillProviderSyntheticTrial.registerForPackageName("com.google.android.gms");

        assertEquals(List.of("WebViewAutofillProvider:Google"), mRegisteredTrials);
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testRegisterForPackageName_deduplicatesDistinctThirdPartyPackages() {
        AwAutofillProviderSyntheticTrial.registerForPackageName("com.lastpass.lpandroid");
        AwAutofillProviderSyntheticTrial.registerForPackageName("com.x8bit.bitwarden");

        assertEquals(List.of("WebViewAutofillProvider:ThirdParty"), mRegisteredTrials);
    }

    @Test
    @Feature({"AndroidWebView"})
    public void testRegisterForPackageName_updatesWhenGroupChanges() {
        AwAutofillProviderSyntheticTrial.registerForPackageName("");
        AwAutofillProviderSyntheticTrial.registerForPackageName("");
        AwAutofillProviderSyntheticTrial.registerForPackageName("com.google.android.gms");
        AwAutofillProviderSyntheticTrial.registerForPackageName(
                "com.samsung.android.samsungpassautofill");
        AwAutofillProviderSyntheticTrial.registerForPackageName("com.dashlane");
        AwAutofillProviderSyntheticTrial.registerForPackageName("");

        assertEquals(
                List.of(
                        "WebViewAutofillProvider:None",
                        "WebViewAutofillProvider:Google",
                        "WebViewAutofillProvider:SamsungPass",
                        "WebViewAutofillProvider:ThirdParty",
                        "WebViewAutofillProvider:None"),
                mRegisteredTrials);
    }
}
