// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme_sync.data;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Matrix;
import android.view.ContextThemeWrapper;

import androidx.annotation.ColorInt;
import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.theme.chrome_colors.NtpThemeColorInfo.NtpThemeColorId;
import org.chromium.chrome.browser.ntp_customization.theme.theme_collections.CustomBackgroundInfo;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.preferences.ChromePreferenceKeys;
import org.chromium.chrome.browser.preferences.ChromeSharedPreferences;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.io.File;
import java.util.List;

/** Tests for {@link NtpBackgroundDataManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpBackgroundDataManagerUnitTest {
    private static final String TEST_COLLECTION_ID = "test_collection";
    private static final String OTHER_COLLECTION_ID = "other_collection";
    private static final String UNUSED_FILE_HASH = "unusedFileHash";
    private static final String HISTORY_FILE_HASH = "historyFileHash";
    private static final String LOCAL_HISTORY_FILE_HASH = "LocalhistoryFileHash";
    private static final @PlatformType int REMOTE_PLATFORM_TYPE = PlatformType.IOS;
    private static final @ColorInt int TEST_PRIMARY_COLOR = Color.RED;

    private NtpBackgroundDataManager mManager;
    private Context mContext;

    @Before
    public void setUp() {
        mContext =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mManager = new NtpBackgroundDataManager(mContext, ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @After
    public void tearDown() {
        NtpBackgroundDataManager.resetSharedPreference();
        ChromeSharedPreferences.getInstance()
                .removeKey(ChromePreferenceKeys.NTP_CUSTOMIZATION_BACKGROUND_IMAGE_FILE_PATH);
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_THEME_COLLECTION_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testSaveRemoteSyncDataToSharedPreference() {
        @PlatformType int platformType = PlatformType.IOS;
        NtpBackgroundDataColor data1 =
                new NtpBackgroundDataColor(
                        mContext,
                        platformType,
                        NtpThemeColorId.NTP_COLORS_VIRIDIAN,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        NtpBackgroundDataColor data2 =
                new NtpBackgroundDataColor(
                        mContext,
                        platformType,
                        NtpThemeColorId.NTP_COLORS_CITRON,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        NtpBackgroundDataColor data3 =
                new NtpBackgroundDataColor(
                        mContext,
                        platformType,
                        NtpThemeColorId.NTP_COLORS_ORANGE,
                        /* isChromeColorDailyRefreshEnabled= */ false);

        // Save first data.
        mManager.saveRemoteSyncDataToSharedPreference(data1);
        RobolectricUtil.runAllBackgroundAndUi();
        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(data1, group.get(0));

        // Save second data. It should be moved to the first.
        mManager.saveRemoteSyncDataToSharedPreference(data2);
        RobolectricUtil.runAllBackgroundAndUi();
        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(2, group.size());
        assertEquals(data2, group.get(0));
        assertEquals(data1, group.get(1));

        // Save third data. It should remove the last one (MAXIMUM_REMOTE_HISTORY = 2).
        mManager.saveRemoteSyncDataToSharedPreference(data3);
        RobolectricUtil.runAllBackgroundAndUi();
        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(2, group.size());
        assertEquals(data3, group.get(0));
        assertEquals(data2, group.get(1));

        // Save first data again. It should move to the first.
        mManager.saveRemoteSyncDataToSharedPreference(data2);
        RobolectricUtil.runAllBackgroundAndUi();
        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(2, group.size());
        assertEquals(data2, group.get(0));
        assertEquals(data3, group.get(1));
    }

    @Test
    public void testSaveRemoteSyncDataListToSharedPreference() {
        @PlatformType int platformType1 = PlatformType.IOS;
        @PlatformType int platformType2 = PlatformType.DESKTOP;
        @PlatformType int platformType3 = PlatformType.ANDROID;
        NtpBackgroundDataColor data1 =
                new NtpBackgroundDataColor(
                        mContext,
                        platformType1,
                        NtpThemeColorId.NTP_COLORS_VIRIDIAN,
                        /* isChromeColorDailyRefreshEnabled= */ true);
        NtpBackgroundDataColor data2 =
                new NtpBackgroundDataColor(
                        mContext,
                        platformType2,
                        NtpThemeColorId.NTP_COLORS_CITRON,
                        /* isChromeColorDailyRefreshEnabled= */ true);
        NtpBackgroundDataColor data3 =
                new NtpBackgroundDataColor(
                        mContext,
                        platformType3,
                        NtpThemeColorId.NTP_COLORS_ORANGE,
                        /* isChromeColorDailyRefreshEnabled= */ true);
        NtpBackgroundDataGroup dataGroup = new NtpBackgroundDataGroup();
        dataGroup.add(data1);
        dataGroup.add(data2);
        dataGroup.add(data3);

        mManager.saveRemoteSyncDataToSharedPreference(dataGroup);
        RobolectricUtil.runAllBackgroundAndUi();
        NtpBackgroundDataGroup group1 =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType1);
        assertNotNull(group1);
        assertEquals(1, group1.size());
        assertEquals(data1, group1.get(0));

        NtpBackgroundDataGroup group2 =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType2);
        assertNotNull(group2);
        assertEquals(1, group2.size());
        assertEquals(data2, group2.get(0));

        NtpBackgroundDataGroup group3 =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType3);
        assertTrue(group3.isEmpty());
    }

    @Test
    public void testSaveUserSelectedBackgroundTypeToSharedPreference() {
        @PlatformType int localPlatform = PlatformType.ANDROID;
        NtpBackgroundDataColor localData1 =
                new NtpBackgroundDataColor(
                        mContext,
                        localPlatform,
                        NtpThemeColorId.NTP_COLORS_BLUE,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        NtpBackgroundDataColor localData2 =
                new NtpBackgroundDataColor(
                        mContext,
                        localPlatform,
                        NtpThemeColorId.NTP_COLORS_AQUA,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        NtpBackgroundDataColor localData3 =
                new NtpBackgroundDataColor(
                        mContext,
                        localPlatform,
                        NtpThemeColorId.NTP_COLORS_GREEN,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        NtpBackgroundDataColor localData4 =
                new NtpBackgroundDataColor(
                        mContext,
                        localPlatform,
                        NtpThemeColorId.NTP_COLORS_VIRIDIAN,
                        /* isChromeColorDailyRefreshEnabled= */ false);

        // Save local selections.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData1);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData2);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData3);
        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(3, group.size());
        assertEquals(localData3, group.get(0));

        // Exceed MAXIMUM_LOCAL_HISTORY = 3.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData4);
        group = mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(3, group.size());
        assertEquals(localData4, group.get(0));
        assertEquals(localData3, group.get(1));
        assertEquals(localData2, group.get(2));

        // Save a remote background.
        NtpBackgroundDataColor iosData =
                new NtpBackgroundDataColor(
                        mContext,
                        PlatformType.IOS,
                        NtpThemeColorId.NTP_COLORS_CITRON,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(iosData);
        group = mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(3, group.size());
        assertEquals(iosData, group.get(0));
        assertEquals(localData4, group.get(1));
        assertEquals(localData3, group.get(2));

        // Save another background from the same remote platform. It should remove the previous one.
        NtpBackgroundDataColor iosData2 =
                new NtpBackgroundDataColor(
                        mContext,
                        PlatformType.IOS,
                        NtpThemeColorId.NTP_COLORS_ORANGE,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(iosData2);
        group = mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(3, group.size());

        // Ensure iosData is gone and iosData2 is at the front.
        assertEquals(iosData2, group.get(0));
        assertEquals(localData4, group.get(1));
        assertEquals(localData3, group.get(2));
    }

    @Test
    public void testSaveUserSelectedBackgroundTypeToSharedPreference_Duplicate() {
        @PlatformType int localPlatform = PlatformType.ANDROID;
        NtpBackgroundDataColor localData1 =
                new NtpBackgroundDataColor(
                        mContext,
                        localPlatform,
                        NtpThemeColorId.NTP_COLORS_BLUE,
                        /* isChromeColorDailyRefreshEnabled= */ false);
        NtpBackgroundDataColor localData2 =
                new NtpBackgroundDataColor(
                        mContext,
                        localPlatform,
                        NtpThemeColorId.NTP_COLORS_AQUA,
                        /* isChromeColorDailyRefreshEnabled= */ false);

        // Save local selections.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData1);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData2);
        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(2, group.size());
        assertEquals(localData2, group.get(0));
        assertEquals(localData1, group.get(1));

        // Save localData1 again. It should move to the front and size remains 2.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(localData1);
        group = mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(2, group.size());
        assertEquals(localData1, group.get(0));
        assertEquals(localData2, group.get(1));
    }

    @Test
    public void testSaveUserSelectedBackgroundType_EvictsUploadImage() {
        @PlatformType int localPlatform = PlatformType.ANDROID;
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        String fileHash = "evictedFileHash";

        NtpBackgroundDataUploadImage uploadImage =
                new NtpBackgroundDataUploadImage(
                        localPlatform,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        fileHash,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        File savedFile = new File(uploadImage.getLastUploadImageFilePath());
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, savedFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(savedFile.exists());

        // Save local selection.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(uploadImage);

        // Fill up history to exceed MAXIMUM_LOCAL_HISTORY (which is 3).
        for (int i = 0; i < 3; i++) {
            NtpBackgroundDataColor colorData =
                    new NtpBackgroundDataColor(
                            mContext,
                            localPlatform,
                            NtpThemeColorId.NTP_COLORS_BLUE + i,
                            /* isChromeColorDailyRefreshEnabled= */ false);
            mManager.saveUserSelectedBackgroundTypeToSharedPreference(colorData);
        }

        // Verify that the uploadImage was evicted and its local file was deleted.
        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(localPlatform);
        assertEquals(3, group.size());
        boolean containsUploadImage = false;
        for (int j = 0; j < group.size(); j++) {
            if (group.get(j).equals(uploadImage)) {
                containsUploadImage = true;
                break;
            }
        }
        assertFalse(containsUploadImage);
        assertFalse(savedFile.exists());

        // Clean up
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_UPLOAD_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testGetBackgroundDataGroupFromSharedPreference_usesProfileBaseName() {
        String profileBaseName = "Profile 1";
        NtpBackgroundDataManager manager = new NtpBackgroundDataManager(mContext, profileBaseName);
        // The saved data uses another profile base name on purpose: it isn't saved to the JSON, so
        // the data read back must use the manager's profile base name.
        manager.saveUserSelectedBackgroundTypeToSharedPreference(
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        Color.RED,
                        "fileHash",
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME));

        NtpBackgroundDataGroup group =
                manager.getBackgroundDataGroupFromSharedPreference(PlatformType.ANDROID);
        assertEquals(1, group.size());
        assertEquals(
                profileBaseName, ((NtpBackgroundDataImageBase) group.get(0)).getProfileBaseName());

        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_UPLOAD_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_UPLOAD_IMAGES_DIR, profileBaseName);
    }

    @Test
    public void testImageFileCleanup_RemotePlatform() {
        @PlatformType int remotePlatform = PlatformType.IOS;
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);

        // Remote data 1.
        NtpBackgroundDataUploadImage remoteData1 =
                new NtpBackgroundDataUploadImage(
                        remotePlatform,
                        null,
                        bitmap,
                        null,
                        "hash_remote1",
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        File file1 = new File(remoteData1.getLastUploadImageFilePath());
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, file1, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(file1.exists());

        // Case 1: Remote platform, in Local List, NOT in Remote List.
        // Save to Local List.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(remoteData1);
        // Add 3 local data to evict remoteData1 from Local List.
        for (int i = 0; i < 3; i++) {
            mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                    new NtpBackgroundDataColor(
                            mContext,
                            PlatformType.ANDROID,
                            NtpThemeColorId.NTP_COLORS_BLUE + i,
                            /* isChromeColorDailyRefreshEnabled= */ false));
        }
        RobolectricUtil.runAllBackgroundAndUi();
        // Should be deleted because it's not in Remote List.
        assertFalse(file1.exists());

        // Case 2: Remote platform, in Local List, AND in Remote List.
        // Re-create the file.
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, file1, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(file1.exists());

        // Add to Remote List.
        mManager.saveRemoteSyncDataToSharedPreference(remoteData1);
        RobolectricUtil.runAllBackgroundAndUi();
        // Add back to Local List.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(remoteData1);
        // Evict from Local List again.
        for (int i = 0; i < 3; i++) {
            mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                    new NtpBackgroundDataColor(
                            mContext,
                            PlatformType.ANDROID,
                            NtpThemeColorId.NTP_COLORS_ORANGE + i,
                            /* isChromeColorDailyRefreshEnabled= */ false));
        }
        RobolectricUtil.runAllBackgroundAndUi();
        // Should NOT be deleted because it is still in Remote List.
        assertTrue(file1.exists());

        // Now evict from Remote List.
        // Add 3 more remote data of the same platform to evict remoteData1.
        for (int i = 0; i < 3; i++) {
            mManager.saveRemoteSyncDataToSharedPreference(
                    new NtpBackgroundDataUploadImage(
                            remotePlatform,
                            null,
                            bitmap,
                            null,
                            "hash_remote_case2_" + i,
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        }
        RobolectricUtil.runAllBackgroundAndUi();
        // Should be deleted because it is not in Local List anymore.
        assertFalse(file1.exists());

        // Case 3: Evict from Remote List, but it IS in Local List.
        // Re-create the file.
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, file1, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(file1.exists());

        // Add to Local List first, so it is NOT evicted.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(remoteData1);
        // Add to Remote List.
        mManager.saveRemoteSyncDataToSharedPreference(remoteData1);
        RobolectricUtil.runAllBackgroundAndUi();
        // Evict from Remote List by adding 3 more remote data.
        for (int i = 0; i < 3; i++) {
            mManager.saveRemoteSyncDataToSharedPreference(
                    new NtpBackgroundDataUploadImage(
                            remotePlatform,
                            null,
                            bitmap,
                            null,
                            "hash_remote_case3_" + i,
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        }
        RobolectricUtil.runAllBackgroundAndUi();
        // Should NOT be deleted because it is still in Local List.
        assertTrue(file1.exists());

        // Clean up
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_UPLOAD_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testImageFileCleanup_MultipleRemotePlatforms() {
        @PlatformType int remotePlatform1 = PlatformType.IOS;
        @PlatformType int remotePlatform2 = PlatformType.DESKTOP;
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        String sharedHash = "shared_remote_hash";

        NtpBackgroundDataUploadImage remoteData1 =
                new NtpBackgroundDataUploadImage(
                        remotePlatform1,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        sharedHash,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataUploadImage remoteData2 =
                new NtpBackgroundDataUploadImage(
                        remotePlatform2,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        sharedHash,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        File sharedFile = new File(remoteData1.getLastUploadImageFilePath());
        assertEquals(
                sharedFile.getAbsolutePath(),
                new File(remoteData2.getLastUploadImageFilePath()).getAbsolutePath());

        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, sharedFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(sharedFile.exists());

        // Save both to their respective remote lists.
        mManager.saveRemoteSyncDataToSharedPreference(remoteData1);
        mManager.saveRemoteSyncDataToSharedPreference(remoteData2);
        RobolectricUtil.runAllBackgroundAndUi();

        // Evict remoteData1 from remotePlatform1 list by adding 3 other themes.
        for (int i = 0; i < 3; i++) {
            mManager.saveRemoteSyncDataToSharedPreference(
                    new NtpBackgroundDataUploadImage(
                            remotePlatform1,
                            /* backgroundImageInfo= */ null,
                            bitmap,
                            /* primaryColor= */ null,
                            "other_hash1_" + i,
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        }
        RobolectricUtil.runAllBackgroundAndUi();

        // The file should NOT be deleted because it is still in remotePlatform2 list.
        assertTrue(sharedFile.exists());

        // Now evict remoteData2 from remotePlatform2 list.
        for (int j = 0; j < 3; j++) {
            mManager.saveRemoteSyncDataToSharedPreference(
                    new NtpBackgroundDataUploadImage(
                            remotePlatform2,
                            /* backgroundImageInfo= */ null,
                            bitmap,
                            /* primaryColor= */ null,
                            "other_hash2_" + j,
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        }
        RobolectricUtil.runAllBackgroundAndUi();

        // Now the file SHOULD be deleted.
        assertFalse(sharedFile.exists());

        // Clean up
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_UPLOAD_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testImageFileCleanup_ReplaceRemoteThemeLocally() {
        @PlatformType int remotePlatform = PlatformType.IOS;
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        String remoteHash = "remote_hash_for_local_replace";

        NtpBackgroundDataUploadImage remoteData =
                new NtpBackgroundDataUploadImage(
                        remotePlatform,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        remoteHash,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        File remoteFile = new File(remoteData.getLastUploadImageFilePath());
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, remoteFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(remoteFile.exists());

        // Save to Remote List.
        mManager.saveRemoteSyncDataToSharedPreference(remoteData);
        // Save to Local List.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(remoteData);
        RobolectricUtil.runAllBackgroundAndUi();

        // Evict from Remote List.
        for (int i = 0; i < 3; i++) {
            mManager.saveRemoteSyncDataToSharedPreference(
                    new NtpBackgroundDataUploadImage(
                            remotePlatform,
                            /* backgroundImageInfo= */ null,
                            bitmap,
                            /* primaryColor= */ null,
                            "other_remote_hash_" + i,
                            ProfileManager.DEFAULT_PROFILE_BASE_NAME));
        }
        RobolectricUtil.runAllBackgroundAndUi();

        // Should NOT be deleted because it is still in Local List.
        assertTrue(remoteFile.exists());

        // Replace the remote theme in Local List by selecting a NEW theme from the SAME remote
        // platform.
        NtpBackgroundDataUploadImage newRemoteData =
                new NtpBackgroundDataUploadImage(
                        remotePlatform,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        "new_remote_hash",
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(newRemoteData);
        RobolectricUtil.runAllBackgroundAndUi();

        // Now the file for the old remote theme SHOULD be deleted.
        assertFalse(remoteFile.exists());

        // Clean up
        NtpCustomizationUtils.deleteThemeImageFileDir(
                NtpCustomizationUtils.NTP_UPLOAD_IMAGES_DIR,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testGetJsonArrayFromSharedPreferenceImpl_Empty() {
        assertNull(mManager.getJsonArrayFromSharedPreferenceImpl(PlatformType.ANDROID));
    }

    @Test
    public void testUpdateRemoteSyncDataToSharedPreference() {
        GURL url = JUnitTestGURLs.URL_1;
        CustomBackgroundInfo info =
                new CustomBackgroundInfo(
                        url,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        NtpBackgroundDataThemeCollection themeCollection =
                new NtpBackgroundDataThemeCollection(
                        REMOTE_PLATFORM_TYPE,
                        info,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        TEST_PRIMARY_COLOR,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        // Case 1: List is empty. Update should do nothing.
        mManager.updateRemoteSyncDataToSharedPreference(themeCollection);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(
                mManager.getBackgroundDataGroupFromSharedPreference(REMOTE_PLATFORM_TYPE)
                        .isEmpty());

        // Case 2: Object not in list. Update should do nothing.
        // First add a different data to the list.
        NtpBackgroundDataThemeCollection differentCollection =
                new NtpBackgroundDataThemeCollection(
                        REMOTE_PLATFORM_TYPE,
                        new CustomBackgroundInfo(
                                JUnitTestGURLs.URL_2,
                                OTHER_COLLECTION_ID,
                                /* isUploadedImage= */ false,
                                /* isDailyRefreshEnabled= */ false),
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        TEST_PRIMARY_COLOR,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mManager.saveRemoteSyncDataToSharedPreference(differentCollection);
        RobolectricUtil.runAllBackgroundAndUi();

        mManager.updateRemoteSyncDataToSharedPreference(themeCollection);
        RobolectricUtil.runAllBackgroundAndUi();
        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(REMOTE_PLATFORM_TYPE);
        assertEquals(1, group.size());
        assertEquals(differentCollection, group.get(0));

        // Case 3: Object is in the list. Update should find and replace it.
        mManager.saveRemoteSyncDataToSharedPreference(themeCollection);
        RobolectricUtil.runAllBackgroundAndUi();

        group = mManager.getBackgroundDataGroupFromSharedPreference(REMOTE_PLATFORM_TYPE);
        assertEquals(2, group.size());
        // saveRemoteSyncDataToSharedPreference adds to the front or moves to front.
        // So themeCollection should be at index 0.
        assertEquals(themeCollection, group.get(0));
        NtpBackgroundDataThemeCollection savedData =
                (NtpBackgroundDataThemeCollection) group.get(0);
        assertFalse(savedData.isBitmapSaved());
        assertNull(savedData.getBackgroundImageInfo());

        // Modify the object as requested by the user.
        themeCollection.setIsBitmapSaved(/* isBitmapSaved= */ true);
        BackgroundImageInfo backgroundImageInfo =
                new BackgroundImageInfo(
                        new Matrix(),
                        new Matrix(),
                        /* portraitWindowSize= */ null,
                        /* landscapeWindowSize= */ null);
        themeCollection.setBackgroundImageInfo(backgroundImageInfo);

        mManager.updateRemoteSyncDataToSharedPreference(themeCollection);
        RobolectricUtil.runAllBackgroundAndUi();

        group = mManager.getBackgroundDataGroupFromSharedPreference(REMOTE_PLATFORM_TYPE);
        assertEquals(2, group.size());
        NtpBackgroundDataThemeCollection updatedData =
                (NtpBackgroundDataThemeCollection) group.get(0);
        assertTrue(updatedData.isBitmapSaved());
        assertNotNull(updatedData.getBackgroundImageInfo());
        assertEquals(backgroundImageInfo, updatedData.getBackgroundImageInfo());

        // Ensure the other object in the list was not modified.
        assertEquals(differentCollection, group.get(1));
    }

    @Test
    public void testSaveRemoteSyncDataToSharedPreference_PreservesEnrichedMetadata() {
        @PlatformType int platformType = PlatformType.DESKTOP;
        GURL url = JUnitTestGURLs.URL_1;
        String collectionId = "test_collection";
        CustomBackgroundInfo customBgInfo =
                new CustomBackgroundInfo(
                        url,
                        collectionId,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true);

        // 1. Initial remote data without BackgroundImageInfo (as received from native sync).
        NtpBackgroundDataThemeCollection initialData =
                new NtpBackgroundDataThemeCollection(
                        platformType,
                        customBgInfo,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        mManager.saveRemoteSyncDataToSharedPreference(initialData);
        RobolectricUtil.runAllBackgroundAndUi();

        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(initialData, group.get(0));
        assertNull(((NtpBackgroundDataThemeCollection) group.get(0)).getBackgroundImageInfo());

        // 2. Simulate UI reading from SharedPreferences and enriching it with BackgroundImageInfo.
        BackgroundImageInfo enrichedInfo =
                new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        NtpBackgroundDataThemeCollection enrichedData =
                new NtpBackgroundDataThemeCollection(
                        platformType,
                        customBgInfo,
                        enrichedInfo,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mManager.saveRemoteSyncDataToSharedPreference(enrichedData);
        RobolectricUtil.runAllBackgroundAndUi();

        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(enrichedData, group.get(0));
        assertNotNull(((NtpBackgroundDataThemeCollection) group.get(0)).getBackgroundImageInfo());

        // 3. Simulate another remote sync update arriving from native with incomplete info (null
        // BackgroundImageInfo).
        NtpBackgroundDataThemeCollection subsequentSyncData =
                new NtpBackgroundDataThemeCollection(
                        platformType,
                        customBgInfo,
                        /* backgroundImageInfo= */ null,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        /* fileIdHash= */ null,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        mManager.saveRemoteSyncDataToSharedPreference(subsequentSyncData);
        RobolectricUtil.runAllBackgroundAndUi();

        // Verify that the enriched BackgroundImageInfo from step 2 was preserved!
        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(enrichedData, group.get(0));
        assertNotNull(((NtpBackgroundDataThemeCollection) group.get(0)).getBackgroundImageInfo());
    }

    @Test
    public void testUpdateRemoteSyncDataToSharedPreference_EnrichesNullPrimaryColorInPlace() {
        @PlatformType int platformType = PlatformType.DESKTOP;
        // A remote entry arrives without a primary color.
        NtpBackgroundDataThemeCollection data =
                createDesktopThemeCollection(/* primaryColor= */ null);
        mManager.saveRemoteSyncDataToSharedPreference(data);
        RobolectricUtil.runAllBackgroundAndUi();

        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertNull(((NtpBackgroundDataThemeCollection) group.get(0)).getPrimaryColor());

        // Mutate the object in place the way NtpCustomizationUtils#saveBackgroundInfo does.
        data.setPrimaryColor(TEST_PRIMARY_COLOR);

        // Because equals() ignores primaryColor for theme collections, indexOf() still matches the
        // stored entry and updates its color in place.
        mManager.updateRemoteSyncDataToSharedPreference(data);
        RobolectricUtil.runAllBackgroundAndUi();

        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(
                Integer.valueOf(TEST_PRIMARY_COLOR),
                ((NtpBackgroundDataThemeCollection) group.get(0)).getPrimaryColor());
    }

    @Test
    public void
            testSaveRemoteSyncDataToSharedPreference_SameImageUpdatesColorAndPreservesNonNullColor() {
        @PlatformType int platformType = PlatformType.DESKTOP;
        NtpBackgroundDataThemeCollection blueVariant = createDesktopThemeCollection(Color.BLUE);
        NtpBackgroundDataThemeCollection redVariant = createDesktopThemeCollection(Color.RED);
        NtpBackgroundDataThemeCollection nullColorVariant =
                createDesktopThemeCollection(/* primaryColor= */ null);

        // 1. Save blue variant -> 1 entry with Color.BLUE.
        mManager.saveRemoteSyncDataToSharedPreference(blueVariant);
        RobolectricUtil.runAllBackgroundAndUi();

        // 2. Save red variant of same image -> updates in place to Color.RED (last non-null wins).
        mManager.saveRemoteSyncDataToSharedPreference(redVariant);
        RobolectricUtil.runAllBackgroundAndUi();

        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(
                Integer.valueOf(Color.RED),
                ((NtpBackgroundDataThemeCollection) group.get(0)).getPrimaryColor());

        // 3. Save null-color variant of same image -> does NOT overwrite existing Color.RED.
        mManager.saveRemoteSyncDataToSharedPreference(nullColorVariant);
        RobolectricUtil.runAllBackgroundAndUi();

        group = mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        assertEquals(
                Integer.valueOf(Color.RED),
                ((NtpBackgroundDataThemeCollection) group.get(0)).getPrimaryColor());
    }

    @Test
    public void
            testSaveRemoteSyncDataToSharedPreference_dailyRefreshRotated_replacesEntryAndDeletesFile() {
        NtpBackgroundDataThemeCollection firstImage =
                createAndSaveThemeCollectionData(
                        PlatformType.DESKTOP,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ true,
                        HISTORY_FILE_HASH);
        firstImage.setPrimaryColor(Color.BLUE);
        // Populate image info like a fetched remote entry.
        completeEntry(firstImage);
        File firstFile = new File(firstImage.getLastUploadImageFilePath());
        mManager.saveRemoteSyncDataToSharedPreference(firstImage);
        RobolectricUtil.runAllBackgroundAndUi();

        // Desktop rotates to a new image without a color.
        mManager.saveRemoteSyncDataToSharedPreference(
                createDesktopDailyRefreshThemeCollection(
                        JUnitTestGURLs.URL_2, /* primaryColor= */ null));
        RobolectricUtil.runAllBackgroundAndUi();

        // The new entry replaces the old one without keeping its color, image info, or file.
        NtpBackgroundDataThemeCollection entry = getOnlyThemeCollectionEntry(PlatformType.DESKTOP);
        assertEquals(JUnitTestGURLs.URL_2, entry.getCustomBackgroundInfo().backgroundUrl);
        assertNull(entry.getPrimaryColor());
        assertNull(entry.getBackgroundImageInfo());
        assertNull(entry.getFileIdHash());
        assertFalse(firstFile.exists());
    }

    @Test
    public void
            testUpdateRemoteSyncDataToSharedPreference_staleDailyRefreshImage_doesNotOverwriteNewImage() {
        // Desktop syncs the first image before the theme history finishes fetching it.
        NtpBackgroundDataThemeCollection firstImage =
                createDesktopDailyRefreshThemeCollection(JUnitTestGURLs.URL_1, Color.BLUE);
        mManager.saveRemoteSyncDataToSharedPreference(firstImage);
        RobolectricUtil.runAllBackgroundAndUi();

        // Desktop rotates to a new image while the first fetch is still in flight.
        mManager.saveRemoteSyncDataToSharedPreference(
                createDesktopDailyRefreshThemeCollection(JUnitTestGURLs.URL_2, Color.BLUE));
        RobolectricUtil.runAllBackgroundAndUi();
        String savedHistory =
                mManager.getJsonArrayFromSharedPreferenceImpl(PlatformType.DESKTOP).toString();

        // Finishing the first image's fetch must not overwrite the new image.
        completeEntry(firstImage);
        mManager.updateRemoteSyncDataToSharedPreference(firstImage);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(
                savedHistory,
                mManager.getJsonArrayFromSharedPreferenceImpl(PlatformType.DESKTOP).toString());
    }

    private NtpBackgroundDataThemeCollection createDesktopThemeCollection(
            @Nullable @ColorInt Integer primaryColor) {
        CustomBackgroundInfo customBgInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        return new NtpBackgroundDataThemeCollection(
                PlatformType.DESKTOP,
                customBgInfo,
                /* backgroundImageInfo= */ null,
                /* bitmap= */ null,
                primaryColor,
                /* fileIdHash= */ null,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    @Test
    public void testMaybeDeleteUnusedImageFiles_unusedFile_deletesFile() {
        NtpBackgroundDataThemeCollection themeData =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        UNUSED_FILE_HASH);
        File savedFile = new File(themeData.getLastUploadImageFilePath());

        // File is not present in history.
        mManager.maybeDeleteUnusedImageFiles(List.of(themeData));
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(savedFile.exists());
    }

    @Test
    public void testMaybeDeleteUnusedImageFiles_inUseByHistory_preservesFile() {
        NtpBackgroundDataThemeCollection themeData =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        File savedFile = new File(themeData.getLastUploadImageFilePath());

        // Save to local history.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(themeData);

        // Attempt to clean up.
        mManager.maybeDeleteUnusedImageFiles(List.of(themeData));
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(savedFile.exists());
    }

    @Test
    public void testMaybeDeleteUnusedImageFiles_inUseByRemoteHistory_preservesFile() {
        NtpBackgroundDataThemeCollection themeData =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        File savedFile = new File(themeData.getLastUploadImageFilePath());

        // Save to remote (desktop) history.
        NtpBackgroundDataThemeCollection desktopThemeData =
                createAndSaveThemeCollectionData(
                        PlatformType.DESKTOP,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        mManager.saveRemoteSyncDataToSharedPreference(desktopThemeData);
        RobolectricUtil.runAllBackgroundAndUi();

        // Attempt to clean up.
        mManager.maybeDeleteUnusedImageFiles(List.of(themeData));
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(savedFile.exists());
    }

    @Test
    public void testMaybeDeleteUnusedImageFiles_currentBackground_keepsFile() {
        NtpBackgroundDataThemeCollection themeData =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        UNUSED_FILE_HASH);
        File savedFile = new File(themeData.getLastUploadImageFilePath());
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                savedFile.getAbsolutePath());

        mManager.maybeDeleteUnusedImageFiles(List.of(themeData));
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(savedFile.exists());
    }

    @Test
    public void testSaveUserSelectedBackgroundType_dailyRefreshEntryReplaced_deletesPreviousFile() {
        NtpBackgroundDataThemeCollection firstEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ true,
                        LOCAL_HISTORY_FILE_HASH);
        NtpBackgroundDataThemeCollection secondEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_2,
                        /* isDailyRefreshEnabled= */ true,
                        HISTORY_FILE_HASH);
        File firstFile = new File(firstEntry.getLastUploadImageFilePath());
        File secondFile = new File(secondEntry.getLastUploadImageFilePath());

        mManager.saveUserSelectedBackgroundTypeToSharedPreference(firstEntry);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(secondEntry);

        assertTrue(secondFile.exists());
        assertFalse(firstFile.exists());
    }

    @Test
    public void testSaveUserSelectedBackgroundType_remotePlatformEntryReselected_keepsFile() {
        NtpBackgroundDataThemeCollection iosEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.IOS,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        LOCAL_HISTORY_FILE_HASH);
        File iosFile = new File(iosEntry.getLastUploadImageFilePath());

        // The entry was selected from the history of another device, and is no longer in that
        // device's remote list when the user selects it again from the local list.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(iosEntry);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_BLUE, /* isDailyRefreshEnabled= */ false));
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(iosEntry);

        assertTrue(iosFile.exists());
    }

    @Test
    public void
            testSaveUserSelectedBackgroundType_evictedEntrySharesFileWithRemainingEntry_keepsFile() {
        NtpBackgroundDataThemeCollection staticEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        NtpBackgroundDataThemeCollection dailyEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ true,
                        HISTORY_FILE_HASH);
        File sharedFile = new File(staticEntry.getLastUploadImageFilePath());

        mManager.saveUserSelectedBackgroundTypeToSharedPreference(staticEntry);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(dailyEntry);
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_BLUE, /* isDailyRefreshEnabled= */ false));
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ false));

        assertTrue(sharedFile.exists());
    }

    @Test
    public void testSaveRemoteSyncData_evictedEntryIsCurrentBackground_keepsFile() {
        NtpBackgroundDataThemeCollection desktopEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.DESKTOP,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        File desktopFile = new File(desktopEntry.getLastUploadImageFilePath());
        mManager.saveRemoteSyncDataToSharedPreference(desktopEntry);
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                desktopFile.getAbsolutePath());

        // desktopEntry is applied and saved as the current background. Two newer remote themes
        // evict it before the sheet closes.
        mManager.saveRemoteSyncDataToSharedPreference(
                createDesktopColorData(NtpThemeColorId.NTP_COLORS_BLUE));
        mManager.saveRemoteSyncDataToSharedPreference(
                createDesktopColorData(NtpThemeColorId.NTP_COLORS_AQUA));
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(desktopFile.exists());
    }

    @Test
    public void testSaveRemoteSyncData_evictedEntrySharesFileWithRemainingEntry_keepsFile() {
        NtpBackgroundDataThemeCollection staticEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.DESKTOP,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        NtpBackgroundDataThemeCollection dailyEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.DESKTOP,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ true,
                        HISTORY_FILE_HASH);
        File sharedFile = new File(staticEntry.getLastUploadImageFilePath());

        mManager.saveRemoteSyncDataToSharedPreference(staticEntry);
        mManager.saveRemoteSyncDataToSharedPreference(dailyEntry);
        mManager.saveRemoteSyncDataToSharedPreference(
                createDesktopColorData(NtpThemeColorId.NTP_COLORS_BLUE));
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(sharedFile.exists());
    }

    private NtpBackgroundDataThemeCollection createAndSaveThemeCollectionData(
            @PlatformType int platformType,
            GURL url,
            boolean isDailyRefreshEnabled,
            String fileHash) {
        Bitmap bitmap =
                Bitmap.createBitmap(/* width= */ 10, /* height= */ 10, Bitmap.Config.ARGB_8888);
        CustomBackgroundInfo customBgInfo =
                new CustomBackgroundInfo(
                        url,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        isDailyRefreshEnabled);
        NtpBackgroundDataThemeCollection themeData =
                new NtpBackgroundDataThemeCollection(
                        platformType,
                        customBgInfo,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        fileHash,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        File savedFile = new File(themeData.getLastUploadImageFilePath());
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, savedFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(savedFile.exists());
        return themeData;
    }

    @Test
    public void testRemoveAllNonAndroidPlatformData() {
        Bitmap bitmap = Bitmap.createBitmap(10, 10, Bitmap.Config.ARGB_8888);
        CustomBackgroundInfo customBgInfoLocallySelected =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_1,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);
        CustomBackgroundInfo customBgInfo =
                new CustomBackgroundInfo(
                        JUnitTestGURLs.URL_2,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ false);

        NtpBackgroundDataThemeCollection iosThemeData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.IOS,
                        customBgInfoLocallySelected,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        LOCAL_HISTORY_FILE_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataThemeCollection desktopThemeData =
                new NtpBackgroundDataThemeCollection(
                        PlatformType.DESKTOP,
                        customBgInfo,
                        /* backgroundImageInfo= */ null,
                        bitmap,
                        /* primaryColor= */ null,
                        HISTORY_FILE_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        File localUsedFile = new File(iosThemeData.getLastUploadImageFilePath());
        File remoteUsedOnlyFile = new File(desktopThemeData.getLastUploadImageFilePath());
        NtpCustomizationUtils.saveBitmapImageToFile(bitmap, localUsedFile, /* useJpeg= */ false);
        NtpCustomizationUtils.saveBitmapImageToFile(
                bitmap, remoteUsedOnlyFile, /* useJpeg= */ false);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(localUsedFile.exists());
        assertTrue(remoteUsedOnlyFile.exists());

        mManager.saveUserSelectedBackgroundTypeToSharedPreference(iosThemeData);
        mManager.saveRemoteSyncDataToSharedPreference(iosThemeData);
        mManager.saveRemoteSyncDataToSharedPreference(desktopThemeData);
        RobolectricUtil.runAllBackgroundAndUi();
        assertFalse(
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.IOS).isEmpty());
        assertFalse(
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.DESKTOP)
                        .isEmpty());

        mManager.removeAllNonAndroidPlatformData();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.IOS).isEmpty());
        assertTrue(
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.DESKTOP)
                        .isEmpty());
        assertFalse(
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.ANDROID)
                        .isEmpty());
        assertTrue(localUsedFile.exists());
        assertFalse(remoteUsedOnlyFile.exists());
    }

    @Test
    public void testRemoveAllNonAndroidPlatformData_remoteEntryIsCurrentBackground_keepsFile() {
        NtpBackgroundDataThemeCollection desktopEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.DESKTOP,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ false,
                        HISTORY_FILE_HASH);
        File desktopFile = new File(desktopEntry.getLastUploadImageFilePath());
        mManager.saveRemoteSyncDataToSharedPreference(desktopEntry);
        RobolectricUtil.runAllBackgroundAndUi();
        NtpCustomizationUtils.setBackgroundImageFilePathToSharedPreference(
                desktopFile.getAbsolutePath());

        mManager.removeAllNonAndroidPlatformData();
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.DESKTOP)
                        .isEmpty());
        assertTrue(desktopFile.exists());
    }

    @Test
    public void testMaybeReplaceUserSelectedBackgroundInPlace_replacesAtSameIndex() {
        // Each save goes to the front, so the daily refresh color ends up in the middle.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_GREEN, /* isDailyRefreshEnabled= */ false));
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_BLUE, /* isDailyRefreshEnabled= */ true));
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_ORANGE, /* isDailyRefreshEnabled= */ false));

        mManager.maybeReplaceUserSelectedBackgroundInPlace(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ true));

        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.ANDROID);
        assertEquals(3, group.size());
        assertColorEntry(
                group.get(0),
                NtpThemeColorId.NTP_COLORS_ORANGE,
                /* isDailyRefreshEnabled= */ false);
        assertColorEntry(
                group.get(1), NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ true);
        assertColorEntry(
                group.get(2), NtpThemeColorId.NTP_COLORS_GREEN, /* isDailyRefreshEnabled= */ false);
    }

    @Test
    public void testMaybeReplaceUserSelectedBackgroundInPlace_noEqualEntry_isNoOp() {
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_BLUE, /* isDailyRefreshEnabled= */ false));
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ false));
        String savedHistory =
                mManager.getJsonArrayFromSharedPreferenceImpl(PlatformType.ANDROID).toString();

        // A static color doesn't equal a daily refresh color of the same ID.
        mManager.maybeReplaceUserSelectedBackgroundInPlace(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ true));

        assertEquals(
                savedHistory,
                mManager.getJsonArrayFromSharedPreferenceImpl(PlatformType.ANDROID).toString());
    }

    @Test
    public void testMaybeReplaceUserSelectedBackgroundInPlace_keepsEntryPlatform() {
        // A daily refresh color selected from the history entry of another device.
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(
                new NtpBackgroundDataColor(
                        mContext,
                        PlatformType.DESKTOP,
                        NtpThemeColorId.NTP_COLORS_BLUE,
                        /* isChromeColorDailyRefreshEnabled= */ true));

        // The rotation on this device is built as an Android color.
        mManager.maybeReplaceUserSelectedBackgroundInPlace(
                createColorData(
                        NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ true));

        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(PlatformType.ANDROID);
        assertEquals(1, group.size());
        assertEquals(PlatformType.DESKTOP, group.get(0).getPlatformType());
        assertColorEntry(
                group.get(0), NtpThemeColorId.NTP_COLORS_AQUA, /* isDailyRefreshEnabled= */ true);
    }

    @Test
    public void
            testMaybeReplaceUserSelectedBackgroundInPlace_dailyRefreshRotated_deletesPreviousFile() {
        NtpBackgroundDataThemeCollection previousEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_1,
                        /* isDailyRefreshEnabled= */ true,
                        LOCAL_HISTORY_FILE_HASH);
        NtpBackgroundDataThemeCollection rotatedEntry =
                createAndSaveThemeCollectionData(
                        PlatformType.ANDROID,
                        JUnitTestGURLs.URL_2,
                        /* isDailyRefreshEnabled= */ true,
                        HISTORY_FILE_HASH);
        File previousFile = new File(previousEntry.getLastUploadImageFilePath());
        File rotatedFile = new File(rotatedEntry.getLastUploadImageFilePath());
        mManager.saveUserSelectedBackgroundTypeToSharedPreference(previousEntry);

        mManager.maybeReplaceUserSelectedBackgroundInPlace(rotatedEntry);

        NtpBackgroundDataThemeCollection entry = getOnlyThemeCollectionEntry(PlatformType.ANDROID);
        assertEquals(JUnitTestGURLs.URL_2, entry.getCustomBackgroundInfo().backgroundUrl);
        assertTrue(rotatedFile.exists());
        assertFalse(previousFile.exists());
    }

    /** Creates a desktop daily refresh theme collection entry for {@link #TEST_COLLECTION_ID}. */
    private static NtpBackgroundDataThemeCollection createDesktopDailyRefreshThemeCollection(
            GURL url, @Nullable @ColorInt Integer primaryColor) {
        return new NtpBackgroundDataThemeCollection(
                PlatformType.DESKTOP,
                new CustomBackgroundInfo(
                        url,
                        TEST_COLLECTION_ID,
                        /* isUploadedImage= */ false,
                        /* isDailyRefreshEnabled= */ true),
                /* backgroundImageInfo= */ null,
                /* bitmap= */ null,
                primaryColor,
                /* fileIdHash= */ null,
                ProfileManager.DEFAULT_PROFILE_BASE_NAME);
    }

    /** Populates {@code entry}'s file hash and image info as if its image had been fetched. */
    private static void completeEntry(NtpBackgroundDataThemeCollection entry) {
        entry.setFileIdHash(HISTORY_FILE_HASH);
        entry.setBackgroundImageInfo(
                new BackgroundImageInfo(
                        new Matrix(),
                        new Matrix(),
                        /* portraitWindowSize= */ null,
                        /* landscapeWindowSize= */ null));
    }

    /** Asserts {@code platformType} has one history entry and returns it as a theme collection. */
    private NtpBackgroundDataThemeCollection getOnlyThemeCollectionEntry(
            @PlatformType int platformType) {
        NtpBackgroundDataGroup group =
                mManager.getBackgroundDataGroupFromSharedPreference(platformType);
        assertEquals(1, group.size());
        return (NtpBackgroundDataThemeCollection) group.get(0);
    }

    /** Creates an Android Chrome color with the given color ID and daily refresh setting. */
    private NtpBackgroundDataColor createColorData(
            @NtpThemeColorId int colorId, boolean isDailyRefreshEnabled) {
        return new NtpBackgroundDataColor(
                mContext, PlatformType.ANDROID, colorId, isDailyRefreshEnabled);
    }

    /** Creates a Desktop Chrome color with daily refresh disabled. */
    private NtpBackgroundDataColor createDesktopColorData(@NtpThemeColorId int colorId) {
        return new NtpBackgroundDataColor(
                mContext,
                PlatformType.DESKTOP,
                colorId,
                /* isChromeColorDailyRefreshEnabled= */ false);
    }

    /** Asserts that {@code entry} is a Chrome color with the given ID and daily refresh setting. */
    private static void assertColorEntry(
            NtpBackgroundDataBase entry,
            @NtpThemeColorId int colorId,
            boolean isDailyRefreshEnabled) {
        NtpBackgroundDataColor colorEntry = (NtpBackgroundDataColor) entry;
        assertEquals(colorId, colorEntry.getThemeColorId());
        assertEquals(isDailyRefreshEnabled, colorEntry.isChromeColorDailyRefreshEnabled());
    }
}
