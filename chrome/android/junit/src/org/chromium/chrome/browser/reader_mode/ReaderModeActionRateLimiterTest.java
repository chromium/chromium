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
import static org.mockito.Mockito.times;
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

import java.util.concurrent.TimeUnit;

/** Unit tests for {@link ReaderModeActionRateLimiter}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
@DisableFeatures(ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY)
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
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    public void testIsActionSuppressed_suppressed() {
        long suppressionEnd =
                System.currentTimeMillis() + ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    public void testIsActionSuppressed_suppressionExpired() {
        long suppressionEnd =
                System.currentTimeMillis() - ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    public void testOnActionShown_incrementsCount() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT));
    }

    @Test
    public void testOnActionShown_setsFirstTimestamp() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mPrefs.getLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP) > 0);
    }

    @Test
    public void testOnActionShown_resetsAfterWindow() {
        long firstShown =
                System.currentTimeMillis() - (ReaderModeActionRateLimiter.TRACKING_WINDOW_MS + 1);
        mPrefs.setLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP, firstShown);
        mPrefs.setInteger(Pref.READER_MODE_ACTION_SHOW_COUNT, 2);

        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);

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
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    public void testIsActionSuppressed_permanentWhenReentryDisabled() {
        mPrefs.setInteger(
                Pref.READER_MODE_ACTION_SUPPRESSION_COUNT,
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    public void testOnActionShown_multipleSuppressionsNotPermanentWithReentry() {
        for (int i = 0; i < ReaderModeActionRateLimiter.SUPPRESSION_LIMIT; i++) {
            createTemporarySuppression();
            resetTemporarySuppression();
        }

        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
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

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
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
    @EnableFeatures(ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/0")
    public void testSnoozePolicy_arm1ZeroShowLimitNeverSnoozes() {
        long suppressionEnd =
                System.currentTimeMillis() + ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);

        int showCalls = ReaderModeActionRateLimiter.CPA_SHOW_LIMIT + 1;
        for (int i = 0; i < showCalls; i++) {
            mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        }

        verify(mObserver, times(showCalls)).onActionShown();
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/2/snooze_hours/24")
    public void testSnoozePolicy_customShowLimitAndSnoozeHours() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        long beforeSecondShow = System.currentTimeMillis();
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        long suppressionEnd = mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);
        long windowMs = suppressionEnd - beforeSecondShow;
        assertTrue(windowMs >= TimeUnit.HOURS.toMillis(24));
        assertTrue(windowMs < TimeUnit.HOURS.toMillis(25));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":show_limit/3/snooze_hours/24/a11y_opt_in_bypasses_limit/true")
    public void testSnoozePolicy_arm2A11yOptInBypassesSuppression() {
        createTemporarySuppression();

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));

        // Additional shows while opted in should not keep incrementing the suppression count.
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ true);
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":require_a11y_opt_in/true/a11y_opt_in_bypasses_limit/true")
    public void testSnoozePolicy_arm3RequireA11yOptIn() {
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));

        for (int i = 0; i < ReaderModeActionRateLimiter.CPA_SHOW_LIMIT; i++) {
            mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        }
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    @EnableFeatures(ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":snooze_hours/0")
    public void testSnoozePolicy_zeroSnoozeHoursNeverSnoozes() {
        assertNeverSuppressesAndWritesNoPrefs();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    @EnableFeatures(ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/-1")
    public void testSnoozePolicy_negativeShowLimitNeverSnoozes() {
        assertNeverSuppressesAndWritesNoPrefs();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    @EnableFeatures(ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":snooze_hours/-1")
    public void testSnoozePolicy_negativeSnoozeHoursNeverSnoozes() {
        assertNeverSuppressesAndWritesNoPrefs();
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":require_a11y_opt_in/true/show_limit/0/snooze_hours/0")
    public void testSnoozePolicy_requireA11yOptInWinsOverDisabledLimit() {
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        for (int i = 0; i < ReaderModeActionRateLimiter.CPA_SHOW_LIMIT + 1; i++) {
            mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        }

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":require_a11y_opt_in/true/a11y_opt_in_bypasses_limit/false")
    public void testSnoozePolicy_requireA11yOptInWithoutBypassAppliesShowLimit() {
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));

        for (int i = 0; i < ReaderModeActionRateLimiter.CPA_SHOW_LIMIT - 1; i++) {
            mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ true);
        }
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));

        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ true);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY)
    public void testSnoozePolicyDisabled_a11yOptInDoesNotBypassLegacyLimit() {
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));

        long beforeLastShow = System.currentTimeMillis();
        createTemporarySuppression();

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));
        long windowMs =
                mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP) - beforeLastShow;
        assertTrue(windowMs >= ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS);
        assertTrue(
                windowMs
                        < ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS
                                + TimeUnit.HOURS.toMillis(1));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.READER_MODE_CPA_REENTRY)
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":a11y_opt_in_bypasses_limit/true")
    public void testSnoozePolicy_a11yOptInBypassesPermanentSuppression() {
        mPrefs.setInteger(
                Pref.READER_MODE_ACTION_SUPPRESSION_COUNT,
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT);

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ true));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/2/snooze_hours/48")
    public void testSnoozePolicy_customSnoozeExpiresAndStartsSecondCycle() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));

        // Simulate the snooze window and the show tracking window both elapsing.
        long now = System.currentTimeMillis();
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, now - 1);
        mPrefs.setLong(
                Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP,
                now - TimeUnit.HOURS.toMillis(48) - 1);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT));

        long beforeSecondSnooze = System.currentTimeMillis();
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(2, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
        long windowMs =
                mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP)
                        - beforeSecondSnooze;
        assertTrue(windowMs >= TimeUnit.HOURS.toMillis(48));
        assertTrue(windowMs < TimeUnit.HOURS.toMillis(49));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/2/snooze_hours/24")
    public void testSnoozePolicy_showsPastLimitDoNotExtendSnooze() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        long suppressionEnd = mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);

        // Even if the tracking window elapses while suppression is still active, additional shows
        // must not mutate prefs or extend the snooze window.
        mPrefs.setLong(
                Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP,
                System.currentTimeMillis() - ReaderModeActionRateLimiter.TRACKING_WINDOW_MS - 1);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);

        verify(mObserver, times(4)).onActionShown();
        assertEquals(2, mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT));
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
        assertEquals(
                suppressionEnd, mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":show_limit/2/snooze_hours/24/a11y_opt_in_bypasses_limit/true")
    public void testSnoozePolicy_a11yBypassShowsWriteNoSuppressionPrefs() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ true);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ true);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ true);

        verify(mObserver, times(3)).onActionShown();
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SHOW_COUNT));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/2/snooze_hours/12")
    public void testSnoozePolicy_shortSnoozeExpiresAndReSnoozesWithinTrackingWindow() {
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));

        // Snooze expires while FIRST_SHOWN_TIMESTAMP is still inside the 24h tracking window.
        mPrefs.setLong(
                Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, System.currentTimeMillis() - 1);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        // Next cycle resets show count cleanly and re-snoozes after show_limit shows.
        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SHOW_COUNT));

        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(2, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY + ":show_limit/1/snooze_hours/24")
    public void testSnoozePolicy_loweringShowLimitMidWindowTriggersSuppression() {
        // Simulate 2 shows recorded under a higher previous show_limit within the tracking window.
        mPrefs.setLong(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP, System.currentTimeMillis());
        mPrefs.setInteger(Pref.READER_MODE_ACTION_SHOW_COUNT, 2);

        mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertEquals(1, mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":show_limit/3/snooze_hours/24/a11y_opt_in_bypasses_limit/true")
    public void testSnoozePolicy_arm2ClickClearsSuppressionForNonOptedIn() {
        createTemporarySuppression();

        mReaderModeActionRateLimiter.onActionClicked();

        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    @Test
    @EnableFeatures(
            ChromeFeatureList.READER_MODE_CPA_SNOOZE_POLICY
                    + ":require_a11y_opt_in/true/a11y_opt_in_bypasses_limit/true")
    public void testSnoozePolicy_arm3ClickDoesNotUnblockNonOptedIn() {
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        mReaderModeActionRateLimiter.onActionClicked();

        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
    }

    /**
     * Asserts that stored suppression prefs are ignored, shows past the default limit write no
     * prefs, and observers are still notified.
     */
    private void assertNeverSuppressesAndWritesNoPrefs() {
        long suppressionEnd =
                System.currentTimeMillis() + ReaderModeActionRateLimiter.SUPPRESSION_WINDOW_MS;
        mPrefs.setLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP, suppressionEnd);
        mPrefs.setInteger(
                Pref.READER_MODE_ACTION_SUPPRESSION_COUNT,
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT);
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));

        int showCalls = ReaderModeActionRateLimiter.CPA_SHOW_LIMIT + 1;
        for (int i = 0; i < showCalls; i++) {
            mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        }

        verify(mObserver, times(showCalls)).onActionShown();
        assertFalse(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SHOW_COUNT));
        assertFalse(mPrefs.hasPrefPath(Pref.READER_MODE_ACTION_FIRST_SHOWN_TIMESTAMP));
        assertEquals(
                suppressionEnd, mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP));
        assertEquals(
                ReaderModeActionRateLimiter.SUPPRESSION_LIMIT,
                mPrefs.getInteger(Pref.READER_MODE_ACTION_SUPPRESSION_COUNT));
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

        assertFalse(secondLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertFalse(secondPrefs.hasPrefPath(Pref.READER_MODE_ACTION_SHOW_COUNT));
        verify(mSecondObserver, never()).onActionShown();

        secondLimiter.removeObserver(mSecondObserver);
        ProfileManager.onProfileDestroyed(secondProfile);
    }

    private void createTemporarySuppression() {
        reset(mObserver);
        for (int i = 0; i < ReaderModeActionRateLimiter.CPA_SHOW_LIMIT; i++) {
            mReaderModeActionRateLimiter.onActionShown(/* isA11yOptedIn= */ false);
        }
        assertTrue(mReaderModeActionRateLimiter.isActionSuppressed(/* isA11yOptedIn= */ false));
        assertTrue(mPrefs.getLong(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP) > 0);
    }

    private void resetTemporarySuppression() {
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SUPPRESSION_END_TIMESTAMP);
        mPrefs.clearPref(Pref.READER_MODE_ACTION_SHOW_COUNT);
    }
}
