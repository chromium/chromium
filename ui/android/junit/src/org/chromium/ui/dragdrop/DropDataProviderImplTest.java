// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.dragdrop;

import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.ui.dragdrop.DropDataProviderImpl.BYTES_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.CACHE_METHOD_NAME;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.CLEAR_CACHE_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.DRAG_ID_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.GET_IMAGE_METHOD_NAME;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.IMAGE_CONTENT_EXTENSION_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.IMAGE_FILE_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.IMAGE_USAGE_PARAM;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.ON_DRAG_END_METHOD_NAME;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.SET_INTERVAL_METHOD_NAME;
import static org.chromium.ui.dragdrop.DropDataProviderImpl.URI_PARAM;

import android.content.Context;
import android.content.ContextWrapper;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.database.Cursor;
import android.net.Uri;
import android.os.BadParcelableException;
import android.os.Build;
import android.os.Bundle;
import android.os.Parcel;
import android.os.Process;
import android.provider.OpenableColumns;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.shadows.ShadowBinder;
import org.robolectric.shadows.ShadowContentResolver;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.ContextUtils;
import org.chromium.base.FakeTimeTestRule;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.ui.base.UiAndroidFeatures;

import java.io.FileNotFoundException;
import java.util.concurrent.TimeUnit;

/** Test basic functionality of {@link DropDataProviderImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class DropDataProviderImplTest {
    private static final byte[] IMAGE_DATA_A = new byte[100];
    private static final byte[] IMAGE_DATA_B = new byte[50];
    private static final byte[] IMAGE_DATA_C = new byte[75];
    private static final String EXTENSION_A = "jpg";
    private static final String EXTENSION_B = "gif";
    private static final String EXTENSION_C = "png";
    private static final String IMAGE_FILENAME_A = "image.jpg";
    private static final String DRAG_ID = "DRAG_ID";
    private static final String IMAGE_FILENAME_B = "image.gif";
    private static final String IMAGE_FILENAME_C = "image.png";
    private static final int CLEAR_CACHED_DATA_INTERVAL_MS = 10_000;

    @Rule public final FakeTimeTestRule mFakeTimeTestRule = new FakeTimeTestRule();

    private DropDataProviderImpl mDropDataProviderImpl;

    @Before
    public void setUp() {
        mDropDataProviderImpl = new DropDataProviderImpl();

        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        DropDataContentProvider provider = new DropDataContentProvider();
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = authority;
        provider.attachInfo(context, providerInfo);
        provider.setDropDataProviderImpl(mDropDataProviderImpl);
        ShadowContentResolver.registerProviderInternal(authority, provider);
        installProviderInPackageManager(
                context, context.getPackageName(), Process.myUid(), /* exported= */ false);
    }

    static void installProviderInPackageManager(
            Context context, String packageName, int uid, boolean exported) {
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = packageName;
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = packageName;
        packageInfo.applicationInfo.uid = uid;
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        providerInfo.name = DropDataContentProvider.class.getName();
        providerInfo.packageName = packageName;
        providerInfo.applicationInfo = packageInfo.applicationInfo;
        providerInfo.exported = exported;
        packageInfo.providers = new ProviderInfo[] {providerInfo};
        Shadows.shadowOf(context.getPackageManager()).installPackage(packageInfo);
    }

    static void clearOwnAppProvidersInPackageManager(Context context) {
        PackageInfo packageInfo = new PackageInfo();
        packageInfo.packageName = context.getPackageName();
        packageInfo.applicationInfo = new ApplicationInfo();
        packageInfo.applicationInfo.packageName = packageInfo.packageName;
        packageInfo.applicationInfo.uid = Process.myUid();
        packageInfo.providers = new ProviderInfo[0];
        Shadows.shadowOf(context.getPackageManager()).installPackage(packageInfo);
    }

    static class RecordingContentProvider extends DropDataContentProvider {
        int mCallCount;
        Bundle mReturnBundle;
        RuntimeException mExceptionToThrow;

        @Override
        public Bundle call(String method, String arg, Bundle extras) {
            mCallCount++;
            if (mExceptionToThrow != null) {
                throw mExceptionToThrow;
            }
            return mReturnBundle;
        }
    }

    private static Uri createParcelledHierarchicalUri(
            String encodedAuthority, String decodedAuthority, String encodedPath) {
        final int hierarchicalUriTypeId = 3;
        final int representationBoth = 0;
        final int representationEncoded = 1;
        Parcel parcel = Parcel.obtain();
        try {
            parcel.writeInt(hierarchicalUriTypeId);
            parcel.writeString("content");
            parcel.writeInt(representationBoth);
            parcel.writeString(encodedAuthority);
            parcel.writeString(decodedAuthority);
            parcel.writeInt(representationEncoded);
            parcel.writeString(encodedPath);
            parcel.writeInt(representationEncoded);
            parcel.writeString("");
            parcel.writeInt(representationEncoded);
            parcel.writeString("");
            parcel.setDataPosition(0);
            return Uri.CREATOR.createFromParcel(parcel);
        } finally {
            parcel.recycle();
        }
    }

    @After
    public void tearDown() {
        mDropDataProviderImpl.clearCache();
        ShadowBinder.reset();
    }

    @Test
    public void testCache() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        Assert.assertEquals(
                "The MIME type for jpg file should be image/jpeg",
                "image/jpeg",
                mDropDataProviderImpl.getType(uri));
        assertImageSizeRecorded(/* expectedCnt= */ 1);

        uri = mDropDataProviderImpl.cache(IMAGE_DATA_B, EXTENSION_B, IMAGE_FILENAME_B);
        Assert.assertEquals(
                "The MIME type for gif file should be image/gif",
                "image/gif",
                mDropDataProviderImpl.getType(uri));
        assertImageSizeRecorded(/* expectedCnt= */ 2);

        uri = mDropDataProviderImpl.cache(IMAGE_DATA_C, EXTENSION_C, IMAGE_FILENAME_C);
        Assert.assertEquals(
                "The MIME type for png file should be image/png",
                "image/png",
                mDropDataProviderImpl.getType(uri));
        assertImageSizeRecorded(/* expectedCnt= */ 3);
    }

    @Test
    public void testGetStreamTypes() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        String[] res = mDropDataProviderImpl.getStreamTypes(uri, "image/*");
        Assert.assertEquals("res length should be 1 when uri matches the filter", 1, res.length);
        Assert.assertEquals(
                "The MIME type for jpg file should be image/jpeg", "image/jpeg", res[0]);

        res = mDropDataProviderImpl.getStreamTypes(uri, "*/gif");
        Assert.assertNull("res should be null when uri does not match the filter", res);

        res = mDropDataProviderImpl.getStreamTypes(uri, "invalid");
        Assert.assertNull("res should be null for filter without slash", res);

        res = mDropDataProviderImpl.getStreamTypes(uri, "*");
        Assert.assertNull("res should be null for wildcard without slash", res);
    }

    @Test
    public void testQuery() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        Cursor cursor = mDropDataProviderImpl.query(uri, null);
        Assert.assertEquals("The number of rows in the cursor should be 1", 1, cursor.getCount());
        Assert.assertEquals("The number of columns should be 2", 2, cursor.getColumnCount());
        cursor.moveToNext();
        int sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE);
        Assert.assertEquals("The file size should be 100", 100, cursor.getInt(sizeIdx));
        int displayNameIdx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
        Assert.assertEquals(
                "The file name should match.", IMAGE_FILENAME_A, cursor.getString(displayNameIdx));
        cursor.close();
    }

    @Test
    public void testClearCache() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        mDropDataProviderImpl.onDragEnd(false);
        Assert.assertNull(
                "Image bytes should be null after clearing cache.",
                mDropDataProviderImpl.getImageBytesForTesting());
        Assert.assertNull(
                "Handler should be null after clearing cache.",
                mDropDataProviderImpl.getHandlerForTesting());
        Assert.assertNull(
                "MIME type should be null after clearing cache.",
                mDropDataProviderImpl.getType(uri));
    }

    @Test
    public void testClearCacheWithDelay() throws FileNotFoundException {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        mDropDataProviderImpl.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS);
        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        // #openFile could be called before or after the Android Drag End event.
        mDropDataProviderImpl.openFile(new DropDataContentProvider(), uri);
        mDropDataProviderImpl.onDragEnd(true);
        Assert.assertNotNull(
                "Image bytes should not be null immediately after clear cache with delay.",
                mDropDataProviderImpl.getImageBytesForTesting());
        Assert.assertNotNull(
                "Handler should not be null after clear cache with delay.",
                mDropDataProviderImpl.getHandlerForTesting());
        Assert.assertEquals(
                "The MIME type for jpg file should be image/jpeg",
                "image/jpeg",
                mDropDataProviderImpl.getType(uri));
        assertImageFirstOpenFileRecorded(/* expectedCnt= */ 1);
        assertImageLastOpenFileRecorded(/* expectedCnt= */ 0);

        ShadowLooper.idleMainLooper(CLEAR_CACHED_DATA_INTERVAL_MS, TimeUnit.MILLISECONDS);
        Assert.assertNull(
                "Image bytes should be null after the delayed time.",
                mDropDataProviderImpl.getImageBytesForTesting());
        Assert.assertNull(
                "MIME type should be null after the delayed time.",
                mDropDataProviderImpl.getType(uri));
        assertImageFirstOpenFileRecorded(/* expectedCnt= */ 1);
        assertImageLastOpenFileRecorded(/* expectedCnt= */ 1);
    }

    @Test
    public void testClearCacheWithDelayCancelled() throws FileNotFoundException {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        mDropDataProviderImpl.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS);
        mDropDataProviderImpl.onDragEnd(true);
        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        mDropDataProviderImpl.openFile(new DropDataContentProvider(), uri);

        // Next image drag starts before the previous image expires.
        mFakeTimeTestRule.advanceMillis(1);
        mDropDataProviderImpl.cache(IMAGE_DATA_B, EXTENSION_B, IMAGE_FILENAME_B);
        assertImageFirstExpiredOpenFileRecorded(/* expectedCnt= */ 0);

        // #openFile is called from the drop target app with the expired uri.
        Assert.assertNull(
                "Previous uri should expire.",
                mDropDataProviderImpl.openFile(new DropDataContentProvider(), uri));
        assertImageFirstExpiredOpenFileRecorded(/* expectedCnt= */ 1);

        // #openFile is called again from the drop target app with the expired uri.
        Assert.assertNull(
                "Previous uri should expire.",
                mDropDataProviderImpl.openFile(new DropDataContentProvider(), uri));
        assertImageFirstExpiredOpenFileRecorded(/* expectedCnt= */ 1);

        ShadowLooper.idleMainLooper(CLEAR_CACHED_DATA_INTERVAL_MS, TimeUnit.MILLISECONDS);
        assertImageFirstOpenFileRecorded(/* expectedCnt= */ 1);
        // Android.DragDrop.Image.OpenFileTime.LastAttempt is not recorded because #clearCache is
        // cancelled by the second #cache.
        assertImageLastOpenFileRecorded(/* expectedCnt= */ 0);
    }

    private void assertImageSizeRecorded(int expectedCnt) {
        final String histogram = "Android.DragDrop.Image.Size";
        final String errorMsg = "<" + histogram + "> is not recorded properly.";
        Assert.assertEquals(
                errorMsg, expectedCnt, RecordHistogram.getHistogramTotalCountForTesting(histogram));
    }

    private void assertImageFirstOpenFileRecorded(int expectedCnt) {
        final String histogram = "Android.DragDrop.Image.OpenFileTime.FirstAttempt";
        final String errorMsg = "<" + histogram + "> is not recorded properly.";
        Assert.assertEquals(
                errorMsg, expectedCnt, RecordHistogram.getHistogramTotalCountForTesting(histogram));
    }

    private void assertImageLastOpenFileRecorded(int expectedCnt) {
        final String histogram = "Android.DragDrop.Image.OpenFileTime.LastAttempt";
        final String errorMsg = "<" + histogram + "> is not recorded properly.";
        Assert.assertEquals(
                errorMsg, expectedCnt, RecordHistogram.getHistogramTotalCountForTesting(histogram));
    }

    private void assertImageFirstExpiredOpenFileRecorded(int expectedCnt) {
        final String histogram = "Android.DragDrop.Image.OpenFileTime.FirstExpired";
        final String errorMsg = "<" + histogram + "> is not recorded properly.";
        Assert.assertEquals(
                errorMsg, expectedCnt, RecordHistogram.getHistogramTotalCountForTesting(histogram));
    }

    @Test
    public void testCall_mismatchedCallingUid() {
        ShadowBinder.setCallingUid(Process.myUid() + 1);

        Bundle cacheBundle = new Bundle();
        cacheBundle.putByteArray(BYTES_PARAM, IMAGE_DATA_A);
        cacheBundle.putString(IMAGE_CONTENT_EXTENSION_PARAM, EXTENSION_A);
        cacheBundle.putString(IMAGE_FILE_PARAM, IMAGE_FILENAME_A);

        Assert.assertThrows(
                SecurityException.class,
                () -> mDropDataProviderImpl.call(CACHE_METHOD_NAME, null, cacheBundle));

        Bundle intervalBundle = new Bundle();
        intervalBundle.putInt(CLEAR_CACHE_PARAM, CLEAR_CACHED_DATA_INTERVAL_MS);
        Assert.assertThrows(
                SecurityException.class,
                () -> mDropDataProviderImpl.call(SET_INTERVAL_METHOD_NAME, null, intervalBundle));

        Bundle dragEndBundle = new Bundle();
        dragEndBundle.putBoolean(IMAGE_USAGE_PARAM, false);
        Assert.assertThrows(
                SecurityException.class,
                () -> mDropDataProviderImpl.call(ON_DRAG_END_METHOD_NAME, null, dragEndBundle));

        Bundle getImageBundle = new Bundle();
        getImageBundle.putParcelable(
                URI_PARAM,
                mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A));
        Assert.assertThrows(
                SecurityException.class,
                () -> mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, getImageBundle));
    }

    @Test
    public void testCall_getImage() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A, DRAG_ID);
        Bundle bundle = new Bundle();
        bundle.putParcelable(URI_PARAM, uri);
        bundle.putString(DRAG_ID_PARAM, DRAG_ID);

        Bundle result = mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, bundle);
        Assert.assertNotNull("Result bundle should not be null.", result);
        Assert.assertArrayEquals(
                "Image bytes should match.", IMAGE_DATA_A, result.getByteArray(BYTES_PARAM));
        Assert.assertEquals(
                "Extension should match.",
                EXTENSION_A,
                result.getString(IMAGE_CONTENT_EXTENSION_PARAM));
        Assert.assertEquals(
                "Filename should match.", IMAGE_FILENAME_A, result.getString(IMAGE_FILE_PARAM));

        Bundle otherUriBundle = new Bundle();
        otherUriBundle.putParcelable(URI_PARAM, Uri.withAppendedPath(uri, "other"));
        otherUriBundle.putString(DRAG_ID_PARAM, DRAG_ID);
        Assert.assertNull(
                "Only the image currently being dragged should be served.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, otherUriBundle));

        Bundle noDragIdBundle = new Bundle();
        noDragIdBundle.putParcelable(URI_PARAM, uri);
        Assert.assertNull(
                "The image should not be served without the drag ID it was cached with.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, noDragIdBundle));

        Bundle otherDragIdBundle = new Bundle();
        otherDragIdBundle.putParcelable(URI_PARAM, uri);
        otherDragIdBundle.putString(DRAG_ID_PARAM, "OTHER_DRAG_ID");
        Assert.assertNull(
                "The image should not be served for another drag's ID.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, otherDragIdBundle));

        mDropDataProviderImpl.onDragEnd(false);
        Assert.assertNull(
                "Nothing should be served after the cache is cleared.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, bundle));
    }

    @Test
    public void testCall_getImage_notServedAfterDragEnd() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A, DRAG_ID);
        Bundle bundle = new Bundle();
        bundle.putParcelable(URI_PARAM, uri);
        bundle.putString(DRAG_ID_PARAM, DRAG_ID);
        Assert.assertNotNull(
                "The image should be served while the drag is in progress.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, bundle));

        // The drop target took the image, so the cache is kept for it to read through the URI,
        // but the image is no longer handed out to in-process drop targets.
        mDropDataProviderImpl.onDragEnd(true);
        Assert.assertNotNull(
                "The cache should be kept for the drop target.",
                mDropDataProviderImpl.getImageBytesForTesting());
        Assert.assertNull(
                "The image should not be served once the drag has ended.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, bundle));
        Assert.assertNull(
                "The image should not be served once the drag has ended.",
                DropDataProviderUtils.getCachedImage(uri, DRAG_ID));
    }

    @Test
    public void testCall_getImage_cachedWithoutDragId() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        Bundle bundle = new Bundle();
        bundle.putParcelable(URI_PARAM, uri);
        Assert.assertNull(
                "An image cached without a drag ID should not be served.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, bundle));
    }

    @Test
    public void testCall_cache_valid() {
        Bundle bundle = new Bundle();
        bundle.putByteArray(BYTES_PARAM, IMAGE_DATA_A);
        bundle.putString(IMAGE_CONTENT_EXTENSION_PARAM, EXTENSION_A);
        bundle.putString(IMAGE_FILE_PARAM, IMAGE_FILENAME_A);

        Bundle result = mDropDataProviderImpl.call(CACHE_METHOD_NAME, null, bundle);
        Assert.assertNotNull("Result bundle should not be null.", result);
        Uri uri = result.getParcelable(URI_PARAM);
        Assert.assertNotNull("URI should not be null.", uri);
        Assert.assertEquals(
                "MIME type should match.", "image/jpeg", mDropDataProviderImpl.getType(uri));
        Assert.assertArrayEquals(
                "Image bytes should match.",
                IMAGE_DATA_A,
                mDropDataProviderImpl.getImageBytesForTesting());
    }

    @Test
    public void testCall_setClearCachedDataIntervalMs_valid() throws FileNotFoundException {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        Bundle bundle = new Bundle();
        bundle.putInt(CLEAR_CACHE_PARAM, CLEAR_CACHED_DATA_INTERVAL_MS);

        mDropDataProviderImpl.call(SET_INTERVAL_METHOD_NAME, null, bundle);
        Assert.assertEquals(
                "Clear cache interval should be updated.",
                CLEAR_CACHED_DATA_INTERVAL_MS,
                mDropDataProviderImpl.getClearCachedDataIntervalMsForTesting());

        mDropDataProviderImpl.onDragEnd(true);

        ShadowLooper.idleMainLooper(CLEAR_CACHED_DATA_INTERVAL_MS - 1, TimeUnit.MILLISECONDS);
        Assert.assertNotNull(
                "Image bytes should not be null before interval elapsed.",
                mDropDataProviderImpl.getImageBytesForTesting());

        ShadowLooper.idleMainLooper(1, TimeUnit.MILLISECONDS);
        Assert.assertNull(
                "Image bytes should be null after interval elapsed.",
                mDropDataProviderImpl.getImageBytesForTesting());
    }

    @Test
    public void testCall_onDragEnd_valid() {
        mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A);
        Assert.assertNotNull(
                "Image bytes should not be null before drag end.",
                mDropDataProviderImpl.getImageBytesForTesting());

        Bundle bundle = new Bundle();
        bundle.putBoolean(IMAGE_USAGE_PARAM, false);

        mDropDataProviderImpl.call(ON_DRAG_END_METHOD_NAME, null, bundle);
        Assert.assertNull(
                "Image bytes should be null after immediate drag end.",
                mDropDataProviderImpl.getImageBytesForTesting());
    }

    @Test
    public void testCall_nullOrInvalidParameters() {
        Assert.assertNull(
                "Result should be null for null method.",
                mDropDataProviderImpl.call(null, null, new Bundle()));
        Assert.assertNull(
                "Result should be null for unknown method.",
                mDropDataProviderImpl.call("unknownMethod", null, new Bundle()));
        Assert.assertNull(
                "Result should be null for null extras.",
                mDropDataProviderImpl.call(CACHE_METHOD_NAME, null, null));
        Assert.assertNull(
                "Result should be null for null extras.",
                mDropDataProviderImpl.call(SET_INTERVAL_METHOD_NAME, null, null));
        Assert.assertNull(
                "Result should be null for null extras.",
                mDropDataProviderImpl.call(ON_DRAG_END_METHOD_NAME, null, null));
        Assert.assertNull(
                "Result should be null for null extras.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, null));
        Assert.assertNull(
                "Result should be null when the URI is missing.",
                mDropDataProviderImpl.call(GET_IMAGE_METHOD_NAME, null, new Bundle()));

        Bundle bundleNoBytes = new Bundle();
        bundleNoBytes.putString(IMAGE_CONTENT_EXTENSION_PARAM, EXTENSION_A);
        bundleNoBytes.putString(IMAGE_FILE_PARAM, IMAGE_FILENAME_A);
        Assert.assertNull(
                "Result should be null when byte array is missing.",
                mDropDataProviderImpl.call(CACHE_METHOD_NAME, null, bundleNoBytes));

        Bundle bundleNoExtension = new Bundle();
        bundleNoExtension.putByteArray(BYTES_PARAM, IMAGE_DATA_A);
        bundleNoExtension.putString(IMAGE_FILE_PARAM, IMAGE_FILENAME_A);
        Assert.assertNull(
                "Result should be null when extension is missing.",
                mDropDataProviderImpl.call(CACHE_METHOD_NAME, null, bundleNoExtension));

        Bundle bundleNoFilename = new Bundle();
        bundleNoFilename.putByteArray(BYTES_PARAM, IMAGE_DATA_A);
        bundleNoFilename.putString(IMAGE_CONTENT_EXTENSION_PARAM, EXTENSION_A);
        Assert.assertNull(
                "Result should be null when filename is missing.",
                mDropDataProviderImpl.call(CACHE_METHOD_NAME, null, bundleNoFilename));
    }

    @Test
    public void testDropDataProviderUtils_cacheAndClear() {
        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null, null, IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A, null, null);
        Uri uri = DropDataProviderUtils.cacheImageData(dropData);
        Assert.assertNotNull("Cached URI should not be null.", uri);
        Assert.assertEquals(
                "MIME type should match.", "image/jpeg", mDropDataProviderImpl.getType(uri));

        boolean setIntervalResult =
                DropDataProviderUtils.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS);
        Assert.assertTrue("setClearCachedDataIntervalMs should succeed.", setIntervalResult);
        Assert.assertEquals(
                "Interval should match.",
                CLEAR_CACHED_DATA_INTERVAL_MS,
                mDropDataProviderImpl.getClearCachedDataIntervalMsForTesting());

        boolean clearResult = DropDataProviderUtils.clearImageCache(false);
        Assert.assertTrue("clearImageCache should succeed.", clearResult);
        Assert.assertNull(
                "Image bytes should be cleared.", mDropDataProviderImpl.getImageBytesForTesting());

        DropDataAndroid invalidDropData =
                DropDataAndroid.create(null, null, null, null, null, null, null);
        Assert.assertNull(
                "cacheImageData should return null for invalid drop data.",
                DropDataProviderUtils.cacheImageData(invalidDropData));
    }

    @Test
    public void testDropDataProviderUtils_getCachedImage() {
        Uri uri = mDropDataProviderImpl.cache(IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A, DRAG_ID);

        DropDataProviderUtils.CachedImage image =
                DropDataProviderUtils.getCachedImage(uri, DRAG_ID);
        Assert.assertNotNull("The image being dragged should be served.", image);
        Assert.assertArrayEquals("Image bytes should match.", IMAGE_DATA_A, image.bytes);
        Assert.assertEquals("Extension should match.", EXTENSION_A, image.extension);
        Assert.assertEquals("Filename should match.", IMAGE_FILENAME_A, image.filename);

        Assert.assertNull(
                "Only the image currently being dragged should be served.",
                DropDataProviderUtils.getCachedImage(Uri.withAppendedPath(uri, "other"), DRAG_ID));
        Assert.assertNull(
                "URIs of other providers should not be served.",
                DropDataProviderUtils.getCachedImage(
                        Uri.parse("content://com.pkg/foo/image.jpg"), DRAG_ID));
        Assert.assertNull(
                "The image should not be served without its drag ID.",
                DropDataProviderUtils.getCachedImage(uri, null));
        Assert.assertNull(
                "The image should not be served for another drag's ID.",
                DropDataProviderUtils.getCachedImage(uri, "OTHER_DRAG_ID"));

        mDropDataProviderImpl.onDragEnd(false);
        Assert.assertNull(
                "Nothing should be served after the cache is cleared.",
                DropDataProviderUtils.getCachedImage(uri, DRAG_ID));
    }

    @Test
    public void testDropDataProviderUtils_cacheImageDataStoresDragId() {
        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null,
                        null,
                        IMAGE_DATA_A,
                        EXTENSION_A,
                        IMAGE_FILENAME_A,
                        null,
                        null,
                        DRAG_ID);
        Uri uri = DropDataProviderUtils.cacheImageData(dropData);
        Assert.assertNotNull("The image should be cached.", uri);
        Assert.assertNotNull(
                "The image should be served for the drag it was cached for.",
                DropDataProviderUtils.getCachedImage(uri, DRAG_ID));
        Assert.assertNull(
                "The image should not be served for another drag's ID.",
                DropDataProviderUtils.getCachedImage(uri, "OTHER_DRAG_ID"));
    }

    @Test
    public void testDropDataProviderUtils_otherAppProviderBlocked() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        int otherUid = Process.myUid() + 1;

        clearOwnAppProvidersInPackageManager(context);
        installProviderInPackageManager(
                context, "com.example.other", otherUid, /* exported= */ true);
        ProviderInfo resolved = context.getPackageManager().resolveContentProvider(authority, 0);
        Assert.assertNotNull("Other app provider should resolve.", resolved);
        Assert.assertEquals(otherUid, resolved.applicationInfo.uid);

        RecordingContentProvider otherProvider = new RecordingContentProvider();
        Bundle response = new Bundle();
        response.putParcelable(
                URI_PARAM,
                Uri.parse("content://" + context.getPackageName() + ".fileprovider/sample.txt"));
        otherProvider.mReturnBundle = response;
        ShadowContentResolver.registerProviderInternal(authority, otherProvider);

        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null,
                        null,
                        IMAGE_DATA_A,
                        EXTENSION_A,
                        IMAGE_FILENAME_A,
                        null,
                        null,
                        DRAG_ID);
        Uri dropDataUri = Uri.parse("content://" + authority + "/123");

        Assert.assertNull(
                "cacheImageData should not call another app's provider.",
                DropDataProviderUtils.cacheImageData(dropData));
        Assert.assertNull(
                "getCachedImage should not call another app's provider.",
                DropDataProviderUtils.getCachedImage(dropDataUri, DRAG_ID));
        Assert.assertFalse(
                "clearImageCache should not call another app's provider.",
                DropDataProviderUtils.clearImageCache(false));
        Assert.assertFalse(
                "setClearCachedDataIntervalMs should not call another app's provider.",
                DropDataProviderUtils.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS));
        Assert.assertEquals(
                "Other app provider should never be called.", 0, otherProvider.mCallCount);
    }

    @Test
    public void testDropDataProviderUtils_unregisteredProviderBlocked() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();

        clearOwnAppProvidersInPackageManager(context);
        Assert.assertNull(
                "Provider should not resolve when unregistered.",
                context.getPackageManager().resolveContentProvider(authority, 0));

        RecordingContentProvider provider = new RecordingContentProvider();
        provider.mReturnBundle = new Bundle();
        ShadowContentResolver.registerProviderInternal(authority, provider);

        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null,
                        null,
                        IMAGE_DATA_A,
                        EXTENSION_A,
                        IMAGE_FILENAME_A,
                        null,
                        null,
                        DRAG_ID);
        Uri dropDataUri = Uri.parse("content://" + authority + "/123");

        Assert.assertNull(
                "cacheImageData should return null when provider is unregistered.",
                DropDataProviderUtils.cacheImageData(dropData));
        Assert.assertNull(
                "getCachedImage should return null when provider is unregistered.",
                DropDataProviderUtils.getCachedImage(dropDataUri, DRAG_ID));
        Assert.assertFalse(
                "clearImageCache should return false when provider is unregistered.",
                DropDataProviderUtils.clearImageCache(false));
        Assert.assertFalse(
                "setClearCachedDataIntervalMs should return false when provider is unregistered.",
                DropDataProviderUtils.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS));
        Assert.assertEquals(
                "Unregistered provider should never be called.", 0, provider.mCallCount);
    }

    @Test
    public void testDropDataProviderUtils_exportedOwnAppProviderAllowed() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        installProviderInPackageManager(
                context, context.getPackageName(), Process.myUid(), /* exported= */ true);
        ProviderInfo resolved = context.getPackageManager().resolveContentProvider(authority, 0);
        Assert.assertNotNull("Own app provider should resolve.", resolved);
        Assert.assertTrue("Own app provider should be marked exported.", resolved.exported);
        Assert.assertEquals(Process.myUid(), resolved.applicationInfo.uid);

        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null,
                        null,
                        IMAGE_DATA_A,
                        EXTENSION_A,
                        IMAGE_FILENAME_A,
                        null,
                        null,
                        DRAG_ID);
        Uri uri = DropDataProviderUtils.cacheImageData(dropData);
        Assert.assertNotNull("Exported own-app provider should cache image.", uri);
        Assert.assertNotNull(
                "Exported own-app provider should serve cached image.",
                DropDataProviderUtils.getCachedImage(uri, DRAG_ID));
        Assert.assertTrue(
                "Exported own-app provider should update interval.",
                DropDataProviderUtils.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS));
        Assert.assertTrue(
                "Exported own-app provider should clear cache.",
                DropDataProviderUtils.clearImageCache(false));
    }

    @Test
    public void testDropDataProviderUtils_cacheImageDataValidatesReturnedUri() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        RecordingContentProvider provider = new RecordingContentProvider();
        ShadowContentResolver.registerProviderInternal(authority, provider);

        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null, null, IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A, null, null);

        Uri invalidUri =
                Uri.parse("content://" + context.getPackageName() + ".fileprovider/sample.txt");
        Bundle invalidUriBundle = new Bundle();
        invalidUriBundle.putParcelable(URI_PARAM, invalidUri);
        provider.mReturnBundle = invalidUriBundle;
        Assert.assertNull(
                "Should reject returned URI outside DropDataProvider authority.",
                DropDataProviderUtils.cacheImageData(dropData));

        // Non-Uri parcelable should also be rejected safely without throwing.
        Bundle wrongTypeBundle = new Bundle();
        wrongTypeBundle.putParcelable(URI_PARAM, new Bundle());
        provider.mReturnBundle = wrongTypeBundle;
        Assert.assertNull(
                "Should reject non-Uri parcelable.",
                DropDataProviderUtils.cacheImageData(dropData));

        // BadParcelableException should be handled cleanly.
        provider.mExceptionToThrow = new BadParcelableException("malformed");
        Assert.assertNull(
                "Should return null on BadParcelableException.",
                DropDataProviderUtils.cacheImageData(dropData));
        provider.mExceptionToThrow = null;

        // Valid DropDataProvider URI should be accepted.
        Uri validUri = Uri.parse("content://" + authority + "/123");
        Bundle validBundle = new Bundle();
        validBundle.putParcelable(URI_PARAM, validUri);
        provider.mReturnBundle = validBundle;
        Assert.assertEquals(
                "Should accept valid DropDataProvider URI.",
                validUri,
                DropDataProviderUtils.cacheImageData(dropData));
        Assert.assertEquals(
                "Every cacheImageData call should have reached the own-app provider.",
                4,
                provider.mCallCount);
    }

    @Test
    public void testDropDataProviderUtils_getCachedImageHandlesBadParcelable() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        RecordingContentProvider provider = new RecordingContentProvider();
        provider.mExceptionToThrow = new BadParcelableException("malformed");
        ShadowContentResolver.registerProviderInternal(authority, provider);

        Uri validUri = Uri.parse("content://" + authority + "/123");
        Assert.assertNull(
                "Should return null on BadParcelableException.",
                DropDataProviderUtils.getCachedImage(validUri, DRAG_ID));
        Assert.assertEquals(1, provider.mCallCount);
    }

    @Test
    @DisableFeatures(UiAndroidFeatures.DROP_DATA_PROVIDER_OWNERSHIP_CHECK)
    public void testDropDataProviderUtils_killSwitchDisabledRestoresCalls() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        clearOwnAppProvidersInPackageManager(context);
        installProviderInPackageManager(
                context, "com.example.other", Process.myUid() + 1, /* exported= */ true);

        RecordingContentProvider otherProvider = new RecordingContentProvider();
        Uri returnedUri =
                Uri.parse("content://" + context.getPackageName() + ".fileprovider/sample.txt");
        Bundle response = new Bundle();
        response.putParcelable(URI_PARAM, returnedUri);
        otherProvider.mReturnBundle = response;
        ShadowContentResolver.registerProviderInternal(authority, otherProvider);

        DropDataAndroid dropData =
                DropDataAndroid.create(
                        null, null, IMAGE_DATA_A, EXTENSION_A, IMAGE_FILENAME_A, null, null);
        Assert.assertEquals(
                "When kill switch is disabled, returned URI should pass through.",
                returnedUri,
                DropDataProviderUtils.cacheImageData(dropData));

        Bundle imageResponse = new Bundle();
        imageResponse.putByteArray(BYTES_PARAM, IMAGE_DATA_A);
        imageResponse.putString(IMAGE_CONTENT_EXTENSION_PARAM, EXTENSION_A);
        imageResponse.putString(IMAGE_FILE_PARAM, IMAGE_FILENAME_A);
        otherProvider.mReturnBundle = imageResponse;
        Assert.assertNotNull(
                "When kill switch is disabled, getCachedImage should call provider.",
                DropDataProviderUtils.getCachedImage(
                        Uri.parse("content://" + authority + "/123"), DRAG_ID));

        Assert.assertTrue(
                "When kill switch is disabled, clearImageCache should call provider.",
                DropDataProviderUtils.clearImageCache(false));
        Assert.assertTrue(
                "When kill switch is disabled, setClearCachedDataIntervalMs should call provider.",
                DropDataProviderUtils.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS));
        Assert.assertEquals(4, otherProvider.mCallCount);
    }

    @Test
    public void testDropDataProviderUtils_samePackageDifferentUidBlocked() {
        Context context = ContextUtils.getApplicationContext();
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        int otherUid = Process.myUid() + 1;

        clearOwnAppProvidersInPackageManager(context);
        installProviderInPackageManager(
                context, context.getPackageName(), otherUid, /* exported= */ true);
        ProviderInfo resolved = context.getPackageManager().resolveContentProvider(authority, 0);
        Assert.assertNotNull(resolved);
        Assert.assertEquals(context.getPackageName(), resolved.packageName);
        Assert.assertEquals(otherUid, resolved.applicationInfo.uid);

        RecordingContentProvider provider = new RecordingContentProvider();
        ShadowContentResolver.registerProviderInternal(authority, provider);

        Assert.assertFalse(
                "Provider with same package name but different UID should be blocked.",
                DropDataProviderUtils.clearImageCache(false));
        Assert.assertEquals(0, provider.mCallCount);
    }

    private static PackageManager installMockPackageManager() {
        PackageManager mockPackageManager = mock(PackageManager.class);
        ContextUtils.initApplicationContextForTests(
                new ContextWrapper(ContextUtils.getApplicationContext()) {
                    @Override
                    public PackageManager getPackageManager() {
                        return mockPackageManager;
                    }
                });
        return mockPackageManager;
    }

    @Test
    public void testDropDataProviderUtils_nullApplicationInfoBlocked() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = authority;
        providerInfo.applicationInfo = null;

        PackageManager mockPackageManager = installMockPackageManager();
        when(mockPackageManager.resolveContentProvider(authority, 0)).thenReturn(providerInfo);

        RecordingContentProvider provider = new RecordingContentProvider();
        ShadowContentResolver.registerProviderInternal(authority, provider);

        Assert.assertFalse(
                "Provider with null applicationInfo should be blocked.",
                DropDataProviderUtils.clearImageCache(false));
        Assert.assertEquals(0, provider.mCallCount);
    }

    @Test
    public void testDropDataProviderUtils_resolveContentProviderThrowsBlocked() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();

        PackageManager mockPackageManager = installMockPackageManager();
        when(mockPackageManager.resolveContentProvider(authority, 0))
                .thenThrow(new RuntimeException("PackageManager failure"));

        RecordingContentProvider provider = new RecordingContentProvider();
        ShadowContentResolver.registerProviderInternal(authority, provider);

        Assert.assertFalse(
                "RuntimeException from resolveContentProvider should fail closed.",
                DropDataProviderUtils.clearImageCache(false));
        Assert.assertEquals(0, provider.mCallCount);
    }

    @Test
    public void testDropDataProviderUtils_cachesOwnedResultOnly() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();

        PackageManager mockPackageManager = installMockPackageManager();
        when(mockPackageManager.resolveContentProvider(authority, 0)).thenReturn(null);

        RecordingContentProvider provider = new RecordingContentProvider();
        ShadowContentResolver.registerProviderInternal(authority, provider);

        // False result must not be cached.
        Assert.assertFalse(DropDataProviderUtils.clearImageCache(false));
        verify(mockPackageManager, times(1)).resolveContentProvider(authority, 0);

        // Once the own-app provider is registered, subsequent calls should succeed and cache true.
        ProviderInfo ownProviderInfo = new ProviderInfo();
        ownProviderInfo.authority = authority;
        ownProviderInfo.applicationInfo = new ApplicationInfo();
        ownProviderInfo.applicationInfo.uid = Process.myUid();
        when(mockPackageManager.resolveContentProvider(authority, 0)).thenReturn(ownProviderInfo);

        Assert.assertTrue(DropDataProviderUtils.clearImageCache(false));
        Assert.assertTrue(
                DropDataProviderUtils.setClearCachedDataIntervalMs(CLEAR_CACHED_DATA_INTERVAL_MS));
        verify(mockPackageManager, times(2)).resolveContentProvider(authority, 0);
        Assert.assertEquals(2, provider.mCallCount);
    }

    @Test
    public void testIsDropDataProviderUri() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        Assert.assertTrue(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("content://" + authority + "/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("file://" + authority + "/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("http://" + authority + "/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("CONTENT://" + authority + "/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("content://com.example.other/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("content://0@" + authority + "/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse("content://" + authority + ":8080/123")));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        Uri.parse(
                                "content://"
                                        + authority.replace(
                                                "DropDataProvider", "%44ropDataProvider")
                                        + "/123")));
        Uri backslashPathUri = Uri.parse("content://" + authority + "\\123");
        Assert.assertEquals(authority, backslashPathUri.getAuthority());
        Assert.assertEquals("\\123", backslashPathUri.getEncodedPath());
        Assert.assertFalse(DropDataProviderUtils.isDropDataProviderUri(backslashPathUri));
        Assert.assertFalse(
                DropDataProviderUtils.isDropDataProviderUri(
                        new Uri.Builder()
                                .scheme("content")
                                .encodedOpaquePart("//" + authority + "/123")
                                .build()));
        Assert.assertFalse(DropDataProviderUtils.isDropDataProviderUri(Uri.EMPTY));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.Q)
    public void testIsDropDataProviderUri_splitAuthority() {
        String authority = DropDataProviderImpl.FULL_AUTH_URI.getAuthority();
        String otherAuthority = "com.example.fileprovider";

        Uri decodedMatches = createParcelledHierarchicalUri(otherAuthority, authority, "/123");
        Assert.assertEquals(authority, decodedMatches.getAuthority());
        Assert.assertEquals(otherAuthority, decodedMatches.getEncodedAuthority());
        Assert.assertEquals("content://" + otherAuthority + "/123", decodedMatches.toString());
        Assert.assertFalse(DropDataProviderUtils.isDropDataProviderUri(decodedMatches));

        Uri encodedMatches = createParcelledHierarchicalUri(authority, otherAuthority, "/123");
        Assert.assertEquals(otherAuthority, encodedMatches.getAuthority());
        Assert.assertEquals(authority, encodedMatches.getEncodedAuthority());
        Assert.assertEquals("content://" + authority + "/123", encodedMatches.toString());
        Assert.assertFalse(DropDataProviderUtils.isDropDataProviderUri(encodedMatches));

        Uri relativePathUri =
                createParcelledHierarchicalUri(authority, authority, ".fileprovider/123");
        Assert.assertEquals(authority, relativePathUri.getAuthority());
        Assert.assertEquals(authority, relativePathUri.getEncodedAuthority());
        Assert.assertEquals(
                "content://" + authority + ".fileprovider/123", relativePathUri.toString());
        Assert.assertFalse(DropDataProviderUtils.isDropDataProviderUri(relativePathUri));
    }
}
