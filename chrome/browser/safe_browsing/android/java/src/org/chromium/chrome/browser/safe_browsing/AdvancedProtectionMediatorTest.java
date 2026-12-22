// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.safe_browsing;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;

import androidx.fragment.app.Fragment;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.UnownedUserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.messages.ManagedMessageDispatcher;
import org.chromium.components.messages.MessagesFactory;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.safe_browsing.OsAdditionalSecurityProvider;
import org.chromium.components.safe_browsing.OsAdditionalSecurityUtil;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;
import java.util.concurrent.TimeUnit;

/** Tests for {@link AdvancedProtectionMediator}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AdvancedProtectionMediatorTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private Profile mProfile;
    private PrefService mPrefService;
    private Context mContext;
    private WeakReference<Context> mWeakContext;
    private final UnownedUserDataHost mWindowUserDataHost = new UnownedUserDataHost();

    @Mock private ManagedMessageDispatcher mMessageDispatcher;

    private static class TestFragment extends Fragment {}

    private static class TestPermissionProvider extends OsAdditionalSecurityProvider {
        private boolean mIsAdvancedProtectionRequestedByOs;
        private Observer mObserver;

        public TestPermissionProvider(boolean isAdvancedProtectionRequestedByOs) {
            mIsAdvancedProtectionRequestedByOs = isAdvancedProtectionRequestedByOs;
        }

        @Override
        public void addObserver(Observer observer) {
            assertThat(mObserver).isNull();
            mObserver = observer;
        }

        @Override
        public boolean isAdvancedProtectionRequestedByOs() {
            return mIsAdvancedProtectionRequestedByOs;
        }

        public void setAdvancedProtectionRequestedByOs(boolean isAdvancedProtectionRequestedByOs) {
            mIsAdvancedProtectionRequestedByOs = isAdvancedProtectionRequestedByOs;
            if (mObserver != null) {
                mObserver.onAdvancedProtectionOsSettingChanged();
            }
        }
    }

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        mWeakContext = new WeakReference<>(mContext);
        when(mWindowAndroid.getUnownedUserDataHost()).thenReturn(mWindowUserDataHost);
        when(mWindowAndroid.getContext()).thenReturn(mWeakContext);
        MessagesFactory.attachMessageDispatcher(mWindowAndroid, mMessageDispatcher);

        mPrefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(mProfile, mPrefService);
    }

    private TestPermissionProvider setPermissionProvider(
            boolean isAdvancedProtectionRequestedByOs) {
        var provider = new TestPermissionProvider(isAdvancedProtectionRequestedByOs);
        OsAdditionalSecurityUtil.setInstanceForTesting(provider);
        return provider;
    }

    private void verifyEnqueuedMessage() {
        verify(mMessageDispatcher, times(1)).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    private void verifyDidNotEnqueueMessage() {
        verify(mMessageDispatcher, times(0)).enqueueWindowScopedMessage(any(), anyBoolean());
    }

    /**
     * Test that {@link AdvancedProtectionCoordinator#showMessageOnStartupIfNeeded()} does not show
     * a message if the pref is not stored and advanced-protection-mode is off.
     */
    @Test
    public void testDontShowMessageNoPrefAdvancedProtectionOff() {
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ false);

        var coordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertFalse(coordinator.showMessageOnStartupIfNeeded());
        verifyDidNotEnqueueMessage();

        coordinator.destroy();
    }

    /**
     * Test that {@link AdvancedProtectionCoordinator#showMessageOnStartupIfNeeded()} shows a
     * message if the pref is not stored and advanced-protection-mode is on.
     */
    @Test
    public void testShowMessageNoPrefAdvancedProtectionOn() {
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ true);

        var coordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertTrue(coordinator.showMessageOnStartupIfNeeded());
        verifyEnqueuedMessage();

        coordinator.destroy();
    }

    /**
     * Test that {@link AdvancedProtectionCoordinator#showMessageOnStartupIfNeeded()} does not show
     * a message if a pref is stored and its value matches the current advanced-protection-mode
     * state.
     */
    @Test
    public void testDontShowMessagePrefMatches() {
        mPrefService.setBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED, true);
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ true);

        var coordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertFalse(coordinator.showMessageOnStartupIfNeeded());
        verifyDidNotEnqueueMessage();

        coordinator.destroy();
    }

    /**
     * Test that {@link AdvancedProtectionCoordinator#showMessageOnStartupIfNeeded()} does not show
     * a message if a pref is stored and its value is true and advanced-protection-mode is off.
     */
    @Test
    public void testShowMessagePrefTrueAndDiffers() {
        mPrefService.setBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED, true);
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ false);

        var coordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        coordinator.showMessageOnStartupIfNeeded();
        verifyDidNotEnqueueMessage();

        assertFalse(mPrefService.getBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED));

        coordinator.destroy();
    }

    /**
     * Test that {@link AdvancedProtectionCoordinator#showMessageOnStartupIfNeeded()} shows a
     * message if a pref is stored and its value is false and advanced-protection-mode is on.
     */
    @Test
    public void testShowMessagePrefFalseAndDiffers() {
        mPrefService.setBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED, false);
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ true);

        var coordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertTrue(coordinator.showMessageOnStartupIfNeeded());
        verifyEnqueuedMessage();

        assertTrue(mPrefService.getBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED));

        coordinator.destroy();
    }

    /**
     * Test that message is shown when advanced-protection-state is changed while Chrome is running.
     */
    @Test
    public void testShowMessageOnStateChange() {
        mPrefService.setBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED, true);
        var provider = setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ false);

        var coordinator =
                new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertFalse(coordinator.showMessageOnStartupIfNeeded());
        verifyDidNotEnqueueMessage();
        provider.setAdvancedProtectionRequestedByOs(/* isAdvancedProtectionRequestedByOs= */ true);
        verifyEnqueuedMessage();

        coordinator.destroy();
    }

    /**
     * Test that {@link Pref#OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME} is updated when the
     * advanced-protection setting is changed.
     */
    @Test
    public void testUpdateTimestampOnStateChange() {
        long yesterdayTimestamp = System.currentTimeMillis() - TimeUnit.DAYS.toMillis(1);

        mPrefService.setBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED, true);
        mPrefService.setLong(Pref.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME, yesterdayTimestamp);
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ false);

        new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertTrue(
                yesterdayTimestamp
                        < mPrefService.getLong(Pref.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME));
    }

    /**
     * Test that {@link Pref#OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME} is not updated if the
     * advanced-protection setting has not changed since the last Chrome run.
     */
    @Test
    public void testDoNotUpdateTimestamp_SameState() {
        long yesterdayTimestamp = System.currentTimeMillis() - TimeUnit.DAYS.toMillis(1);

        mPrefService.setBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED, true);
        mPrefService.setLong(Pref.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME, yesterdayTimestamp);
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ true);

        new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertEquals(
                yesterdayTimestamp,
                mPrefService.getLong(Pref.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME));
    }

    /**
     * Test that {@link Pref#OS_ADVANCED_PROTECTION_SETTING_ENABLED} and {@link
     * Pref#OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME} are set by the {@link
     * AdvancedProtectionCoordinator} constructor if they are not set.
     */
    @Test
    public void testUpdateTimestamp_FirstRun() {
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ true);

        new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertTrue(mPrefService.getBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED));
        assertTrue(mPrefService.getLong(Pref.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME) != 0);
    }

    /** Test that the cached advanced-protection state is stored per profile. */
    @Test
    public void testPrefsArePerProfile() {
        Profile otherProfile = mock(Profile.class);
        PrefService otherPrefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(otherProfile, otherPrefService);
        setPermissionProvider(/* isAdvancedProtectionRequestedByOs= */ true);

        new AdvancedProtectionCoordinator(mWindowAndroid, mProfile, TestFragment.class);
        assertTrue(mPrefService.getBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED));
        assertFalse(otherPrefService.getBoolean(Pref.OS_ADVANCED_PROTECTION_SETTING_ENABLED));
        assertEquals(0, otherPrefService.getLong(Pref.OS_ADVANCED_PROTECTION_SETTING_UPDATED_TIME));
    }
}
