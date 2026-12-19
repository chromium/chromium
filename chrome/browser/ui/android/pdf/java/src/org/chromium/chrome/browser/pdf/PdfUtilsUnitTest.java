// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalHistoryUrl;

import android.content.ComponentName;
import android.content.ContentResolver;
import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ProviderInfo;
import android.net.Uri;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.os.ext.SdkExtensions;
import android.text.TextUtils;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowParcelFileDescriptor;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.util.ChromeFileProvider;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestOrigins;
import org.chromium.url.Origin;

import java.io.File;
import java.io.IOException;

@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {PdfUtilsUnitTest.CustomShadowParcelFileDescriptor.class})
public class PdfUtilsUnitTest {
    @Implements(ParcelFileDescriptor.class)
    public static class CustomShadowParcelFileDescriptor extends ShadowParcelFileDescriptor {
        @Implementation
        protected static ParcelFileDescriptor fromFd(int fd) throws IOException {
            File tempFile = File.createTempFile("shadow_pfd", ".pdf");
            tempFile.deleteOnExit();
            return ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_READ_ONLY);
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private LoadUrlParams mLoadUrlParams;
    @Mock private NativePage mNativePage;
    @Mock private Context mContext;
    @Mock private ContentResolver mContentResolver;
    @Mock private PackageManager mPackageManager;
    private String mPdfPageUrl;
    private String mPdfPageBlobUrl;
    private UserActionTester mUserActionTester;

    private static final ComponentName PDF_LAUNCHER_COMPONENT =
            new ComponentName(
                    "org.chromium.chrome",
                    "org.chromium.chrome.browser.document.PdfLauncherActivityAlias");
    private static final String DEFAULT_TAB_TITLE = "Loading PDF…";
    private static final String CONTENT_URL = "content://media/external/downloads/1000000022";
    private static final String CONTENT_URL_SPECIAL_CHARACTER =
            "content://com.android.chrome.DownloadFileProvider/external_volume?file=abc%20(1).pdf";
    private static final String FILE_URL = "file:///media/external/downloads/sample.pdf";
    private static final String PDF_LINK = "https://www.foo.com/testfiles/pdf/sample.pdf";
    private static final String PDF_BLOB_URL = "blob:https://www.foo.com/abc";
    private static final String PDF_LINK_ENCODED =
            "chrome-native://pdf/link?url=https%3A%2F%2Fwww.foo.com%2Ftestfiles%2Fpdf%2Fsample.pdf";
    private static final String PDF_LINK_ENCODED_INVALID =
            "chrome-native://pdf/link?url=chrome%3A%2F%2Fversion";
    private static final String FILE_PATH = "/media/external/downloads/sample.pdf";
    private static final String FILE_NAME = "sample.pdf";

    @Before
    public void setUp() {
        ContextUtils.initApplicationContextForTests(mContext);
        PdfUtils.setShouldOpenPdfInlineForTesting(true);
        ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(CONTENT_URL));
        mPdfPageUrl = PdfUtils.encodePdfPageUrl(PDF_LINK);
        mPdfPageBlobUrl = PdfUtils.encodePdfPageUrl(PDF_BLOB_URL);
        when(mContext.getContentResolver()).thenReturn(mContentResolver);
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() throws Exception {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ChromeFileProvider.setGeneratedUriForTesting(null);
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
    }

    @Test
    public void testGetUriFromFilePath() {
        Uri uri = PdfUtils.getUriFromFilePath(FILE_PATH);
        Assert.assertNotNull("Uri should not be null.", uri);
        uri = PdfUtils.getUriFromFilePath(CONTENT_URL);
        Assert.assertNotNull("Uri should not be null.", uri);
        Assert.assertEquals(
                "Uri should match the input when it is already a content uri",
                CONTENT_URL,
                uri.toString());
        uri = PdfUtils.getUriFromFilePath(FILE_URL);
        Assert.assertNotNull("Uri should not be null.", uri);
        Assert.assertEquals(
                "Uri should match the input when it is already a file uri",
                FILE_URL,
                uri.toString());
    }

    @Test
    public void testGetFileNameFromUrl() {
        String filename = PdfUtils.getFileNameFromUrl(FILE_URL, DEFAULT_TAB_TITLE);
        Assert.assertEquals("Filename does not match for file url.", FILE_NAME, filename);

        filename = PdfUtils.getFileNameFromUrl(PDF_LINK, DEFAULT_TAB_TITLE);
        Assert.assertEquals("Filename does not match for pdf link.", DEFAULT_TAB_TITLE, filename);
    }

    @Test
    public void testIsPdfNavigation_FileScheme() {
        boolean result = PdfUtils.isPdfNavigation(FILE_URL, null);
        Assert.assertFalse(
                "It is not pdf navigation when the url does not start with chrome-native://pdf/.",
                result);

        result = PdfUtils.isPdfNavigation(PdfUtils.encodePdfPageUrl(FILE_URL), null);
        Assert.assertTrue("It is pdf navigation when the decoded url is file scheme.", result);
    }

