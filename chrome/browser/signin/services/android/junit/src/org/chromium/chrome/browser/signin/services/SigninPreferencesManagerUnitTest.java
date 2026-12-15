// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for the per-profile methods of {@link SigninPreferencesManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class SigninPreferencesManagerUnitTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private Profile mProfile;
    @Mock private Profile mProfile2;
    @Mock private Profile mOffTheRecordProfile;

    private final PrefService mPrefService = PrefService.createForTesting();
    private final PrefService mPrefService2 = PrefService.createForTesting();

    @Before
    public void setUp() {
        when(mOffTheRecordProfile.isOffTheRecord()).thenReturn(true);
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        UserPrefs.setPrefServiceForTesting(mProfile2, mPrefService2);
    }

    @After
    public void tearDown() {
        ProfileManager.onProfileDestroyed(mProfile);
        ProfileManager.onProfileDestroyed(mProfile2);
    }

    @Test
    public void testGetInstance_sameProfile_returnsSameInstance() {
        assertSame(
                SigninPreferencesManager.getInstance(mProfile),
                SigninPreferencesManager.getInstance(mProfile));
    }

    @Test
    public void testGetInstance_differentProfiles_returnsDifferentInstances() {
        assertNotSame(
                SigninPreferencesManager.getInstance(mProfile),
                SigninPreferencesManager.getInstance(mProfile2));
    }

    @Test
    public void testGetInstance_offTheRecordProfile_throws() {
        assertThrows(
                IllegalArgumentException.class,
                () -> SigninPreferencesManager.getInstance(mOffTheRecordProfile));
    }

    @Test
    public void testWebSigninAccountPickerActiveDismissalCount() {
        SigninPreferencesManager manager = SigninPreferencesManager.getInstance(mProfile);
        assertEquals(0, manager.getWebSigninAccountPickerActiveDismissalCount());

        manager.incrementWebSigninAccountPickerActiveDismissalCount();
        manager.incrementWebSigninAccountPickerActiveDismissalCount();
        assertEquals(2, manager.getWebSigninAccountPickerActiveDismissalCount());
        assertEquals(
                2, mPrefService.getInteger(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT));

        mPrefService.setInteger(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT, 5);
        assertEquals(5, manager.getWebSigninAccountPickerActiveDismissalCount());

        manager.clearWebSigninAccountPickerActiveDismissalCount();
        assertEquals(0, manager.getWebSigninAccountPickerActiveDismissalCount());
        assertFalse(
                mPrefService.hasPrefPath(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT));
    }

    @Test
    public void testWebSigninAccountPickerActiveDismissalCount_independentPerProfile() {
        SigninPreferencesManager manager = SigninPreferencesManager.getInstance(mProfile);
        SigninPreferencesManager manager2 = SigninPreferencesManager.getInstance(mProfile2);

        manager.incrementWebSigninAccountPickerActiveDismissalCount();
        manager.incrementWebSigninAccountPickerActiveDismissalCount();
        manager2.incrementWebSigninAccountPickerActiveDismissalCount();
        assertEquals(2, manager.getWebSigninAccountPickerActiveDismissalCount());
        assertEquals(1, manager2.getWebSigninAccountPickerActiveDismissalCount());
        assertEquals(
                1, mPrefService2.getInteger(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT));

        manager.clearWebSigninAccountPickerActiveDismissalCount();
        assertEquals(0, manager.getWebSigninAccountPickerActiveDismissalCount());
        assertEquals(1, manager2.getWebSigninAccountPickerActiveDismissalCount());
        assertTrue(
                mPrefService2.hasPrefPath(Pref.WEB_SIGNIN_ACCOUNT_PICKER_ACTIVE_DISMISSAL_COUNT));
    }
}
