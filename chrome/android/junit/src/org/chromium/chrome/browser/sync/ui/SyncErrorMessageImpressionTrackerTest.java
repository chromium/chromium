// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.sync.ui;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.TimeUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;

/** Unit tests for SyncErrorMessageImpressionTracker. */
@RunWith(BaseRobolectricTestRunner.class)
public class SyncErrorMessageImpressionTrackerTest {
    @Rule public FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private TestProfile mProfile;
    private PrefService mPrefService;

    @Before
    public void setUp() {
        mProfile = TestProfile.createRegular();
        mPrefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
        mPrefService.setString(Pref.UPM_ERROR_UI_SHOWN_TIMESTAMP, "0");
    }

    @After
    public void tearDown() {
        mFakeTimeTestRule.resetTimes();
    }

    @Test
    public void testNotEnoughTimeSinceLastSyncErrorUi() {
        final long timeOfFirstSyncMessage = TimeUtils.currentTimeMillis();
        mPrefService.setLong(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME, timeOfFirstSyncMessage);
        // Make sure not enough time passed since the time of the first sync error message.
        mFakeTimeTestRule.advanceMillis(
                SyncErrorMessageImpressionTracker.MINIMAL_DURATION_BETWEEN_UI_MS);

        // Pretend enough time has passed since the last password manager message.
        final long timeOfPwmMessage =
                TimeUtils.currentTimeMillis()
                        - SyncErrorMessageImpressionTracker.MINIMAL_DURATION_TO_PWM_ERROR_UI_MS
                        - 1;
        mPrefService.setString(Pref.UPM_ERROR_UI_SHOWN_TIMESTAMP, Long.toString(timeOfPwmMessage));

        assertFalse(SyncErrorMessageImpressionTracker.canShowNow(mProfile));
    }

    @Test
    public void testNotEnoughTimeSinceLastPwmUi() {
        final long timeOfFirstSyncMessage = TimeUtils.currentTimeMillis();
        mPrefService.setLong(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME, timeOfFirstSyncMessage);
        // Make sure enough time passed since the last sync error UI.
        mFakeTimeTestRule.advanceMillis(
                SyncErrorMessageImpressionTracker.MINIMAL_DURATION_BETWEEN_UI_MS + 1);

        // Pretend not enough time passed since last password manager UI.
        final long timeOfPwmMessage =
                TimeUtils.currentTimeMillis()
                        - SyncErrorMessageImpressionTracker.MINIMAL_DURATION_TO_PWM_ERROR_UI_MS;
        mPrefService.setString(Pref.UPM_ERROR_UI_SHOWN_TIMESTAMP, Long.toString(timeOfPwmMessage));

        assertFalse(SyncErrorMessageImpressionTracker.canShowNow(mProfile));
    }

    @Test
    public void testEnoughTimeSinceBothUis() {
        final long timeOfFirstSyncMessage = TimeUtils.currentTimeMillis();
        mPrefService.setLong(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME, timeOfFirstSyncMessage);

        // Make sure enough time passed since the last sync error UI.
        mFakeTimeTestRule.advanceMillis(
                SyncErrorMessageImpressionTracker.MINIMAL_DURATION_BETWEEN_UI_MS + 1);

        // Pretend enough time passed since the last password manager error UI.
        final long timeOfPwmMessage =
                TimeUtils.currentTimeMillis()
                        - SyncErrorMessageImpressionTracker.MINIMAL_DURATION_TO_PWM_ERROR_UI_MS
                        - 1;

        mPrefService.setString(Pref.UPM_ERROR_UI_SHOWN_TIMESTAMP, Long.toString(timeOfPwmMessage));

        assertTrue(SyncErrorMessageImpressionTracker.canShowNow(mProfile));
    }

    @Test
    public void testUpdateAndResetLastShownTime() {
        SyncErrorMessageImpressionTracker.updateLastShownTime(mProfile);
        assertTrue(mPrefService.hasPrefPath(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME));
        assertFalse(SyncErrorMessageImpressionTracker.canShowNow(mProfile));

        SyncErrorMessageImpressionTracker.resetLastShownTime(mProfile);
        assertFalse(mPrefService.hasPrefPath(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME));
        assertTrue(SyncErrorMessageImpressionTracker.canShowNow(mProfile));
    }

    @Test
    public void testProfilesDoNotShareTimestamp() {
        TestProfile otherProfile = TestProfile.createRegular("Profile 1");
        PrefService otherPrefs = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(otherProfile, otherPrefs);

        SyncErrorMessageImpressionTracker.updateLastShownTime(mProfile);
        assertTrue(mPrefService.hasPrefPath(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME));
        assertFalse(otherPrefs.hasPrefPath(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME));

        SyncErrorMessageImpressionTracker.updateLastShownTime(otherProfile);
        SyncErrorMessageImpressionTracker.resetLastShownTime(mProfile);
        assertFalse(mPrefService.hasPrefPath(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME));
        assertTrue(otherPrefs.hasPrefPath(Pref.SYNC_ERROR_MESSAGE_SHOWN_AT_TIME));
    }
}