    @Test
    public void testIsPdfNavigation_PdfLink() {
        doReturn(true).when(mLoadUrlParams).getIsPdf();
        boolean result = PdfUtils.isPdfNavigation(mPdfPageUrl, mLoadUrlParams);
        Assert.assertTrue("It is pdf navigation when IsPdf is set in LoadUrlParams.", result);

        doReturn(false).when(mLoadUrlParams).getIsPdf();
        result = PdfUtils.isPdfNavigation(mPdfPageUrl, mLoadUrlParams);
        Assert.assertFalse(
                "It is not pdf navigation when IsPdf is not set in LoadUrlParams.", result);

        result = PdfUtils.isPdfNavigation(mPdfPageUrl, null);
        Assert.assertFalse("It is not pdf navigation when LoadUrlParams is null.", result);
    }

    @Test
    public void testIsPdfNavigation_PdfLink_BlobUrl() {
        doReturn(true).when(mLoadUrlParams).getIsPdf();
        boolean result = PdfUtils.isPdfNavigation(mPdfPageBlobUrl, mLoadUrlParams);
        Assert.assertTrue("It is pdf navigation when IsPdf is set in LoadUrlParams.", result);

        doReturn(false).when(mLoadUrlParams).getIsPdf();
        result = PdfUtils.isPdfNavigation(mPdfPageBlobUrl, mLoadUrlParams);
        Assert.assertFalse(
                "It is not pdf navigation when IsPdf is not set in LoadUrlParams.", result);

        result = PdfUtils.isPdfNavigation(mPdfPageBlobUrl, null);
        Assert.assertFalse("It is not pdf navigation when LoadUrlParams is null.", result);
    }

    @Test
    public void testIsPdfNavigation_SchemeNotMatch() {
        boolean result =
                PdfUtils.isPdfNavigation(PdfUtils.encodePdfPageUrl(getOriginalHistoryUrl()), null);
        Assert.assertFalse(
                "It is not pdf navigation when the scheme is not one of content/file/http/https.",
                result);
    }

    @Test
    public void testIsDownloadedPdf_ContentScheme() {
        boolean result = PdfUtils.isDownloadedPdf(CONTENT_URL);
        Assert.assertFalse(
                "It is not downloaded pdf when the url does not start with chrome-native://pdf/.",
                result);

        result = PdfUtils.isDownloadedPdf(PdfUtils.encodePdfPageUrl(CONTENT_URL));
        Assert.assertTrue("It is downloaded pdf when the decoded url is content scheme.", result);
    }

    @Test
    public void testIsDownloadedPdf_SchemeNotMatch() {
        boolean result = PdfUtils.isDownloadedPdf(mPdfPageUrl);
        Assert.assertFalse(
                "It is not downloaded pdf when the scheme is not content or file.", result);
    }

    @Test
    public void testRecordPdfFrozenStateWhenDisplayed_NativePageNull() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.FrozenStateWhenDisplayed")
                        .build();
        PdfUtils.recordPdfFrozenStateWhenDisplayed(null);
        histogramExpectation.assertExpected(
                "The histogram should not be recorded when the native page is null.");
    }

    @Test
    public void testRecordPdfFrozenStateWhenDisplayed_NativePageIsNotPdf() {
        doReturn(false).when(mNativePage).isPdf();
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.FrozenStateWhenDisplayed")
                        .build();
        PdfUtils.recordPdfFrozenStateWhenDisplayed(mNativePage);
        histogramExpectation.assertExpected(
                "The histogram should not be recorded when the native page is not pdf page.");
    }

