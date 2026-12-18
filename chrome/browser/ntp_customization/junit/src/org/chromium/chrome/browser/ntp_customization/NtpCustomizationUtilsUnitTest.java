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
import static org.junit.Assume.assumeFalse;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.COLOR_FROM_HEX;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.DEFAULT;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType.IMAGE_FROM_DISK;
import static org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.getBackground;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_TYPE;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR;
import static org.chromium.chrome.browser.preferences.ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH;
import static org.chromium.components.browser_ui.styles.SemanticColorUtils.getDefaultIconColor;

import android.content.ContentResolver;
import android.content.Context;
import android.content.res.AssetFileDescriptor;
import android.content.res.ColorStateList;
import android.content.res.Resources;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Point;
import android.graphics.drawable.Drawable;
import android.net.Uri;
import android.os.Build;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageButton;

import androidx.annotation.ColorInt;
import androidx.annotation.Nullable;
import androidx.core.content.ContextCompat;
import androidx.core.view.ViewCompat;
import androidx.test.core.app.ApplicationProvider;

import org.json.JSONException;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;

import org.chromium.base.Callback;
import org.chromium.base.DeviceInfo;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.build.BuildConfig;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.policy.NtpCustomizationPolicyManager;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorFromHexInfo;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorUtils;
import org.chromium.chrome.browser.ntp_customization.theme.daily_refresh.NtpThemeDailyRefreshManager;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo.CustomBackgroundInfoVersion;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataCustomizedColor;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataImageBase;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataThemeCollection;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.NtpBackgroundDataUploadImage;
import org.chromium.chrome.browser.ntp_customization.theme_sync.data.PlatformType;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileKey;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.util.HashUtil;
import org.chromium.components.image_fetcher.ImageFetcher;
import org.chromium.components.image_fetcher.ImageFetcher.Params;
import org.chromium.components.image_fetcher.ImageFetcherConfig;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.ui.util.ColorUtils;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.file.Files;

/** Unit tests for {@link NtpCustomizationUtils} */
@RunWith(BaseRobolectricTestRunner.class)
@Config(sdk = Build.VERSION_CODES.R)
public class NtpCustomizationUtilsUnitTest {
    private static final String TEST_FILE_NAME = "test_file.png";
    private static final String LARGE_FILE_NAME = "large_file.png";
    private static final String ERROR_FILE_NAME = "error_file.png";
    private static final String INVALID_FILE_NAME = "invalid_file.png";
    private static final String NULL_FILE_NAME = "null_file.png";
    private static final String FILE_ID_HASH_SUFFIX = "_-1";
    private static final String STREAM_ERROR_MESSAGE = "Stream error";
    private static final String COLLECTION_ID = "id";
    private static final String DAILY_REFRESH_COLLECTION_ID = "daily_id";
    // Old and new images for daily refresh tests.
    private static final GURL PREVIOUS_IMAGE_URL = JUnitTestGURLs.BLUE_1;
    private static final GURL ROTATED_IMAGE_URL = JUnitTestGURLs.BLUE_2;
    private static final float DAILY_REFRESH_LANDSCAPE_SCALE = 2.f;
    private static final int DAILY_REFRESH_PRIMARY_COLOR = Color.GREEN;
    // Material falls back to this when no candidate color survives quantization, e.g. for a fully
    // transparent or otherwise chroma-less bitmap. See the vendored
    // third_party/material_color_utilities/src/java/score/Score.java (Score#score fallback).
    private static final int MATERIAL_SCORE_FALLBACK_COLOR = 0xFF4285F4;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Captor private ArgumentCaptor<NtpBackgroundDataThemeCollection> mRotatedDataCaptor;

    @Mock private Callback<NtpBackgroundDataThemeCollection> mOnDailyRefreshImageMoved;
    @Mock private Tab mTab;
    @Mock private Drawable mDrawable;
    @Mock private NtpCustomizationConfigManager mConfigManager;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private NtpCustomizationUtils.Natives mMockJni;
    @Mock private NtpCustomizationPolicyManager mPolicyManager;
    @Mock private Profile mProfile;
    @Mock private ProfileKey mProfileKey;

    private Context mContext;
    private Resources mResources;
    private EdgeToEdgeStateProvider mEdgeToEdgeStateProvider;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mResources = mContext.getResources();
        NtpCustomizationConfigManager.setInstanceForTesting(mConfigManager);
        NtpCustomizationUtilsJni.setInstanceForTesting(mMockJni);

