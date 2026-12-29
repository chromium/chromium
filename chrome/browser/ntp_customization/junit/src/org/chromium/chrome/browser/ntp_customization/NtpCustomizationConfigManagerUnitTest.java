// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Matrix;
import android.os.Build;
import android.view.ContextThemeWrapper;

import androidx.annotation.ColorInt;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager.HomepageStateListener;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpSyncedThemeManager;
import org.chromium.chrome.browser.ntp_customization.theme.NtpThemeStateProvider;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorUtils;
import org.chromium.chrome.browser.ntp_customization.theme.daily_refresh.NtpThemeDailyRefreshManager;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataImageBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataManager;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUploadImage;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.ui.theme.ChromeSemanticColorUtils;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.JUnitTestGURLs;

import java.io.File;
import java.io.IOException;
import java.util.concurrent.Executor;

/** Unit tests for {@link NtpCustomizationConfigManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpCustomizationConfigManagerUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private HomepageStateListener mListener;
    @Mock private NtpThemeDailyRefreshManager mNtpThemeDailyRefreshManager;
    @Mock private NtpBackgroundDataManager mNtpBackgroundDataManager;
    @Mock private NtpThemeStateProvider mNtpThemeStateProvider;
    @Mock private NtpSyncedThemeManager mNtpSyncedThemeManager;
    @Captor private ArgumentCaptor<Bitmap> mBitmapCaptor;
    @Captor private ArgumentCaptor<BackgroundImageInfo> mBackgroundImageInfoCaptor;
    @Captor private ArgumentCaptor<Callback<Bitmap>> mBitmapCallbackCaptor;

    private static final String FILE_ID_HASH = "fileIdHash";
    private static final String OTHER_FILE_ID_HASH = "otherFileIdHash";
    private static final String TEST_COLLECTION_ID = "collectionId";
    private static final String OTHER_COLLECTION_ID = "otherCollection";

    private Context mContext;
    private NtpCustomizationConfigManager mNtpCustomizationConfigManager;
    private Matrix mPortraitMatrix;
    private Matrix mLandscapeMatrix;
    private Bitmap mBitmap;
    private BackgroundImageInfo mBackgroundImageInfo;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        NtpThemeDailyRefreshManager.setInstanceForTesting(mNtpThemeDailyRefreshManager);
        NtpThemeStateProvider.setInstanceForTesting(mNtpThemeStateProvider);
        NtpSyncedThemeManager.setInstanceForTesting(mNtpSyncedThemeManager);
        ThreadUtils.runOnUiThreadBlocking(
                () -> mNtpCustomizationConfigManager = new NtpCustomizationConfigManager());
        mNtpCustomizationConfigManager.setNtpBackgroundDataManagerForTesting(
                mNtpBackgroundDataManager);

        // Makes mPortraitMatrix and mLandscapeMatrix different in terms of values.
        mPortraitMatrix = new Matrix();
        mLandscapeMatrix = new Matrix();
        mPortraitMatrix.setScale(2f, 2f);
        mLandscapeMatrix.setScale(7f, 5f);

        mBitmap = createBitmap();
        mBackgroundImageInfo =
                new BackgroundImageInfo(mPortraitMatrix, mLandscapeMatrix, null, null);
    }

    @After
    public void tearDown() {
        // Clean up listeners to not affect other tests.
        mNtpCustomizationConfigManager.removeListener(mListener);
        mNtpCustomizationConfigManager.resetForTesting();

        // Removes the newly generated file and cleans up SharedPreference.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        ChromeSharedPreferences.getInstance().removeKey(ChromePreferenceKeys.IS_DSE_GOOGLE);
        NtpCustomizationUtils.maybeDeleteFile(
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        NtpCustomizationUtils.maybeDeleteFile(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        NtpCustomizationConfigManager.setInstanceForTesting(null);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnBackgroundDataChanged_Color() {
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);
        clearInvocations(mListener);

        // 1. Test non-default color.
        int colorInfoId = NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE;
        NtpThemeColorInfo colorInfo = NtpThemeColorUtils.createNtpThemeColorInfo(colorInfoId);
        NtpBackgroundDataColor dataColor =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        colorInfo);

        mNtpCustomizationConfigManager.onBackgroundDataChanged(dataColor);

        // Verify it triggers color change.
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(colorInfo),
                        eq(false),
                        eq(NtpBackgroundType.DEFAULT),
                        eq(NtpBackgroundType.CHROME_COLOR));
        assertEquals(
                NtpBackgroundType.CHROME_COLOR, mNtpCustomizationConfigManager.getBackgroundType());

        clearInvocations(mListener);

        // 2. Test default color.
        NtpThemeColorInfo defaultColorInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        NtpThemeColorInfo.NtpThemeColorId.DEFAULT);
        NtpBackgroundDataColor defaultDataColor =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        defaultColorInfo);

        mNtpCustomizationConfigManager.onBackgroundDataChanged(defaultDataColor);

        // Verify it triggers reset.
        verify(mListener).onBackgroundReset(eq(NtpBackgroundType.CHROME_COLOR));
        assertEquals(NtpBackgroundType.DEFAULT, mNtpCustomizationConfigManager.getBackgroundType());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnUploadedImageSelected_persistsStateAndNotifiesListener() {
        int initialBackgroundType = mNtpCustomizationConfigManager.getBackgroundType();
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);

        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(uploadImageData);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNotNull(
                ChromeSharedPreferences.getInstance()
                        .readString(
                                ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO,
                                /* defaultValue= */ null));
        assertNotNull(
                ChromeSharedPreferences.getInstance()
                        .readString(
                                ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO,
                                /* defaultValue= */ null));
        assertNotNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());

        // Verifies the listener was notified with the correct parameters.
        verify(mListener)
                .onBackgroundImageChanged(
                        mBitmapCaptor.capture(),
                        mBackgroundImageInfoCaptor.capture(),
                        /* fromInitialization= */ eq(false),
                        /* oldType= */ eq(initialBackgroundType),
                        /* newType= */ eq(NtpBackgroundType.IMAGE_FROM_DISK));

        assertEquals(mBitmap, mBitmapCaptor.getValue());
        assertEquals(mPortraitMatrix, mBackgroundImageInfoCaptor.getValue().getPortraitMatrix());
        assertEquals(mLandscapeMatrix, mBackgroundImageInfoCaptor.getValue().getLandscapeMatrix());
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                mNtpCustomizationConfigManager.getBackgroundType());
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        // Verifies that the image file are saved to the disk and matrices are persisted to prefs.
        assertTrue(
                NtpCustomizationUtils.createBackgroundImageFile(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                        .exists());
        assertTrue(uploadImageData.isBitmapSaved());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnUploadedImageSelected_sync() {
        testOnUploadedImageSelectedImpl(/* primaryColor= */ null);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnUploadedImageSelected_fromHistory() {
        testOnUploadedImageSelectedImpl(Color.BLUE);
    }

    private void testOnUploadedImageSelectedImpl(@Nullable @ColorInt Integer primaryColor) {
        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        mBackgroundImageInfo,
                        mBitmap,
                        primaryColor,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(uploadImageData);
        RobolectricUtil.runAllBackgroundAndUi();

        if (primaryColor == null) {
            assertTrue(
                    NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                                    FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                            .exists());
            assertEquals(
                    NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                                    FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                            .getAbsolutePath(),
                    NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
            assertTrue(uploadImageData.isBitmapSaved());
        } else {
            assertEquals(
                    primaryColor,
                    NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
            assertFalse(uploadImageData.isBitmapSaved());
        }
    }

    @Test
    public void testAddListener_skipNotify() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        // Passes non-null matrices to mNtpCustomizationConfigManager.
        mNtpCustomizationConfigManager.notifyBackgroundImageChanged(
                mBitmap,
                mBackgroundImageInfo,
                /* fromInitialization= */ true,
                /* oldType= */ NtpBackgroundType.DEFAULT);

        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ true);

        // Verifies that the listener isn't notified immediately with skipNotify being true.
        verify(mListener, never())
                .onBackgroundImageChanged(
                        any(Bitmap.class),
                        any(BackgroundImageInfo.class),
                        anyBoolean(),
                        anyInt(),
                        anyInt());
    }

    @Test
    public void testAddListener_notifiesImmediatelyWithImage_forImageFromDisk() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        // Passes non-null matrices to mNtpCustomizationConfigManager.
        mNtpCustomizationConfigManager.onBackgroundImageChanged(
                mBitmap, mBackgroundImageInfo, /* oldBackgroundType= */ NtpBackgroundType.DEFAULT);

        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);

        // Verifies that the listener should be called back immediately with
        // fromInitialization=true.
        verify(mListener)
                .onBackgroundImageChanged(
                        eq(mBitmap),
                        eq(mBackgroundImageInfo),
                        /* fromInitialization= */ eq(true),
                        /* oldType= */ eq(NtpBackgroundType.DEFAULT),
                        /* newType= */ eq(NtpBackgroundType.IMAGE_FROM_DISK));
        verify(mListener, never())
                .onBackgroundColorChanged(any(), anyBoolean(), anyInt(), anyInt());
    }

    @Test
    public void testAddListener_notifiesImmediatelyWithDefaultType() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);

        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);

        // Verifies that the listener should be notified immediately.
        verify(mListener).onBackgroundReset(/* oldType= */ eq(NtpBackgroundType.DEFAULT));
        verify(mListener, never())
                .onBackgroundImageChanged(any(), any(), anyBoolean(), anyInt(), anyInt());
    }

    @Test
    public void testAddListener_notifiesImmediatelyWithColorFromHex() {
        // COLOR_FROM_HEX without primary color in SharedPreferences resets to DEFAULT on startup.
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        NtpCustomizationUtils.removeCustomizedPrimaryColorFromSharedPreference();
        clearInvocations(mNtpThemeDailyRefreshManager);
        NtpCustomizationConfigManager invalidManager = createConfigManager();
        assertEquals(NtpBackgroundType.DEFAULT, invalidManager.getBackgroundType());
        verify(mNtpThemeDailyRefreshManager).discardPendingDailyRefresh();
        invalidManager.addListener(mListener, /* skipNotify= */ false);
        verify(mListener, never())
                .onBackgroundColorChanged(any(), anyBoolean(), anyInt(), anyInt());
        verify(mListener).onBackgroundReset(NtpBackgroundType.DEFAULT);
        clearInvocations(mListener);

        @ColorInt int primaryColor = Color.RED;
        @ColorInt int backgroundColor = Color.BLUE;
        NtpThemeColorFromHexInfo colorFromHexInfo =
                new NtpThemeColorFromHexInfo(backgroundColor, primaryColor);
        NtpBackgroundDataCustomizedColor backgroundData =
                new NtpBackgroundDataCustomizedColor(PlatformType.ANDROID, colorFromHexInfo);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);

        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);

        // Verifies that the listener should be called back immediately with
        // fromInitialization=true.
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(colorFromHexInfo),
                        /* fromInitialization= */ eq(true),
                        /* oldType= */ eq(NtpBackgroundType.DEFAULT),
                        /* newType= */ eq(NtpBackgroundType.COLOR_FROM_HEX));
    }

    @Test
    public void testCreate_colorFromHex_restoresLightAndDarkColors() {
        @ColorInt int backgroundColorLight = Color.WHITE;
        @ColorInt int backgroundColorDark = Color.BLACK;
        @ColorInt int primaryColorLight = Color.RED;
        @ColorInt int primaryColorDark = Color.BLUE;
        NtpThemeColorFromHexInfo savedHexInfo =
                new NtpThemeColorFromHexInfo(
                        backgroundColorLight,
                        backgroundColorDark,
                        primaryColorLight,
                        primaryColorDark);
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(savedHexInfo);

        ColorUtils.setInNightModeForTesting(true);
        NtpCustomizationConfigManager manager = createConfigManager();
        manager.addListener(mListener, /* skipNotify= */ false);

        assertEquals(savedHexInfo, manager.getNtpThemeColorInfo());
        assertEquals(backgroundColorDark, manager.getBackgroundColor(mContext));
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(savedHexInfo),
                        /* fromInitialization= */ eq(true),
                        /* oldType= */ eq(NtpBackgroundType.DEFAULT),
                        /* newType= */ eq(NtpBackgroundType.COLOR_FROM_HEX));

        ColorUtils.setInNightModeForTesting(false);
        assertEquals(backgroundColorLight, manager.getBackgroundColor(mContext));
    }

    @Test
    public void testCreate_colorFromHex_unsetBackgroundTracksLightAndDarkDefaults() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);

        NtpCustomizationConfigManager manager = createConfigManager();

        NtpThemeColorFromHexInfo hexInfo =
                (NtpThemeColorFromHexInfo) manager.getNtpThemeColorInfo();
        assertNotNull(hexInfo);
        assertNull(hexInfo.backgroundColorLight);
        assertNull(hexInfo.backgroundColorDark);

        Configuration darkConfig = new Configuration(mContext.getResources().getConfiguration());
        darkConfig.uiMode =
                (darkConfig.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                        | Configuration.UI_MODE_NIGHT_YES;
        Context darkContext =
                new ContextThemeWrapper(
                        mContext.createConfigurationContext(darkConfig),
                        R.style.Theme_BrowserUI_DayNight);
        @ColorInt int lightDefault = NtpThemeColorUtils.getDefaultBackgroundColor(mContext);
        @ColorInt int darkDefault = NtpThemeColorUtils.getDefaultBackgroundColor(darkContext);
        assertNotEquals(lightDefault, darkDefault);

        assertEquals(lightDefault, manager.getBackgroundColor(mContext));
        assertEquals(darkDefault, manager.getBackgroundColor(darkContext));
    }

    @Test
    public void testRemoveListener_stopsReceivingUpdates_onBackgroundChanged() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        mNtpCustomizationConfigManager.removeListener(mListener);

        // Triggers a change that would normally notify the listener.
        clearInvocations(mListener);
        mNtpCustomizationConfigManager.onBackgroundImageChanged(
                mBitmap, mBackgroundImageInfo, NtpBackgroundType.IMAGE_FROM_DISK);

        // Verifies the listener is removed.
        verify(mListener, never())
                .onBackgroundImageChanged(any(), any(), anyBoolean(), anyInt(), anyInt());
    }

    @Test
    public void testRemoveListener_stopsReceivingUpdates_onBackgroundReset() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        mNtpCustomizationConfigManager.removeListener(mListener);

        // Triggers a change that would normally notify the listener.
        clearInvocations(mListener);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(/* backgroundData= */ null);

        // Verifies the listener is removed.
        verify(mListener, never()).onBackgroundReset(anyInt());
    }

    @Test
    public void testAddAndRemoveMvtVisibilityListener() {
        // Verifies the listener added is notified when the visibility if changed.
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        mNtpCustomizationConfigManager.setPrefIsMvtToggleOn(/* isMvtToggleOn= */ true);
        verify(mListener).onMvtToggleChanged();

        // Removes listener and verifies it's not called.
        clearInvocations(mListener);
        mNtpCustomizationConfigManager.removeListener(mListener);
        mNtpCustomizationConfigManager.setPrefIsMvtToggleOn(/* isMvtToggleOn= */ true);
        mNtpCustomizationConfigManager.setPrefIsMvtToggleOn(/* isMvtToggleOn= */ false);
        verify(mListener, never()).onMvtToggleChanged();
    }

    @Test
    public void testSetAndGetPrefMvtVisibility() {
        // Verifies setPrefIsMvtVisible() sets the ChromeSharedPreferences properly and
        // getPrefIsMvtVisible() gets the right value.
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        mNtpCustomizationConfigManager.setPrefIsMvtToggleOn(/* isMvtToggleOn= */ false);
        assertFalse(
                ChromeSharedPreferences.getInstance()
                        .readBoolean(
                                ChromePreferenceKeys.IS_MVT_VISIBLE, /* defaultValue= */ true));
        assertFalse(mNtpCustomizationConfigManager.getPrefIsMvtToggleOn());
        verify(mListener).onMvtToggleChanged();

        clearInvocations(mListener);
        mNtpCustomizationConfigManager.setPrefIsMvtToggleOn(/* isMvtToggleOn= */ true);
        assertTrue(
                ChromeSharedPreferences.getInstance()
                        .readBoolean(
                                ChromePreferenceKeys.IS_MVT_VISIBLE, /* defaultValue= */ true));
        assertTrue(mNtpCustomizationConfigManager.getPrefIsMvtToggleOn());
        verify(mListener).onMvtToggleChanged();
    }

    @Test
    public void testDefaultPrefMvtVisibility() {
        // Verifies the default value is true.
        assertTrue(mNtpCustomizationConfigManager.getPrefIsMvtToggleOn());
    }

    @Test
    public void testOnBackgroundColorChanged() {
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        clearInvocations(mListener);

        int colorInfoId = NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE;
        NtpThemeColorInfo colorInfo = NtpThemeColorUtils.createNtpThemeColorInfo(colorInfoId);
        NtpBackgroundDataColor backgroundDataColor =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        colorInfo);

        @ColorInt
        int backgroundColor =
                NtpThemeColorUtils.getBackgroundColorFromNtpBackgroundData(
                        mContext, backgroundDataColor);
        @ColorInt
        int defaultColor = ChromeSemanticColorUtils.getHomeSurfaceBackgroundColor(mContext);

        assertEquals(defaultColor, NtpThemeColorUtils.getDefaultBackgroundColor(mContext));
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);

        // Test case for choosing a new customized color.
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundDataColor);
        assertEquals(backgroundColor, mNtpCustomizationConfigManager.getBackgroundColor(mContext));
        assertEquals(colorInfoId, NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(colorInfo),
                        eq(false),
                        eq(NtpBackgroundType.DEFAULT),
                        eq(NtpBackgroundType.CHROME_COLOR));

        clearInvocations(mListener);

        // Test case for resetting to the default color.
        mNtpCustomizationConfigManager.onBackgroundDataChanged(/* backgroundData= */ null);
        assertEquals(defaultColor, mNtpCustomizationConfigManager.getBackgroundColor(mContext));
        assertNull(mNtpCustomizationConfigManager.getNtpThemeColorInfo());

        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        assertFalse(prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR));
        assertFalse(prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID));
        assertFalse(prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE));
        assertFalse(
                prefsManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED));

        verify(mListener).onBackgroundReset(eq(NtpBackgroundType.CHROME_COLOR));
    }

    @Test
    public void testOnBackgroundColorChanged_colorFromHexString() {
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        clearInvocations(mListener);

        @ColorInt int backgroundColor = Color.RED;
        @ColorInt int primaryColor = Color.BLUE;

        NtpThemeColorFromHexInfo colorFromHexInfo =
                new NtpThemeColorFromHexInfo(backgroundColor, primaryColor);
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);

        // Test case for choosing a new customized color.
        NtpBackgroundDataCustomizedColor backgroundData =
                new NtpBackgroundDataCustomizedColor(PlatformType.ANDROID, colorFromHexInfo);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        assertEquals(
                Integer.valueOf(backgroundColor),
                NtpCustomizationUtils.getBackgroundColorFromSharedPreference());
        assertEquals(
                Integer.valueOf(primaryColor),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(colorFromHexInfo),
                        eq(false),
                        eq(NtpBackgroundType.DEFAULT),
                        eq(NtpBackgroundType.COLOR_FROM_HEX));
    }

    @Test
    public void testOnBackgroundColorChanged_dailyRefresh() {
        int colorInfoId = NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE;
        NtpThemeColorInfo colorInfo = NtpThemeColorUtils.createNtpThemeColorInfo(colorInfoId);
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);

        // Test case for daily refresh isn't enabled.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        assertFalse(
                NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());

        NtpBackgroundDataColor backgroundData =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        colorInfo);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        assertEquals(colorInfoId, NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        assertFalse(prefsManager.contains(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));

        // Test case for daily refresh enabled.
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(true);
        NtpBackgroundDataColor backgroundData2 =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ true,
                        colorInfo);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData2);
        assertEquals(colorInfoId, NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
        assertTrue(prefsManager.contains(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
        assertNotEquals(0, NtpCustomizationUtils.getDailyRefreshTimestampToSharedPreference());
    }

    private void testOnBackgroundReset_fromUploadImageImpl(boolean deleteImageFile) {
        if (deleteImageFile) {
            // Re-initialize to pick up enabled features.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> mNtpCustomizationConfigManager = new NtpCustomizationConfigManager());
            mNtpCustomizationConfigManager.setNtpBackgroundDataManagerForTesting(
                    mNtpBackgroundDataManager);
        }
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);

        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(uploadImageData);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                mNtpCustomizationConfigManager.getBackgroundType());

        File imageFile =
                NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                        FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertTrue(imageFile.exists());

        // Test case for resetting to the default color.
        mNtpCustomizationConfigManager.onBackgroundDataChanged(/* backgroundData= */ null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(NtpBackgroundType.DEFAULT, mNtpCustomizationConfigManager.getBackgroundType());
        assertNull(mNtpCustomizationConfigManager.getBackgroundImageInfoForTesting());
        assertNull(mNtpCustomizationConfigManager.getOriginalBitmapForTesting());
        if (deleteImageFile) {
            assertFalse(imageFile.exists());

        } else {
            assertTrue(imageFile.exists());
        }

        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        assertFalse(prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE));

        verify(mListener).onBackgroundReset(eq(NtpBackgroundType.IMAGE_FROM_DISK));
    }

    @Test
    public void testOnBackgroundReset_fromUploadImage() {
        testOnBackgroundReset_fromUploadImageImpl(/* deleteImageFile= */ true);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnBackgroundReset_fromUploadImage_syncEnabled() {
        testOnBackgroundReset_fromUploadImageImpl(/* deleteImageFile= */ false);
    }

    @Test
    public void testOnBackgroundImageLoadedFromDisk_fallback() {
        testOnBackgroundImageLoadedFromDiskImpl(
                /* bitmap= */ null, /* imageInfo= */ null, NtpBackgroundType.DEFAULT);
    }

    @Test
    public void testOnBackgroundImageLoadedFromDisk() {
        BackgroundImageInfo imageInfo = mock(BackgroundImageInfo.class);
        testOnBackgroundImageLoadedFromDiskImpl(
                createBitmap(), imageInfo, NtpBackgroundType.IMAGE_FROM_DISK);
    }

    @Test
    public void testOnThemeCollectionImageSelected() {
        int initialBackgroundType = mNtpCustomizationConfigManager.getBackgroundType();
        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection backgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);

        // Verifies the listener was notified with the correct parameters.
        verify(mListener)
                .onBackgroundImageChanged(
                        mBitmapCaptor.capture(),
                        mBackgroundImageInfoCaptor.capture(),
                        /* fromInitialization= */ eq(false),
                        /* oldType= */ eq(initialBackgroundType),
                        /* newType= */ eq(NtpBackgroundType.THEME_COLLECTION));

        assertEquals(mBitmap, mBitmapCaptor.getValue());
        assertEquals(
                mBackgroundImageInfo.getPortraitMatrix(),
                mBackgroundImageInfoCaptor.getValue().getPortraitMatrix());
        assertEquals(
                mBackgroundImageInfo.getLandscapeMatrix(),
                mBackgroundImageInfoCaptor.getValue().getLandscapeMatrix());
        assertEquals(
                NtpBackgroundType.THEME_COLLECTION,
                mNtpCustomizationConfigManager.getBackgroundType());
        assertEquals(
                NtpBackgroundType.THEME_COLLECTION,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        assertEquals(
                customBackgroundInfo, mNtpCustomizationConfigManager.getCustomBackgroundInfo());
    }

    @Test
    public void testOnThemeCollectionImageSelected_dailyRefresh() {
        // Test case for daily refresh isn't enabled.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection backgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        assertFalse(prefsManager.contains(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
        verify(mNtpSyncedThemeManager, never()).maybeFetchNextThemeCollectionImage();

        // Test case for daily refresh enabled.
        clearInvocations(mNtpSyncedThemeManager);
        customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true);
        backgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        assertTrue(prefsManager.contains(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
        assertNotEquals(0, NtpCustomizationUtils.getDailyRefreshTimestampToSharedPreference());
        // Native reads the collection from prefs, so commit must happen before pre-fetching.
        InOrder inOrder = inOrder(mNtpSyncedThemeManager);
        inOrder.verify(mNtpSyncedThemeManager).onThemeCommitted(backgroundData);
        inOrder.verify(mNtpSyncedThemeManager).maybeFetchNextThemeCollectionImage();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnThemeCollectionImageSelected_sync() {
        testOnThemeCollectionImageSelectedImpl(/* primaryColor= */ null);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnThemeCollectionImageSelected_fromHistory() {
        testOnThemeCollectionImageSelectedImpl(Color.RED);
    }

    private void testOnThemeCollectionImageSelectedImpl(@Nullable @ColorInt Integer primaryColor) {
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection backgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        mBackgroundImageInfo,
                        mBitmap,
                        primaryColor,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        RobolectricUtil.runAllBackgroundAndUi();

        if (primaryColor == null) {
            verify(mNtpBackgroundDataManager, never())
                    .saveUserSelectedBackgroundTypeToSharedPreference(any());
            assertTrue(
                    NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                                    FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                            .exists());
            assertEquals(
                    NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                                    FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                            .getAbsolutePath(),
                    NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
            assertNotNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
            assertTrue(backgroundData.isBitmapSaved());
            // The color extracted from the bitmap must also be kept on the data object, since that
            // is what the outbound sync payload is built from.
            assertEquals(
                    NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference(),
                    backgroundData.getPrimaryColor());
        } else {
            assertEquals(
                    primaryColor,
                    NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
            assertTrue(
                    NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                                    FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                            .exists());
            assertTrue(backgroundData.isBitmapSaved());
            // An entry that already carries a color keeps it.
            assertEquals(primaryColor, backgroundData.getPrimaryColor());
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnThemeCollectionImageSelected_isBitmapSavedTrue() {
        testOnThemeCollectionImageSelected_isBitmapSavedImpl(
                /* isBitmapSaved= */ true, /* expectedSaved= */ false);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnThemeCollectionImageSelected_isBitmapSavedFalse_fromHistory() {
        testOnThemeCollectionImageSelected_isBitmapSavedImpl(
                /* isBitmapSaved= */ false, /* expectedSaved= */ true);
    }

    private void testOnThemeCollectionImageSelected_isBitmapSavedImpl(
            boolean isBitmapSaved, boolean expectedSaved) {
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection backgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        mBackgroundImageInfo,
                        mBitmap,
                        Color.RED,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        File expectedSavedFile =
                NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                        FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        if (expectedSavedFile.exists()) {
            expectedSavedFile.delete();
        }
        assertFalse(expectedSavedFile.exists());

        backgroundData.setIsBitmapSaved(isBitmapSaved);

        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(expectedSaved, expectedSavedFile.exists());
        assertTrue(backgroundData.isBitmapSaved());
    }

    @Test
    public void testAddListener_notifiesImmediatelyWithThemeCollection() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.THEME_COLLECTION);
        // Passes non-null matrices to mNtpCustomizationConfigManager.
        mNtpCustomizationConfigManager.onBackgroundImageChanged(
                mBitmap, mBackgroundImageInfo, NtpBackgroundType.DEFAULT);

        mNtpCustomizationConfigManager.addListener(mListener, /* skipNotify= */ false);

        // Verifies that the listener should be called back immediately with
        // fromInitialization=true.
        verify(mListener)
                .onBackgroundImageChanged(
                        eq(mBitmap),
                        eq(mBackgroundImageInfo),
                        /* fromInitialization= */ eq(true),
                        /* oldType= */ eq(NtpBackgroundType.DEFAULT),
                        /* newType= */ eq(NtpBackgroundType.THEME_COLLECTION));
        verify(mListener, never())
                .onBackgroundColorChanged(any(), anyBoolean(), anyInt(), anyInt());
    }

    @Test
    public void testGetCustomBackgroundInfo() {
        mNtpCustomizationConfigManager.setCustomBackgroundInfoForTesting(null);
        assertNull(mNtpCustomizationConfigManager.getCustomBackgroundInfo());

        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection backgroundData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mNtpCustomizationConfigManager.onBackgroundDataChanged(backgroundData);
        assertEquals(
                customBackgroundInfo, mNtpCustomizationConfigManager.getCustomBackgroundInfo());
    }

    @Test
    public void testInitialization_withThemeCollection() {
        // 1. Set up shared preferences to indicate a theme collection background.
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.THEME_COLLECTION);
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.NTP_URL,
                        /* collectionId= */ "test",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);

        // 2. Mock NtpThemeDailyRefreshManager behavior.
        when(mNtpThemeDailyRefreshManager.getNtpBackgroundImageInfoForThemeCollection())
                .thenReturn(mBackgroundImageInfo);
        when(mNtpThemeDailyRefreshManager.getNtpCustomBackgroundInfoForThemeCollection())
                .thenReturn(customBackgroundInfo);
        when(mNtpThemeDailyRefreshManager.getNtpBackgroundImageFileIdHashForThemeCollection(
                        customBackgroundInfo))
                .thenReturn(FILE_ID_HASH);

        // 3. Create a new instance, which will trigger the constructor logic.
        NtpCustomizationConfigManager configManager =
                ThreadUtils.runOnUiThreadBlocking(NtpCustomizationConfigManager::new);

        // 4. Verify that the manager tried to read the background image.
        verify(mNtpThemeDailyRefreshManager)
                .readNtpBackgroundImageForThemeCollection(
                        mBitmapCallbackCaptor.capture(),
                        any(Executor.class),
                        eq(ProfileManager.DEFAULT_PROFILE_BASE_NAME));

        // 5. Add a listener and simulate the bitmap becoming available.
        configManager.addListener(mListener, /* skipNotify= */ true);
        mBitmapCallbackCaptor.getValue().onResult(mBitmap);
        RobolectricUtil.runAllBackgroundAndUi();

        // 6. Verify listener is notified with correct data from initialization.
        verify(mListener)
                .onBackgroundImageChanged(
                        eq(mBitmap),
                        eq(mBackgroundImageInfo),
                        /* fromInitialization= */ eq(true),
                        /* oldType= */ eq(NtpBackgroundType.DEFAULT),
                        /* newType= */ eq(NtpBackgroundType.THEME_COLLECTION));

        // 7. Verify internal state is correct.
        assertEquals(NtpBackgroundType.THEME_COLLECTION, configManager.getBackgroundType());
        assertEquals(customBackgroundInfo, configManager.getCustomBackgroundInfo());
        assertEquals(
                FILE_ID_HASH,
                ((NtpBackgroundDataThemeCollection) configManager.getNtpBackgroundData())
                        .getFileIdHash());
    }

    @Test
    public void testInitialization_withThemeCollection_noCustomBackgroundInfo() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.THEME_COLLECTION);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);
        // mNtpThemeDailyRefreshManager returns a null CustomBackgroundInfo by default, e.g., when
        // the persisted info is missing or invalid.

        NtpCustomizationConfigManager configManager =
                ThreadUtils.runOnUiThreadBlocking(NtpCustomizationConfigManager::new);

        // Verify that it falls back to the default background instead of crashing.
        assertEquals(NtpBackgroundType.DEFAULT, configManager.getBackgroundType());
        assertNull(configManager.getNtpBackgroundData());
        assertNull(configManager.getCustomBackgroundInfo());
        verify(mNtpThemeDailyRefreshManager, never())
                .readNtpBackgroundImageForThemeCollection(any(), any(), any());
        assertPrefsRemoved(NTP_CUSTOMIZATION_BACKGROUND_TYPE, NTP_CUSTOMIZATION_PRIMARY_COLOR);
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        verify(mNtpThemeStateProvider, never()).notifyCustomBackgroundChanged();
    }

    private void testOnBackgroundImageLoadedFromDiskImpl(
            @Nullable Bitmap bitmap,
            @Nullable BackgroundImageInfo imageInfo,
            @NtpBackgroundType int expectedImageType) {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                mNtpCustomizationConfigManager.getBackgroundType());
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.IMAGE_FROM_DISK);
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());

        mNtpCustomizationConfigManager.onBackgroundImageLoadedFromDisk(bitmap, imageInfo);
        assertEquals(expectedImageType, mNtpCustomizationConfigManager.getBackgroundType());
        assertEquals(
                expectedImageType,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        assertEquals(imageInfo, mNtpCustomizationConfigManager.getBackgroundImageInfoForTesting());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testInitialize_imageFromDisk() throws IOException {
        testInitialize_imageFromDiskImpl(/* isSyncEnabled= */ false);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testInitialize_syncEnabled_imageFromDisk() throws IOException {
        testInitialize_imageFromDiskImpl(/* isSyncEnabled= */ true);
    }

    private void testInitialize_imageFromDiskImpl(boolean isSyncEnabled) throws IOException {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NtpBackgroundType.IMAGE_FROM_DISK);

        if (isSyncEnabled) {
            File customImageFile =
                    NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                            FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
            NtpCustomizationUtils.saveBitmapImageToFile(
                    mBitmap, customImageFile, /* useJpeg= */ false);
            NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                    customImageFile.getAbsolutePath());
        } else {
            File defaultImageFile =
                    NtpCustomizationUtils.createBackgroundImageFile(
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME);
            NtpCustomizationUtils.saveBitmapImageToFile(
                    mBitmap, defaultImageFile, /* useJpeg= */ false);
        }

        NtpBackgroundDataUploadImage imageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        isSyncEnabled ? FILE_ID_HASH : null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpCustomizationUtils.saveBackgroundInfo(imageData, mBitmap, mBackgroundImageInfo);
        assertTrue(imageData.isBitmapSaved());

        NtpCustomizationConfigManager manager =
                ThreadUtils.runOnUiThreadBlocking(NtpCustomizationConfigManager::new);
        manager.setNtpBackgroundDataManagerForTesting(mNtpBackgroundDataManager);

        manager.addListener(mListener, /* skipNotify= */ false);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async read operation.

        verify(mListener)
                .onBackgroundImageChanged(
                        mBitmapCaptor.capture(),
                        any(),
                        /* fromInitialization= */ eq(true),
                        anyInt(),
                        anyInt());

        assertTrue(mBitmap.sameAs(mBitmapCaptor.getValue()));
    }

    private Bitmap createBitmap() {
        return Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedThemeCollectionImageChanged() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info = createTestCustomBackgroundInfo();
        NtpBackgroundDataThemeCollection themeCollectionData = createTestThemeCollectionData(info);

        // A synced Chrome color is pending when the synced theme collection arrives.
        manager.onSyncedChromeColorChanged(createTestColorData());
        assertTrue(
                ChromeSharedPreferences.getInstance()
                        .contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID));

        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                NtpBackgroundType.THEME_COLLECTION,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        assertEquals(info, NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
        assertEquals(themeCollectionData, manager.getSyncedNtpBackgroundData());
        assertFalse(
                ChromeSharedPreferences.getInstance()
                        .contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testMaybeSaveUserSelectedBackgroundTypeToSharedPreference() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info = createTestCustomBackgroundInfo();
        NtpBackgroundDataThemeCollection themeCollectionData = createTestThemeCollectionData(info);
        manager.setNtpBackgroundDataForTesting(themeCollectionData);

        manager.maybeSaveUserSelectedBackgroundTypeToSharedPreference();

        verify(mNtpBackgroundDataManager)
                .saveUserSelectedBackgroundTypeToSharedPreference(themeCollectionData);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testMaybeApplyBackgroundUpdateFromDeviceSync_withThemeMismatch() {
        testMaybeApplyBackgroundUpdateFromDeviceSyncImpl(/* isDailyRefreshEnabled= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void
            testMaybeApplyBackgroundUpdateFromDeviceSync_dailyRefreshThemeCollection_fetchesNextImage() {
        testMaybeApplyBackgroundUpdateFromDeviceSyncImpl(/* isDailyRefreshEnabled= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedThemeCollectionImageChanged_dailyRefresh_setsTimestamp() {
        testOnSyncedThemeCollectionTimestampImpl(/* isDailyRefreshEnabled= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedThemeCollectionImageChanged_staticCollection_doesNotSetTimestamp() {
        testOnSyncedThemeCollectionTimestampImpl(/* isDailyRefreshEnabled= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedChromeColorChanged_dailyRefresh_setsTimestamp() {
        testOnSyncedChromeColorTimestampImpl(/* isDailyRefreshEnabled= */ true);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedChromeColorChanged_staticColor_doesNotSetTimestamp() {
        testOnSyncedChromeColorTimestampImpl(/* isDailyRefreshEnabled= */ false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testMaybeApplyBackgroundUpdateFromDeviceSync_withoutMismatch() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();

        // No synced data has been received.
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        verify(mNtpBackgroundDataManager, never())
                .saveUserSelectedBackgroundTypeToSharedPreference(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testMaybeApplyBackgroundUpdateFromDeviceSync_colorOnlyChange_reapplies() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info = createTestCustomBackgroundInfo();
        manager.onBackgroundDataChanged(createTestThemeCollectionDataWithColor(info, Color.RED));
        RobolectricUtil.runAllBackgroundAndUi();

        // Sync delivers the same image with a different primary color.
        NtpBackgroundDataThemeCollection syncedData =
                createTestThemeCollectionDataWithColor(info, Color.BLUE);
        manager.onSyncedThemeCollectionImageChanged(syncedData);
        RobolectricUtil.runAllBackgroundAndUi();

        manager.maybeApplyBackgroundUpdateFromDeviceSync();

        // equals() ignores the color, but the color change must still be applied.
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        verify(mNtpBackgroundDataManager)
                .saveUserSelectedBackgroundTypeToSharedPreference(syncedData);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedThemeCollectionImageChanged_replacesOldPendingSync_cleansUpOldImage() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info1 = createTestCustomBackgroundInfo();
        NtpBackgroundDataThemeCollection themeData1 = createTestThemeCollectionData(info1);

        CustomBackgroundInfo info2 =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_2,
                        OTHER_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection themeData2 =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        info2,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        OTHER_FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        manager.onSyncedThemeCollectionImageChanged(themeData1);
        RobolectricUtil.runAllBackgroundAndUi();

        // Second sync arrives before first sync was applied.
        manager.onSyncedThemeCollectionImageChanged(themeData2);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify old pending sync image was cleaned up.
        verifyImageFileCleanupRequested(themeData1);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_withPendingSync_clearsPendingSyncAndCleansUp() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info = createTestCustomBackgroundInfo();
        NtpBackgroundDataThemeCollection themeCollectionData = createTestThemeCollectionData(info);

        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(themeCollectionData, manager.getSyncedNtpBackgroundData());

        // User manually changes background (e.g. to a color or upload image).
        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        manager.onBackgroundDataChanged(uploadImageData);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify pending sync was cleared and its unused image cleaned up.
        assertNull(manager.getSyncedNtpBackgroundData());
        verifyImageFileCleanupRequested(themeCollectionData);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_selectingTheSyncedTheme_keepsImageAndDoesNotReapply() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info = createTestCustomBackgroundInfo();
        NtpBackgroundDataThemeCollection themeCollectionData = createTestThemeCollectionData(info);

        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(themeCollectionData, manager.getSyncedNtpBackgroundData());

        // The user applies the very theme sync just delivered. Its primary color has meanwhile
        // been extracted from the bitmap, which no longer makes it a different theme.
        NtpBackgroundDataThemeCollection sameThemeWithColor =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        info,
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ Color.BLUE,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        manager.onBackgroundDataChanged(sameThemeWithColor);
        RobolectricUtil.runAllBackgroundAndUi();

        // The image is the one being applied, so it must not be cleaned up, and the pending sync
        // state must be dropped so the theme is not applied a second time.
        verify(mNtpBackgroundDataManager, never()).maybeDeleteUnusedImageFiles(any());
        assertNull(manager.getSyncedNtpBackgroundData());

        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void
            testOnBackgroundDataChanged_otherImageOfPendingDailyCollection_cleansUpPendingImage() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        NtpBackgroundDataThemeCollection pendingDailyData =
                createTestThemeCollectionData(
                        new CustomBackgroundInfo(
                                JUnitTestGURLs.URL_1,
                                TEST_COLLECTION_ID,
                                /* isUploadedImage= */ false,
                                /* isDailyRefreshEnabled= */ true));
        manager.onSyncedThemeCollectionImageChanged(pendingDailyData);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(pendingDailyData, manager.getSyncedNtpBackgroundData());

        // Selecting the same daily refresh collection locally picks another image, so the pending
        // image is cleaned up.
        manager.onBackgroundDataChanged(
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        new CustomBackgroundInfo(
                                JUnitTestGURLs.URL_2,
                                TEST_COLLECTION_ID,
                                /* isUploadedImage= */ false,
                                /* isDailyRefreshEnabled= */ true),
                        mBackgroundImageInfo,
                        mBitmap,
                        /* primaryColor= */ null,
                        OTHER_FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(manager.getSyncedNtpBackgroundData());
        verifyImageFileCleanupRequested(pendingDailyData);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedChromeColorChanged() throws IOException {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        NtpBackgroundDataColor colorData = createTestColorData();
        NtpBackgroundDataThemeCollection themeCollectionData =
                createTestThemeCollectionData(createTestCustomBackgroundInfo());

        // A synced theme collection is pending when the synced Chrome color arrives.
        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        File imageFile = setupCustomizedImageState();

        manager.onSyncedChromeColorChanged(colorData);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                NtpBackgroundType.CHROME_COLOR,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        assertEquals(colorData, manager.getSyncedNtpBackgroundData());
        assertCustomizedImageMetadataCleared(imageFile);
        verifyImageFileCleanupRequested(themeCollectionData);

        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mListener)
                .onBackgroundColorChanged(
                        eq(colorData.getNtpThemeColorInfo()),
                        eq(false),
                        eq(NtpBackgroundType.DEFAULT),
                        eq(NtpBackgroundType.CHROME_COLOR));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedDefaultThemeReset() throws IOException {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestColorData());
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mListener);
        assertTrue(hasPref(NTP_CUSTOMIZATION_THEME_COLOR_ID));

        // A synced theme collection is pending when the synced default theme reset arrives.
        NtpBackgroundDataThemeCollection themeCollectionData =
                createTestThemeCollectionData(createTestCustomBackgroundInfo());
        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        // The active Chrome color data is cleared when the synced theme is persisted.
        assertPrefsRemoved(NTP_CUSTOMIZATION_THEME_COLOR_ID);
        File imageFile = setupCustomizedImageState();

        manager.onSyncedDefaultThemeReset();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                NtpBackgroundType.DEFAULT,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        assertNull(manager.getSyncedNtpBackgroundData());
        assertCustomizedImageMetadataCleared(imageFile);
        assertNull(NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        verifyImageFileCleanupRequested(themeCollectionData);
        // The active in-memory state isn't changed until the synced reset is applied.
        assertEquals(NtpBackgroundType.CHROME_COLOR, manager.getBackgroundType());

        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mListener).onBackgroundReset(eq(NtpBackgroundType.CHROME_COLOR));
        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedCustomizedColorChanged() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        NtpBackgroundDataCustomizedColor customizedColorData = createTestHexColorData();

        manager.onSyncedCustomizedColorChanged(customizedColorData);

        assertPersistedBackgroundType(NtpBackgroundType.COLOR_FROM_HEX);
        assertHexColorDataPersisted();
        assertEquals(customizedColorData, manager.getSyncedNtpBackgroundData());
        // The active in-memory state isn't changed until the synced theme is applied.
        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());

        manager.maybeApplyBackgroundUpdateFromDeviceSync();

        assertEquals(customizedColorData, manager.getNtpBackgroundData());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        // A theme that came from sync isn't written back to native.
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedCustomizedColorChanged_sameColor_isIgnored() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestHexColorData());

        manager.onSyncedCustomizedColorChanged(createTestHexColorData());

        assertNull(manager.getSyncedNtpBackgroundData());
        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedChromeColorChanged_clearsActiveHexColorData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestHexColorData());
        assertHexColorDataPersisted();

        manager.onSyncedChromeColorChanged(createTestColorData());

        assertHexColorDataCleared();
        assertPersistedBackgroundType(NtpBackgroundType.CHROME_COLOR);
        // The active in-memory state isn't changed until the synced theme is applied.
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedThemeCollectionImageChanged_sameTheme_isIgnored() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info = createTestCustomBackgroundInfo();
        NtpBackgroundDataThemeCollection themeCollectionData =
                createTestThemeCollectionDataWithColor(info, Color.RED);
        manager.onBackgroundDataChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        String filePath = NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference();
        assertNotNull(filePath);
        clearInvocations(mNtpThemeDailyRefreshManager);

        manager.onSyncedThemeCollectionImageChanged(
                createTestThemeCollectionDataWithColor(info, Color.RED));
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(manager.getSyncedNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.THEME_COLLECTION);
        assertEquals(
                filePath, NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        verify(mNtpBackgroundDataManager, never()).maybeDeleteUnusedImageFiles(any());
        verify(mNtpThemeDailyRefreshManager, never()).discardPendingDailyRefresh();

        // A synced reset to default clears SharedPreferences while the in-memory background is
        // still THEME_COLLECTION. The same theme synced again in that window is staged normally.
        manager.onSyncedDefaultThemeReset();
        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(themeCollectionData, manager.getSyncedNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.THEME_COLLECTION);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedDefaultThemeReset_alreadyDefault_isIgnored() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        // A sentinel which the SharedPreferences wipe of a real reset would remove.
        ChromeSharedPreferences.getInstance().writeInt(NTP_CUSTOMIZATION_BACKGROUND_COLOR, 1);

        manager.onSyncedDefaultThemeReset();

        assertNull(manager.getSyncedNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        assertTrue(
                ChromeSharedPreferences.getInstance().contains(NTP_CUSTOMIZATION_BACKGROUND_COLOR));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedChromeColorChanged_beforeNtpShown_recreatesActivityWhenNtpShown() {
        // A Chrome color is persisted and loaded during initialization, before any NTP is shown.
        // The Activity's dynamic colors were computed from SharedPreferences.
        NtpCustomizationConfigManager manager = createConfigManagerWithChromeColor();
        NtpBackgroundDataColor greenColorData =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        NtpThemeColorUtils.createNtpThemeColorInfo(
                                NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_GREEN));

        // The synced color replaces SharedPreferences while keeping the active in-memory color.
        manager.onSyncedChromeColorChanged(greenColorData);

        assertEquals(createTestColorData(), manager.getNtpBackgroundData());
        assertEquals(greenColorData, manager.getSyncedNtpBackgroundData());
        assertEquals(
                NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_GREEN,
                NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());

        // Showing the NTP applies the staged synced theme and recreates the Activity so its
        // dynamic colors follow.
        manager.addListener(mListener, /* skipNotify= */ false);
        manager.maybeApplyBackgroundUpdateFromDeviceSync();

        assertEquals(greenColorData, manager.getNtpBackgroundData());
        assertNull(manager.getSyncedNtpBackgroundData());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();

        // Showing the NTP again doesn't recreate the Activity again.
        clearInvocations(mNtpThemeStateProvider);
        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedChromeColorChanged_sameColorBeforeNtpShown_isIgnored() {
        // The persisted Chrome color is replayed on startup before any NTP is shown. It matches
        // SharedPreferences, so nothing is replaced and the Activity isn't recreated.
        NtpCustomizationConfigManager manager = createConfigManagerWithChromeColor();

        manager.onSyncedChromeColorChanged(createTestColorData());

        assertEquals(createTestColorData(), manager.getNtpBackgroundData());
        assertNull(manager.getSyncedNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.CHROME_COLOR);
        assertEquals(
                NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE,
                NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());

        manager.addListener(mListener, /* skipNotify= */ false);
        manager.maybeApplyBackgroundUpdateFromDeviceSync();

        assertEquals(createTestColorData(), manager.getNtpBackgroundData());
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnSyncedDefaultThemeReset_beforeNtpShown_recreatesActivityWhenNtpShown() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(
                createTestHexColorData().getNtpThemeColorFromHexInfo());
        NtpCustomizationConfigManager manager = createConfigManager();

        manager.onSyncedDefaultThemeReset();

        assertEquals(createTestHexColorData(), manager.getNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);

        // Showing the NTP applies the synced reset and recreates the Activity.
        manager.addListener(mListener, /* skipNotify= */ false);
        manager.maybeApplyBackgroundUpdateFromDeviceSync();

        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertNull(manager.getNtpBackgroundData());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testSyncedBackground_discardsPendingDailyRefresh() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();

        manager.onSyncedChromeColorChanged(createTestColorData());
        verify(mNtpThemeDailyRefreshManager).discardPendingDailyRefresh();
        clearInvocations(mNtpThemeDailyRefreshManager);

        manager.onSyncedThemeCollectionImageChanged(
                createTestThemeCollectionData(createTestCustomBackgroundInfo()));
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mNtpThemeDailyRefreshManager).discardPendingDailyRefresh();
        clearInvocations(mNtpThemeDailyRefreshManager);

        manager.onSyncedDefaultThemeReset();
        verify(mNtpThemeDailyRefreshManager).discardPendingDailyRefresh();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_discardsPendingDailyRefresh() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        clearInvocations(mNtpThemeDailyRefreshManager);

        // A local selection replaces the persisted background, so a daily refresh computed from
        // the previous background must not be saved over it.
        manager.onBackgroundDataChanged(createTestColorData());
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mNtpThemeDailyRefreshManager).discardPendingDailyRefresh();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testThemeCollectionToUploadImage_clearsThemeCollectionAndDailyRefreshData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(
                createTestThemeCollectionData(createTestCustomBackgroundInfo()));
        RobolectricUtil.runAllBackgroundAndUi();
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeString(NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH, "info");
        prefs.writeString(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH, "portrait");
        prefs.writeLong(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP, 100L);

        manager.onBackgroundDataChanged(
                createTestUploadImageData(mBitmap, /* primaryColor= */ null, OTHER_FILE_ID_HASH));
        RobolectricUtil.runAllBackgroundAndUi();

        assertPersistedBackgroundType(NtpBackgroundType.IMAGE_FROM_DISK);
        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
        assertNull(manager.getCustomBackgroundInfo());
        assertPrefsRemoved(
                NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH,
                NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH,
                NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testChromeColorToHexColor_clearsChromeColorData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestColorData(/* isDailyRefreshEnabled= */ true));
        assertTrue(hasPref(NTP_CUSTOMIZATION_THEME_COLOR_ID));
        assertTrue(hasPref(NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED));

        manager.onBackgroundDataChanged(createTestHexColorData());

        assertHexColorDataPersisted();
        assertPersistedBackgroundType(NtpBackgroundType.COLOR_FROM_HEX);
        assertPrefsRemoved(
                NTP_CUSTOMIZATION_THEME_COLOR_ID,
                NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testHexColorToChromeColor_clearsHexColorData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestHexColorData());
        assertHexColorDataPersisted();

        manager.onBackgroundDataChanged(createTestColorData());

        assertPersistedBackgroundType(NtpBackgroundType.CHROME_COLOR);
        assertHexColorDataCleared();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testHexColorToDefault_clearsHexColorData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestHexColorData());
        assertHexColorDataPersisted();

        manager.onBackgroundDataChanged(/* backgroundData= */ null);

        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        assertHexColorDataCleared();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testImageToDefault_clearsFilePath() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(
                createTestThemeCollectionData(createTestCustomBackgroundInfo()));
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(hasPref(NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH));

        manager.onBackgroundDataChanged(/* backgroundData= */ null);

        assertPrefsRemoved(NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH);
        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
        assertNull(manager.getOriginalBitmapForTesting());
        assertNull(manager.getCustomBackgroundInfo());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testChromeColorSelected_savesDailyRefreshFromData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        NtpBackgroundDataColor colorData = createTestColorData(/* isDailyRefreshEnabled= */ true);

        manager.onBackgroundDataChanged(colorData);

        assertPersistedChromeColor(colorData);
        assertTrue(NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());
        assertTrue(hasPref(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testChromeColorSelected_dailyRefreshDisabledInData_overridesPref() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(true);

        manager.onBackgroundDataChanged(createTestColorData());

        assertFalse(
                NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());
        assertPrefsRemoved(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_uploadImageWithoutBitmap_resetsToDefault() {
        testOnBackgroundDataChangedWithoutBitmapImpl(
                createTestUploadImageData(/* bitmap= */ null, Color.RED, FILE_ID_HASH));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_themeCollectionWithoutBitmap_resetsToDefault() {
        testOnBackgroundDataChangedWithoutBitmapImpl(
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        createTestCustomBackgroundInfo(),
                        mBackgroundImageInfo,
                        /* bitmap= */ null,
                        Color.RED,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
    }

    private void testOnBackgroundDataChangedWithoutBitmapImpl(
            NtpBackgroundDataImageBase imageData) {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestColorData());
        clearInvocations(mNtpSyncedThemeManager);

        manager.onBackgroundDataChanged(imageData);

        // Verifies that it resets to the default background, both locally and for the
        // NtpSyncedThemeManager.
        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertNull(manager.getNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        assertPrefsRemoved(
                NTP_CUSTOMIZATION_THEME_COLOR_ID,
                NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH,
                NTP_CUSTOMIZATION_PRIMARY_COLOR);
        verify(mListener).onBackgroundReset(eq(NtpBackgroundType.CHROME_COLOR));
        verify(mNtpSyncedThemeManager).onThemeCommitted(null);
    }

    @Test
    public void testOnBackgroundDataChanged_defaultChromeColor_commitsNull() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();

        manager.onBackgroundDataChanged(
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        NtpThemeColorUtils.createNtpThemeColorInfo(
                                NtpThemeColorInfo.NtpThemeColorId.DEFAULT)));

        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        verify(mNtpSyncedThemeManager).onThemeCommitted(null);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_resetWithPendingSyncedThemeCollection_clearsSyncedData()
            throws IOException {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        NtpBackgroundDataThemeCollection themeCollectionData =
                createTestThemeCollectionData(createTestCustomBackgroundInfo());
        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        File imageFile = setupCustomizedImageState();

        // Resets to default before the pending synced theme is applied.
        manager.onBackgroundDataChanged(/* backgroundData= */ null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        assertNull(manager.getSyncedNtpBackgroundData());
        assertCustomizedImageMetadataCleared(imageFile);
        verifyImageFileCleanupRequested(themeCollectionData);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundDataChanged_resetWithPendingSyncedChromeColor_clearsSyncedData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onSyncedChromeColorChanged(createTestColorData());
        assertTrue(hasPref(NTP_CUSTOMIZATION_THEME_COLOR_ID));

        // Resets to default before the pending synced theme is applied.
        manager.onBackgroundDataChanged(/* backgroundData= */ null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        assertNull(manager.getSyncedNtpBackgroundData());
        assertPrefsRemoved(NTP_CUSTOMIZATION_THEME_COLOR_ID);
        verify(mNtpBackgroundDataManager, never()).maybeDeleteUnusedImageFiles(any());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC})
    public void testOnBackgroundImageLoadedFromDiskFailed_withPendingSync_keepsSyncedData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithLoadingImage();
        NtpBackgroundDataThemeCollection themeCollectionData =
                createTestThemeCollectionData(createTestCustomBackgroundInfo());
        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        File syncedImageFile =
                NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                        FILE_ID_HASH, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertTrue(syncedImageFile.exists());

        // Failing to load the active background image resets the background, which doesn't go
        // through onBackgroundDataChanged().
        manager.onBackgroundImageLoadedFromDisk(/* bitmap= */ null, /* imageInfo= */ null);
        RobolectricUtil.runAllBackgroundAndUi();

        // The pending synced theme, its persisted data and its image file are kept.
        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertEquals(themeCollectionData, manager.getSyncedNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.THEME_COLLECTION);
        assertTrue(syncedImageFile.exists());

        // The pending synced theme is applied later.
        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(NtpBackgroundType.THEME_COLLECTION, manager.getBackgroundType());
        assertNull(manager.getSyncedNtpBackgroundData());
        assertPersistedBackgroundType(NtpBackgroundType.THEME_COLLECTION);
        assertTrue(syncedImageFile.exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundImageLoadedFromDisk_withPendingSyncedChromeColor_keepsSyncedData() {
        NtpCustomizationConfigManager manager = createConfigManagerWithLoadingImage();
        NtpBackgroundDataColor colorData = createTestColorData();
        manager.onSyncedChromeColorChanged(colorData);

        // The active background image finishes loading after the synced theme is received.
        manager.onBackgroundImageLoadedFromDisk(createBitmap(), mBackgroundImageInfo);

        // The persisted pending synced theme isn't overwritten.
        assertEquals(NtpBackgroundType.IMAGE_FROM_DISK, manager.getBackgroundType());
        assertPersistedChromeColor(colorData);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testOnBackgroundImageLoadedFromDiskFailed_clearsPrefsAndDeletesFile()
            throws IOException {
        NtpCustomizationConfigManager manager = createConfigManagerWithLoadingImage();
        File imageFile = setupCustomizedImageState();
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.IMAGE_FROM_DISK);
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                imageFile.getAbsolutePath());

        manager.onBackgroundImageLoadedFromDisk(/* bitmap= */ null, /* imageInfo= */ null);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        assertPrefsRemoved(
                NTP_CUSTOMIZATION_BACKGROUND_TYPE,
                NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH,
                NTP_BACKGROUND_IMAGE_PORTRAIT_INFO,
                NTP_CUSTOMIZATION_BACKGROUND_INFO);
        // The image file is deleted when sync is disabled.
        assertFalse(imageFile.exists());
        verify(mListener).onBackgroundReset(eq(NtpBackgroundType.IMAGE_FROM_DISK));
    }

    /** Creates a manager whose active background image hasn't finished loading from disk. */
    private NtpCustomizationConfigManager createConfigManagerWithLoadingImage() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        return manager;
    }

    private static boolean hasPref(String key) {
        return ChromeSharedPreferences.getInstance().contains(key);
    }

    private static void assertPrefsRemoved(String... keys) {
        for (String key : keys) {
            assertFalse(key, hasPref(key));
        }
    }

    private static void assertPersistedBackgroundType(@NtpBackgroundType int type) {
        assertEquals(type, NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
    }

    private static void assertPersistedChromeColor(NtpBackgroundDataColor colorData) {
        assertPersistedBackgroundType(NtpBackgroundType.CHROME_COLOR);
        assertEquals(
                colorData.getThemeColorId(),
                NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
    }

    private NtpBackgroundDataCustomizedColor createTestHexColorData() {
        return new NtpBackgroundDataCustomizedColor(
                PlatformType.ANDROID, new NtpThemeColorFromHexInfo(Color.YELLOW, Color.GREEN));
    }

    private static void assertHexColorDataPersisted() {
        assertTrue(hasPref(NTP_CUSTOMIZATION_BACKGROUND_COLOR));
        assertTrue(hasPref(NTP_CUSTOMIZATION_PRIMARY_COLOR));
    }

    private static void assertHexColorDataCleared() {
        assertPrefsRemoved(
                NTP_CUSTOMIZATION_BACKGROUND_COLOR,
                NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK,
                NTP_CUSTOMIZATION_PRIMARY_COLOR,
                NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK);
    }

    private NtpBackgroundDataColor createTestColorData() {
        return createTestColorData(/* isDailyRefreshEnabled= */ false);
    }

    private NtpBackgroundDataColor createTestColorData(boolean isDailyRefreshEnabled) {
        NtpThemeColorInfo colorInfo =
                NtpThemeColorUtils.createNtpThemeColorInfo(
                        NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE);
        return new NtpBackgroundDataColor(PlatformType.ANDROID, isDailyRefreshEnabled, colorInfo);
    }

    private NtpBackgroundDataUploadImage createTestUploadImageData(
            @Nullable Bitmap bitmap, @Nullable @ColorInt Integer primaryColor, String fileIdHash) {
        return new NtpBackgroundDataUploadImage(
                PlatformType.ANDROID,
                mBackgroundImageInfo,
                bitmap,
                primaryColor,
                fileIdHash,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    private File setupCustomizedImageState() throws IOException {
        File imageFile =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        imageFile.createNewFile();
        assertTrue(imageFile.exists());

        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, "portrait_info");
        ChromeSharedPreferences.getInstance()
                .writeString(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO, "background_info");
        assertTrue(
                ChromeSharedPreferences.getInstance()
                        .contains(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO));
        assertTrue(
                ChromeSharedPreferences.getInstance()
                        .contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO));
        return imageFile;
    }

    private void assertCustomizedImageMetadataCleared(File imageFile) {
        assertFalse(
                ChromeSharedPreferences.getInstance()
                        .contains(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO));
        assertFalse(
                ChromeSharedPreferences.getInstance()
                        .contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO));
        // Verifies image file on disk is preserved when sync is enabled.
        assertTrue(imageFile.exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testMaybeApplyBackgroundUpdateFromDeviceSync_syncedDefaultReset() {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        manager.onBackgroundDataChanged(createTestColorData());
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(NtpBackgroundType.CHROME_COLOR, manager.getBackgroundType());

        manager.onSyncedDefaultThemeReset();
        assertPersistedBackgroundType(NtpBackgroundType.DEFAULT);
        // The active in-memory state isn't changed until the NTP is shown.
        assertEquals(NtpBackgroundType.CHROME_COLOR, manager.getBackgroundType());

        manager.maybeApplyBackgroundUpdateFromDeviceSync();
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(NtpBackgroundType.DEFAULT, manager.getBackgroundType());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
    }

    @Test
    public void testOnBackgroundDataChanged_commitsToSyncedThemeManager() {
        NtpCustomizationConfigManager manager =
                ThreadUtils.runOnUiThreadBlocking(NtpCustomizationConfigManager::new);
        manager.setNtpBackgroundDataManagerForTesting(mNtpBackgroundDataManager);

        int colorInfoId = NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE;
        NtpThemeColorInfo colorInfo = NtpThemeColorUtils.createNtpThemeColorInfo(colorInfoId);
        NtpBackgroundDataColor colorData =
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        /* isChromeColorDailyRefreshEnabled= */ false,
                        colorInfo);
        manager.onBackgroundDataChanged(colorData, /* shouldNotifySyncedThemeManager= */ true);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mNtpSyncedThemeManager).onThemeCommitted(eq(colorData));

        clearInvocations(mNtpSyncedThemeManager);
        manager.onBackgroundDataChanged(
                /* backgroundData= */ null, /* shouldNotifySyncedThemeManager= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());
    }

    @Test
    public void testOnBackgroundImageLoadedFromDisk_whenResetBeforeLoadCompletes_ignored() {
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);
        mNtpCustomizationConfigManager.onBackgroundImageLoadedFromDisk(
                mBitmap, mBackgroundImageInfo);
        assertNull(mNtpCustomizationConfigManager.getOriginalBitmapForTesting());

        mNtpCustomizationConfigManager.onBackgroundDataChanged(
                createTestUploadImageData(mBitmap, /* primaryColor= */ null, "file_id_hash"),
                /* shouldNotifySyncedThemeManager= */ false);
        mNtpCustomizationConfigManager.onBackgroundImageLoadedFromDisk(
                /* bitmap= */ null, /* imageInfo= */ null);
        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                mNtpCustomizationConfigManager.getBackgroundType());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.S)
    public void testCreate_PolicyThemeColor() {
        int seedColor = Color.parseColor("#1A73E8");
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        NtpCustomizationConfigManager manager = createConfigManager();
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());

        assertTrue(manager.getNtpBackgroundData() instanceof NtpBackgroundDataCustomizedColor);
        NtpThemeColorFromHexInfo expectedInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(seedColor);
        NtpThemeColorFromHexInfo actualInfo =
                ((NtpBackgroundDataCustomizedColor) manager.getNtpBackgroundData())
                        .getNtpThemeColorFromHexInfo();
        assertEquals(expectedInfo, actualInfo);
        assertNotEquals(actualInfo.backgroundColorLight, actualInfo.backgroundColorDark);
        assertNotEquals(actualInfo.primaryColorLight, actualInfo.primaryColorDark);
        assertEquals(
                NtpThemeColorUtils.getDefaultBackgroundColor(mContext),
                manager.getBackgroundColor(mContext));

        assertEquals(
                NtpBackgroundType.CHROME_COLOR,
                NtpCustomizationUtils.getNtpBackgroundTypeFromSharedPreference());
        assertNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        verify(mNtpBackgroundDataManager, never())
                .saveUserSelectedBackgroundTypeToSharedPreference(any());
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testCreate_PolicyThemeColor_withoutDynamicColors() {
        int seedColor = Color.parseColor("#1A73E8");
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        NtpCustomizationConfigManager manager = createConfigManager();

        NtpThemeColorFromHexInfo expectedInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(seedColor);
        ColorUtils.setInNightModeForTesting(false);
        assertEquals(
                expectedInfo.backgroundColorLight,
                Integer.valueOf(manager.getBackgroundColor(mContext)));
        ColorUtils.setInNightModeForTesting(true);
        assertEquals(
                expectedInfo.backgroundColorDark,
                Integer.valueOf(manager.getBackgroundColor(mContext)));
        ColorUtils.setInNightModeForTesting(false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_3P_DSE)
    public void testCreate_PolicyThemeColor_WebUiNtpEnabledPreservesUserTheme() {
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, true);
        int seedColor = Color.parseColor("#1A73E8");
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        // When no user theme is persisted, WebUI NTP stays DEFAULT instead of applying policy.
        NtpCustomizationConfigManager defaultManager = createConfigManager();
        assertEquals(NtpBackgroundType.DEFAULT, defaultManager.getBackgroundType());
        assertNull(defaultManager.getNtpBackgroundData());

        // When a user/WebUI-synced theme is persisted, BrowserThemeColor is ignored without
        // resetting getNtpBackgroundType() to DEFAULT.
        int userPrimaryColor = Color.GREEN;
        int userBackgroundColor = Color.WHITE;
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        ChromeSharedPreferences.getInstance()
                .writeInt(NTP_CUSTOMIZATION_PRIMARY_COLOR, userPrimaryColor);
        ChromeSharedPreferences.getInstance()
                .writeInt(NTP_CUSTOMIZATION_BACKGROUND_COLOR, userBackgroundColor);

        NtpCustomizationConfigManager manager = createConfigManager();
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());
        assertTrue(manager.getNtpBackgroundData() instanceof NtpBackgroundDataCustomizedColor);
        NtpThemeColorFromHexInfo actualInfo =
                ((NtpBackgroundDataCustomizedColor) manager.getNtpBackgroundData())
                        .getNtpThemeColorFromHexInfo();
        assertEquals(userPrimaryColor, actualInfo.primaryColorLight);
        assertEquals(Integer.valueOf(userBackgroundColor), actualInfo.backgroundColorLight);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_3P_DSE)
    public void testCreate_PolicyThemeColor_dseFlipWithNoSavedColorPrefPreservesPrefs() {
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, false);
        int seedColor = Color.parseColor("#1A73E8");
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(
                NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE);
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(true);

        NtpCustomizationConfigManager manager = createConfigManager();
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());

        // Defensive regression check: a mid-session DSE flip after construction must keep using
        // the policy theme initialized in the constructor and preserve persisted user prefs.
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, true);
        manager.addListener(mListener, /* skipNotify= */ false);

        NtpThemeColorFromHexInfo expectedPolicyInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(seedColor);
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());
        assertEquals(expectedPolicyInfo, manager.getNtpThemeColorInfo());
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(expectedPolicyInfo),
                        eq(true),
                        eq(NtpBackgroundType.DEFAULT),
                        eq(NtpBackgroundType.COLOR_FROM_HEX));
        verify(mListener, never()).onBackgroundReset(anyInt());

        // Persisted user theme preferences must not be wiped.
        assertPersistedBackgroundType(NtpBackgroundType.CHROME_COLOR);
        assertEquals(
                NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE,
                NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
        assertTrue(NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_ANDROID)
    @DisableFeatures(ChromeFeatureList.USE_WEB_UI_NTP_3P_DSE)
    public void testCreate_PolicyThemeColor_dseFlipWithImageThemePreservesPrefs() {
        testDseFlipWithImagePrimaryColorImpl(NtpBackgroundType.IMAGE_FROM_DISK);
        tearDownForDseFlipSubcase();
        testDseFlipWithImagePrimaryColorImpl(NtpBackgroundType.THEME_COLLECTION);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testApplyThemeFromNative_presetCustomAndDefault() {
        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
        // 1. Default theme when already DEFAULT and following device theme is a no-op.
        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ true, /* skipOsThemeColor= */ false);
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());

        // 2. Chrome preset color updates state, syncs, and skips duplicate applications.
        int colorId = NtpThemeColorId.NTP_COLORS_BLUE;
        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                colorId, /* shouldResetImageBackground= */ false);
        assertEquals(
                NtpBackgroundType.CHROME_COLOR, mNtpCustomizationConfigManager.getBackgroundType());
        assertEquals(colorId, NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager)
                .onThemeCommitted(eq(mNtpCustomizationConfigManager.getNtpBackgroundData()));

        clearInvocations(mNtpThemeStateProvider, mNtpSyncedThemeManager);
        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                colorId, /* shouldResetImageBackground= */ false);
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();

        // 3. Custom seed/grayscale colors update all 4 ARGB SharedPreferences and skip duplicates.
        @ColorInt int primaryLight = Color.rgb(0x11, 0x22, 0x33);
        @ColorInt int primaryDark = Color.rgb(0xAA, 0xBB, 0xCC);
        @ColorInt int backgroundLight = Color.rgb(0xEE, 0xF0, 0xF5);
        @ColorInt int backgroundDark = Color.rgb(0x15, 0x18, 0x20);
        NtpCustomizationConfigManager.onCustomColorSelectedFromNative(
                primaryLight,
                primaryDark,
                backgroundLight,
                backgroundDark,
                /* shouldResetImageBackground= */ false);
        assertEquals(
                NtpBackgroundType.COLOR_FROM_HEX,
                mNtpCustomizationConfigManager.getBackgroundType());
        assertEquals(
                Integer.valueOf(primaryLight),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        assertEquals(
                Integer.valueOf(primaryDark),
                NtpCustomizationUtils.getCustomizedPrimaryColorDarkFromSharedPreference());
        assertEquals(
                Integer.valueOf(backgroundLight),
                NtpCustomizationUtils.getBackgroundColorFromSharedPreference());
        assertEquals(
                Integer.valueOf(backgroundDark),
                NtpCustomizationUtils.getBackgroundColorDarkFromSharedPreference());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager)
                .onThemeCommitted(eq(mNtpCustomizationConfigManager.getNtpBackgroundData()));

        clearInvocations(mNtpThemeStateProvider, mNtpSyncedThemeManager);
        NtpCustomizationConfigManager.onCustomColorSelectedFromNative(
                primaryLight,
                primaryDark,
                backgroundLight,
                backgroundDark,
                /* shouldResetImageBackground= */ false);
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();

        // 4. Default with skipOsThemeColor=true skips OS colors (and no-ops on repeat);
        // skipOsThemeColor=false restores following OS colors.
        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ false, /* skipOsThemeColor= */ true);
        assertEquals(NtpBackgroundType.DEFAULT, mNtpCustomizationConfigManager.getBackgroundType());
        assertNull(mNtpCustomizationConfigManager.getNtpBackgroundData());
        assertTrue(NtpCustomizationUtils.shouldSkipOsThemeColor());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager).onThemeCommitted(eq(null));

        clearInvocations(mNtpThemeStateProvider, mNtpSyncedThemeManager);
        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ false, /* skipOsThemeColor= */ true);
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();

        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ true, /* skipOsThemeColor= */ false);
        assertFalse(NtpCustomizationUtils.shouldSkipOsThemeColor());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testNativeThemeUpdates_preserveImageBackgroundUnlessResetToDefault() {
        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
        // 1. Active IMAGE_FROM_DISK is preserved on color-only picks and cleared on full reset.
        NtpBackgroundDataUploadImage uploadImage =
                createTestUploadImageData(
                        /* bitmap= */ null, /* primaryColor= */ null, FILE_ID_HASH);
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        mNtpCustomizationConfigManager.setNtpBackgroundDataForTesting(uploadImage);

        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ false);
        NtpCustomizationConfigManager.onCustomColorSelectedFromNative(
                Color.RED,
                Color.GREEN,
                Color.BLUE,
                Color.BLACK,
                /* shouldResetImageBackground= */ false);
        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ false, /* skipOsThemeColor= */ true);

        assertEquals(
                NtpBackgroundType.IMAGE_FROM_DISK,
                mNtpCustomizationConfigManager.getBackgroundType());
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());

        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ true, /* skipOsThemeColor= */ false);
        assertEquals(NtpBackgroundType.DEFAULT, mNtpCustomizationConfigManager.getBackgroundType());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager).onThemeCommitted(eq(null));

        // 2. A coalesced UseDefaultTheme() + color pick clears the active image and applies color.
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        mNtpCustomizationConfigManager.setNtpBackgroundDataForTesting(uploadImage);
        clearInvocations(mNtpThemeStateProvider, mNtpSyncedThemeManager);
        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ true);
        assertEquals(
                NtpBackgroundType.CHROME_COLOR, mNtpCustomizationConfigManager.getBackgroundType());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();

        // 3. Staged synced THEME_COLLECTION image is also preserved on color-only picks.
        NtpBackgroundDataThemeCollection syncedImage =
                createTestThemeCollectionDataWithColor(createTestCustomBackgroundInfo(), Color.RED);
        mNtpCustomizationConfigManager.onSyncedThemeCollectionImageChanged(syncedImage);
        RobolectricUtil.runAllBackgroundAndUi();
        clearInvocations(mNtpThemeStateProvider, mNtpSyncedThemeManager);

        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ false);
        assertEquals(syncedImage, mNtpCustomizationConfigManager.getSyncedNtpBackgroundData());
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures({
        ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC,
        ChromeFeatureList.USE_WEB_UI_NTP_ANDROID,
    })
    public void testNativeThemeUpdates_legacyImageDoesNotBlockWhenWebUiNtpEnabled() {
        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, true);
        mNtpCustomizationConfigManager.setBackgroundTypeForTesting(
                NtpBackgroundType.IMAGE_FROM_DISK);
        mNtpCustomizationConfigManager.setNtpBackgroundDataForTesting(
                createTestUploadImageData(
                        /* bitmap= */ null, /* primaryColor= */ null, FILE_ID_HASH));

        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ false);
        assertEquals(
                NtpBackgroundType.CHROME_COLOR, mNtpCustomizationConfigManager.getBackgroundType());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testNativeThemeUpdates_ignoredWhenPolicyDisablesOrOverrides() {
        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
        // 1. Enterprise BrowserThemeColor policy active.
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.RED);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ false);
        NtpCustomizationConfigManager.onCustomColorSelectedFromNative(
                Color.RED,
                Color.GREEN,
                Color.BLUE,
                Color.BLACK,
                /* shouldResetImageBackground= */ false);
        NtpCustomizationConfigManager.onDefaultThemeSelectedFromNative(
                /* shouldResetImageBackground= */ true, /* skipOsThemeColor= */ true);

        assertEquals(NtpBackgroundType.DEFAULT, mNtpCustomizationConfigManager.getBackgroundType());
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());

        // 2. Enterprise NtpCustomBackgroundEnabled=false policy active.
        prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR);
        prefsManager.writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ false);
        assertEquals(NtpBackgroundType.DEFAULT, mNtpCustomizationConfigManager.getBackgroundType());
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager, never()).onThemeCommitted(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testNativeThemeUpdates_overridesStagedSyncedColor() {
        NtpCustomizationConfigManager manager = createConfigManagerWithChromeColor();
        NtpCustomizationConfigManager.setInstanceForTesting(manager);
        manager.onSyncedChromeColorChanged(
                new NtpBackgroundDataColor(
                        PlatformType.ANDROID,
                        NtpThemeColorId.NTP_COLORS_GREEN,
                        /* isChromeColorDailyRefreshEnabled= */ false));

        // Selecting the already-active BLUE color still runs while GREEN is staged from Sync,
        // clearing the staged synced theme and restoring BLUE in SharedPreferences.
        NtpCustomizationConfigManager.onChromeColorSelectedFromNative(
                NtpThemeColorId.NTP_COLORS_BLUE, /* shouldResetImageBackground= */ false);
        assertNull(manager.getSyncedNtpBackgroundData());
        assertEquals(
                NtpThemeColorId.NTP_COLORS_BLUE,
                NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
    }

    private void tearDownForDseFlipSubcase() {
        clearInvocations(mListener);
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        ChromeSharedPreferences.getInstance().removeKey(ChromePreferenceKeys.IS_DSE_GOOGLE);
    }

    private void testDseFlipWithImagePrimaryColorImpl(@NtpBackgroundType int imageType) {
        DeviceInfo.setIsDesktopForTesting(true);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, false);
        int seedColor = Color.parseColor("#1A73E8");
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        int extractedPrimaryColor = Color.RED;
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(imageType);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(extractedPrimaryColor);

        NtpCustomizationConfigManager manager = createConfigManager();
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());

        // Defensive regression check: a mid-session DSE flip after construction must keep using
        // the policy color initialized in the constructor rather than misreading the image theme's
        // extracted primary color as user COLOR_FROM_HEX.
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, true);
        manager.addListener(mListener, /* skipNotify= */ false);

        NtpThemeColorFromHexInfo expectedPolicyInfo =
                NtpCustomizationPolicyManager.createPolicyThemeColorInfo(seedColor);
        assertEquals(NtpBackgroundType.COLOR_FROM_HEX, manager.getBackgroundType());
        assertEquals(expectedPolicyInfo, manager.getNtpThemeColorInfo());
        verify(mListener)
                .onBackgroundColorChanged(
                        eq(expectedPolicyInfo),
                        eq(true),
                        eq(NtpBackgroundType.DEFAULT),
                        eq(NtpBackgroundType.COLOR_FROM_HEX));
        verify(mListener, never()).onBackgroundReset(anyInt());

        assertPersistedBackgroundType(imageType);
        assertEquals(
                Integer.valueOf(extractedPrimaryColor),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
    }

    private NtpCustomizationConfigManager createConfigManagerWithListener() {
        NtpCustomizationConfigManager manager = createConfigManager();
        manager.addListener(mListener, /* skipNotify= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        return manager;
    }

    /** Creates a manager from the current SharedPreferences, without adding a listener. */
    private NtpCustomizationConfigManager createConfigManager() {
        NtpCustomizationConfigManager manager =
                ThreadUtils.runOnUiThreadBlocking(NtpCustomizationConfigManager::new);
        manager.setNtpBackgroundDataManagerForTesting(mNtpBackgroundDataManager);
        return manager;
    }

    /** Persists a blue Chrome color and creates a manager without adding a listener. */
    private NtpCustomizationConfigManager createConfigManagerWithChromeColor() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(
                NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE);
        when(mNtpThemeDailyRefreshManager.getNtpThemeColorIdForChromeColorTheme())
                .thenReturn(NtpThemeColorInfo.NtpThemeColorId.NTP_COLORS_BLUE);
        return createConfigManager();
    }

    private CustomBackgroundInfo createTestCustomBackgroundInfo() {
        return new CustomBackgroundInfo(
                JUnitTestGURLs.URL_1,
                TEST_COLLECTION_ID,
                /* isUploadedImage= */ false,
                /* isDailyRefreshEnabled= */ false);
    }

    private NtpBackgroundDataThemeCollection createTestThemeCollectionData(
            CustomBackgroundInfo info) {
        return new NtpBackgroundDataThemeCollection(
                PlatformType.ANDROID,
                info,
                mBackgroundImageInfo,
                mBitmap,
                /* primaryColor= */ null,
                FILE_ID_HASH,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    private NtpBackgroundDataThemeCollection createTestThemeCollectionDataWithColor(
            CustomBackgroundInfo info, @ColorInt int primaryColor) {
        return new NtpBackgroundDataThemeCollection(
                PlatformType.ANDROID,
                info,
                mBackgroundImageInfo,
                mBitmap,
                primaryColor,
                FILE_ID_HASH,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    /**
     * Verifies that {@code imageData}, and nothing else, was handed over to delete its image file
     * if unused. The instance is compared, because two images of one daily refresh collection are
     * equal.
     */
    private void verifyImageFileCleanupRequested(NtpBackgroundDataImageBase imageData) {
        verify(mNtpBackgroundDataManager)
                .maybeDeleteUnusedImageFiles(
                        argThat(list -> list.size() == 1 && list.get(0) == imageData));
    }

    /**
     * Verifies applying a staged synced theme collection, and that the next image is pre-fetched
     * only when daily refresh is enabled.
     */
    private void testMaybeApplyBackgroundUpdateFromDeviceSyncImpl(boolean isDailyRefreshEnabled) {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        CustomBackgroundInfo info =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        isDailyRefreshEnabled);
        NtpBackgroundDataThemeCollection themeCollectionData = createTestThemeCollectionData(info);

        manager.onSyncedThemeCollectionImageChanged(themeCollectionData);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mNtpThemeStateProvider, never()).notifyApplyThemeChanges();
        verify(mNtpSyncedThemeManager, never()).maybeFetchNextThemeCollectionImage();

        manager.maybeApplyBackgroundUpdateFromDeviceSync();

        verify(mNtpThemeStateProvider).notifyApplyThemeChanges();
        verify(mNtpBackgroundDataManager)
                .saveUserSelectedBackgroundTypeToSharedPreference(themeCollectionData);
        if (isDailyRefreshEnabled) {
            verify(mNtpSyncedThemeManager).maybeFetchNextThemeCollectionImage();
        } else {
            verify(mNtpSyncedThemeManager, never()).maybeFetchNextThemeCollectionImage();
        }
    }

    /**
     * Verifies that persisting a synced theme collection records the daily refresh timestamp only
     * when daily refresh is enabled.
     */
    private void testOnSyncedThemeCollectionTimestampImpl(boolean isDailyRefreshEnabled) {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        assertFalse(hasPref(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));

        CustomBackgroundInfo info =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        isDailyRefreshEnabled);
        manager.onSyncedThemeCollectionImageChanged(createTestThemeCollectionData(info));
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                isDailyRefreshEnabled, hasPref(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
    }

    /**
     * Verifies that persisting a synced Chrome color records the daily refresh timestamp only when
     * daily refresh is enabled.
     */
    private void testOnSyncedChromeColorTimestampImpl(boolean isDailyRefreshEnabled) {
        NtpCustomizationConfigManager manager = createConfigManagerWithListener();
        assertFalse(hasPref(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));

        manager.onSyncedChromeColorChanged(createTestColorData(isDailyRefreshEnabled));

        assertEquals(
                isDailyRefreshEnabled, hasPref(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
    }
}
