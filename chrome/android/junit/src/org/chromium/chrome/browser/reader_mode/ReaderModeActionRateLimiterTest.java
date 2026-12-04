// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.reader_mode;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.verify;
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
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.components.user_prefs.UserPrefsJni;

/** Unit tests for {@link ReaderModeActionRateLimiter}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
public class ReaderModeActionRateLimiterTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private UserPrefs.Natives mUserPrefsJni;
    private @Mock ReaderModeActionRateLimiter.Observer mObserver;
    private @Mock ReaderModeActionRateLimiter.Observer mSecondObserver;

    private final PrefService mPrefs = PrefService.createForTesting();
    private TestProfile mProfile;
    private ReaderModeActionRateLimiter mReaderModeActionRateLimiter;

    @Before
    public void setUp() {
        UserPrefsJni.setInstanceForTesting(mUserPrefsJni);
        mProfile = TestProfile.createRegular();
        when(mUserPrefsJni.get(mProfile)).thenReturn(mPrefs);
        mReaderModeActionRateLimiter = ReaderModeActionRateLimiter.getInstance(mProfile);
        mReaderModeActionRateLimiter.addObserver(mObserver);
    }

    @After
    public void tearDown() {
        mReaderModeActionRateLimiter.removeObserver(mObserver);
        ProfileManager.onProfileDestroyed(mProfile);
    }

    @Test
    public void testIsActionSuppressed_default() {
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed());
    }

    @Test
    public void testIsActionSuppressed_suppressed() {
        long suppressionEnd =
                System.currentTimeMillis() + ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed());
    }

    @Test
    public void testIsActionSuppressed_suppressionExpired() {
        long suppressionEnd =
                System.currentTimeMillis() - ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed());
    }

    @Test
    public void testOnActionShown_incrementsCount() {
        mReaderModeActionRateLimiter.onActionShown();
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT));
    }

    @Test
    public void testOnActionShown_setsFirstTimestamp() {
        mReaderModeActionRateLimiter.onActionShown();
        assertTrue(mPrefs.getLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP) > 0);
    }

    @Test
    public void testOnActionShown_resetsAfterWindow() {
        long firstShown =
                System.currentTimeMillis() - (ReaderModeActionRateLimiter.TRACKING_WINDOW_MS + 1);
        mPrefs.setLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP, firstShown);
        mPrefs.setInteger(Pref.READER_MODE_ACTION_SHOW_COUNT, 2);

        mReaderModeActionRateLimiter.onActionShown();

        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT));
        assertTrue(mPrefs.getLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP) > firstShown);
    }

    @Test
    public void testOnActionShown_suppressesAtLimit() {
        createTemporarySuppression();
    }

    @Test
    public void testIsActionSuppressed_permanentCountIgnoredWithReentry() {
        mPrefs.setInteger(
                Pref.READER_MODE_ACTION_SUPPRESSION_COUNT,
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    public void testIsActionSuppressed_permanentWhenReentryDisabled() {
        mPrefs.setInteger(
                Pref.READER_MODE_ACTION_SUPPRESSION_COUNT,
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed());
    }

    @Test
    public void testOnActionShown_multipleSuppressionsNotPermanentWithReentry() {
        for (int i = 0; i < ReaderModeActionRateLimiter.SUPPRESSION_LIMIT; i++) {
            createTemporarySuppression();
            resetTemporarySuppression();
        }

        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed());
        assertEquals(
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT,
                mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    public void testOnActionShown_permanentSuppressionAfterMultipleSuppressions() {
        for (int i = 0; i < ReaderModeActionRateLimiter.SUPPRESSION_LIMIT; i++) {
            createTemporarySuppression();
            resetTemporarySuppression();
        }

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed());
    }

    @Test
    public void testOnActionClicked_clearsPrefs() {
        mPrefs.setInteger(Pref.READER_MODE_ACTION_SHOW_COUNT, 2);
        mPrefs.setLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP, 12345L);
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, 56789L);

        mReaderModeActionRateLimiter.onActionClicked();

        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SHOW_COUNT));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP));
    }

    @Test
    public void testGetInstance_incognitoUsesOriginalProfile() {
        TestProfile incognito = TestProfile.createIncognito(mProfile);
        assertSame(
                mReaderModeActionRateLimiter, ReaderModeActionRateLimiter.getInstance(incognito));
    }

    @Test
    public void testProfilesDoNotShareState() {
        TestProfile secondProfile = TestProfile.createRegular("Profile 1");
        PrefService secondPrefs = PrefService.createForTesting();
        when(mUserPrefsJni.get(secondProfile)).thenReturn(secondPrefs);
        ReaderModeActionRateLimiter secondLimiter =
                ReaderModeActionRateLimiter.getInstance(secondProfile);
        secondLimiter.addObserver(mSecondObserver);

        createTemporarySuppression();

        assertFalse(secondLimiter.isActionSuppressed());
        assertFalse(secondPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SHOW_COUNT));
        verify(mSecondObserver, never()).onActionShown();

        secondLimiter.removeObserver(mSecondObserver);
        ProfileManager.onProfileDestroyed(secondProfile);
    }

    private void createTemporarySuppression() {
        reset(mObserver);
        for (int i = 0; i < ReaderModeActionRateLimiter.CPA_SHOW_LIMIT; i++) {
            mReaderModeActionRateLimiter.onActionShown();
        }
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed());
        assertTrue(mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP) > 0);
    }

    private void resetTemporarySuppression() {
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SHOW_COUNT);
    }
}