        mEdgeToEdgeStateProvider = NtpCustomizationTestHelper.setupEdgeToEdge(mWindowAndroid);
    }

    @After
    public void tearDown() {
        // Clean up preferences to not affect other tests.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        ChromeSharedPreferences.getInstance().removeKey(ChromePreferenceKeys.IS_DSE_GOOGLE);
        ColorUtils.setInNightModeForTesting(false);
        // Clean up files.
        NtpCustomizationUtils.maybeDeleteFile(
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        NtpCustomizationUtils.maybeDeleteFile(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_THEME_COLLECTION_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mEdgeToEdgeStateProvider.detach();
    }

    @Test
    public void testGetProfileBaseNameForThemeImages_lastUsedProfile() {
        final String profileBaseName = "Profile 1";
        testGetProfileBaseNameForThemeImagesImpl(
                /* lastUsedProfileBaseName= */ profileBaseName,
                /* expectedProfileBaseName= */ profileBaseName);
    }

    @Test
    public void testGetProfileBaseNameForThemeImages_noLastUsedProfile() {
        testGetProfileBaseNameForThemeImagesImpl(
                /* lastUsedProfileBaseName= */ null,
                /* expectedProfileBaseName= */ ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testGetBackgroundSizeOne() {
        int resId = getBackground(1, 0);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_single, resId);
    }

    @Test
    public void testGetBackgroundSizeTwo() {
        int resId = getBackground(2, 0);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_top, resId);

        resId = getBackground(2, 1);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_bottom, resId);
    }

    @Test
    public void testGetBackgroundSizeThree() {
        int resId = getBackground(3, 0);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_top, resId);

        resId = getBackground(3, 1);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_middle, resId);

        resId = getBackground(3, 2);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_bottom, resId);
    }

    @Test
    public void testGetBackgroundLargeSize() {
        int listSize = 10;
        int resId = getBackground(listSize, 0);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_top, resId);

        for (int index = 1; index < listSize - 1; index++) {
            resId = getBackground(listSize, index);
            assertEquals(
                    R.drawable.ntp_customization_bottom_sheet_list_item_background_middle, resId);
        }

        resId = getBackground(listSize, listSize - 1);
        assertEquals(R.drawable.ntp_customization_bottom_sheet_list_item_background_bottom, resId);
    }

    @Test
    public void testIsNtpThemeCustomizationEnabledByPolicy() {
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);

        assertTrue(NtpCustomizationUtils.isNtpThemeCustomizationEnabledByPolicy());

        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertFalse(NtpCustomizationUtils.isNtpThemeCustomizationEnabledByPolicy());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testIsNTPCustomizationSyncEnabled_ThemeSyncEnabled() {
        assertTrue(NtpCustomizationUtils.isNTPCustomizationSyncEnabled());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testIsNTPCustomizationSyncEnabled_ThemeSyncDisabled() {
        assertFalse(NtpCustomizationUtils.isNTPCustomizationSyncEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testIsNTPCustomizationSyncEnabledWithWindowAndroid_ThemeSyncEnabled() {
        NtpCustomizationPolicyManager.setInstanceForTesting(mPolicyManager);
        when(mPolicyManager.getPolicyThemeColor()).thenReturn(null);

        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ true));
        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ false));

        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        assertTrue(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ true));
        assertTrue(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ false));

        // Setting BrowserThemeColor policy disables sync for both phones and LFF devices.
        when(mPolicyManager.getPolicyThemeColor()).thenReturn(Color.BLUE);
        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ true));
        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ false));
        when(mPolicyManager.getPolicyThemeColor()).thenReturn(null);

        // Disabling edge-to-edge only affects phones; LFF devices remain unaffected.
        mEdgeToEdgeStateProvider.detach();
        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ false));
        assertTrue(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ true));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testIsNTPCustomizationSyncEnabledWithWindowAndroid_ThemeSyncDisabled() {
        NtpCustomizationPolicyManager.setInstanceForTesting(mPolicyManager);
        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(mPolicyManager.getPolicyThemeColor()).thenReturn(null);

        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));

        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ true));
        assertFalse(
                NtpCustomizationUtils.isNTPCustomizationSyncEnabled(
                        mWindowAndroid, /* isLff= */ false));
    }

    @Test
    public void testIsNtpThemeCustomizationEnabledWithWindowAndroid() {
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.getPolicyThemeColor()).thenReturn(null);

        // Case 1: returns false on tablet if policy is disabled.
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        // Case 2: Tablet - return true regardless of EdgeToEdge.
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        // Case 3: Phone - should return true if EdgeToEdge is enabled.
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));

        // Case 4: Phone - should return false if EdgeToEdge is disabled.
        mEdgeToEdgeStateProvider.releaseSetDecorFitsSystemWindowToken(0);
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));
        mEdgeToEdgeStateProvider.detach();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_ANDROID})
    @DisableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_3P_DSE})
    public void testIsNtpThemeCustomizationEnabledWithWindowAndroid_WebUiNtpEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        // Skips the early exit: !isNtpThemeCustomizationEnabledByPolicy()
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(policyManager.getPolicyThemeColor()).thenReturn(null);

        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ false));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertFalse(NtpCustomizationUtils.isNtpThemeEditableByUser());
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        // Switching to a 3P DSE without USE_WEB_UI_NTP_3P_DSE shows the Java NTP, so theme
        // customization is supported and editable again.
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, false);
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertTrue(NtpCustomizationUtils.isNtpThemeEditableByUser());
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));
    }

    @Test
    @DisableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_ANDROID})
    public void testIsNtpThemeSupportedForDevice_DesktopWithoutWebUiNtpEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        NtpCustomizationPolicyManager.setInstanceForTesting(mPolicyManager);
        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(mPolicyManager.getPolicyThemeColor()).thenReturn(null);

        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ false));
        assertTrue(NtpCustomizationUtils.isNtpThemeEditableByUser());
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));
    }

    @Test
    public void testIsNtpThemeSupportedForDevice() {
        NtpCustomizationPolicyManager.setInstanceForTesting(mPolicyManager);

        // Tablet / LFF and edge-to-edge phones stay supported even while policies disable editing.
        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(mPolicyManager.getPolicyThemeColor()).thenReturn(Color.BLUE);
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ false));
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));

        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ false));
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        // Non-edge-to-edge phones remain gated out.
        mEdgeToEdgeStateProvider.releaseSetDecorFitsSystemWindowToken(0);
        assertFalse(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ false));
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        mEdgeToEdgeStateProvider.detach();
    }

    @Test
    public void testGetAndSetNtpBackgroundType() {
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        when(policyManager.getPolicyThemeColor()).thenReturn(null);

        assertEquals(NtpBackgroundType.DEFAULT, NtpCustomizationUtils.getNtpBackgroundType());

        @NtpBackgroundType int imageType = IMAGE_FROM_DISK;
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(imageType);

        assertEquals(imageType, NtpCustomizationUtils.getNtpBackgroundType());
    }

    @Test
    public void testGetAndSetNtpBackgroundType_diabledByPolicy() {
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);

        @NtpBackgroundType int imageType = IMAGE_FROM_DISK;
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(imageType);

        assertEquals(DEFAULT, NtpCustomizationUtils.getNtpBackgroundType());
    }

    @Test
    public void testDeleteBackgroundImageFile() {
        // Saves the bitmap to a file on the disk.
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        File file =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, file, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        assertTrue(file.exists());

        NtpCustomizationUtils.maybeDeleteFile(file);
        assertFalse(file.exists());
    }

    @Test
    public void testSaveAndReadBackgroundImage() {
        // Saves the bitmap to a file on the disk.
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        File file =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, file, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        // Reads the bitmap from the file.
        Bitmap bitmapResult = NtpCustomizationUtils.readNtpBackgroundImageImpl(file);

        // Verifies that the bitmap read from the file matches the original bitmap.
        assertTrue(bitmap.sameAs(bitmapResult));
    }

    @Test
    public void testReadNtpBackgroundImage_defaultPath() {
        testReadNtpBackgroundImageImpl(/* filePath= */ null);
    }

    @Test
    public void testReadNtpBackgroundImage_customPath() {
        File customFile =
                NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                        "customImage.png", ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        testReadNtpBackgroundImageImpl(customFile.getAbsolutePath());
    }

    private void testReadNtpBackgroundImageImpl(@Nullable String filePath) {
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        File targetFile;
        if (filePath == null || filePath.isEmpty()) {
            targetFile =
                    NtpCustomizationUtils.createBackgroundImageFile(
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        } else {
            targetFile = new File(filePath);
        }
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, targetFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        Callback<Bitmap> callback = MockitoHelper.mockCallback();
        NtpCustomizationUtils.readNtpBackgroundImage(
                callback,
                /* executor= */ Runnable::run,
                filePath,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        ArgumentCaptor<Bitmap> captor = ArgumentCaptor.forClass(Bitmap.class);
        verify(callback).onResult(captor.capture());
        assertTrue(bitmap.sameAs(captor.getValue()));

        NtpCustomizationUtils.maybeDeleteFile(targetFile);
    }

    @Test
    @SuppressWarnings("DirectInvocationOnMock")
    public void testSupportsEnableEdgeToEdgeOnTop() {
        assertFalse(NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(null));

        when(mTab.isNativePage()).thenReturn(false);
        assertFalse(NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(mTab));

        when(mTab.isNativePage()).thenReturn(true);
        NativePage nativePage = mock(NativePage.class);
        when(mTab.getNativePage()).thenReturn(nativePage);
        assertFalse(nativePage.supportsEdgeToEdgeOnTop());
        assertFalse(NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(mTab));

        when(nativePage.supportsEdgeToEdgeOnTop()).thenReturn(true);
        assertTrue(NtpCustomizationUtils.supportsEnableEdgeToEdgeOnTop(mTab));
    }

    @Test
    public void testShouldSkipTopInsetChange() {
        assertTrue(
                NtpCustomizationUtils.shouldSkipTopInsetsChange(
                        /* appliedTopPadding= */ 50,
                        /* systemTopInset= */ 50,
                        /* consumeTopInset= */ true));
        assertTrue(
                NtpCustomizationUtils.shouldSkipTopInsetsChange(
                        /* appliedTopPadding= */ 0,
                        /* systemTopInset= */ 50,
                        /* consumeTopInset= */ false));
        // Verifies do NOT skip if NTP should consume top inset while its current layout doesn't
        // have a top padding.
        assertFalse(
                NtpCustomizationUtils.shouldSkipTopInsetsChange(
                        /* appliedTopPadding= */ 0,
                        /* systemTopInset= */ 50,
                        /* consumeTopInset= */ true));
        // Verifies do NOT skip if NTP shouldn't consume top inset while its current layout has a
        // top padding.
        assertFalse(
                NtpCustomizationUtils.shouldSkipTopInsetsChange(
                        /* appliedTopPadding= */ 50,
                        /* systemTopInset= */ 50,
                        /* consumeTopInset= */ false));
    }

    @Test
    public void testUpdateBackgroundColor() {
        @ColorInt int color = Color.RED;

        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR);
        assertNull(NtpCustomizationUtils.getBackgroundColorFromSharedPreference());

        NtpCustomizationUtils.setBackgroundColorToSharedPreference(color);
        assertEquals(
                Integer.valueOf(color),
                NtpCustomizationUtils.getBackgroundColorFromSharedPreference());

        NtpCustomizationUtils.removeAllNtpBackgroundDataFromSharedPreference();
        assertFalse(prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR));
    }

    @Test
    public void testSaveThemeColorFromHexInfoToSharedPreference() {
        assertNull(NtpCustomizationUtils.getBackgroundColorFromSharedPreference());
        assertNull(NtpCustomizationUtils.getBackgroundColorDarkFromSharedPreference());

        @ColorInt int primaryColorLight = Color.RED;
        @ColorInt int primaryColorDark = Color.BLUE;
        @ColorInt int backgroundColorLight = Color.GREEN;
        @ColorInt int backgroundColorDark = Color.YELLOW;

        NtpThemeColorFromHexInfo colorInfo =
                new NtpThemeColorFromHexInfo(
                        backgroundColorLight,
                        backgroundColorDark,
                        primaryColorLight,
                        primaryColorDark);

        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(colorInfo);

        assertEquals(
                Integer.valueOf(primaryColorLight),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        assertEquals(
                Integer.valueOf(primaryColorDark),
                NtpCustomizationUtils.getCustomizedPrimaryColorDarkFromSharedPreference());
        assertEquals(
                Integer.valueOf(backgroundColorLight),
                NtpCustomizationUtils.getBackgroundColorFromSharedPreference());
        assertEquals(
                Integer.valueOf(backgroundColorDark),
                NtpCustomizationUtils.getBackgroundColorDarkFromSharedPreference());

        // Saving null background colors clears the previously stored background keys.
        NtpThemeColorFromHexInfo unsetBackgroundColorInfo =
                new NtpThemeColorFromHexInfo(
                        /* backgroundColorLight= */ null,
                        /* backgroundColorDark= */ null,
                        primaryColorLight,
                        primaryColorDark);
        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(unsetBackgroundColorInfo);
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        assertFalse(prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR));
        assertFalse(
                prefsManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK));
        assertNull(NtpCustomizationUtils.getBackgroundColorFromSharedPreference());
        assertNull(NtpCustomizationUtils.getBackgroundColorDarkFromSharedPreference());
    }

    @Test
    public void testRemoveAllNtpBackgroundDataAndDeleteImageFiles() {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();

        // Setup data.
        sharedPreferencesManager.writeInt(NTP_CUSTOMIZATION_BACKGROUND_TYPE, COLOR_FROM_HEX);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR, Color.RED);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK, Color.BLACK);
        sharedPreferencesManager.writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID, 1);
        sharedPreferencesManager.writeBoolean(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED, true);
        sharedPreferencesManager.writeInt(NTP_CUSTOMIZATION_PRIMARY_COLOR, Color.RED);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK, Color.GREEN);
        sharedPreferencesManager.writeInt(
                NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH, Color.BLUE);
        sharedPreferencesManager.writeString(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH, "file_path");
        sharedPreferencesManager.writeString(NTP_CUSTOMIZATION_BACKGROUND_INFO, "background_info");
        sharedPreferencesManager.writeString(
                NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH, "daily_refresh_info");
        sharedPreferencesManager.writeString(NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, "portrait");
        sharedPreferencesManager.writeString(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO, "landscape");
        sharedPreferencesManager.writeString(
                NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH, "daily_refresh_portrait");
        sharedPreferencesManager.writeString(
                NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH, "daily_refresh_landscape");
        sharedPreferencesManager.writeLong(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP, 100L);

        // Create background image files.
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        File imageFile =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        File dailyRefreshImageFile =
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        File uploadImageFile =
                NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                        "test", ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        File themeCollectionImageFile =
                NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                        "test_theme", ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, imageFile, /* useJpeg= */ false);
        NtpCustomizationUtils.saveBitmapImageToFile(
                bitmap, dailyRefreshImageFile, /* useJpeg= */ false);
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, uploadImageFile, /* useJpeg= */ false);
        NtpCustomizationUtils.saveBitmapImageToFile(
                bitmap, themeCollectionImageFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(imageFile.exists());
        assertTrue(dailyRefreshImageFile.exists());
        assertTrue(uploadImageFile.exists());
        assertTrue(themeCollectionImageFile.exists());

        // Call reset.
        NtpCustomizationUtils.removeAllNtpBackgroundDataFromSharedPreference();
        NtpCustomizationUtils.deleteAllNtpBackgroundImageFiles(
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify all keys are removed.
        assertFalse(sharedPreferencesManager.contains(NTP_CUSTOMIZATION_BACKGROUND_TYPE));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_THEME_COLOR_ID));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK));
        assertFalse(
                sharedPreferencesManager.contains(
                        NTP_CUSTOMIZATION_PRIMARY_COLOR_FOR_DAILY_REFRESH));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH));
        assertFalse(sharedPreferencesManager.contains(NTP_CUSTOMIZATION_BACKGROUND_INFO));
        assertFalse(
                sharedPreferencesManager.contains(
                        NTP_CUSTOMIZATION_BACKGROUND_INFO_FOR_DAILY_REFRESH));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO));
        assertFalse(
                sharedPreferencesManager.contains(
                        NTP_BACKGROUND_IMAGE_PORTRAIT_INFO_FOR_DAILY_REFRESH));
        assertFalse(sharedPreferencesManager.contains(NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO));
        assertFalse(
                sharedPreferencesManager.contains(
                        NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO_FOR_DAILY_REFRESH));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));

        assertFalse(imageFile.exists());
        assertFalse(dailyRefreshImageFile.exists());
        assertFalse(uploadImageFile.exists());
        assertFalse(uploadImageFile.getParentFile().exists());
        assertFalse(themeCollectionImageFile.exists());
        assertFalse(themeCollectionImageFile.getParentFile().exists());
    }

    @Test
    public void testResetNtpCustomBackgroundData() {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeInt(NTP_CUSTOMIZATION_BACKGROUND_TYPE, IMAGE_FROM_DISK);

        NtpCustomizationUtils.resetNtpCustomBackgroundDataForPolicy(
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(sharedPreferencesManager.contains(NTP_CUSTOMIZATION_BACKGROUND_TYPE));
    }

    @Test
    public void testResetNtpCustomBackgroundData_colorFromHex() throws IOException {
        SharedPreferencesManager sharedPreferencesManager = ChromeSharedPreferences.getInstance();
        sharedPreferencesManager.writeInt(NTP_CUSTOMIZATION_BACKGROUND_TYPE, COLOR_FROM_HEX);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR, Color.RED);
        sharedPreferencesManager.writeInt(NTP_CUSTOMIZATION_PRIMARY_COLOR, Color.BLUE);
        sharedPreferencesManager.writeInt(
                ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK, Color.GREEN);
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference("/path/to/image");
        String syncHistoryKey =
                ChromePreferenceKeys.NTP_CUSTOMIZATION_SYNC_HISTORY_DATA.createKey("history_test");
        sharedPreferencesManager.writeString(syncHistoryKey, "history_data");
        File dailyRefreshFile =
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        dailyRefreshFile.createNewFile();
        assertTrue(dailyRefreshFile.exists());

        NtpCustomizationUtils.resetNtpCustomBackgroundDataForPolicy(
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(sharedPreferencesManager.contains(NTP_CUSTOMIZATION_BACKGROUND_TYPE));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR));
        assertFalse(sharedPreferencesManager.contains(NTP_CUSTOMIZATION_PRIMARY_COLOR));
        assertFalse(
                sharedPreferencesManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR_DARK));
        assertNull(NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        assertFalse(sharedPreferencesManager.contains(syncHistoryKey));
        assertFalse(dailyRefreshFile.exists());

        // Also cleans up when active theme was reset to default (no background type key), but sync
        // history and cached images remain.
        sharedPreferencesManager.writeString(syncHistoryKey, "history_data");
        dailyRefreshFile.createNewFile();
        assertTrue(dailyRefreshFile.exists());

        NtpCustomizationUtils.resetNtpCustomBackgroundDataForPolicy(
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        assertFalse(sharedPreferencesManager.contains(syncHistoryKey));
        assertFalse(dailyRefreshFile.exists());
    }

    @Test
    public void testUpdateCustomizedPrimaryColor() {
        assertNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());

        @ColorInt int color = Color.BLUE;
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(color);
        assertEquals(
                Integer.valueOf(color),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());

        // Verify Color.WHITE (-1) is preserved and not treated as unset.
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.WHITE);
        assertEquals(
                Integer.valueOf(Color.WHITE),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
    }

    @Test
    public void testUpdateBackgroundImageFilePath() {
        String filePath = "/path/to/image.png";
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();

        assertNull(NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());

        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(filePath);
        assertEquals(
                filePath, NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        assertEquals(
                filePath,
                prefsManager.readString(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH, null));

        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        assertFalse(
                prefsManager.contains(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_colorFromHex_LightAndDark() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(COLOR_FROM_HEX);

        @ColorInt int primaryColorLight = Color.RED;
        @ColorInt int primaryColorDark = Color.BLUE;
        @ColorInt int backgroundColorLight = Color.GREEN;
        @ColorInt int backgroundColorDark = Color.YELLOW;

        NtpThemeColorFromHexInfo colorInfo =
                new NtpThemeColorFromHexInfo(
                        backgroundColorLight,
                        backgroundColorDark,
                        primaryColorLight,
                        primaryColorDark);
        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(colorInfo);

        // Test light mode case.
        ColorUtils.setInNightModeForTesting(false);
        assertEquals(
                primaryColorLight,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));

        // Test dark mode case.
        ColorUtils.setInNightModeForTesting(true);
        assertEquals(
                primaryColorDark,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_wrongImageType() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(NtpBackgroundType.DEFAULT);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);
        assertNull(
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_chromeColor_colorNotSet() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        prefsManager.removeKey(NTP_CUSTOMIZATION_PRIMARY_COLOR);

        assertNull(
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_chromeColor_colorSet() {
        @NtpThemeColorId int colorId = NtpThemeColorId.NTP_COLORS_BLUE;
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(colorId);
        @ColorInt int primaryColor = mContext.getColor(R.color.ntp_color_blue_primary);

        assertEquals(
                primaryColor,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_chromeColor_colorSet_dailyRefresh() {
        @NtpThemeColorId int colorId = NtpThemeColorId.NTP_COLORS_BLUE;
        @NtpThemeColorId int newColorId = NtpThemeColorId.NTP_COLORS_BLUE + 1;

        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        // Saves the old color id to the SharedPreference.
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(colorId);
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(true);

        // Primary color of the new color id.
        @ColorInt
        int primaryColor =
                mContext.getColor(NtpThemeColorUtils.getNtpThemePrimaryColorResId(newColorId));
        // Creates a new instance for the singleton NtpThemeDailyRefreshManager.
        NtpThemeDailyRefreshManager.createInstanceForTesting();

        // Verifies a refreshed color is returned when applying the daily refresh.
        assertEquals(
                primaryColor,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ true));

        // Verifies the new refreshed primary color is returned when not applying daily refresh
        // again.
        assertEquals(
                primaryColor,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_colorFromHex() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(COLOR_FROM_HEX);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.GREEN);

        assertEquals(
                Color.GREEN,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));

        // Verify Color.WHITE (-1) is returned properly and not filtered out as null.
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.WHITE);
        assertEquals(
                Color.WHITE,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_colorSetWithImage() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(IMAGE_FROM_DISK);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.BLUE);

        assertEquals(
                Color.BLUE,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_themeCollection() {
        NtpThemeDailyRefreshManager.createInstanceForTesting();
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.THEME_COLLECTION);

        // Test with daily refresh disabled.
        CustomBackgroundInfo infoNoRefresh =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        /* collectionId= */ COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(infoNoRefresh);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);
        assertEquals(
                "Without daily refresh, it should return the regular color.",
                Color.RED,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ true));

        // Test with daily refresh enabled.
        CustomBackgroundInfo infoWithRefresh =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        /* collectionId= */ COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true);
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(infoWithRefresh);
        NtpCustomizationUtils.setDailyRefreshCustomizedPrimaryColorToSharedPreference(Color.BLUE);
        NtpCustomizationUtils.setDailyRefreshCustomBackgroundInfoToSharedPreference(
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_2,
                        /* collectionId= */ "id_daily",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true));
        assertEquals(
                "With daily refresh, it should return the daily refresh color.",
                Color.BLUE,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ true));
        // Verify that after daily refresh, getting the color without daily refresh returns the new
        // color.
        assertEquals(
                "After daily refresh, it should return the new color even without check.",
                Color.BLUE,
                (int)
                        NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                                mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testUpdateBackgroundImageInfo_SavesToSharedPreferences() {
        Matrix portrait = new Matrix();
        portrait.setTranslate(10, 10);
        Matrix landscape = new Matrix();
        landscape.setScale(2, 2);

        Point portraitSize = new Point(1080, 1920);
        Point landscapeSize = new Point(2000, 1080);
        BackgroundImageInfo info =
                new BackgroundImageInfo(portrait, landscape, portraitSize, landscapeSize);

        NtpCustomizationUtils.updateBackgroundImageInfo(info);

        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        String storedPortrait =
                prefs.readString(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, "");
        String storedLandscape =
                prefs.readString(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO, "");

        assertEquals(
                "Portrait info mismatch",
                "[1.0, 0.0, 10.0, 0.0, 1.0, 10.0, 0.0, 0.0, 1.0]|1080|1920",
                storedPortrait);

        assertEquals(
                "Landscape info mismatch",
                "[2.0, 0.0, 0.0, 0.0, 2.0, 0.0, 0.0, 0.0, 1.0]|2000|1080",
                storedLandscape);
    }

    @Test
    public void testReadNtpBackgroundImageInfo_ParsesCorrectly() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();

        // Format: MatrixString|Width|Height
        String portraitImageInfo = "[8.0, 0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 0.0, 1.0]|500|800";
        String landscapeImageInfo =
                "[9.0, 0.0, 0.0, 0.0, 14.0, 0.0, 0.0, 0.0, 1.0]"; // In landscape mode, the window
        // size is not saved in the disk

        prefs.writeString(
                ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, portraitImageInfo);
        prefs.writeString(
                ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO, landscapeImageInfo);

        BackgroundImageInfo result = NtpCustomizationUtils.readNtpBackgroundImageInfo();

        // Verifies the matrices
        assertEquals(
                "Portrait matrix should match input string",
                "[8.0, 0.0, 0.0, 0.0, 4.0, 0.0, 0.0, 0.0, 1.0]",
                BackgroundImageInfo.matrixToString(result.getPortraitMatrix()));
        assertEquals(
                "Landscape matrix should match input string",
                "[9.0, 0.0, 0.0, 0.0, 14.0, 0.0, 0.0, 0.0, 1.0]",
                BackgroundImageInfo.matrixToString(result.getLandscapeMatrix()));

        // Verifies image information in portrait mode
        Point portraitSize = result.getPortraitWindowSize();
        assertEquals(500, portraitSize.x);
        assertEquals(800, portraitSize.y);

        // Verifies image information in landscape mode
        Point landscapeSize = result.getLandscapeWindowSize();
        assertNull(landscapeSize);
    }

    @Test
    public void testResetSharedPreference_ClearsInfoKeys() {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        prefs.writeString(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO, "foo");
        prefs.writeString(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO, "bar");

        NtpCustomizationUtils.resetSharedPreferenceForTesting();

        assertFalse(prefs.contains(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_PORTRAIT_INFO));
        assertFalse(prefs.contains(ChromePreferenceKeys.NTP_BACKGROUND_IMAGE_LANDSCAPE_INFO));
    }

    @Test
    public void testGetTintedGoogleLogoDrawable_nonChromeColor() {
        ColorUtils.setInNightModeForTesting(false);
        Drawable mutateDrawable = mock(Drawable.class);
        when(mDrawable.mutate()).thenReturn(mutateDrawable);
        @ColorInt int primaryColor = Color.RED;

        // Test cases in light mode:
        // Verifies that no tint color is set for the default theme in light mode.
        NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                mContext, mDrawable, NtpBackgroundType.DEFAULT, primaryColor);
        verify(mutateDrawable, never()).setTint(anyInt());

        // Verifies that color white is set for customized background images.
        NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                mContext, mDrawable, NtpBackgroundType.IMAGE_FROM_DISK, primaryColor);
        verify(mutateDrawable).setTint(eq(Color.WHITE));

        // Test cases in dark mode:
        ColorUtils.setInNightModeForTesting(true);
        clearInvocations(mutateDrawable);

        // Verifies that color white is set for customized background images.
        NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                mContext, mDrawable, NtpBackgroundType.IMAGE_FROM_DISK, primaryColor);
        verify(mutateDrawable).setTint(eq(Color.WHITE));

        // Verifies that color white is set for the default theme.
        NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                mContext, mDrawable, NtpBackgroundType.DEFAULT, primaryColor);
        verify(mutateDrawable, times(2)).setTint(eq(Color.WHITE));
    }

    @Test
    public void testGetTintedGoogleLogoDrawable_chromeColor_lightMode() {
        // Test cases in light mode.
        ColorUtils.setInNightModeForTesting(false);
        @ColorInt int primaryColor = mContext.getColor(R.color.ntp_color_blue_primary);
        Drawable mutateDrawable = mock(Drawable.class);
        when(mDrawable.mutate()).thenReturn(mutateDrawable);

        // Verifies that the saved primary color is set for customized color themes if exists.
        assertEquals(
                mutateDrawable,
                NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                        mContext, mDrawable, NtpBackgroundType.CHROME_COLOR, primaryColor));
        verify(mutateDrawable).setTint(eq(primaryColor));

        clearInvocations(mutateDrawable);
        // Verifies that if primary color is missing, no tint color is set in light mode.
        assertEquals(
                mDrawable,
                NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                        mContext,
                        mDrawable,
                        NtpBackgroundType.CHROME_COLOR,
                        /* primaryColor= */ null));
        verify(mutateDrawable, never()).setTint(eq(primaryColor));
    }

    @Test
    public void testGetTintedGoogleLogoDrawable_chromeColor_darkMode() {
        // Test cases in dark mode.
        ColorUtils.setInNightModeForTesting(true);
        @ColorInt int primaryColor = mContext.getColor(R.color.ntp_color_blue_primary);

        Drawable mutateDrawable = mock(Drawable.class);
        when(mDrawable.mutate()).thenReturn(mutateDrawable);

        // Verifies that the saved primary color is set for customized color themes.
        NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                mContext, mDrawable, NtpBackgroundType.CHROME_COLOR, primaryColor);
        verify(mutateDrawable).setTint(eq(primaryColor));

        clearInvocations(mutateDrawable);
        // Verifies when the primary color is missing, color white is set in dark mode.
        NtpCustomizationUtils.getTintedGoogleLogoDrawableImpl(
                mContext, mDrawable, NtpBackgroundType.CHROME_COLOR, /* primaryColor= */ null);
        verify(mutateDrawable).setTint(eq(Color.WHITE));
    }

    @Test
    public void testSetAndGetNtpThemeColorIdFromSharedPreference() {
        assertEquals(
                NtpThemeColorId.DEFAULT,
                NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());

        @NtpThemeColorId int id = NtpThemeColorId.NTP_COLORS_AQUA;
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(id);
        assertEquals(id, NtpCustomizationUtils.getNtpThemeColorIdFromSharedPreference());
    }

    @Test
    public void testShouldApplyWhiteBackgroundOnSearchBox_disabledByPolicy() {
        // TODO(crbug.com/525121661): Failing on Desktop Android.
        assumeFalse(BuildConfig.IS_DESKTOP_ANDROID);

        NtpCustomizationConfigManager configManager = new NtpCustomizationConfigManager();
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);
        configManager.setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        assertTrue(NtpCustomizationUtils.shouldApplyWhiteBackgroundOnSearchBox());

        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertFalse(NtpCustomizationUtils.shouldApplyWhiteBackgroundOnSearchBox());

        configManager.resetForTesting();
    }

    @Test
    public void testShouldApplyWhiteBackgroundOnSearchBox_withType() {
        assertFalse(
                NtpCustomizationUtils.shouldApplyWhiteBackgroundForNtpBackgroundType(
                        NtpBackgroundType.DEFAULT));
        assertFalse(
                NtpCustomizationUtils.shouldApplyWhiteBackgroundForNtpBackgroundType(
                        NtpBackgroundType.CHROME_COLOR));
        assertFalse(
                NtpCustomizationUtils.shouldApplyWhiteBackgroundForNtpBackgroundType(
                        NtpBackgroundType.COLOR_FROM_HEX));

        assertTrue(
                NtpCustomizationUtils.shouldApplyWhiteBackgroundForNtpBackgroundType(
                        NtpBackgroundType.IMAGE_FROM_DISK));
        assertTrue(
                NtpCustomizationUtils.shouldApplyWhiteBackgroundForNtpBackgroundType(
                        NtpBackgroundType.THEME_COLLECTION));
    }

    @Test
    public void testFetchThemeCollectionImage() {
        ImageFetcher imageFetcher = mock(ImageFetcher.class);
        GURL imageUrl = JUnitTestGURLs.URL_1;
        Callback<Bitmap> callback = MockitoHelper.mockCallback();

        NtpCustomizationUtils.fetchThemeCollectionImage(imageFetcher, imageUrl, callback);

        ArgumentCaptor<Params> paramsCaptor = ArgumentCaptor.forClass(ImageFetcher.Params.class);
        verify(imageFetcher).fetchImage(paramsCaptor.capture(), eq(callback));

        ImageFetcher.Params params = paramsCaptor.getValue();
        assertEquals(imageUrl.getSpec(), params.url);
    }

    @Test
    public void testShouldAdjustIconTintForNtp_isLff() {
        NtpCustomizationConfigManager configManager = new NtpCustomizationConfigManager();
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        assertFalse(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ true));

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.THEME_COLLECTION);
        assertFalse(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ true));

        configManager.resetForTesting();
    }

    @Test
    public void testShouldAdjustIconTintForNtp_phone() {
        NtpCustomizationConfigManager configManager = new NtpCustomizationConfigManager();
        NtpCustomizationConfigManager.setInstanceForTesting(configManager);

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.DEFAULT);
        assertFalse(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ false));

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.CHROME_COLOR);
        assertFalse(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ false));

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.COLOR_FROM_HEX);
        assertFalse(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ false));

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.IMAGE_FROM_DISK);
        assertTrue(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ false));

        configManager.setBackgroundTypeForTesting(NtpBackgroundType.THEME_COLLECTION);
        assertTrue(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ false));

        // Verifies that false is returned if the NTP's custom background is disabled by policy.
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertFalse(
                NtpCustomizationUtils.shouldAdjustIconTintForNtp(
                        mWindowAndroid, /* isLff= */ false));

        configManager.resetForTesting();
    }

    @Test
    public void testRemoveCustomizedPrimaryColorFromSharedPreference() {
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);
        assertEquals(
                Integer.valueOf(Color.RED),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        NtpCustomizationUtils.removeCustomizedPrimaryColorFromSharedPreference();
        assertNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
    }

    @Test
    public void testSetAndGetCustomBackgroundInfo() {
        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());

        CustomBackgroundInfo info =
                createCustomBackgroundInfoWithAttributions(JUnitTestGURLs.URL_1);
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(info);

        assertCustomBackgroundInfoEquals(
                info, NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testGetCustomBackgroundInfo_legacyVersion_hasNoAttributions() {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        NTP_CUSTOMIZATION_BACKGROUND_INFO,
                        JUnitTestGURLs.URL_1.getSpec() + "|" + COLLECTION_ID + "|false|true");

        assertCustomBackgroundInfoEquals(
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true,
                        /* attributionLine1= */ null,
                        /* attributionLine2= */ null,
                        GURL.emptyGURL()),
                NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testGetCustomBackgroundInfo_unknownVersion_returnsNull() throws JSONException {
        ChromeSharedPreferences.getInstance()
                .writeString(
                        NTP_CUSTOMIZATION_BACKGROUND_INFO,
                        createCustomBackgroundInfoWithAttributions(JUnitTestGURLs.URL_1)
                                .toJson()
                                .put(
                                        CustomBackgroundInfo.VERSION_KEY,
                                        CustomBackgroundInfoVersion.JSON_V1 + 1)
                                .toString());

        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testGetCustomBackgroundInfo_malformedJson_returnsNull() {
        ChromeSharedPreferences.getInstance()
                .writeString(NTP_CUSTOMIZATION_BACKGROUND_INFO, "{not_json");

        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testGetCustomBackgroundInfo_invalidBackgroundUrl_returnsNull() {
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(
                createCustomBackgroundInfoWithAttributions(GURL.emptyGURL()));
        assertTrue(
                ChromeSharedPreferences.getInstance().contains(NTP_CUSTOMIZATION_BACKGROUND_INFO));

        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testRemoveCustomBackgroundInfoFromSharedPreference() {
        CustomBackgroundInfo info =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true);
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(info);
        NtpCustomizationUtils.removeCustomBackgroundInfoFromSharedPreference();
        assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testCalculateDefaultBackgroundImageInfo() {
        Bitmap bitmap = Bitmap.createBitmap(800, 600, Bitmap.Config.ARGB_8888);
        BackgroundImageInfo info =
                NtpCustomizationUtils.getDefaultBackgroundImageInfo(mContext, bitmap);
        assertNotNull(info);
        assertNotNull(info.getPortraitMatrix());
        assertNotNull(info.getLandscapeMatrix());
    }

    @Test
    public void testSetAndGetIsChromeColorDailyRefreshEnabledToSharedPreference() {
        ChromeSharedPreferences.getInstance()
                .removeKey(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_CHROME_COLOR_DAILY_REFRESH_ENABLED);
        assertFalse(
                NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());

        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(true);
        assertTrue(NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());

        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(false);
        assertFalse(
                NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());
    }

    @Test
    public void testMaybeUpdateDailyRefreshTimestamp_chromeColor() {
        long timestamp = 100;
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();

        // Test case for daily refresh for CHROME_COLOR isn't enabled.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        assertFalse(
                NtpCustomizationUtils.getIsChromeColorDailyRefreshEnabledFromSharedPreference());
        NtpCustomizationUtils.maybeUpdateDailyRefreshTimestamp(
                timestamp, NtpBackgroundType.CHROME_COLOR, /* customBackgroundInfo= */ null);
        assertFalse(prefsManager.contains(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));
        assertEquals(0, NtpCustomizationUtils.getDailyRefreshTimestampToSharedPreference());

        // Test case for daily refresh for CHROME_COLOR enabled.
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(true);
        NtpCustomizationUtils.maybeUpdateDailyRefreshTimestamp(
                timestamp, NtpBackgroundType.CHROME_COLOR, /* customBackgroundInfo= */ null);
        assertEquals(timestamp, NtpCustomizationUtils.getDailyRefreshTimestampToSharedPreference());
    }

    @Test
    public void testMaybeUpdateDailyRefreshTimestamp_themeCollection() {
        long timestamp = 100;
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();

        // Test case for daily refresh for THEME_COLLECTION isn't enabled.
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(JUnitTestGURLs.URL_1, COLLECTION_ID, false, false);
        NtpCustomizationUtils.maybeUpdateDailyRefreshTimestamp(
                timestamp, NtpBackgroundType.THEME_COLLECTION, customBackgroundInfo);
        assertFalse(prefsManager.contains(NTP_CUSTOMIZATION_LAST_DAILY_REFRESH_TIMESTAMP));

        // Test case for daily refresh for THEME_COLLECTION is enabled.
        customBackgroundInfo =
                new CustomBackgroundInfo(JUnitTestGURLs.URL_1, COLLECTION_ID, false, true);
        NtpCustomizationUtils.maybeUpdateDailyRefreshTimestamp(
                timestamp, NtpBackgroundType.THEME_COLLECTION, customBackgroundInfo);
        assertEquals(timestamp, NtpCustomizationUtils.getDailyRefreshTimestampToSharedPreference());
    }

    @Test
    public void testSaveBackgroundInfo_withCustomBackgroundInfo() {
        CustomBackgroundInfo customBackgroundInfo =
                new CustomBackgroundInfo(JUnitTestGURLs.URL_1, COLLECTION_ID, false, true);
        NtpBackgroundDataThemeCollection themeCollectionData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        customBackgroundInfo,
                        /* previewBitmap= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        testSaveBackgroundInfoImpl(themeCollectionData);
    }

    @Test
    public void testSaveBackgroundInfo_withPrecalculatedPrimaryColor() {
        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        Color.RED,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        testSaveBackgroundInfoImpl(uploadImageData);
    }

    @Test
    public void testSaveBackgroundInfo_withUploadImage() {
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        "uniqueHash",
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        testSaveBackgroundInfoImpl(uploadImageData);
    }

    @Test
    public void testSaveBackgroundInfo_withThemeCollection() {
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        NtpBackgroundDataThemeCollection themeCollectionData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        createCustomBackgroundInfo(),
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        "themeHash",
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        testSaveBackgroundInfoImpl(themeCollectionData);
    }

    private void testSaveBackgroundInfoImpl(NtpBackgroundDataImageBase ntpBackgroundImageData) {
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        Matrix portraitMatrix = new Matrix();
        Matrix landscapeMatrix = new Matrix();
        landscapeMatrix.setScale(2.0f, 2.0f);
        BackgroundImageInfo backgroundImageInfo =
                new BackgroundImageInfo(
                        portraitMatrix,
                        landscapeMatrix,
                        /* portraitWindowSize= */ null,
                        /* landscapeWindowSize= */ null);

        NtpCustomizationUtils.saveBackgroundInfo(
                ntpBackgroundImageData, bitmap, backgroundImageInfo);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        File expectedSavedFile;
        if (ntpBackgroundImageData.getFileIdHash() != null) {
            expectedSavedFile =
                    NtpCustomizationUtils.createThemeImageFileInDir(
                            ntpBackgroundImageData.getFileIdHash(),
                            ntpBackgroundImageData.getImageDirName(),
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        } else {
            expectedSavedFile =
                    NtpCustomizationUtils.createBackgroundImageFile(
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        }
        assertTrue(expectedSavedFile.exists());

        CustomBackgroundInfo customBackgroundInfo =
                ntpBackgroundImageData.getCustomBackgroundInfo();
        if (customBackgroundInfo != null) {
            CustomBackgroundInfo restoredInfo =
                    NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference();
            assertEquals(customBackgroundInfo.backgroundUrl, restoredInfo.backgroundUrl);
            assertEquals(customBackgroundInfo.collectionId, restoredInfo.collectionId);
            assertEquals(customBackgroundInfo.isUploadedImage, restoredInfo.isUploadedImage);
            assertEquals(
                    customBackgroundInfo.isDailyRefreshEnabled, restoredInfo.isDailyRefreshEnabled);
        } else {
            assertNull(NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
        }

        assertNotNull(ntpBackgroundImageData.getPrimaryColor());
        assertEquals(
                ntpBackgroundImageData.getPrimaryColor(),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());

        BackgroundImageInfo restoredMatrices = NtpCustomizationUtils.readNtpBackgroundImageInfo();
        assertNotNull(restoredMatrices);
        assertEquals(portraitMatrix, restoredMatrices.getPortraitMatrix());
        assertEquals(landscapeMatrix, restoredMatrices.getLandscapeMatrix());

        // Clean up
        if (ntpBackgroundImageData != null && ntpBackgroundImageData.getFileIdHash() != null) {
            NtpCustomizationUtils.deleteThemeImageFileDir(
                    ntpBackgroundImageData.getImageDirName(),
                    ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        } else {
            NtpCustomizationUtils.maybeDeleteFile(expectedSavedFile);
        }
        NtpCustomizationUtils.resetSharedPreferenceForTesting();
    }

    @Test
    public void testSaveBackgroundInfo_noColorAndNoBitmap_clearsStalePrimaryColor() {
        // The color of the background that is being replaced.
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);

        // A theme collection whose bitmap has already been saved on this device is passed a null
        // bitmap, so there is nothing to extract a color from.
        String themeHash = "themeHash";
        NtpBackgroundDataThemeCollection themeCollectionData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        createCustomBackgroundInfo(),
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        themeHash,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        NtpCustomizationUtils.saveBackgroundInfo(
                themeCollectionData,
                /* bitmap= */ null,
                new BackgroundImageInfo(
                        new Matrix(),
                        new Matrix(),
                        /* portraitWindowSize= */ null,
                        /* landscapeWindowSize= */ null));
        RobolectricUtil.runAllBackgroundAndUi();

        // The replaced background's color must not be left behind for this one.
        assertNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        assertNull(themeCollectionData.getPrimaryColor());

        NtpCustomizationUtils.resetSharedPreferenceForTesting();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testCommitThemeCollectionDailyRefresh_syncDisabled_movesToMainFile() {
        setUpDailyRefreshRotationToCommit();
        File mainFile =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertFalse(mainFile.exists());

        NtpCustomizationUtils.commitThemeCollectionDailyRefresh(
                mOnDailyRefreshImageMoved, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        assertDailyRefreshCommitted();
        assertEquals(
                mainFile.getAbsolutePath(),
                NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        assertTrue(mainFile.exists());
        assertFalse(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                        .exists());
        verify(mOnDailyRefreshImageMoved, never()).onResult(any());
    }

    @Test
    public void testCommitThemeCollectionDailyRefresh_noPrimaryColor_clearsCurrentColor() {
        setUpDailyRefreshRotationToCommit();
        NtpCustomizationUtils.removeDailyRefreshCustomizedPrimaryColorFromSharedPreference();

        NtpCustomizationUtils.commitThemeCollectionDailyRefresh(
                mOnDailyRefreshImageMoved, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
    }

    @Test
    public void testCommitThemeCollectionDailyRefresh_noDailyRefreshInfo_doesNothing() {
        File previousFile = setUpDailyRefreshRotationToCommit();
        NtpCustomizationUtils.removeDailyRefreshCustomBackgroundInfoFromSharedPreference();

        NtpCustomizationUtils.commitThemeCollectionDailyRefresh(
                mOnDailyRefreshImageMoved, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        // The current background and its image file are untouched.
        assertEquals(
                PREVIOUS_IMAGE_URL,
                NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference().backgroundUrl);
        assertEquals(
                previousFile.getAbsolutePath(),
                NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        assertEquals(
                Integer.valueOf(Color.RED),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        assertTrue(previousFile.exists());
        verify(mOnDailyRefreshImageMoved, never()).onResult(any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testCommitThemeCollectionDailyRefresh_syncEnabled_movesImageAndNotifiesCallback() {
        setUpDailyRefreshRotationToCommit();
        File rotatedFile = getThemeCollectionImageFile(ROTATED_IMAGE_URL);
        assertFalse(rotatedFile.exists());

        NtpCustomizationUtils.commitThemeCollectionDailyRefresh(
                mOnDailyRefreshImageMoved, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        assertDailyRefreshCommitted();
        assertEquals(
                rotatedFile.getAbsolutePath(),
                NtpCustomizationUtils.getBackgroundImageFilePathFromSharedPreference());
        assertTrue(rotatedFile.exists());
        assertFalse(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                        .exists());
        assertFalse(
                NtpCustomizationUtils.createBackgroundImageFile(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                        .exists());

        verify(mOnDailyRefreshImageMoved).onResult(mRotatedDataCaptor.capture());
        NtpBackgroundDataThemeCollection rotatedData = mRotatedDataCaptor.getValue();
        assertCustomBackgroundInfoEquals(
                createRotatedDailyRefreshInfo(), rotatedData.getCustomBackgroundInfo());
        assertEquals(
                NtpCustomizationUtils.getFileIdHashFromUrl(ROTATED_IMAGE_URL),
                rotatedData.getFileIdHash());
        assertEquals(Integer.valueOf(DAILY_REFRESH_PRIMARY_COLOR), rotatedData.getPrimaryColor());
        assertEquals(createPrefetchedImageInfo(), rotatedData.getBackgroundImageInfo());
        assertTrue(rotatedData.isBitmapSaved());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NEW_TAB_PAGE_CUSTOMIZATION_THEME_SYNC)
    public void testCommitThemeCollectionDailyRefresh_noDailyRefreshFile_doesNotNotifyCallback() {
        setUpDailyRefreshRotationToCommit();
        NtpCustomizationUtils.maybeDeleteFile(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));

        NtpCustomizationUtils.commitThemeCollectionDailyRefresh(
                mOnDailyRefreshImageMoved, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();

        assertDailyRefreshCommitted();
        assertFalse(getThemeCollectionImageFile(ROTATED_IMAGE_URL).exists());
        verify(mOnDailyRefreshImageMoved, never()).onResult(any());
    }

    @Test
    public void testSaveAndReadDailyRefreshBackgroundImage() {
        // Saves the bitmap to a file on the disk.
        Bitmap bitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        File dailyRefreshFile =
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, dailyRefreshFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        // Reads the bitmap from the file.
        Bitmap bitmapResult = NtpCustomizationUtils.readNtpBackgroundImageImpl(dailyRefreshFile);

        // Verifies that the bitmap read from the file matches the original bitmap.
        assertTrue(bitmap.sameAs(bitmapResult));
    }

    @Test
    public void testSetAndGetDailyRefreshCustomBackgroundInfo() {
        assertNull(NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference());

        CustomBackgroundInfo info =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        /* collectionId= */ "daily_id",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true);
        NtpCustomizationUtils.setDailyRefreshCustomBackgroundInfoToSharedPreference(info);

        CustomBackgroundInfo restoredInfo =
                NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference();
        assertEquals(JUnitTestGURLs.URL_1, restoredInfo.backgroundUrl);
        assertEquals("daily_id", restoredInfo.collectionId);
        assertFalse(restoredInfo.isUploadedImage);
        assertTrue(restoredInfo.isDailyRefreshEnabled);

        NtpCustomizationUtils.removeDailyRefreshCustomBackgroundInfoFromSharedPreference();
        assertNull(NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference());
    }

    @Test
    public void testDailyRefreshBackgroundImageInfo() {
        Matrix portrait = new Matrix();
        portrait.setTranslate(10, 10);
        Matrix landscape = new Matrix();
        landscape.setScale(2, 2);

        Point portraitSize = new Point(1080, 1920);
        Point landscapeSize = new Point(2000, 1080);
        BackgroundImageInfo info =
                new BackgroundImageInfo(portrait, landscape, portraitSize, landscapeSize);

        NtpCustomizationUtils.updateDailyRefreshBackgroundImageInfo(info);

        BackgroundImageInfo restoredInfo =
                NtpCustomizationUtils.readDailyRefreshNtpBackgroundImageInfo();
        assertNotNull(restoredInfo);
        assertEquals(info.getPortraitInfoString(), restoredInfo.getPortraitInfoString());
        assertEquals(info.getLandscapeInfoString(), restoredInfo.getLandscapeInfoString());

        NtpCustomizationUtils.removeDailyRefreshNtpBackgroundImageInfo();
        assertNull(NtpCustomizationUtils.readDailyRefreshNtpBackgroundImageInfo());
    }

    @Test
    public void testDailyRefreshCustomizedPrimaryColor() {
        assertNull(
                NtpCustomizationUtils.getDailyRefreshCustomizedPrimaryColorFromSharedPreference());

        int color = Color.RED;
        NtpCustomizationUtils.setDailyRefreshCustomizedPrimaryColorToSharedPreference(color);
        assertEquals(
                Integer.valueOf(color),
                NtpCustomizationUtils.getDailyRefreshCustomizedPrimaryColorFromSharedPreference());

        // Verify Color.WHITE (-1) is preserved and not treated as unset.
        NtpCustomizationUtils.setDailyRefreshCustomizedPrimaryColorToSharedPreference(Color.WHITE);
        assertEquals(
                Integer.valueOf(Color.WHITE),
                NtpCustomizationUtils.getDailyRefreshCustomizedPrimaryColorFromSharedPreference());

        NtpCustomizationUtils.removeDailyRefreshCustomizedPrimaryColorFromSharedPreference();
        assertNull(
                NtpCustomizationUtils.getDailyRefreshCustomizedPrimaryColorFromSharedPreference());
    }

    @Test
    public void testSaveDailyRefreshBackgroundInfo() throws IOException {
        CustomBackgroundInfo customBackgroundInfo = startSavingDailyRefreshBackgroundInfo();

        // Nothing is saved until the image file has been written.
        assertNoDailyRefreshDataSaved();

        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.
        assertDailyRefreshDataSaved(customBackgroundInfo);
        assertIsJpegFile(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
    }

    @Test
    public void testSaveDailyRefreshBackgroundInfo_backgroundClearedBeforeImageSaved() {
        startSavingDailyRefreshBackgroundInfo();

        // E.g., the user selects a Chrome color.
        NtpCustomizationUtils.removeAllNtpBackgroundDataFromSharedPreference();
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        assertNoDailyRefreshDataSaved();
    }

    @Test
    public void testSaveDailyRefreshBackgroundInfo_collectionChangedBeforeImageSaved() {
        startSavingDailyRefreshBackgroundInfo();

        // The user selects another theme collection with daily refresh.
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_2,
                        /* collectionId= */ "other_id",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true));
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        assertNoDailyRefreshDataSaved();
    }

    @Test
    public void testSaveDailyRefreshBackgroundInfo_writeFailed() {
        // The image can't be written to a directory.
        assertTrue(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                        .mkdir());

        startSavingDailyRefreshBackgroundInfo();
        RobolectricUtil.runAllBackgroundAndUi(); // Wait for async file operations.

        assertNoDailyRefreshDataSaved();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testGetSearchBoxHeight_auroraEnabled() {
        testGetSearchBoxHeightImpl(/* isAuroraEnabled= */ true);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testGetSearchBoxHeight_auroraDisabled() {
        testGetSearchBoxHeightImpl(/* isAuroraEnabled= */ false);
    }

    private void testGetSearchBoxHeightImpl(boolean isAuroraEnabled) {
        int searchBoxHeightTall =
                mResources.getDimensionPixelSize(R.dimen.ntp_search_box_height_tall);
        int searchBoxHeight = mResources.getDimensionPixelSize(R.dimen.ntp_search_box_height);

        // Test case 1: Tall search box.
        int expectedHeight = searchBoxHeightTall;
        int actualHeight =
                NtpCustomizationUtils.getSearchBoxHeight(mResources, /* showSearchBoxTall= */ true);
        assertEquals(expectedHeight, actualHeight);

        // Test case 2: Regular search box.
        expectedHeight = isAuroraEnabled ? searchBoxHeightTall : searchBoxHeight;
        actualHeight =
                NtpCustomizationUtils.getSearchBoxHeight(
                        mResources, /* showSearchBoxTall= */ false);
        assertEquals(expectedHeight, actualHeight);
    }

    @Test
    public void testShouldUseEditIconWithGreyBackground_disabledByPolicy() {
        NtpCustomizationPolicyManager policyManager = mock(NtpCustomizationPolicyManager.class);
        NtpCustomizationPolicyManager.setInstanceForTesting(policyManager);
        when(policyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        when(mConfigManager.getBackgroundType()).thenReturn(NtpBackgroundType.DEFAULT);
        assertFalse(NtpCustomizationUtils.shouldUseEditIconWithGreyBackground());

        when(mConfigManager.getBackgroundType()).thenReturn(NtpBackgroundType.CHROME_COLOR);
        assertFalse(NtpCustomizationUtils.shouldUseEditIconWithGreyBackground());

        when(mConfigManager.getBackgroundType()).thenReturn(NtpBackgroundType.COLOR_FROM_HEX);
        assertFalse(NtpCustomizationUtils.shouldUseEditIconWithGreyBackground());

        when(mConfigManager.getBackgroundType()).thenReturn(NtpBackgroundType.IMAGE_FROM_DISK);
        assertFalse(NtpCustomizationUtils.shouldUseEditIconWithGreyBackground());

        when(mConfigManager.getBackgroundType()).thenReturn(NtpBackgroundType.THEME_COLLECTION);
        assertFalse(NtpCustomizationUtils.shouldUseEditIconWithGreyBackground());
    }

    @Test
    public void testCreateNtpCustomizationButton_greyBackground() {
        when(mConfigManager.getBackgroundType()).thenReturn(IMAGE_FROM_DISK);
        View.OnClickListener listener = mock(View.OnClickListener.class);

        ImageButton button = NtpCustomizationUtils.createNtpCustomizationButton(mContext, listener);

        assertNotNull(button);
        assertEquals(R.drawable.ic_edit_24dp, shadowOf(button.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.edit_icon_circle_background,
                shadowOf(button.getBackground()).getCreatedFromResId());
        assertEquals(
                mContext.getString(R.string.ntp_customization_title),
                button.getContentDescription());
        assertEquals(ColorStateList.valueOf(Color.WHITE), button.getImageTintList());
        assertEquals(
                ColorStateList.valueOf(
                        ContextCompat.getColor(
                                mContext,
                                R.color.ntp_customization_edit_icon_color_in_grey_background)),
                ViewCompat.getBackgroundTintList(button));

        button.performClick();
        verify(listener).onClick(button);
    }

    @Test
    public void testCreateNtpCustomizationButton_defaultBackground() {
        when(mConfigManager.getBackgroundType()).thenReturn(DEFAULT);
        View.OnClickListener listener = mock(View.OnClickListener.class);

        ImageButton button = NtpCustomizationUtils.createNtpCustomizationButton(mContext, listener);

        assertNotNull(button);
        assertEquals(R.drawable.ic_edit_24dp, shadowOf(button.getDrawable()).getCreatedFromResId());
        assertEquals(
                R.drawable.edit_icon_circle_background,
                shadowOf(button.getBackground()).getCreatedFromResId());
        assertEquals(
                mContext.getString(R.string.ntp_customization_title),
                button.getContentDescription());
        assertEquals(
                ColorStateList.valueOf(getDefaultIconColor(mContext)), button.getImageTintList());
        assertNull(ViewCompat.getBackgroundTintList(button));
    }

    @Test
    public void testGetContentBasedSeedColor() {
        // Test with a small bitmap.
        Bitmap smallBitmap =
                Bitmap.createBitmap(/* width= */ 50, /* height= */ 50, Bitmap.Config.ARGB_8888);
        // A bitmap with no vibrant color (Robolectric's shadow Bitmap defaults to transparent)
        // does not yield null: every low-chroma candidate is filtered out and Material falls back
        // to a fixed color.
        assertEquals(
                Integer.valueOf(MATERIAL_SCORE_FALLBACK_COLOR),
                NtpCustomizationUtils.getContentBasedSeedColor(smallBitmap));

        // Erase to a real color so the rest asserts a true extraction rather than that fallback.
        smallBitmap.eraseColor(Color.RED);
        assertEquals(
                Integer.valueOf(Color.RED),
                NtpCustomizationUtils.getContentBasedSeedColor(smallBitmap));

        // Test with a large bitmap.
        Bitmap largeBitmap =
                Bitmap.createBitmap(/* width= */ 200, /* height= */ 200, Bitmap.Config.ARGB_8888);
        largeBitmap.eraseColor(Color.BLUE);
        assertEquals(
                Integer.valueOf(Color.BLUE),
                NtpCustomizationUtils.getContentBasedSeedColor(largeBitmap));
    }

    @Test
    public void testGetBitmapFromUriAsync_SingleReadSuccess() throws IOException {
        String fileName = TEST_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        byte[] bitmapBytes = new byte[] {1, 2, 3, 4, 5};
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        setupMockInputStream(contentResolver, uri, bitmapBytes);
        Bitmap mockBitmap = setupMockJniDecodeSuccess();

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(contentResolver).openInputStream(uri);
        verify(mMockJni).decodeImage(eq(bitmapBytes), any());
        verify(callback).onImageLoaded(eq(mockBitmap), eq(expectedFileIdHash));
    }

    @Test
    public void testGetBitmapFromUriAsync_ExceedsMaxSizeCap() throws IOException {
        String fileName = LARGE_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        byte[] largeBytes = new byte[25 * 1024 * 1024 + 100];
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        setupMockInputStream(contentResolver, uri, largeBytes);

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(contentResolver).openInputStream(uri);
        verify(mMockJni, never()).decodeImage(any(), any());
        verify(callback).onImageLoaded(isNull(), eq(expectedFileIdHash));
    }

    @Test
    public void testGetBitmapFromUriAsync_StreamIOException() throws IOException {
        String fileName = ERROR_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        String errorMessage = STREAM_ERROR_MESSAGE;
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        when(contentResolver.openInputStream(uri))
                .thenThrow(new FileNotFoundException(errorMessage));

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(mMockJni, never()).decodeImage(any(), any());
        verify(callback).onImageLoaded(isNull(), eq(expectedFileIdHash));
    }

    @Test
    public void testGetBitmapFromUriAsync_DecodingFailed() throws IOException {
        String fileName = INVALID_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        byte[] bitmapBytes = new byte[] {1, 2, 3};
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        setupMockInputStream(contentResolver, uri, bitmapBytes);

        doAnswer(
                        invocation -> {
                            Callback<Bitmap> callback = invocation.getArgument(1);
                            callback.onResult(null);
                            return null;
                        })
                .when(mMockJni)
                .decodeImage(any(), any());

        NtpCustomizationUtils.OnImageLoadedCallback imageLoadedCallback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(mMockJni).decodeImage(eq(bitmapBytes), any());
        verify(imageLoadedCallback).onImageLoaded(isNull(), eq(expectedFileIdHash));
    }

    @Test
    public void testGetBitmapFromUriAsync_NullInputStream() throws IOException {
        String fileName = NULL_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        when(contentResolver.openInputStream(uri)).thenReturn(null);

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(mMockJni, never()).decodeImage(any(), any());
        verify(callback).onImageLoaded(isNull(), eq(expectedFileIdHash));
    }

    @Test
    public void testGetBitmapFromUriAsync_AssetFileDescriptorExceedsMaxSize() throws IOException {
        String fileName = LARGE_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        AssetFileDescriptor afd =
                setupMockAssetFileDescriptor(contentResolver, uri, 25 * 1024 * 1024 + 100L);

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(afd).getLength();
        verify(contentResolver, never()).openInputStream(any());
        verify(mMockJni, never()).decodeImage(any(), any());
        verify(callback).onImageLoaded(isNull(), eq(expectedFileIdHash));
    }

    @Test
    public void testGetBitmapFromUriAsync_AssetFileDescriptorNormalSize() throws IOException {
        byte[] bitmapBytes = new byte[] {10, 20, 30};
        runAssetFileDescriptorSuccessTest((long) bitmapBytes.length, bitmapBytes);
    }

    @Test
    public void testGetBitmapFromUriAsync_AssetFileDescriptorUnknownLength() throws IOException {
        byte[] bitmapBytes = new byte[] {40, 50, 60};
        runAssetFileDescriptorSuccessTest(AssetFileDescriptor.UNKNOWN_LENGTH, bitmapBytes);
    }

    @Test
    public void testGetBitmapFromUriAsync_AssetFileDescriptorException() throws IOException {
        String fileName = TEST_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        byte[] bitmapBytes = new byte[] {70, 80, 90};
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        when(contentResolver.openAssetFileDescriptor(uri, "r"))
                .thenThrow(new FileNotFoundException(STREAM_ERROR_MESSAGE));
        setupMockInputStream(contentResolver, uri, bitmapBytes);
        Bitmap mockBitmap = setupMockJniDecodeSuccess();

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(contentResolver).openInputStream(uri);
        verify(mMockJni).decodeImage(eq(bitmapBytes), any());
        verify(callback).onImageLoaded(eq(mockBitmap), eq(expectedFileIdHash));
    }

    @Test
    public void testLastApplyThemeTimestamp() {
        long timestamp = 12345L;
        NtpCustomizationUtils.setLastApplyThemeTimestampToSharedPreference(timestamp);
        assertEquals(
                timestamp, NtpCustomizationUtils.getLastApplyThemeTimestampFromSharedPreference());
    }

    @Test
    public void testThemeTipBottomSheetShownTimestamp() {
        Profile profile = mock(Profile.class);
        Profile incognitoProfile = mock(Profile.class);
        when(profile.getOriginalProfile()).thenReturn(profile);
        when(incognitoProfile.getOriginalProfile()).thenReturn(profile);
        PrefService prefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(profile, prefService);

        assertFalse(NtpCustomizationUtils.isThemeTipBottomSheetShown(profile));
        assertEquals(0, NtpCustomizationUtils.getThemeTipBottomSheetShownTimestamp(profile));

        long timestamp = 100L;
        NtpCustomizationUtils.setThemeTipBottomSheetShownTimestamp(profile, timestamp);
        assertEquals(
                timestamp, NtpCustomizationUtils.getThemeTipBottomSheetShownTimestamp(profile));
        assertTrue(NtpCustomizationUtils.isThemeTipBottomSheetShown(profile));
        // Off-the-record profiles share the value of their original profile.
        assertTrue(NtpCustomizationUtils.isThemeTipBottomSheetShown(incognitoProfile));

        NtpCustomizationUtils.resetThemeTipBottomSheetShownTimestampForTesting(profile);
        assertFalse(NtpCustomizationUtils.isThemeTipBottomSheetShown(profile));
    }

    @Test
    public void testThemeSnackbarShown() {
        Profile profile = mock(Profile.class);
        Profile incognitoProfile = mock(Profile.class);
        when(profile.getOriginalProfile()).thenReturn(profile);
        when(incognitoProfile.getOriginalProfile()).thenReturn(profile);
        PrefService prefService = PrefService.createForTesting();
        UserPrefs.setPrefServiceForTesting(profile, prefService);

        assertFalse(NtpCustomizationUtils.isThemeSnackbarShown(profile));

        NtpCustomizationUtils.setThemeSnackbarShown(incognitoProfile, true);
        assertTrue(NtpCustomizationUtils.isThemeSnackbarShown(profile));
        assertTrue(prefService.getBoolean(Pref.NTP_CUSTOMIZATION_THEME_SNACKBAR_SHOWN));
    }

    @Test
    public void testGetFileIdHashFromFilePath() {
        assertNull(NtpCustomizationUtils.getFileIdHashFromFilePath(null));
        assertNull(NtpCustomizationUtils.getFileIdHashFromFilePath(""));
        assertNull(
                NtpCustomizationUtils.getFileIdHashFromFilePath(
                        "/path/to/" + NtpCustomizationUtils.NTP_BACKGROUND_IMAGE_FILE));
        assertEquals(
                "image_for_testing.jpg",
                NtpCustomizationUtils.getFileIdHashFromFilePath("/path/to/image_for_testing.jpg"));
    }

    private NtpCustomizationUtils.OnImageLoadedCallback loadBitmapFromUriForTesting(
            Uri uri, String fileName, ContentResolver contentResolver) {
        Context context = spy(mContext);
        when(context.getContentResolver()).thenReturn(contentResolver);
        when(uri.toString()).thenReturn(fileName);

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                mock(NtpCustomizationUtils.OnImageLoadedCallback.class);
        NtpCustomizationUtils.getBitmapFromUriAsync(context, uri, callback);
        RobolectricUtil.runAllBackgroundAndUi();
        return callback;
    }

    private AssetFileDescriptor setupMockAssetFileDescriptor(
            ContentResolver contentResolver, Uri uri, long length) throws IOException {
        AssetFileDescriptor afd = mock(AssetFileDescriptor.class);
        when(contentResolver.openAssetFileDescriptor(uri, "r")).thenReturn(afd);
        when(afd.getLength()).thenReturn(length);
        return afd;
    }

    private void setupMockInputStream(ContentResolver contentResolver, Uri uri, byte[] data)
            throws IOException {
        when(contentResolver.openInputStream(uri))
                .thenAnswer(invocation -> new ByteArrayInputStream(data));
    }

    private Bitmap setupMockJniDecodeSuccess() {
        Bitmap mockBitmap = Bitmap.createBitmap(100, 100, Bitmap.Config.ARGB_8888);
        doAnswer(
                        invocation -> {
                            Callback<Bitmap> callback = invocation.getArgument(1);
                            callback.onResult(mockBitmap);
                            return null;
                        })
                .when(mMockJni)
                .decodeImage(any(), any());
        return mockBitmap;
    }

    private void runAssetFileDescriptorSuccessTest(long afdLength, byte[] bitmapBytes)
            throws IOException {
        String fileName = TEST_FILE_NAME;
        String expectedFileIdHash =
                HashUtil.getSha256Hash(new HashUtil.Params(fileName + FILE_ID_HASH_SUFFIX));
        Uri uri = mock(Uri.class);
        ContentResolver contentResolver = mock(ContentResolver.class);
        AssetFileDescriptor afd = setupMockAssetFileDescriptor(contentResolver, uri, afdLength);
        setupMockInputStream(contentResolver, uri, bitmapBytes);
        Bitmap mockBitmap = setupMockJniDecodeSuccess();

        NtpCustomizationUtils.OnImageLoadedCallback callback =
                loadBitmapFromUriForTesting(uri, fileName, contentResolver);

        verify(afd).getLength();
        verify(contentResolver).openInputStream(uri);
        verify(mMockJni).decodeImage(eq(bitmapBytes), any());
        verify(callback).onImageLoaded(eq(mockBitmap), eq(expectedFileIdHash));
    }

    @Test
    public void testGetFileIdHashFromUrl() {
        assertNull(NtpCustomizationUtils.getFileIdHashFromUrl(/* url= */ null));
        assertNull(NtpCustomizationUtils.getFileIdHashFromUrl(GURL.emptyGURL()));
        assertNull(NtpCustomizationUtils.getFileIdHashFromUrl(JUnitTestGURLs.INVALID_URL));

        // A URL with only a root path "/" still gets a valid file name.
        assertEquals(
                "bb68db1cad2e167ad64ae238ad107f5a7147e50563c9062ada1f66415e042b02",
                NtpCustomizationUtils.getFileIdHashFromUrl(JUnitTestGURLs.URL_1));

        // Different hosts with the same path get different file names.
        String red1Hash = NtpCustomizationUtils.getFileIdHashFromUrl(JUnitTestGURLs.RED_1);
        String blue1Hash = NtpCustomizationUtils.getFileIdHashFromUrl(JUnitTestGURLs.BLUE_1);
        assertNotNull(red1Hash);
        assertNotNull(blue1Hash);
        assertNotEquals(red1Hash, blue1Hash);

        // Different query strings with the same path get different file names.
        String searchHash = NtpCustomizationUtils.getFileIdHashFromUrl(JUnitTestGURLs.SEARCH_URL);
        String search2Hash =
                NtpCustomizationUtils.getFileIdHashFromUrl(JUnitTestGURLs.SEARCH_2_URL);
        assertNotNull(searchHash);
        assertNotNull(search2Hash);
        assertNotEquals(searchHash, search2Hash);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testApplyWhiteBackgroundAndShadow_NtpAuroraEnabled() {
        FrameLayout container = new FrameLayout(mContext);
        container.setLayoutParams(
                new ViewGroup.MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        View searchBox = new View(mContext);

        NtpCustomizationUtils.applyWhiteBackgroundAndShadow(
                mContext, container, searchBox, /* applyWhiteBackground= */ true);
        float expectedElevation =
                mContext.getResources().getDimensionPixelSize(R.dimen.fake_search_box_elevation);
        int expectedLateralPadding =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.search_box_padding_for_shadow_lateral);

        assertEquals(expectedElevation, searchBox.getElevation(), 0.01f);
        assertEquals(expectedLateralPadding, container.getPaddingLeft());
        assertEquals(expectedLateralPadding, container.getPaddingRight());
        assertFalse(container.getClipToPadding());
        assertFalse(container.getClipChildren());

        // Container without layoutParams should return early without modifying padding.
        FrameLayout containerWithoutParams = new FrameLayout(mContext);
        NtpCustomizationUtils.applyWhiteBackgroundAndShadow(
                mContext, containerWithoutParams, searchBox, /* applyWhiteBackground= */ true);
        assertEquals(0, containerWithoutParams.getPaddingLeft());
        assertEquals(0, containerWithoutParams.getPaddingRight());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.NTP_AURORA)
    public void testApplyWhiteBackgroundAndShadow_NtpAuroraDisabled() {
        FrameLayout container = new FrameLayout(mContext);
        container.setLayoutParams(
                new ViewGroup.MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        View searchBox = new View(mContext);

        NtpCustomizationUtils.applyWhiteBackgroundAndShadow(
                mContext, container, searchBox, /* applyWhiteBackground= */ true);

        assertEquals(0f, searchBox.getElevation(), 0.01f);
        assertEquals(0, container.getPaddingLeft());
        assertEquals(0, container.getPaddingRight());
        assertTrue(container.getClipToPadding());
        assertTrue(container.getClipChildren());
    }

    @Test
    public void testApplyShadow() {
        FrameLayout container = new FrameLayout(mContext);
        View searchBox = new View(mContext);

        // Verifies elevation is applied and clipping is disabled when Aurora is enabled.
        NtpCustomizationUtils.applyShadow(
                mContext, container, searchBox, /* isNtpAuroraEnabled= */ true);
        float expectedElevation =
                mContext.getResources().getDimensionPixelSize(R.dimen.fake_search_box_elevation);
        assertEquals(expectedElevation, searchBox.getElevation(), 0.01f);
        assertFalse(container.getClipToPadding());
        assertFalse(container.getClipChildren());

        // Verifies clipping is restored when Aurora is disabled.
        searchBox.setElevation(0f);
        NtpCustomizationUtils.applyShadow(
                mContext, container, searchBox, /* isNtpAuroraEnabled= */ false);
        assertEquals(0f, searchBox.getElevation(), 0.01f);
        assertTrue(container.getClipToPadding());
        assertTrue(container.getClipChildren());
    }

    @Test
    public void testApplyShadowImpl() {
        View view = new View(mContext);

        NtpCustomizationUtils.applyShadowImpl(mContext, view);
        float expectedElevation =
                mContext.getResources().getDimensionPixelSize(R.dimen.fake_search_box_elevation);
        assertEquals(expectedElevation, view.getElevation(), 0.01f);
    }

    @Test
    public void testUpdateSearchBoxPaddingAndMarginForShadow() {
        FrameLayout container = new FrameLayout(mContext);
        container.setLayoutParams(
                new ViewGroup.MarginLayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        // Verifies lateral padding is applied when shadow is enabled.
        NtpCustomizationUtils.updateSearchBoxPaddingAndMarginForShadow(
                mContext, container, /* applyShadow= */ true);
        int expectedLateralPadding =
                mContext.getResources()
                        .getDimensionPixelSize(R.dimen.search_box_padding_for_shadow_lateral);
        assertEquals(expectedLateralPadding, container.getPaddingLeft());
        assertEquals(expectedLateralPadding, container.getPaddingRight());

        // Verifies lateral padding is reset to 0 when shadow is disabled.
        NtpCustomizationUtils.updateSearchBoxPaddingAndMarginForShadow(
                mContext, container, /* applyShadow= */ false);
        assertEquals(0, container.getPaddingLeft());
        assertEquals(0, container.getPaddingRight());

        // Container without layoutParams should return early without modifying padding.
        FrameLayout containerWithoutParams = new FrameLayout(mContext);
        NtpCustomizationUtils.updateSearchBoxPaddingAndMarginForShadow(
                mContext, containerWithoutParams, /* applyShadow= */ true);
        assertEquals(0, containerWithoutParams.getPaddingLeft());
        assertEquals(0, containerWithoutParams.getPaddingRight());
    }

    @Test
    public void testIsSyncedBackgroundPersisted_default() {
        assertTrue(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        /* syncedBackgroundData= */ null));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ false)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createThemeCollectionCandidate(
                                createCustomBackgroundInfo(), /* primaryColor= */ null)));
    }

    @Test
    public void testIsSyncedBackgroundPersisted_chromeColor() {
        persistChromeColor(NtpThemeColorId.NTP_COLORS_BLUE, /* isDailyRefreshEnabled= */ false);

        assertTrue(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ false)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_AQUA,
                                /* isDailyRefreshEnabled= */ false)));
        // Same color, but refreshed daily on the other device.
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ true)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        /* syncedBackgroundData= */ null));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createThemeCollectionCandidate(
                                createCustomBackgroundInfo(), /* primaryColor= */ null)));
        // An invalid persisted color ID does not match.
        persistChromeColor(NtpThemeColorId.NUM_ENTRIES, /* isDailyRefreshEnabled= */ false);
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ false)));
    }

    @Test
    public void testIsSyncedBackgroundPersisted_chromeColorDailyRefresh() {
        persistChromeColor(NtpThemeColorId.NTP_COLORS_BLUE, /* isDailyRefreshEnabled= */ true);

        // The daily refresh rotates the color on each device, so the color doesn't matter.
        assertTrue(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ true)));
        assertTrue(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_AQUA,
                                /* isDailyRefreshEnabled= */ true)));
        // Same color, but static on the other device.
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ false)));
    }

    @Test
    public void testIsSyncedBackgroundPersisted_themeCollection() {
        CustomBackgroundInfo info = createCustomBackgroundInfo();
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.THEME_COLLECTION);
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(info);
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);

        // Same theme and color. Built without a bitmap, image info or file ID hash, since only the
        // theme identity and color are compared.
        assertTrue(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createThemeCollectionCandidate(info, Color.RED)));
        // Same theme, different color.
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createThemeCollectionCandidate(info, Color.BLUE)));
        // Same theme, unknown color (e.g. synced from iOS).
        assertTrue(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createThemeCollectionCandidate(info, /* primaryColor= */ null)));
        // Different theme.
        CustomBackgroundInfo otherInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_2,
                        /* collectionId= */ "other_id",
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createThemeCollectionCandidate(otherInfo, Color.RED)));
        // Different type.
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createColorData(
                                NtpThemeColorId.NTP_COLORS_BLUE,
                                /* isDailyRefreshEnabled= */ false)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        /* syncedBackgroundData= */ null));
    }

    @Test
    public void testIsSyncedBackgroundPersisted_customizedColor() {
        NtpBackgroundDataCustomizedColor customizedColorData =
                createCustomizedColorData(Color.RED, Color.GREEN, Color.BLUE, Color.YELLOW);
        // Nothing is persisted yet.
        assertFalse(NtpCustomizationUtils.isSyncedBackgroundPersisted(customizedColorData));

        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.COLOR_FROM_HEX);
        NtpCustomizationUtils.saveThemeColorFromHexInfoToSharedPreference(
                customizedColorData.getNtpThemeColorFromHexInfo());

        assertTrue(NtpCustomizationUtils.isSyncedBackgroundPersisted(customizedColorData));
        // Each of the four colors is compared.
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createCustomizedColorData(
                                Color.BLACK, Color.GREEN, Color.BLUE, Color.YELLOW)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createCustomizedColorData(
                                Color.RED, Color.BLACK, Color.BLUE, Color.YELLOW)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createCustomizedColorData(
                                Color.RED, Color.GREEN, Color.BLACK, Color.YELLOW)));
        assertFalse(
                NtpCustomizationUtils.isSyncedBackgroundPersisted(
                        createCustomizedColorData(
                                Color.RED, Color.GREEN, Color.BLUE, Color.BLACK)));
        // A missing persisted color key does not match.
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_COLOR_DARK);
        assertFalse(NtpCustomizationUtils.isSyncedBackgroundPersisted(customizedColorData));
    }

    @Test
    public void testShouldSkipOsThemeColor_andPolicyReset() {
        SharedPreferencesManager prefsManager = ChromeSharedPreferences.getInstance();
        assertFalse(NtpCustomizationUtils.shouldSkipOsThemeColor());

        NtpCustomizationUtils.setShouldSkipOsThemeColor(true);
        assertTrue(
                prefsManager.readBoolean(
                        ChromePreferenceKeys.NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR, false));
        assertTrue(NtpCustomizationUtils.shouldSkipOsThemeColor());

        NtpCustomizationUtils.setShouldSkipOsThemeColor(false);
        assertFalse(
                prefsManager.contains(ChromePreferenceKeys.NTP_CUSTOMIZATION_SKIP_OS_THEME_COLOR));
        assertFalse(NtpCustomizationUtils.shouldSkipOsThemeColor());

        // Policy-disabled state forces OS dynamic colors on, and policy cleanup removes the key.
        NtpCustomizationUtils.setShouldSkipOsThemeColor(true);
        NtpCustomizationPolicyManager.setInstanceForTesting(mPolicyManager);
        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(false);
        assertFalse(NtpCustomizationUtils.shouldSkipOsThemeColor());

        when(mPolicyManager.isNtpCustomBackgroundEnabled()).thenReturn(true);
        NtpCustomizationUtils.resetNtpCustomBackgroundDataForPolicy(
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(NtpCustomizationUtils.shouldSkipOsThemeColor());
    }

    @Test
    public void testIsNtpThemeEditableByUser_PolicyThemeColor() {
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, true);
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        assertTrue(NtpCustomizationUtils.isNtpThemeCustomizationEnabledByPolicy());
        assertTrue(NtpCustomizationUtils.isNtpThemeEditableByUser());
        assertTrue(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));

        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.BLUE);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        assertTrue(NtpCustomizationUtils.isNtpThemeCustomizationEnabledByPolicy());
        assertFalse(NtpCustomizationUtils.isNtpThemeEditableByUser());
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ false));
    }

    @Test
    public void testGetNtpBackgroundType_PolicyThemeColor() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(IMAGE_FROM_DISK);

        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.BLUE);
        NtpCustomizationPolicyManager.createInstanceForTesting();
        assertEquals(COLOR_FROM_HEX, NtpCustomizationUtils.getNtpBackgroundType());

        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR);
        NtpCustomizationPolicyManager.createInstanceForTesting();
        assertEquals(IMAGE_FROM_DISK, NtpCustomizationUtils.getNtpBackgroundType());

        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, Color.BLUE);
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_ENABLED, false);
        NtpCustomizationPolicyManager.createInstanceForTesting();
        assertEquals(DEFAULT, NtpCustomizationUtils.getNtpBackgroundType());
    }

    @Test
    public void testGetPrimaryColorFromCustomizedThemeColor_PolicyThemeColor() {
        int seedColor = Color.parseColor("#1A73E8");
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);

        ColorUtils.setInNightModeForTesting(false);
        Integer lightPrimary =
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false);
        assertNotNull(lightPrimary);
        assertEquals(
                NtpCustomizationPolicyManager.getPolicyPrimaryColor(mContext, seedColor),
                lightPrimary.intValue());

        ColorUtils.setInNightModeForTesting(true);
        Integer darkPrimary =
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false);
        assertNotNull(darkPrimary);
        assertEquals(
                NtpCustomizationPolicyManager.getPolicyPrimaryColor(mContext, seedColor),
                darkPrimary.intValue());
        assertFalse(lightPrimary.equals(darkPrimary));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_ANDROID})
    @DisableFeatures({ChromeFeatureList.USE_WEB_UI_NTP_3P_DSE})
    public void testGetPrimaryColorFromCustomizedThemeColor_PolicyThemeColor_WebUiNtpEnabled() {
        DeviceInfo.setIsDesktopForTesting(true);
        int seedColor = Color.parseColor("#1A73E8");
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_POLICY_THEME_COLOR, seedColor);
        NtpCustomizationPolicyManager.createInstanceForTesting();

        // Cached BrowserThemeColor must not apply when WebUI NTP is shown on Android Desktop,
        // while isNtpThemeSupportedForDevice() remains true so policy observation stays active.
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertFalse(
                NtpCustomizationUtils.isNtpThemeEditableByUser(mWindowAndroid, /* isLff= */ true));
        assertNull(NtpCustomizationUtils.getEffectivePolicyThemeColor());
        assertEquals(DEFAULT, NtpCustomizationUtils.getNtpBackgroundType());
        assertNull(
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false));

        // WebUI-synced / user themes in SharedPreferences must still be served by
        // getNtpBackgroundType() and getPrimaryColorFromCustomizedThemeColor() when WebUI NTP is
        // active, without being overridden by BrowserThemeColor.
        int userColor = Color.GREEN;
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(COLOR_FROM_HEX);
        ChromeSharedPreferences.getInstance()
                .writeInt(ChromePreferenceKeys.NTP_CUSTOMIZATION_PRIMARY_COLOR, userColor);
        assertEquals(COLOR_FROM_HEX, NtpCustomizationUtils.getNtpBackgroundType());
        assertEquals(
                Integer.valueOf(userColor),
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false));

        // When WebUI NTP is not shown (3P DSE with USE_WEB_UI_NTP_3P_DSE disabled),
        // BrowserThemeColor applies to the Java NTP.
        ChromeSharedPreferences.getInstance()
                .writeBoolean(ChromePreferenceKeys.IS_DSE_GOOGLE, false);
        assertTrue(
                NtpCustomizationUtils.isNtpThemeSupportedForDevice(
                        mWindowAndroid, /* isLff= */ true));
        assertEquals(
                Integer.valueOf(seedColor), NtpCustomizationUtils.getEffectivePolicyThemeColor());
        assertEquals(COLOR_FROM_HEX, NtpCustomizationUtils.getNtpBackgroundType());
        assertEquals(
                Integer.valueOf(
                        NtpCustomizationPolicyManager.getPolicyPrimaryColor(mContext, seedColor)),
                NtpCustomizationUtils.getPrimaryColorFromCustomizedThemeColor(
                        mContext, /* checkDailyRefresh= */ false));
    }

    @Test
    public void testSaveBackgroundImageFile_themeCollection_savesAsJpeg() throws IOException {
        Bitmap bitmap =
                Bitmap.createBitmap(/* width= */ 100, /* height= */ 100, Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(Color.WHITE);
        NtpBackgroundDataThemeCollection themeCollectionData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.ANDROID,
                        createDailyRefreshInfo(JUnitTestGURLs.URL_1),
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        File file =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        NtpCustomizationUtils.saveBackgroundImageFile(themeCollectionData, bitmap);
        RobolectricUtil.runAllBackgroundAndUi();

        assertIsJpegFile(file);
        Bitmap decoded = NtpCustomizationUtils.readNtpBackgroundImageImpl(file);
        assertNotNull(decoded);
        assertEquals(bitmap.getWidth(), decoded.getWidth());
        assertEquals(bitmap.getHeight(), decoded.getHeight());
    }

    @Test
    public void testSaveBackgroundImageFile_uploadedImage_savesAsPng() throws IOException {
        Bitmap bitmap =
                Bitmap.createBitmap(/* width= */ 10, /* height= */ 10, Bitmap.Config.ARGB_8888);
        bitmap.eraseColor(Color.TRANSPARENT);
        bitmap.setPixel(/* x= */ 0, /* y= */ 0, Color.BLUE);
        NtpBackgroundDataUploadImage uploadImageData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        File file =
                NtpCustomizationUtils.createBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        NtpCustomizationUtils.saveBackgroundImageFile(uploadImageData, bitmap);
        RobolectricUtil.runAllBackgroundAndUi();

        byte[] bytes = Files.readAllBytes(file.toPath());
        assertTrue(bytes.length >= 4);
        // PNG files start with 0x89, 'P', 'N', 'G'.
        assertEquals((byte) 0x89, bytes[0]);
        assertEquals((byte) 0x50, bytes[1]);
        assertEquals((byte) 0x4E, bytes[2]);
        assertEquals((byte) 0x47, bytes[3]);
        Bitmap decoded = NtpCustomizationUtils.readNtpBackgroundImageImpl(file);
        assertNotNull(decoded);
        assertTrue(bitmap.sameAs(decoded));
    }

    @Test
    public void testCreateImageFetchers_useExpectedConfigs() {
        when(mProfile.getProfileKey()).thenReturn(mProfileKey);

        ImageFetcher diskCachedFetcher = NtpCustomizationUtils.createImageFetcher(mProfile);
        ImageFetcher networkFetcher = NtpCustomizationUtils.createNetworkImageFetcher(mProfile);

        assertEquals(ImageFetcherConfig.IN_MEMORY_WITH_DISK_CACHE, diskCachedFetcher.getConfig());
        assertEquals(ImageFetcherConfig.NETWORK_ONLY, networkFetcher.getConfig());
        diskCachedFetcher.destroy();
        networkFetcher.destroy();
    }

    private static void assertIsJpegFile(File file) throws IOException {
        byte[] bytes = Files.readAllBytes(file.toPath());
        assertTrue(bytes.length >= 3);
        // JPEG files start with 0xFF, 0xD8, 0xFF.
        assertEquals((byte) 0xFF, bytes[0]);
        assertEquals((byte) 0xD8, bytes[1]);
        assertEquals((byte) 0xFF, bytes[2]);
    }

    private NtpBackgroundDataColor createColorData(
            @NtpThemeColorId int colorId, boolean isDailyRefreshEnabled) {
        return new NtpBackgroundDataColor(PlatformType.ANDROID, colorId, isDailyRefreshEnabled);
    }

    /** Creates a custom color with the given four colors. */
    private static NtpBackgroundDataCustomizedColor createCustomizedColorData(
            @ColorInt int primaryColorLight,
            @ColorInt int primaryColorDark,
            @ColorInt int backgroundColorLight,
            @ColorInt int backgroundColorDark) {
        return new NtpBackgroundDataCustomizedColor(
                PlatformType.ANDROID,
                primaryColorLight,
                primaryColorDark,
                backgroundColorLight,
                backgroundColorDark);
    }

    /** Persists a Chrome color with the given color ID and daily refresh setting locally. */
    private static void persistChromeColor(
            @NtpThemeColorId int colorId, boolean isDailyRefreshEnabled) {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.CHROME_COLOR);
        NtpCustomizationUtils.setNtpThemeColorIdToSharedPreference(colorId);
        NtpCustomizationUtils.setIsChromeColorDailyRefreshEnabledToSharedPreference(
                isDailyRefreshEnabled);
    }

    private static NtpBackgroundDataThemeCollection createThemeCollectionCandidate(
            CustomBackgroundInfo info, @Nullable @ColorInt Integer primaryColor) {
        return new NtpBackgroundDataThemeCollection(
                PlatformType.ANDROID,
                info,
                /* backgroundImageInfo= */ null,
                /* bitmap= */ null,
                primaryColor,
                /* fileIdHash= */ null,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    private static CustomBackgroundInfo createCustomBackgroundInfo() {
        return new CustomBackgroundInfo(
                JUnitTestGURLs.URL_1,
                COLLECTION_ID,
                /* isUploadedImage= */ false,
                /* isDailyRefreshEnabled= */ false);
    }

    /** Returns the info of an image of {@link #DAILY_REFRESH_COLLECTION_ID} with daily refresh. */
    private static CustomBackgroundInfo createDailyRefreshInfo(GURL url) {
        return new CustomBackgroundInfo(
                url,
                DAILY_REFRESH_COLLECTION_ID,
                /* isUploadedImage= */ false,
                /* isDailyRefreshEnabled= */ true);
    }

    /**
     * Sets the background to a theme collection with daily refresh, and starts saving the next
     * daily refresh image of the collection.
     *
     * @return The {@link CustomBackgroundInfo} being saved.
     */
    private static CustomBackgroundInfo startSavingDailyRefreshBackgroundInfo() {
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(
                createDailyRefreshInfo(JUnitTestGURLs.URL_2));
        CustomBackgroundInfo customBackgroundInfo = createDailyRefreshInfo(JUnitTestGURLs.URL_1);
        NtpCustomizationUtils.saveDailyRefreshBackgroundInfo(
                customBackgroundInfo,
                Bitmap.createBitmap(/* width= */ 10, /* height= */ 10, Bitmap.Config.ARGB_8888),
                createPrefetchedImageInfo(),
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        return customBackgroundInfo;
    }

    private static void assertNoDailyRefreshDataSaved() {
        assertNull(NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference());
        assertNull(
                NtpCustomizationUtils.getDailyRefreshCustomizedPrimaryColorFromSharedPreference());
        assertNull(NtpCustomizationUtils.readDailyRefreshNtpBackgroundImageInfo());
    }

    /**
     * Asserts that the daily refresh data and the image file saved by {@link
     * #startSavingDailyRefreshBackgroundInfo} exist.
     */
    private static void assertDailyRefreshDataSaved(CustomBackgroundInfo customBackgroundInfo) {
        assertTrue(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                                ProfileManager.DEFAULT_PROFILE_BASE_NAME)
                        .exists());
        CustomBackgroundInfo restoredInfo =
                NtpCustomizationUtils.getDailyRefreshCustomBackgroundInfoFromSharedPreference();
        assertNotNull(restoredInfo);
        assertEquals(customBackgroundInfo.backgroundUrl, restoredInfo.backgroundUrl);
        assertEquals(customBackgroundInfo.collectionId, restoredInfo.collectionId);
        assertNotNull(
                NtpCustomizationUtils.getDailyRefreshCustomizedPrimaryColorFromSharedPreference());
        BackgroundImageInfo restoredMatrices =
                NtpCustomizationUtils.readDailyRefreshNtpBackgroundImageInfo();
        assertNotNull(restoredMatrices);
        Matrix expectedLandscapeMatrix = new Matrix();
        expectedLandscapeMatrix.setScale(
                DAILY_REFRESH_LANDSCAPE_SCALE, DAILY_REFRESH_LANDSCAPE_SCALE);
        assertEquals(expectedLandscapeMatrix, restoredMatrices.getLandscapeMatrix());
    }

    private static CustomBackgroundInfo createCustomBackgroundInfoWithAttributions(
            GURL backgroundUrl) {
        return new CustomBackgroundInfo(
                backgroundUrl,
                COLLECTION_ID,
                /* isUploadedImage= */ false,
                /* isDailyRefreshEnabled= */ true,
                /* attributionLine1= */ "Attribution line 1",
                /* attributionLine2= */ "Attribution line 2",
                JUnitTestGURLs.URL_3);
    }

    private void testGetProfileBaseNameForThemeImagesImpl(
            @Nullable String lastUsedProfileBaseName, String expectedProfileBaseName) {
        SharedPreferencesManager prefs = ChromeSharedPreferences.getInstance();
        if (lastUsedProfileBaseName != null) {
            prefs.writeString(
                    ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME,
                    lastUsedProfileBaseName);
        }

        assertEquals(
                expectedProfileBaseName, NtpCustomizationUtils.getProfileBaseNameForThemeImages());
        prefs.removeKey(ChromePreferenceKeys.PROFILES_LAST_USED_PROFILE_BASE_NAME);
    }

    /** Asserts that all fields of {@code expectedInfo} and {@code actualInfo} match. */
    private static void assertCustomBackgroundInfoEquals(
            CustomBackgroundInfo expectedInfo, @Nullable CustomBackgroundInfo actualInfo) {
        assertNotNull(actualInfo);
        assertEquals(expectedInfo.backgroundUrl, actualInfo.backgroundUrl);
        assertEquals(expectedInfo.collectionId, actualInfo.collectionId);
        assertEquals(expectedInfo.isUploadedImage, actualInfo.isUploadedImage);
        assertEquals(expectedInfo.isDailyRefreshEnabled, actualInfo.isDailyRefreshEnabled);
        assertEquals(expectedInfo.attributionLine1, actualInfo.attributionLine1);
        assertEquals(expectedInfo.attributionLine2, actualInfo.attributionLine2);
        assertEquals(expectedInfo.attributionActionUrl, actualInfo.attributionActionUrl);
    }

    /** Returns the info of {@link #ROTATED_IMAGE_URL} with daily refresh and attributions. */
    private static CustomBackgroundInfo createRotatedDailyRefreshInfo() {
        return new CustomBackgroundInfo(
                ROTATED_IMAGE_URL,
                DAILY_REFRESH_COLLECTION_ID,
                /* isUploadedImage= */ false,
                /* isDailyRefreshEnabled= */ true,
                /* attributionLine1= */ "Rotated attribution line 1",
                /* attributionLine2= */ "Rotated attribution line 2",
                JUnitTestGURLs.URL_3);
    }

    /**
     * Sets up a theme collection background ({@link #PREVIOUS_IMAGE_URL}) and a pre-fetched next
     * image ({@link #ROTATED_IMAGE_URL}) ready to commit.
     *
     * @return The current image file in theme_collection_images/.
     */
    private static File setUpDailyRefreshRotationToCommit() {
        NtpCustomizationUtils.setNtpBackgroundTypeToSharedPreference(
                NtpBackgroundType.THEME_COLLECTION);
        NtpCustomizationUtils.setCustomBackgroundInfoToSharedPreference(
                createDailyRefreshInfo(PREVIOUS_IMAGE_URL));
        NtpCustomizationUtils.setCustomizedPrimaryColorToSharedPreference(Color.RED);
        File previousFile = getThemeCollectionImageFile(PREVIOUS_IMAGE_URL);
        saveBitmapToFile(previousFile);
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                previousFile.getAbsolutePath());

        NtpCustomizationUtils.updateDailyRefreshBackgroundImageInfo(createPrefetchedImageInfo());
        NtpCustomizationUtils.setDailyRefreshCustomizedPrimaryColorToSharedPreference(
                DAILY_REFRESH_PRIMARY_COLOR);
        NtpCustomizationUtils.setDailyRefreshCustomBackgroundInfoToSharedPreference(
                createRotatedDailyRefreshInfo());
        saveBitmapToFile(
                NtpCustomizationUtils.createDailyRefreshBackgroundImageFile(
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        return previousFile;
    }

    /** Returns the matrices of the pre-fetched daily refresh image. */
    private static BackgroundImageInfo createPrefetchedImageInfo() {
        Matrix landscapeMatrix = new Matrix();
        landscapeMatrix.setScale(DAILY_REFRESH_LANDSCAPE_SCALE, DAILY_REFRESH_LANDSCAPE_SCALE);
        return new BackgroundImageInfo(
                new Matrix(),
                landscapeMatrix,
                /* portraitWindowSize= */ null,
                /* landscapeWindowSize= */ null);
    }

    /** Returns the file of a theme collection image in theme_collection_images/. */
    private static File getThemeCollectionImageFile(GURL url) {
        return NtpCustomizationUtils.createThemeCollectionImageFileInDirForTesting(
                NtpCustomizationUtils.getFileIdHashFromUrl(url),
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    /** Saves a bitmap to {@code file} and waits for it to exist. */
    private static void saveBitmapToFile(File file) {
        NtpCustomizationUtils.saveBitmapImageToFile(
                Bitmap.createBitmap(/* width= */ 1, /* height= */ 1, Bitmap.Config.ARGB_8888),
                file,
                /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(file.exists());
    }

    /**
     * Asserts that the rotated image from {@link #setUpDailyRefreshRotationToCommit} is now saved
     * as the current background and the daily refresh keys are cleared.
     */
    private static void assertDailyRefreshCommitted() {
        assertCustomBackgroundInfoEquals(
                createRotatedDailyRefreshInfo(),
                NtpCustomizationUtils.getCustomBackgroundInfoFromSharedPreference());
        assertEquals(
                Integer.valueOf(DAILY_REFRESH_PRIMARY_COLOR),
                NtpCustomizationUtils.getCustomizedPrimaryColorFromSharedPreference());
        assertEquals(
                createPrefetchedImageInfo(), NtpCustomizationUtils.readNtpBackgroundImageInfo());
        assertNoDailyRefreshDataSaved();
    }
}
