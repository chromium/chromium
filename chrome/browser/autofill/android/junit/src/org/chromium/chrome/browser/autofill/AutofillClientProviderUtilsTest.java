// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.junit.Assert.assertEquals;
import static org.mockito.Mockito.when;

import android.content.ComponentName;
import android.content.Context;
import android.view.autofill.AutofillManager;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.components.prefs.PrefService;

/** Unit tests for {@link AutofillClientProviderUtils}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillClientProviderUtilsTest {
    private static final String AWG_PACKAGE = "com.google.android.gms";
    private static final String THIRD_PARTY_PACKAGE = "com.example.autofill";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Context mContext;
    @Mock private AutofillManager mAutofillManager;
    @Mock private PrefService mPrefService;

    @Before
    public void setUp() {
        ContextUtils.initApplicationContextForTests(mContext);
        when(mContext.getSystemService(AutofillManager.class)).thenReturn(mAutofillManager);
        when(mPrefService.getBoolean(Pref.AUTOFILL_THIRD_PARTY_PASSWORD_MANAGERS_ALLOWED))
                .thenReturn(true);
        when(mPrefService.getBoolean(Pref.AUTOFILL_USING_PLATFORM_AUTOFILL)).thenReturn(false);
        when(mPrefService.getString(Pref.AUTOFILL_THIRD_PARTY_PACKAGE_USED_FOR_PLATFORM_AUTOFILL))
                .thenReturn("");
    }

    @Test
    public void testEmptyStoredPackageDoesNotMatchEmptyAutofillServicePackage() {
        when(mAutofillManager.isAutofillSupported()).thenReturn(true);
        when(mAutofillManager.getAutofillServiceComponentName())
                .thenReturn(new ComponentName("", ".AutofillService"));

        assertEquals(
                AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF,
                AutofillClientProviderUtils.getAndroidAutofillFrameworkAvailability(mPrefService));
    }

    @Test
    public void testSystemAvailabilityForUmaRespectsTestOverride() {
        AutofillClientProviderUtils.setAutofillAvailabilityToUseForTesting(
                AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_NOT_SUPPORTED);

        assertEquals(
                AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_NOT_SUPPORTED,
                AutofillClientProviderUtils.getSystemAutofillAvailabilityForUma());
    }

    @Test
    public void testSystemAvailabilityForUmaMatchesFullCheckWhenPrefsOff() {
        when(mAutofillManager.isAutofillSupported()).thenReturn(true);
        when(mAutofillManager.getAutofillServiceComponentName())
                .thenReturn(new ComponentName(AWG_PACKAGE, ".AutofillService"));
        assertEquals(
                AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_SERVICE_IS_GOOGLE,
                AutofillClientProviderUtils.getSystemAutofillAvailabilityForUma());

        when(mAutofillManager.getAutofillServiceComponentName())
                .thenReturn(new ComponentName(THIRD_PARTY_PACKAGE, ".AutofillService"));
        assertEquals(
                AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF,
                AutofillClientProviderUtils.getSystemAutofillAvailabilityForUma());
        assertEquals(
                AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF,
                AutofillClientProviderUtils.getAndroidAutofillFrameworkAvailability(mPrefService));
    }

    @Test
    public void testSystemAvailabilityForUmaHandlesUnsupportedAndMissingManager() {
        when(mAutofillManager.isAutofillSupported()).thenReturn(false);
        assertEquals(
                AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_NOT_SUPPORTED,
                AutofillClientProviderUtils.getSystemAutofillAvailabilityForUma());

        when(mContext.getSystemService(AutofillManager.class)).thenReturn(null);
        assertEquals(
                AndroidAutofillAvailabilityStatus.ANDROID_AUTOFILL_MANAGER_NOT_AVAILABLE,
                AutofillClientProviderUtils.getSystemAutofillAvailabilityForUma());
    }
}