    @Test
    public void testRecordPdfFrozenStateWhenDisplayed_NotFrozen() {
        doReturn(true).when(mNativePage).isPdf();
        doReturn(false).when(mNativePage).isFrozen();
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.FrozenStateWhenDisplayed",
                        PdfUtils.AndroidPdfFrozenStateWhenDisplayed.NOT_FROZEN);
        PdfUtils.recordPdfFrozenStateWhenDisplayed(mNativePage);
        histogramExpectation.assertExpected(
                "The recorded value should be NOT_FROZEN when the pdf page is not frozen.");
        verify(mNativePage, never()).hasUnsavedChanges();
    }

    @Test
    public void testRecordPdfFrozenStateWhenDisplayed_FrozenNoUnsavedChanges() {
        doReturn(true).when(mNativePage).isPdf();
        doReturn(true).when(mNativePage).isFrozen();
        doReturn(false).when(mNativePage).hasUnsavedChanges();
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.FrozenStateWhenDisplayed",
                        PdfUtils.AndroidPdfFrozenStateWhenDisplayed.FROZEN_NO_UNSAVED_CHANGES);
        PdfUtils.recordPdfFrozenStateWhenDisplayed(mNativePage);
        histogramExpectation.assertExpected(
                "The recorded value should be FROZEN_NO_UNSAVED_CHANGES when the frozen pdf has no"
                        + " unsaved changes.");
    }

    @Test
    public void testRecordPdfFrozenStateWhenDisplayed_FrozenWithUnsavedChanges() {
        doReturn(true).when(mNativePage).isPdf();
        doReturn(true).when(mNativePage).isFrozen();
        doReturn(true).when(mNativePage).hasUnsavedChanges();
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.FrozenStateWhenDisplayed",
                        PdfUtils.AndroidPdfFrozenStateWhenDisplayed.FROZEN_WITH_UNSAVED_CHANGES);
        PdfUtils.recordPdfFrozenStateWhenDisplayed(mNativePage);
        histogramExpectation.assertExpected(
                "The recorded value should be FROZEN_WITH_UNSAVED_CHANGES when the frozen pdf has"
                        + " unsaved changes.");
    }

    @Test
    public void testEncodePdfPageUrl() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.Pdf.DownloadUrlEncoded", true)
                        .build();
        String encodedUrl = PdfUtils.encodePdfPageUrl(PDF_LINK);
        Assert.assertEquals("The encoded url should match", PDF_LINK_ENCODED, encodedUrl);
        histogramExpectation.assertExpected();
    }

    @Test
    public void testDecodePdfPageUrl() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.Pdf.DownloadUrlDecoded", true)
                        .build();
        String decodedUrl = PdfUtils.decodePdfPageUrl(PDF_LINK_ENCODED);
        Assert.assertEquals("The decoded url should match", PDF_LINK, decodedUrl);
        histogramExpectation.assertExpected();
    }

    @Test
    public void testGetPdfReDownloadUrl_Https() {
        String downloadUrl = PdfUtils.getPdfReDownloadUrl(PDF_LINK_ENCODED);
        Assert.assertEquals("The re-download url should match", PDF_LINK, downloadUrl);
    }

    @Test
    public void testGetPdfReDownloadUrl_RawHttps() {
        String downloadUrl = PdfUtils.getPdfReDownloadUrl(PDF_LINK);
        Assert.assertEquals(
                "The re-download url should match raw HTTP(S) url", PDF_LINK, downloadUrl);
    }

    @Test
    public void testIsPdfUrlMatch() {
        Assert.assertTrue(PdfUtils.isPdfUrlMatch(PDF_LINK, PDF_LINK_ENCODED));
        Assert.assertTrue(PdfUtils.isPdfUrlMatch(PDF_LINK_ENCODED, PDF_LINK));
        Assert.assertTrue(PdfUtils.isPdfUrlMatch(PDF_LINK, PDF_LINK));
        Assert.assertTrue(PdfUtils.isPdfUrlMatch(CONTENT_URL, CONTENT_URL));
        Assert.assertFalse(PdfUtils.isPdfUrlMatch(PDF_LINK, "https://www.example.com/other.pdf"));
        Assert.assertFalse(PdfUtils.isPdfUrlMatch(PDF_LINK, null));
        Assert.assertFalse(PdfUtils.isPdfUrlMatch(null, PDF_LINK));
        Assert.assertFalse(PdfUtils.isPdfUrlMatch(null, null));
    }

    @Test
    public void testGetPdfReDownloadUrl_Invalid() {
        String downloadUrl = PdfUtils.getPdfReDownloadUrl(PDF_LINK_ENCODED_INVALID);
        Assert.assertNull("The re-download url should be null", downloadUrl);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.ANDROID_HANDLE_PDF_IN_IFRAME)
    public void testGetPdfReDownloadUrlForNavigation() {
        Assert.assertEquals(
                PDF_LINK,
                PdfUtils.getPdfReDownloadUrlForNavigation(new GURL(PDF_LINK), /* isPdf= */ true));
        Assert.assertNull(
                PdfUtils.getPdfReDownloadUrlForNavigation(new GURL(PDF_LINK), /* isPdf= */ false));
        Assert.assertEquals(
                PDF_LINK,
                PdfUtils.getPdfReDownloadUrlForNavigation(
                        new GURL(PDF_LINK_ENCODED), /* isPdf= */ false));
        Assert.assertEquals(
                PDF_BLOB_URL,
                PdfUtils.getPdfReDownloadUrlForNavigation(
                        new GURL(mPdfPageBlobUrl), /* isPdf= */ false));
        Assert.assertNull(
                PdfUtils.getPdfReDownloadUrlForNavigation(
                        new GURL(mPdfPageBlobUrl), /* isPdf= */ true));
        Assert.assertNull(
                PdfUtils.getPdfReDownloadUrlForNavigation(
                        new GURL(PDF_LINK_ENCODED_INVALID), /* isPdf= */ false));
    }

    @Test
    public void testEncodeDecodeUrlWithSpecialCharacter() {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL_SPECIAL_CHARACTER);
        String decodedUrl = PdfUtils.decodePdfPageUrl(encodedUrl);
        Assert.assertEquals(
                "The decoded url should match", CONTENT_URL_SPECIAL_CHARACTER, decodedUrl);
    }

    @Test
    public void testGetEncodedContentUri_PDF() {
        when(mContentResolver.getType(any())).thenReturn(MimeTypeUtils.PDF_MIME_TYPE);
        String encodedUrl = PdfUtils.getEncodedContentUri(CONTENT_URL, mContext);
        Assert.assertFalse("The encoded url should exist", TextUtils.isEmpty(encodedUrl));
    }

    @Test
    public void testGetEncodedContentUri_Image() {
        when(mContentResolver.getType(any())).thenReturn("image/jpeg");
        String encodedUrl = PdfUtils.getEncodedContentUri(CONTENT_URL, mContext);
        Assert.assertTrue("The encoded url should not exist", TextUtils.isEmpty(encodedUrl));
    }

    @Test
    public void testGetEncodedContentUri_Https() {
        String encodedUrl = PdfUtils.getEncodedContentUri(PDF_LINK, mContext);
        Assert.assertTrue("The encoded url should not exist", TextUtils.isEmpty(encodedUrl));
    }

    @Test
    public void testGetContentUri_NonIncognito() {
        Uri uri = PdfUtils.getContentUri(FILE_PATH, FILE_NAME, "tab_id", false);
        Assert.assertNotNull("Uri should not be null", uri);
        // Should be a file URI or content URI from ChromeFileProvider (which is mocked to
        // CONTENT_URL)
        Assert.assertTrue(uri.toString().startsWith(CONTENT_URL));
    }

    @Test
    public void testGetContentUri_Incognito() {
        ContextUtils.initApplicationContextForTests(mContext);
        when(mContext.getPackageName()).thenReturn("com.example.app");

        String incognitoPath = "/proc/self/fd/123";
        Uri uri = PdfUtils.getContentUri(incognitoPath, FILE_NAME, "tab_id", true);
        Assert.assertNotNull("Uri should not be null", uri);
        Assert.assertTrue(uri.getAuthority().endsWith(".PdfContentProvider"));
        Assert.assertNotEquals("tab_id", uri.getLastPathSegment());

        // Reuse test
        Uri uri2 = PdfUtils.getContentUri(incognitoPath, FILE_NAME, "tab_id", true);
        Assert.assertEquals("Should reuse the same URI for same tab and path", uri, uri2);

        // Different path test (should NOT reuse, should return a new URI)
        String incognitoPath2 = "/proc/self/fd/124";
        Uri uri3 = PdfUtils.getContentUri(incognitoPath2, FILE_NAME, "tab_id", true);
        Assert.assertNotNull("Uri should not be null", uri3);
        Assert.assertNotEquals("Should not reuse URI for different path", uri, uri3);
    }

    @Test
    public void testGetContentUri_Incognito_InvalidPath() {
        Uri uri = PdfUtils.getContentUri("/invalid/path", FILE_NAME, "tab_id", true);
        Assert.assertNull("Uri should be null for invalid path in Incognito", uri);
    }

    @Test
    public void testIsUriSafeForSharing_NullUri() {
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(null, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_NonContentScheme() {
        Uri fileUri = Uri.parse("file:///sdcard/Downloads/sample.pdf");
        Assert.assertTrue(PdfUtils.isUriSafeForSharing(fileUri, mContext));

        Uri httpsUri = Uri.parse("https://example.com/sample.pdf");
        Assert.assertTrue(PdfUtils.isUriSafeForSharing(httpsUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_UnresolvedProvider() {
        Uri contentUri = Uri.parse("content://unknown.provider/sample.pdf");
        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("unknown.provider", 0)).thenReturn(null);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_ExternalProvider() {
        Uri contentUri = Uri.parse("content://com.external.provider/sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("com.external.app", Process.myUid() + 1);

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("com.external.provider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_InternalFileProvider_PdfsAllowed() {
        Uri contentUri = Uri.parse("content://org.chromium.chrome.FileProvider/pdfs/sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.FileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_InternalFileProvider_DownloadsAllowed() {
        Uri contentUri =
                Uri.parse("content://org.chromium.chrome.FileProvider/downloads/sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.FileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_InternalFileProvider_PasswordsBlocked() {
        Uri contentUri =
                Uri.parse("content://org.chromium.chrome.FileProvider/passwords/ChromePass.csv");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.FileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertFalse(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_InternalPdfContentProvider_Allowed() {
        Uri contentUri = Uri.parse("content://org.chromium.chrome.PdfContentProvider/12345678");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.PdfContentProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_OtherInternalProvider_Blocked() {
        Uri contentUri = Uri.parse("content://org.chromium.chrome.ChromeBrowserProvider/bookmarks");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.ChromeBrowserProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertFalse(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_DownloadFileProvider_DownloadAllowed() {
        Uri contentUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/download?file=sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.DownloadFileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_DownloadFileProvider_DownloadExternalAllowed() {
        Uri contentUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/download_external?file=sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.DownloadFileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_DownloadFileProvider_ExternalVolumeAllowed() {
        Uri contentUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/external_volume?file=sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.DownloadFileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertTrue(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_DownloadFileProvider_InvalidPathBlocked() {
        Uri contentUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/invalid_path?file=sample.pdf");
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());

        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.DownloadFileProvider", 0))
                .thenReturn(providerInfo);

        Assert.assertFalse(PdfUtils.isUriSafeForSharing(contentUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_EncodedOrUserInfoAuthority_Blocked() {
        ProviderInfo fileProviderInfo = createProviderInfo("org.chromium.chrome", Process.myUid());
        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.FileProvider", 0))
                .thenReturn(fileProviderInfo);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.DownloadFileProvider", 0))
                .thenReturn(fileProviderInfo);

        Uri encodedFileProviderUri =
                Uri.parse("content://org%2Echromium%2Echrome.FileProvider/downloads/statement.pdf");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(encodedFileProviderUri, mContext));

        Uri encodedPdfsUri =
                Uri.parse("content://org%2Echromium%2Echrome.FileProvider/pdfs/tax-return.pdf");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(encodedPdfsUri, mContext));

        Uri encodedDownloadProviderUri =
                Uri.parse(
                        "content://org%2Echromium%2Echrome.DownloadFileProvider/download?file=report.pdf");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(encodedDownloadProviderUri, mContext));

        Uri userInfoUri =
                Uri.parse("content://user@org.chromium.chrome.FileProvider/downloads/sample.pdf");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(userInfoUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_InternalFileProvider_InvalidSegmentsBlocked() {
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());
        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.FileProvider", 0))
                .thenReturn(providerInfo);

        Uri rootOnlyUri = Uri.parse("content://org.chromium.chrome.FileProvider/downloads");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(rootOnlyUri, mContext));

        Uri traversalUri =
                Uri.parse(
                        "content://org.chromium.chrome.FileProvider/downloads/../passwords/ChromePass.csv");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(traversalUri, mContext));

        Uri encodedTraversalUri =
                Uri.parse(
                        "content://org.chromium.chrome.FileProvider/downloads/%2e%2e/passwords/ChromePass.csv");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(encodedTraversalUri, mContext));
    }

    @Test
    public void testIsUriSafeForSharing_DownloadFileProvider_InvalidQueryOrSegmentsBlocked() {
        ProviderInfo providerInfo = createProviderInfo("org.chromium.chrome", Process.myUid());
        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.resolveContentProvider("org.chromium.chrome.DownloadFileProvider", 0))
                .thenReturn(providerInfo);

        Uri missingFileParamUri =
                Uri.parse("content://org.chromium.chrome.DownloadFileProvider/download");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(missingFileParamUri, mContext));

        Uri emptyFileParamUri =
                Uri.parse("content://org.chromium.chrome.DownloadFileProvider/download?file=");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(emptyFileParamUri, mContext));

        Uri traversalFileParamUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/download?file=../secret.pdf");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(traversalFileParamUri, mContext));

        Uri extraPathSegmentUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/download/extra?file=sample.pdf");
        Assert.assertFalse(PdfUtils.isUriSafeForSharing(extraPathSegmentUri, mContext));

        Uri doubleDotFilenameUri =
                Uri.parse(
                        "content://org.chromium.chrome.DownloadFileProvider/download?file=report..draft.pdf");
        Assert.assertTrue(PdfUtils.isUriSafeForSharing(doubleDotFilenameUri, mContext));
    }

    private static ProviderInfo createProviderInfo(String packageName, int uid) {
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.packageName = packageName;
        providerInfo.applicationInfo = new ApplicationInfo();
        providerInfo.applicationInfo.uid = uid;
        return providerInfo;
    }

    @Implements(SdkExtensions.class)
    public static class ShadowSdkExtensions {
        private static int sExtensionVersion;

        @Implementation
        protected static int getExtensionVersion(int extension) {
            return sExtensionVersion;
        }

        public static void setExtensionVersion(int version) {
            sExtensionVersion = version;
        }
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testIsInlinePdfV2Enabled_FeatureDisabled() {
        Assert.assertFalse(PdfUtils.isInlinePdfV2Enabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(sdk = Build.VERSION_CODES.R)
    public void testIsInlinePdfV2Enabled_LowSdk() {
        Assert.assertFalse(PdfUtils.isInlinePdfV2Enabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2Enabled_SdkS_LowExtension() {
        ShadowSdkExtensions.setExtensionVersion(12);
        Assert.assertFalse(PdfUtils.isInlinePdfV2Enabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2Enabled_SdkS_HighExtension() {
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertTrue(PdfUtils.isInlinePdfV2Enabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.TIRAMISU,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2Enabled_SdkT_LowExtension() {
        ShadowSdkExtensions.setExtensionVersion(12);
        Assert.assertFalse(PdfUtils.isInlinePdfV2Enabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.TIRAMISU,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2Enabled_SdkT_HighExtension() {
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertTrue(PdfUtils.isInlinePdfV2Enabled());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testIsInlinePdfV2FormFillingEnabled_FeatureDisabled() {
        Assert.assertFalse(PdfUtils.isInlinePdfV2FormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/false")
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2FormFillingEnabled_ParamDisabled() {
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertFalse(PdfUtils.isInlinePdfV2FormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2FormFillingEnabled_ParamEnabled() {
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertTrue(PdfUtils.isInlinePdfV2FormFillingEnabled());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testIsInlinePdfV2EditEnabled_FeatureDisabled() {
        Assert.assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(sdk = Build.VERSION_CODES.R)
    public void testIsInlinePdfV2EditEnabled_LowSdk() {
        Assert.assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2EditEnabled_SdkS_LowExtension() {
        ShadowSdkExtensions.setExtensionVersion(17);
        Assert.assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2EditEnabled_SdkS_HighExtension() {
        ShadowSdkExtensions.setExtensionVersion(18);
        Assert.assertTrue(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.TIRAMISU,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2EditEnabled_SdkT_LowExtension() {
        ShadowSdkExtensions.setExtensionVersion(17);
        Assert.assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.TIRAMISU,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2EditEnabled_SdkT_HighExtension() {
        ShadowSdkExtensions.setExtensionVersion(18);
        Assert.assertTrue(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2EditEnabled_SdkV_LowExtension() {
        ShadowSdkExtensions.setExtensionVersion(17);
        Assert.assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testIsInlinePdfV2EditEnabled_SdkV_HighExtension() {
        ShadowSdkExtensions.setExtensionVersion(18);
        Assert.assertTrue(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testIsInlinePdfV2EditEnabled_SdkBaklava() {
        Assert.assertTrue(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    public void testIsInlinePdfV2EditEnabled_TestingOverride() {
        PdfUtils.setInlinePdfV2EditEnabledForTesting(true);
        Assert.assertTrue(PdfUtils.isInlinePdfV2EditEnabled());

        PdfUtils.setInlinePdfV2EditEnabledForTesting(false);
        Assert.assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    public void testShouldOpenPdfInline_LowSdk() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(false));
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testShouldOpenPdfInline_SdkS_LowExtension() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ShadowSdkExtensions.setExtensionVersion(12);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(false));
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testShouldOpenPdfInline_SdkS_HighExtension() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertTrue(PdfUtils.shouldOpenPdfInline(false));
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.TIRAMISU,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testShouldOpenPdfInline_SdkT_LowExtension() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ShadowSdkExtensions.setExtensionVersion(12);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(false));
    }

    @Test
    @Config(
            sdk = Build.VERSION_CODES.TIRAMISU,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testShouldOpenPdfInline_SdkT_HighExtension() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertTrue(PdfUtils.shouldOpenPdfInline(false));
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testShouldOpenPdfInline_SdkV() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        Assert.assertTrue(PdfUtils.shouldOpenPdfInline(false));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2_INCOGNITO)
    @Config(sdk = Build.VERSION_CODES.Q)
    public void testShouldOpenPdfInline_Incognito_SdkQ() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2_INCOGNITO)
    @Config(sdk = Build.VERSION_CODES.R)
    public void testShouldOpenPdfInline_Incognito_SdkR() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2_INCOGNITO)
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testShouldOpenPdfInline_Incognito_SdkS_LowExtension() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ShadowSdkExtensions.setExtensionVersion(12);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2_INCOGNITO)
    @Config(
            sdk = Build.VERSION_CODES.S,
            shadows = {PdfUtilsUnitTest.ShadowSdkExtensions.class})
    public void testShouldOpenPdfInline_Incognito_SdkS_HighExtension() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        ShadowSdkExtensions.setExtensionVersion(13);
        Assert.assertTrue(PdfUtils.shouldOpenPdfInline(true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2_INCOGNITO)
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testShouldOpenPdfInline_Incognito_SdkV_Enabled() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        Assert.assertTrue(PdfUtils.shouldOpenPdfInline(true));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2_INCOGNITO)
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testShouldOpenPdfInline_Incognito_SdkV_Disabled() {
        PdfUtils.setShouldOpenPdfInlineForTesting(false);
        Assert.assertFalse(PdfUtils.shouldOpenPdfInline(true));
    }

    @Test
    public void testRecordSelectionMenuItem() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.SelectionMenuItem", PdfUtils.PdfSelectionMenuItem.SHARE);
        PdfUtils.recordSelectionMenuItem(PdfUtils.PdfSelectionMenuItem.SHARE);
        histogramExpectation.assertExpected();
    }

    @Test
    public void testRecordHyperlinkClickResult() {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.Hyperlink.ClickResult",
                        PdfUtils.PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED);
        PdfUtils.recordHyperlinkClickResult(
                PdfUtils.PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED);
        histogramExpectation.assertExpected();
    }

    @Test
    public void testRecordDiscardAnnotations() {
        PdfUtils.recordDiscardAnnotations();
        Assert.assertTrue(
                mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
    }

    @Test
    public void testRecordEditFabAction() {
        PdfUtils.recordEditFabAction();
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.EditFab"));
    }

    @Test
    public void testMaybeDeleteTransientFile_WebPdf_DeletesFile() throws Exception {
        File tempFile = File.createTempFile("test_transient_web", ".pdf");
        tempFile.deleteOnExit();
        Assert.assertTrue(tempFile.exists());

        PdfUtils.maybeDeleteTransientFile(tempFile.getAbsolutePath(), mPdfPageUrl);
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertFalse("Transient file should be deleted for web PDF", tempFile.exists());
    }

    @Test
    public void testMaybeDeleteTransientFile_LocalPdf_DoesNotDeleteFile() throws Exception {
        File tempFile = File.createTempFile("test_transient_local", ".pdf");
        tempFile.deleteOnExit();
        Assert.assertTrue(tempFile.exists());

        PdfUtils.maybeDeleteTransientFile(tempFile.getAbsolutePath(), CONTENT_URL);
        RobolectricUtil.runAllBackgroundAndUi();

        Assert.assertTrue("File should not be deleted for local PDF", tempFile.exists());
        tempFile.delete();
    }

    @Test
    public void testMaybeDeleteTransientFile_ContentUriPath_DoesNothing() {
        PdfUtils.maybeDeleteTransientFile("content://downloads/1", mPdfPageUrl);
        // Should not throw or perform file operations.
    }

    @Test
    public void testRecordRecoveredFragmentUriMatches() {
        HistogramWatcher histogramExpectationTrue =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.RecoveredFragmentUriMatches", true);
        PdfUtils.recordRecoveredFragmentUriMatches(true);
        histogramExpectationTrue.assertExpected();

        HistogramWatcher histogramExpectationFalse =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.RecoveredFragmentUriMatches", false);
        PdfUtils.recordRecoveredFragmentUriMatches(false);
        histogramExpectationFalse.assertExpected();
    }

    @Test
    public void testGetPageNumberFromUrl() {
        Assert.assertEquals("Null url should return 0.", 0, PdfUtils.getPageNumberFromUrl(null));
        Assert.assertEquals(
                "Url without a fragment should return 0.",
                0,
                PdfUtils.getPageNumberFromUrl(PDF_LINK));
        Assert.assertEquals(
                "Direct http url with #page should return the page number.",
                10,
                PdfUtils.getPageNumberFromUrl(PDF_LINK + "#page=10"));
        Assert.assertEquals(
                "File url with #page should return the page number.",
                2,
                PdfUtils.getPageNumberFromUrl(FILE_URL + "#page=2"));
        Assert.assertEquals(
                "Wrapped pdf page url should return the page from the encoded download url.",
                3,
                PdfUtils.getPageNumberFromUrl(PdfUtils.encodePdfPageUrl(PDF_LINK + "#page=3")));
        Assert.assertEquals(
                "The page parameter should be parsed among other open parameters.",
                5,
                PdfUtils.getPageNumberFromUrl(PDF_LINK + "#nameddest=chapter1&page=5&zoom=100"));
        Assert.assertEquals(
                "page=0 is invalid and should return 0.",
                0,
                PdfUtils.getPageNumberFromUrl(PDF_LINK + "#page=0"));
        Assert.assertEquals(
                "Negative page should return 0.",
                0,
                PdfUtils.getPageNumberFromUrl(PDF_LINK + "#page=-1"));
        Assert.assertEquals(
                "Non-numeric page should return 0.",
                0,
                PdfUtils.getPageNumberFromUrl(PDF_LINK + "#page=abc"));
    }

    @Test
    public void testGetPageNumberFromUrl_DoesNotRecordDecodeHistogram() {
        String encodedWithPage = PdfUtils.encodePdfPageUrl(PDF_LINK + "#page=3");
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadUrlDecoded")
                        .build();

        Assert.assertEquals(0, PdfUtils.getPageNumberFromUrl(PDF_LINK_ENCODED));
        Assert.assertEquals(3, PdfUtils.getPageNumberFromUrl(encodedWithPage));
        histogramWatcher.assertExpected();
    }

    @Test
    public void testGetPdfInfo_PreservesInitiatorOrigin() {
        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);
        doReturn(true).when(mNativePage).isPdf();
        doReturn(FILE_NAME).when(mNativePage).getTitle();
        doReturn(FILE_PATH).when(mNativePage).getCanonicalFilepath();
        doReturn(true).when(mNativePage).isDownloadSafe();
        doReturn(initiatorOrigin).when(mNativePage).getInitiatorOrigin();

        PdfInfo pdfInfo = PdfUtils.getPdfInfo(mNativePage);
        Assert.assertNotNull(pdfInfo);
        Assert.assertEquals(FILE_NAME, pdfInfo.filename);
        Assert.assertEquals(FILE_PATH, pdfInfo.filepath);
        Assert.assertTrue(pdfInfo.isDownloadSafe);
        Assert.assertEquals(initiatorOrigin, pdfInfo.initiatorOrigin);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_LAUNCHER_ACTIVITY)
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testUpdatePdfLauncherActivityEnabled_FlagEnabled() throws Exception {
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ true,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
                /* expectedState= */ null);
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ true,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                /* expectedState= */ null);
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ true,
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED);
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ false,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.PDF_LAUNCHER_ACTIVITY)
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testUpdatePdfLauncherActivityEnabled_FlagDisabled() throws Exception {
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ true,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ false,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
                /* expectedState= */ null);
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ false,
                PackageManager.COMPONENT_ENABLED_STATE_ENABLED,
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_LAUNCHER_ACTIVITY)
    @Config(sdk = Build.VERSION_CODES.R)
    public void testUpdatePdfLauncherActivityEnabled_UnsupportedPlatform() throws Exception {
        verifyUpdatePdfLauncherActivityEnabled(
                /* isManifestEnabled= */ true,
                PackageManager.COMPONENT_ENABLED_STATE_DEFAULT,
                PackageManager.COMPONENT_ENABLED_STATE_DISABLED);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_LAUNCHER_ACTIVITY)
    @Config(sdk = Build.VERSION_CODES.BAKLAVA)
    public void testUpdatePdfLauncherActivityEnabled_ComponentMissing() throws Exception {
        when(mContext.getPackageName()).thenReturn(PDF_LAUNCHER_COMPONENT.getPackageName());
        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.getComponentEnabledSetting(PDF_LAUNCHER_COMPONENT))
                .thenReturn(PackageManager.COMPONENT_ENABLED_STATE_DEFAULT);
        when(mPackageManager.getActivityInfo(
                        PDF_LAUNCHER_COMPONENT, PackageManager.MATCH_DISABLED_COMPONENTS))
                .thenThrow(new PackageManager.NameNotFoundException());

        PdfUtils.updatePdfLauncherActivityEnabled();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mPackageManager)
                .getActivityInfo(PDF_LAUNCHER_COMPONENT, PackageManager.MATCH_DISABLED_COMPONENTS);
        verify(mPackageManager, never()).setComponentEnabledSetting(any(), anyInt(), anyInt());
    }

    private void verifyUpdatePdfLauncherActivityEnabled(
            boolean isManifestEnabled, int currentState, @Nullable Integer expectedState)
            throws Exception {
        clearInvocations(mPackageManager);
        when(mContext.getPackageName()).thenReturn(PDF_LAUNCHER_COMPONENT.getPackageName());
        when(mContext.getPackageManager()).thenReturn(mPackageManager);
        when(mPackageManager.getComponentEnabledSetting(PDF_LAUNCHER_COMPONENT))
                .thenReturn(currentState);
        if (currentState == PackageManager.COMPONENT_ENABLED_STATE_DEFAULT) {
            ActivityInfo activityInfo = new ActivityInfo();
            activityInfo.enabled = isManifestEnabled;
            when(mPackageManager.getActivityInfo(
                            PDF_LAUNCHER_COMPONENT, PackageManager.MATCH_DISABLED_COMPONENTS))
                    .thenReturn(activityInfo);
        }

        PdfUtils.updatePdfLauncherActivityEnabled();
        RobolectricUtil.runAllBackgroundAndUi();

        if (expectedState == null) {
            verify(mPackageManager).getComponentEnabledSetting(PDF_LAUNCHER_COMPONENT);
            verify(mPackageManager, never()).setComponentEnabledSetting(any(), anyInt(), anyInt());
        } else {
            verify(mPackageManager)
                    .setComponentEnabledSetting(
                            PDF_LAUNCHER_COMPONENT, expectedState, PackageManager.DONT_KILL_APP);
        }
    }
}
