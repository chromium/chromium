// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ntp_customization.theme_sync.data;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Matrix;

import androidx.annotation.ColorInt;

import org.json.JSONException;
import org.json.JSONObject;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationConfigManager;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils;
import org.chromium.chrome.browser.ntp_customization.NtpCustomizationUtils.NtpBackgroundType;
import org.chromium.chrome.browser.ntp_customization.R;
import org.chromium.chrome.browser.ntp_customization.theme.upload_image.BackgroundImageInfo;
import org.chromium.chrome.browser.profiles.ProfileManager;

/** Tests for {@link NtpBackgroundDataUploadImage}. */
@RunWith(BaseRobolectricTestRunner.class)
public class NtpBackgroundDataUploadImageUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private NtpCustomizationConfigManager mNtpCustomizationConfigManager;
    @Mock private Callback<Bitmap> mCallback;
    @Mock private Bitmap mBitmap;

    private static final String FILE_ID_HASH = "fileIdHash";
    private static final String FILE_ID_HASH_1 = "fileIdHash1";
    private static final String FILE_ID_HASH_2 = "fileIdHash2";
    private static final String TEST_FILE_ID_HASH = "test_file_id_hash";

    private Context mContext;

    @Before
    public void setUp() {
        mContext = ContextUtils.getApplicationContext();
        NtpCustomizationConfigManager.setInstanceForTesting(mNtpCustomizationConfigManager);
    }

    @Test
    public void testEquals() {
        BackgroundImageInfo info1 = new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        BackgroundImageInfo info2 = new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        NtpBackgroundDataUploadImage data1 =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info1,
                        /* bitmap= */ null,
                        Color.RED,
                        FILE_ID_HASH_1,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataUploadImage data2 =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info2,
                        /* bitmap= */ null,
                        Color.RED,
                        FILE_ID_HASH_1,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataUploadImage data3 =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info1,
                        /* bitmap= */ null,
                        Color.BLUE,
                        FILE_ID_HASH_1,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        NtpBackgroundDataUploadImage data4 =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info1,
                        /* bitmap= */ null,
                        Color.RED,
                        FILE_ID_HASH_2,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        assertEquals(data1, data2);
        assertNotEquals(data1, data3);
        assertNotEquals(data1, data4);
        assertEquals(data1.hashCode(), data2.hashCode());

        // isBitmapSaved should not affect equality.
        data1.setIsBitmapSaved(/* isBitmapSaved= */ true);
        assertEquals(data1, data2);
        assertEquals(data1.hashCode(), data2.hashCode());
    }

    @Test
    public void testToJsonAndFromJson() throws JSONException {
        Matrix portraitMatrix = new Matrix();
        portraitMatrix.setTranslate(1f, 2f);
        Matrix landscapeMatrix = new Matrix();
        landscapeMatrix.setScale(0.5f, 0.5f);
        BackgroundImageInfo backgroundImageInfo =
                new BackgroundImageInfo(portraitMatrix, landscapeMatrix, null, null);
        // The profile base name isn't saved to JSON, so the restored data uses the given one.
        String restoredProfileBaseName = "Profile 1";
        String filePath =
                NtpCustomizationUtils.createUploadImageFileInDirForTesting(
                                TEST_FILE_ID_HASH, restoredProfileBaseName)
                        .getAbsolutePath();
        @PlatformType int platformType = PlatformType.ANDROID;
        @ColorInt Integer primaryColor = Color.BLUE;

        NtpBackgroundDataUploadImage data =
                new NtpBackgroundDataUploadImage(
                        platformType,
                        backgroundImageInfo,
                        /* bitmap= */ null,
                        primaryColor,
                        TEST_FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        JSONObject json = data.toJson();
        NtpBackgroundDataUploadImage restored =
                NtpBackgroundDataUploadImage.fromJson(json, restoredProfileBaseName);

        assertEquals(restoredProfileBaseName, restored.getProfileBaseName());
        assertEquals(platformType, restored.getPlatformType());
        assertEquals(NtpBackgroundType.IMAGE_FROM_DISK, restored.getBackgroundType());
        assertEquals(filePath, restored.getLastUploadImageFilePath());
        assertEquals(primaryColor, restored.getPrimaryColor());
        assertEquals(TEST_FILE_ID_HASH, restored.getFileIdHash());
        assertEquals(data.isBitmapSaved(), restored.isBitmapSaved());
        assertNotNull(restored.getBackgroundImageInfo());
        assertEquals(
                portraitMatrix.toShortString(),
                restored.getBackgroundImageInfo().getPortraitMatrix().toShortString());
        assertEquals(
                landscapeMatrix.toShortString(),
                restored.getBackgroundImageInfo().getLandscapeMatrix().toShortString());
        assertEquals(
                mContext.getString(R.string.accessibility_upload_image),
                restored.getContentDescription(mContext));
    }

    @Test
    public void testGetImageBitmap() {
        BackgroundImageInfo info = new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        NtpBackgroundDataUploadImage data =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertEquals(mBitmap, data.getImageBitmapForTesting());

        NtpBackgroundDataUploadImage dataWithoutBitmap =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertNull(dataWithoutBitmap.getImageBitmapForTesting());
    }

    @Test
    public void testLoadImage_withBitmap() {
        BackgroundImageInfo info = new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        NtpBackgroundDataUploadImage data =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        data.getBitmapOrLoadImage(mCallback);
        verify(mCallback).onResult(mBitmap);
    }

    @Test
    public void testLoadImage_fromCurrentBackgroundData() {
        BackgroundImageInfo info = new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        // The currentData has a bitmap.
        NtpBackgroundDataUploadImage currentData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        when(mNtpCustomizationConfigManager.getNtpBackgroundData()).thenReturn(currentData);

        // The testData does not have a bitmap, but is equal to currentData (same path).
        NtpBackgroundDataUploadImage testData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        testData.getBitmapOrLoadImage(mCallback);
        verify(mCallback).onResult(mBitmap);
        // Also verify that testData now has the bitmap cached.
        assertEquals(mBitmap, testData.getImageBitmapForTesting());
    }

    @Test
    public void testLoadImage_otherCurrentBackgroundData_doesNotBorrow() {
        BackgroundImageInfo info =
                new BackgroundImageInfo(
                        new Matrix(),
                        new Matrix(),
                        /* portraitWindowSize= */ null,
                        /* landscapeWindowSize= */ null);
        NtpBackgroundDataUploadImage currentData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        mBitmap,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        when(mNtpCustomizationConfigManager.getNtpBackgroundData()).thenReturn(currentData);

        // Another uploaded image: it has its own file, so the current bitmap doesn't fit it.
        NtpBackgroundDataUploadImage testData =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        "other_file_id_hash",
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);

        testData.getBitmapOrLoadImage(mCallback);
        RobolectricUtil.runAllBackgroundAndUi();

        assertNull(testData.getImageBitmapForTesting());
    }

    @Test
    public void testContentDescription() {
        BackgroundImageInfo info = new BackgroundImageInfo(new Matrix(), new Matrix(), null, null);
        NtpBackgroundDataUploadImage data =
                new NtpBackgroundDataUploadImage(
                        PlatformType.ANDROID,
                        info,
                        /* bitmap= */ null,
                        /* primaryColor= */ null,
                        FILE_ID_HASH,
                        ProfileManager.DEFAULT_PROFILE_BASE_NAME);
        assertEquals(
                mContext.getString(R.string.accessibility_upload_image),
                data.getContentDescription(mContext));
    }
}
