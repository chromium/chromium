// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.mockito.Mockito.verify;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.profiles.TestProfile;

/** Unit tests for {@link SettingsAutofillAndPaymentsObserver}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SettingsAutofillAndPaymentsObserverTest {
    private static final String GUID = "test-guid";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private SettingsAutofillAndPaymentsObserver.Observer mObserver;

    // The instances are static and outlive each test, so unregister even if a test fails.
    private SettingsAutofillAndPaymentsObserver mRegisteredInstance;

    @After
    public void tearDown() {
        if (mRegisteredInstance != null) mRegisteredInstance.unregisterObserver(mObserver);
    }

    @Test
    public void testIncognitoSharesOriginalProfileInstance() {
        TestProfile profile = TestProfile.createRegular("Default");
        TestProfile incognito = profile.getOrCreatePrimaryOtrProfile();

        assertSame(
                SettingsAutofillAndPaymentsObserver.getForProfile(profile),
                SettingsAutofillAndPaymentsObserver.getForProfile(incognito));
    }

    @Test
    public void testRegularProfilesHaveSeparateInstances() {
        TestProfile profile = TestProfile.createRegular("Default");
        TestProfile secondProfile = TestProfile.createRegular("Profile 1");

        assertNotSame(
                SettingsAutofillAndPaymentsObserver.getForProfile(profile),
                SettingsAutofillAndPaymentsObserver.getForProfile(secondProfile));
    }

    @Test
    public void testIncognitoObserverNotifiedOfOriginalProfileChanges() {
        TestProfile profile = TestProfile.createRegular("Default");
        TestProfile incognito = profile.getOrCreatePrimaryOtrProfile();
        mRegisteredInstance = SettingsAutofillAndPaymentsObserver.getForProfile(incognito);
        mRegisteredInstance.registerObserver(mObserver);

        // Settings notifies through the original Profile.
        SettingsAutofillAndPaymentsObserver.getForProfile(profile).notifyOnAddressDeleted(GUID);
        ShadowLooper.idleMainLooper();

        verify(mObserver).onAddressDeleted(GUID);
    }
}
