// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme_sync;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;

import org.jni_zero.JniRawPtr;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.CrossDeviceThemeTracker.NativeCrossDeviceThemeTrackerAndroid;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataGroup;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataManager;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.components.sync_device_info.FormFactor;
import org.chromium.components.sync_device_info.OsType;

import java.lang.reflect.Method;
import java.util.Collections;

/** Unit tests for {@link CrossDeviceThemeTracker}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CrossDeviceThemeTrackerUnitTest {
    private static final String TEST_IMAGE_URL = "https://www.example.com/image.png";
    private static final String TEST_COLLECTION_ID = "test_collection";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private CrossDeviceThemeTracker.Natives mNatives;
    @Mock private JniRawPtr<NativeCrossDeviceThemeTrackerAndroid> mNativePtr;
    @Mock private Profile mProfile;

    private Activity mActivity;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(Activity.class).setup().get();
        CrossDeviceThemeTracker.setInstanceForTesting(mNatives);
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
    }

    @After
    public void tearDown() {
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
    }

    @Test
    public void testGetForProfile() {
        CrossDeviceThemeTracker tracker = mock(CrossDeviceThemeTracker.class);
        when(mNatives.getForProfile(mProfile)).thenReturn(tracker);

        assertEquals(tracker, CrossDeviceThemeTracker.getForProfile(mProfile));
        verify(mNatives).getForProfile(mProfile);
    }

    @Test
    public void testGetThemes() throws Exception {
        NtpBackgroundDataColor remoteColor =
                new NtpBackgroundDataColor(
                        PlatformType.DESKTOP, NtpThemeColorId.NTP_COLORS_VIOLET, false);
        when(mNatives.getThemes(mNativePtr)).thenReturn(Collections.singletonList(remoteColor));

        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        assertEquals(Collections.singletonList(remoteColor), tracker.getThemes());
        verify(mNatives).getThemes(mNativePtr);
    }

    @Test
    public void testSetActivity_FlushesPendingSyncData() throws Exception {
        NtpBackgroundDataColor remoteColor =
                new NtpBackgroundDataColor(
                        PlatformType.DESKTOP, NtpThemeColorId.NTP_COLORS_VIOLET, false);
        when(mNatives.getThemes(mNativePtr)).thenReturn(Collections.singletonList(remoteColor));

        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        assertTrue(tracker.getHasPendingSyncDataForTesting());

        // Setting Activity flushes pending sync data to SharedPreferences.
        tracker.setActivity(mActivity);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(tracker.getHasPendingSyncDataForTesting());
        NtpBackgroundDataManager manager =
                new NtpBackgroundDataManager(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataGroup desktopGroup =
                manager.getBackgroundDataGroupFromSharedPreference(PlatformType.DESKTOP);
        assertNotNull(desktopGroup);
        assertTrue(desktopGroup.getList().contains(remoteColor));
    }

    @Test
    public void testNotifyThemesChanged_WithActivity_SyncsImmediately() throws Exception {
        NtpBackgroundDataColor remoteColor =
                new NtpBackgroundDataColor(
                        PlatformType.DESKTOP, NtpThemeColorId.NTP_COLORS_VIOLET, false);
        when(mNatives.getThemes(mNativePtr)).thenReturn(Collections.singletonList(remoteColor));

        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);
        tracker.setActivity(mActivity);
        RobolectricUtil.runAllBackgroundAndUi();

        // Simulate notifyThemesChanged() called from native while Activity is set.
        Method notifyMethod =
                CrossDeviceThemeTracker.class.getDeclaredMethod("notifyThemesChanged");
        notifyMethod.setAccessible(true);
        notifyMethod.invoke(tracker);

        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(tracker.getHasPendingSyncDataForTesting());
        NtpBackgroundDataManager manager =
                new NtpBackgroundDataManager(ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataGroup desktopGroup =
                manager.getBackgroundDataGroupFromSharedPreference(PlatformType.DESKTOP);
        assertNotNull(desktopGroup);
        assertTrue(desktopGroup.getList().contains(remoteColor));
    }

    @Test
    public void testNotifyThemesChanged_WithoutActivity_SetsPendingFlag() throws Exception {
        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        // Clear activity.
        tracker.setActivity(null);

        // Simulate notifyThemesChanged() called from native with no Activity set.
        Method notifyMethod =
                CrossDeviceThemeTracker.class.getDeclaredMethod("notifyThemesChanged");
        notifyMethod.setAccessible(true);
        notifyMethod.invoke(tracker);

        assertTrue(tracker.getHasPendingSyncDataForTesting());
    }

    @Test
    public void testNotifyThemesChanged_NotifiesObservers() throws Exception {
        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        CrossDeviceThemeTracker.Observer observer = mock(CrossDeviceThemeTracker.Observer.class);
        tracker.addObserver(observer);

        Method notifyMethod =
                CrossDeviceThemeTracker.class.getDeclaredMethod("notifyThemesChanged");
        notifyMethod.setAccessible(true);
        notifyMethod.invoke(tracker);

        verify(observer).onThemesChanged();
    }

    @Test
    public void testGetThemeForOsTypeAndFormFactor() throws Exception {
        NtpBackgroundDataColor remoteColor =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID, NtpThemeColorId.NTP_COLORS_VIOLET, false);
        when(mNatives.getThemeForOsTypeAndFormFactor(mNativePtr, OsType.ANDROID, FormFactor.PHONE))
                .thenReturn(remoteColor);
        when(mNatives.getThemeForOsTypeAndFormFactor(
                        mNativePtr, OsType.UNKNOWN, FormFactor.UNKNOWN))
                .thenReturn(remoteColor);

        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        assertEquals(
                remoteColor,
                tracker.getThemeForOsTypeAndFormFactor(OsType.ANDROID, FormFactor.PHONE));
        verify(mNatives)
                .getThemeForOsTypeAndFormFactor(mNativePtr, OsType.ANDROID, FormFactor.PHONE);

        // Passing null should pass OsType.UNKNOWN and FormFactor.UNKNOWN to native.
        assertEquals(remoteColor, tracker.getThemeForOsTypeAndFormFactor(null, null));
        verify(mNatives)
                .getThemeForOsTypeAndFormFactor(mNativePtr, OsType.UNKNOWN, FormFactor.UNKNOWN);
    }

    @Test
    public void testGetServiceStatus() {
        when(mNatives.getServiceStatus(mNativePtr)).thenReturn(ServiceStatus.ACTIVE);

        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        assertEquals(ServiceStatus.ACTIVE, tracker.getServiceStatus());
        verify(mNatives).getServiceStatus(mNativePtr);
    }

    @Test
    public void testClearNativePtr() {
        CrossDeviceThemeTracker tracker = CrossDeviceThemeTracker.create(mNativePtr);

        tracker.clearNativePtr();
        verify(mNativePtr).release();

        assertEquals(Collections.emptyList(), tracker.getThemes());
        assertNull(tracker.getThemeForOsTypeAndFormFactor(OsType.ANDROID, null));
        assertEquals(ServiceStatus.SYNC_DISABLED, tracker.getServiceStatus());
        verify(mNatives, never()).getThemes(any());
        verify(mNatives, never()).getThemeForOsTypeAndFormFactor(any(), anyInt(), anyInt());
        verify(mNatives, never()).getServiceStatus(any());
    }

    @Test
    public void testCreateThemeCollectionData() {
        testCreateThemeCollectionDataImpl(
                "Attribution 1",
                "Attribution 2",
                "https://www.example.com/photographer",
                "Attribution 1, Attribution 2");
    }

    @Test
    public void testCreateThemeCollectionData_emptyAttribution() {
        testCreateThemeCollectionDataImpl(
                /* attributionLine1= */ "",
                /* attributionLine2= */ "",
                /* attributionActionUrl= */ "",
                /* expectedContentDescription= */ "");
    }

    @Test
    public void testCreateThemeCollectionData_withUserColor() {
        Integer expectedColor = 0xFF123456;
        NtpBackgroundDataThemeCollection data =
                CrossDeviceThemeTracker.createThemeCollectionData(
                        PlatformType.DESKTOP,
                        TEST_IMAGE_URL,
                        TEST_COLLECTION_ID,
                        /* isDailyRefresh= */ false,
                        /* attributionLine1= */ "",
                        /* attributionLine2= */ "",
                        /* attributionActionUrl= */ "",
                        /* hasUserColor= */ true,
                        expectedColor);
        assertEquals(expectedColor, data.getPrimaryColor());
    }

    private void testCreateThemeCollectionDataImpl(
            String attributionLine1,
            String attributionLine2,
            String attributionActionUrl,
            String expectedContentDescription) {
        NtpBackgroundDataThemeCollection data =
                CrossDeviceThemeTracker.createThemeCollectionData(
                        PlatformType.DESKTOP,
                        TEST_IMAGE_URL,
                        TEST_COLLECTION_ID,
                        /* isDailyRefresh= */ false,
                        attributionLine1,
                        attributionLine2,
                        attributionActionUrl,
                        /* hasUserColor= */ false,
                        /* userPrimaryColor= */ 0);
        assertNotNull(data);
        CustomBackgroundInfo bgInfo = data.getCustomBackgroundInfo();
        assertNotNull(bgInfo);
        assertEquals(TEST_IMAGE_URL, bgInfo.backgroundUrl.getSpec());
        assertEquals(TEST_COLLECTION_ID, bgInfo.collectionId);
        assertFalse(bgInfo.isUploadedImage);
        assertFalse(bgInfo.isDailyRefreshEnabled);
        assertEquals(attributionLine1, bgInfo.attributionLine1);
        assertEquals(attributionLine2, bgInfo.attributionLine2);
        assertEquals(attributionActionUrl, bgInfo.attributionActionUrl.getSpec());
        assertEquals(expectedContentDescription, data.getContentDescription(mActivity));
        assertNull(data.getPrimaryColor());
    }
}
