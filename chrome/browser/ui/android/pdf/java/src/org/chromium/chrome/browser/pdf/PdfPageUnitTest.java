// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.DialogInterface;
import android.net.Uri;
import android.os.Build;
import android.view.View;
import android.view.ViewGroup;

import androidx.appcompat.app.AlertDialog;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowDialog;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowToast;

import org.chromium.base.UserDataHost;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.FrozenNativePage;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.browser.util.ChromeFileProvider;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.MimeTypeUtils;
import org.chromium.ui.base.TestActivity;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestOrigins;
import org.chromium.url.Origin;

import java.io.File;

@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
@DisableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
@Config(
        sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM,
        instrumentedPackages = {"androidx.fragment.app", "androidx.pdf"},
        shadows = {
            PdfCoordinatorUnitTest.ShadowPdfViewerFragment.class,
            PdfCoordinatorUnitTest.ShadowEditablePdfViewerFragment.class,
            ShadowToast.class
        })
public class PdfPageUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private NativePageHost mMockNativePageHost;
    @Mock private Profile mMockProfile;
    @Mock private Destroyable mMarginSupplier;
    @Mock private PdfFragmentViewTracker mPdfFragmentViewTracker;
    @Mock private Tab mMockTab;

    private Activity mActivity;
    private UserDataHost mUserDataHost;
    private PdfInfo mPdfInfo;
    private String mPdfPageUrl;
    private String mPdfPageBlobUrl;
    private UserActionTester mUserActionTester;

    private static final String DEFAULT_TAB_TITLE = "Loading PDF…";
    private static final int TAB_ID = 123;
    private static final String CONTENT_URL = "content://media/external/downloads/1000000022";
    private static final String FILE_URL = "file:///media/external/downloads/sample.pdf";
    private static final String PDF_LINK = "https://www.foo.com/testfiles/pdf/sample.pdf";
    private static final String PDF_BLOB_URL = "blob:https://www.foo.com/abc";
    private static final String FILE_PATH = "/media/external/downloads/sample.pdf";
    private static final String FILE_NAME = "sample.pdf";

    @Before
    public void setUp() {
        PostTask.setPrenativeThreadPoolExecutorForTesting(Runnable::run);
        mActivityScenarioRule
                .getScenario()
                .onActivity(
                        activity -> {
                            mActivity = activity;
                            doReturn(activity).when(mMockNativePageHost).getContext();
                        });
        doReturn(mMarginSupplier).when(mMockNativePageHost).createDefaultMarginAdapter(any());
        doReturn(TAB_ID).when(mMockTab).getId();
        UserDataHost userDataHost = new UserDataHost();
        doReturn(userDataHost).when(mMockTab).getUserDataHost();
        mPdfInfo = new PdfInfo();
        ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(CONTENT_URL));
        PdfCoordinator.skipLoadPdfForTesting(true);
        mPdfPageUrl = PdfUtils.encodePdfPageUrl(PDF_LINK);
        mPdfPageBlobUrl = PdfUtils.encodePdfPageUrl(PDF_BLOB_URL);
        mUserDataHost = new UserDataHost();
        doReturn(mUserDataHost).when(mMockTab).getUserDataHost();
        doReturn(mMockProfile).when(mMockTab).getProfile();
        doReturn(TAB_ID).when(mMockTab).getId();
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() throws Exception {
        ShadowToast.reset();
        ChromeFileProvider.setGeneratedUriForTesting(null);
        PdfContentProvider.cleanUpForTesting();
        PdfCoordinator.skipLoadPdfForTesting(false);
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
        }
    }

    @Test
    public void testCreatePdfPage_WithContentUri() throws Exception {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.Pdf.AssistContent.IsWorkProfile", true)
                        .build();
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);
        Assert.assertEquals(
                "Pdf page host should match.", UrlConstants.PDF_HOST, pdfPage.getHost());
        Assert.assertEquals("Pdf page url should match.", encodedUrl, pdfPage.getUrl());
        Assert.assertFalse(
                "Pdf should not be loaded when the view is not attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        // Simulate tab brought from background to foreground
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();
        Assert.assertTrue(
                "Pdf should be loaded when the view is attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());
        String jsonString = pdfPage.requestAssistContent(/* isWorkProfile= */ true);
        Assert.assertNotNull(
                "Assist content should be generated when the pdf is ready to load", jsonString);
        JSONObject jsonObject = new JSONObject(jsonString);
        JSONObject metadata = (JSONObject) jsonObject.get(PdfCoordinator.JSON_KEY_FILE_METADATA);
        Assert.assertEquals(
                "File uri should match.",
                pdfPage.mPdfCoordinator.getUri().toString(),
                metadata.get(PdfCoordinator.JSON_KEY_FILE_URI));
        Assert.assertEquals(
                "File name should match.",
                pdfPage.getTitle(),
                metadata.get(PdfCoordinator.JSON_KEY_FILE_NAME));
        Assert.assertEquals(
                "Mime type should match.",
                MimeTypeUtils.PDF_MIME_TYPE,
                metadata.get(PdfCoordinator.JSON_KEY_MIME_TYPE));
        Assert.assertEquals(
                "Work profile should match.",
                true,
                metadata.get(PdfCoordinator.JSON_KEY_IS_WORK_PROFILE));
        histogramExpectation.assertExpected();

        Uri fileUri =
                pdfPage.getFileUri(
                        /* isWorkProfile= */ true, "com.google.android.googlequicksearchbox");
        Assert.assertNotNull("File uri should be generated when the pdf is ready to load", fileUri);
        Assert.assertEquals(
                "File uri should match.",
                pdfPage.mPdfCoordinator.getUri().toString(),
                fileUri.toString());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_HttpPdf() throws Exception {
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before reload", tempFile.exists());

        pdfPage.reload();

        verify(mMockNativePageHost)
                .loadUrl(
                        argThat(
                                params ->
                                        params.getUrl().equals(PDF_LINK)
                                                && params.getShouldReplaceCurrentEntry()
                                                && params.getInitiatorOrigin() == null),
                        eq(false));
        assertFalse("Transient file should be deleted on reload", tempFile.exists());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_HttpPdf_PreservesInitiatorOrigin() throws Exception {
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        Origin initiatorOrigin = JUnitTestOrigins.createTuple("https", "initiator.example", 443);
        PdfInfo pdfInfo = PdfInfo.initReuse(/* preferReuse= */ false, initiatorOrigin);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        pdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertEquals(initiatorOrigin, pdfPage.getInitiatorOrigin());
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);

        pdfPage.reload();

        verify(mMockNativePageHost)
                .loadUrl(
                        argThat(
                                params ->
                                        params.getUrl().equals(PDF_LINK)
                                                && params.getShouldReplaceCurrentEntry()
                                                && initiatorOrigin.equals(
                                                        params.getInitiatorOrigin())),
                        eq(false));

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_HttpPdf_RawUrl() throws Exception {
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        // Test when PdfPage is initialized with raw HTTP(S) URL (e.g. after tab reparenting / drag
        // & drop)
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        PDF_LINK,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before reload", tempFile.exists());

        pdfPage.reload();

        verify(mMockNativePageHost)
                .loadUrl(
                        argThat(
                                params ->
                                        params.getUrl().equals(PDF_LINK)
                                                && params.getShouldReplaceCurrentEntry()),
                        eq(false));
        assertFalse("Transient file should be deleted on reload", tempFile.exists());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_HttpPdf_Incognito_CleansUpContentUri() throws Exception {
        doReturn(true).when(mMockProfile).isOffTheRecord();
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before reload", tempFile.exists());

        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();
        assertTrue(
                "Pdf should be loaded when view is attached",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        Uri uri = pdfPage.getUri();
        assertNotNull(uri);
        String streamId = uri.getLastPathSegment();
        assertNotNull(streamId);
        assertTrue(PdfContentProvider.hasStreamForTesting(streamId));

        pdfPage.reload();

        verify(mMockNativePageHost)
                .loadUrl(
                        argThat(
                                params ->
                                        params.getUrl().equals(PDF_LINK)
                                                && params.getShouldReplaceCurrentEntry()),
                        eq(true));
        assertFalse("Transient file should be deleted on reload", tempFile.exists());
        assertFalse(
                "Content URI stream should be removed on reload in incognito",
                PdfContentProvider.hasStreamForTesting(streamId));

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_ContentUri() throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);

        // Simulate tab brought from background to foreground to load PDF
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();
        Assert.assertTrue(
                "Pdf should be loaded when the view is attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        PdfCoordinator.ChromePdfViewerFragment oldFragment =
                ((PdfCoordinator) pdfPage.mPdfCoordinator).mChromePdfViewerFragment;
        Assert.assertNotNull("Fragment should not be null initially", oldFragment);

        pdfPage.reload();

        Assert.assertNotSame(
                "Fragment should be recreated",
                oldFragment,
                ((PdfCoordinator) pdfPage.mPdfCoordinator).mChromePdfViewerFragment);

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDestroy_WebPdf_DeletesFile() throws Exception {
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before destroy", tempFile.exists());

        pdfPage.destroy();

        assertFalse("Transient file should be deleted on destroy", tempFile.exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDestroy_WebPdf_Incognito_CleansUpContentUri() throws Exception {
        doReturn(true).when(mMockProfile).isOffTheRecord();
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before destroy", tempFile.exists());

        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();
        assertTrue(
                "Pdf should be loaded when view is attached",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        Uri uri = pdfPage.getUri();
        assertNotNull(uri);
        String streamId = uri.getLastPathSegment();
        assertNotNull(streamId);
        assertTrue(PdfContentProvider.hasStreamForTesting(streamId));

        contentView.removeView(view);
        pdfPage.destroy();

        assertFalse("Transient file should be deleted on destroy", tempFile.exists());
        assertFalse(
                "Content URI stream should be removed on destroy in incognito",
                PdfContentProvider.hasStreamForTesting(streamId));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDestroy_PreservesFile_WhenTabDetachedFromActivity() throws Exception {
        doReturn(true).when(mMockTab).isDetachedFromActivity();
        doReturn(new GURL(mPdfPageUrl)).when(mMockTab).getUrl();
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before destroy", tempFile.exists());

        pdfPage.destroy();

        assertTrue(
                "Transient file should be preserved when tab is transferred across activities",
                tempFile.exists());
        tempFile.delete();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDestroy_PreservesFile_WhenTabHidden() throws Exception {
        doReturn(true).when(mMockTab).isHidden();
        doReturn(new GURL(mPdfPageUrl)).when(mMockTab).getUrl();
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        assertTrue("Transient file should exist before destroy", tempFile.exists());

        pdfPage.destroy();

        assertTrue(
                "Transient file should be preserved when tab is hidden in background",
                tempFile.exists());
        tempFile.delete();
    }

    @Test
    public void testCreatePdfPage_WithFileUri() {
        String encodedUrl = PdfUtils.encodePdfPageUrl(FILE_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);
        Assert.assertEquals("Pdf page title should match.", FILE_NAME, pdfPage.getTitle());
        Assert.assertEquals(
                "Pdf page host should match.", UrlConstants.PDF_HOST, pdfPage.getHost());
        Assert.assertEquals("Pdf page url should match.", encodedUrl, pdfPage.getUrl());
        Assert.assertFalse(
                "Pdf should not be loaded when the view is not attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        // Simulate tab brought from background to foreground
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();
        Assert.assertTrue(
                "Pdf should be loaded when the view is attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());
        contentView.removeView(view);
    }

    @Test
    public void testChangeZoomLevel() {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);

        // Current zoom level is 1.0f.
        // Decrease zoom level (decrease = true) -> next level should be 0.9f, which is valid, so it
        // returns true.
        Assert.assertTrue(pdfPage.changeZoomLevel(/* decrease= */ true));

        // Simulate viewport update so the model reflects the current zoom level.
        ((PdfCoordinator) pdfPage.mPdfCoordinator).onViewportChanged(0, 0.9f);

        // Increase zoom level (decrease = false) -> next level should be 1.0f, which is valid, so
        // it returns true.
        Assert.assertTrue(pdfPage.changeZoomLevel(/* decrease= */ false));
    }

    @Test
    public void testResetZoomLevel() {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);

        PdfCoordinator pdfCoordinator = (PdfCoordinator) pdfPage.mPdfCoordinator;
        PdfToolbarCoordinator toolbar = pdfCoordinator.getToolbarCoordinatorForTesting();
        Assert.assertNotNull(toolbar);

        // Initially no default zoom level set.
        Assert.assertFalse(pdfPage.resetZoomLevel());

        // Set default zoom level.
        toolbar.setDefaultZoomLevel(1.5f);

        // Zoom should reset successfully.
        Assert.assertTrue(pdfPage.resetZoomLevel());
    }

    @Test
    public void testCreatePdfPage_WithPdfLink_Https() throws Exception {
        testCreatePdfPage_WithPdfLink(mPdfPageUrl);
    }

    @Test
    public void testCreatePdfPage_WithPdfLink_Blob() throws Exception {
        testCreatePdfPage_WithPdfLink(mPdfPageBlobUrl);
    }

    // Test the current NativePage for a local pdf is reused for various pdf URLs.
    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testShouldReusePage_LocalPdf() throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        String currentUrl = encodedUrl;
        String nextUrl = "content://media/external/downloads/1000000088";
        String nextUrlExternal = PDF_LINK;
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        assertTrue(
                "Entering a local pdf URL should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrl, /* preferReuse= */ true));
        assertTrue(
                "Navigating to a local pdf should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrl, /* preferReuse= */ false));
        assertFalse(
                "Reloading a local pdf URL on activity restart should create a new the page",
                pdfPage.shouldReusePage(currentUrl, currentUrl, /* preferReuse= */ false));

        assertTrue(
                "Entering an external pdf URL should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrlExternal, /* preferReuse= */ true));
        assertTrue(
                "Navigating to an external pdf should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrlExternal, /* preferReuse= */ false));
    }

    // Test the current NativePage for an external pdf is reused for various pdf URLs.
    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testShouldReusePage_ExternalPdf() throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(PDF_LINK);
        String currentUrl = encodedUrl;
        String nextUrlLocal = "content://media/external/downloads/1000000088";
        String nextUrlExternal = "https://abc.xyz/report.pdf";
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        assertTrue(
                "Entering a local pdf URL should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrlLocal, /* preferReuse= */ true));
        assertTrue(
                "Navigating to a local pdf should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrlLocal, /* preferReuse= */ false));
        assertFalse(
                "Reloading the current pdf URL on activity restart should create a new the page",
                pdfPage.shouldReusePage(currentUrl, PDF_LINK, /* preferReuse= */ false));

        assertTrue(
                "Entering an external pdf URL should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrlExternal, /* preferReuse= */ true));
        assertTrue(
                "Navigating to an external pdf should reuse the page",
                pdfPage.shouldReusePage(currentUrl, nextUrlExternal, /* preferReuse= */ false));
    }

    private void testCreatePdfPage_WithPdfLink(String pdfPageUrl) throws Exception {
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newBuilder()
                        .expectBooleanRecord("Android.Pdf.AssistContent.IsWorkProfile", false)
                        .build();
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        pdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);
        Assert.assertFalse(
                "Pdf should not be loaded when the download is not completed.",
                pdfPage.mPdfCoordinator.isPdfLoaded());
        Assert.assertNull(
                "Assist content cannot be generated when the pdf is not ready to load",
                pdfPage.requestAssistContent(/* isWorkProfile= */ false));

        // Simulate download complete
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        Assert.assertEquals("Pdf page title should match.", FILE_NAME, pdfPage.getTitle());
        Assert.assertEquals(
                "Pdf page host should match.", UrlConstants.PDF_HOST, pdfPage.getHost());
        Assert.assertEquals("Pdf page url should match.", pdfPageUrl, pdfPage.getUrl());
        Assert.assertFalse(
                "Pdf should not be loaded when the view is not attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        // Simulate tab brought from background to foreground
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();
        Assert.assertTrue(
                "Pdf should be loaded when the view is attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());
        String jsonString = pdfPage.requestAssistContent(/* isWorkProfile= */ false);
        Assert.assertNotNull(
                "Assist content should be generated when the pdf is ready to load", jsonString);
        JSONObject jsonObject = new JSONObject(jsonString);
        JSONObject metadata = (JSONObject) jsonObject.get(PdfCoordinator.JSON_KEY_FILE_METADATA);
        Assert.assertEquals(
                "File uri should match.",
                pdfPage.mPdfCoordinator.getUri().toString(),
                metadata.get(PdfCoordinator.JSON_KEY_FILE_URI));
        Assert.assertEquals(
                "File name should match.",
                pdfPage.getTitle(),
                metadata.get(PdfCoordinator.JSON_KEY_FILE_NAME));
        Assert.assertEquals(
                "Mime type should match.",
                MimeTypeUtils.PDF_MIME_TYPE,
                metadata.get(PdfCoordinator.JSON_KEY_MIME_TYPE));
        Assert.assertEquals(
                "Work profile should match.",
                false,
                metadata.get(PdfCoordinator.JSON_KEY_IS_WORK_PROFILE));
        histogramExpectation.assertExpected();

        Uri fileUri =
                pdfPage.getFileUri(
                        /* isWorkProfile= */ false, "com.google.android.googlequicksearchbox");
        Assert.assertNotNull("File uri should be generated when the pdf is ready to load", fileUri);
        Assert.assertEquals(
                "File uri should match.",
                pdfPage.mPdfCoordinator.getUri().toString(),
                fileUri.toString());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_NonLocalPdf_ResetsLoadState() throws Exception {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should be loaded after download complete and attached.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        pdfPage.updateForUrl(mPdfPageUrl + "&new=1");

        Assert.assertFalse(
                "Pdf load state should be reset for non-local pdf in updateForUrl.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should be loaded after new download complete.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testOnDownloadComplete_WhenAlreadyLoaded_ReusesFragment() throws Exception {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should be loaded after download complete and attached.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        // Simulate reload of identical URL without changes, where updateForUrl returns early.
        pdfPage.updateForUrl(mPdfPageUrl);
        Assert.assertTrue(
                "Load state remains true for identical URL without changes.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        // When the download completes, onDownloadComplete should not assert and should reload
        // document.
        String newFilePath = FILE_PATH + "_new";
        pdfPage.onDownloadComplete(FILE_NAME, newFilePath, true);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should still be loaded after new download complete.",
                pdfPage.mPdfCoordinator.isPdfLoaded());
        Assert.assertEquals(newFilePath, pdfPage.mPdfCoordinator.getFilepath());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_LocalPdf_ResetsLoadState() throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should be loaded when attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        String newEncodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL + "5");
        pdfPage.updateForUrl(newEncodedUrl);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should be reloaded after updateForUrl on local PDF.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_WithChanges_ShowsReloadDialog() throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        // Simulate changes applied
        ((PdfCoordinator) pdfPage.mPdfCoordinator).onEditsApplied();

        pdfPage.updateForUrl(encodedUrl);

        // Verify reload dialog is shown
        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        Assert.assertNotNull("Dialog should be shown on reload with changes", latestDialog);
        Assert.assertTrue("Dialog should be showing", latestDialog.isShowing());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_IdenticalUrl_WithoutChanges_DoesNotShowReloadDialog()
            throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(
                "Pdf should be loaded when attached to window.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        // Calling updateForUrl with identical URL and no changes should return early (no-op).
        pdfPage.updateForUrl(encodedUrl);
        ShadowLooper.idleMainLooper();

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        if (latestDialog != null) {
            Assert.assertFalse("Dialog should not be showing", latestDialog.isShowing());
        }

        Assert.assertTrue("Pdf should remain loaded.", pdfPage.mPdfCoordinator.isPdfLoaded());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_IdenticalUrl_AfterChangesDiscarded_ReloadsLocalPdf()
            throws Exception {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Assert.assertTrue(pdfPage.mPdfCoordinator.isPdfLoaded());

        // Simulate changes applied then discarded (e.g. user confirmed "Leave" on omnibox reload)
        ((PdfCoordinator) pdfPage.mPdfCoordinator).onEditsApplied();
        Assert.assertTrue(pdfPage.mPdfCoordinator.hasChanges());

        pdfPage.mPdfCoordinator.discardChanges();
        pdfPage.mPdfCoordinator.resetLoadState();
        Assert.assertFalse(pdfPage.mPdfCoordinator.hasChanges());
        Assert.assertFalse(pdfPage.mPdfCoordinator.isPdfLoaded());

        // updateForUrl with same URL should reload since load state was reset, and not show dialog.
        pdfPage.updateForUrl(encodedUrl);
        ShadowLooper.idleMainLooper();

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        if (latestDialog != null) {
            Assert.assertFalse("Dialog should not be showing", latestDialog.isShowing());
        }

        Assert.assertTrue(
                "Pdf should be reloaded after changes discarded.",
                pdfPage.mPdfCoordinator.isPdfLoaded());

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_localAfterTransientDownload_updatesTitle() {
        String localPageUrl = PdfUtils.encodePdfPageUrl(FILE_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        localPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertEquals(FILE_NAME, pdfPage.getTitle());

        pdfPage.updateForUrl(mPdfPageUrl);
        pdfPage.onDownloadComplete("transient.pdf", FILE_PATH, true);
        Assert.assertEquals("transient.pdf", pdfPage.getTitle());
        Assert.assertFalse(pdfPage.mPdfCoordinator.isPdfLoaded());
        Assert.assertFalse(pdfPage.mPdfCoordinator.hasChanges());

        pdfPage.updateForUrl(localPageUrl);
        Assert.assertEquals(FILE_NAME, pdfPage.getTitle());
        Assert.assertEquals(FILE_URL, pdfPage.getCanonicalFilepath());

        String contentPageUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        pdfPage.updateForUrl(contentPageUrl);
        Assert.assertEquals(DEFAULT_TAB_TITLE, pdfPage.getTitle());
        Assert.assertEquals(CONTENT_URL, pdfPage.getCanonicalFilepath());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_localToTransient_resetsTitleToDefault() {
        String localPageUrl = PdfUtils.encodePdfPageUrl(FILE_URL);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        localPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertEquals(FILE_NAME, pdfPage.getTitle());
        Assert.assertFalse(pdfPage.mPdfCoordinator.isPdfLoaded());
        Assert.assertFalse(pdfPage.mPdfCoordinator.hasChanges());

        pdfPage.updateForUrl(mPdfPageUrl);
        Assert.assertEquals(DEFAULT_TAB_TITLE, pdfPage.getTitle());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_sameTransientUrl_preservesPdfInfoFilename() {
        PdfInfo pdfInfo = new PdfInfo("downloaded.pdf", FILE_PATH, true);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        pdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertEquals("downloaded.pdf", pdfPage.getTitle());
        Assert.assertFalse(pdfPage.mPdfCoordinator.isPdfLoaded());
        Assert.assertFalse(pdfPage.mPdfCoordinator.hasChanges());

        pdfPage.updateForUrl(mPdfPageUrl);
        Assert.assertEquals("downloaded.pdf", pdfPage.getTitle());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(sdk = Build.VERSION_CODES.VANILLA_ICE_CREAM)
    public void testReload_WebPdf_WithChanges_ShowsDialog() throws Exception {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);

        // Create a temporary file to simulate downloaded PDF
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        String tempFilePath = tempFile.getAbsolutePath();
        String tempFileName = tempFile.getName();

        // Simulate download complete and attach view to load PDF
        pdfPage.onDownloadComplete(tempFileName, tempFilePath, true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);

        PdfCoordinator pdfCoordinator = (PdfCoordinator) pdfPage.mPdfCoordinator;

        // Simulate changes applied
        pdfCoordinator.onEditsApplied();

        // Call reload
        pdfPage.reload();

        // Verify loadUrl was NOT called yet (since dialog should be shown)
        verify(mMockNativePageHost, never()).loadUrl(any(), anyBoolean());

        // Verify dialog is shown
        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        Assert.assertNotNull("Dialog should be shown", latestDialog);
        Assert.assertTrue("Dialog should be showing", latestDialog.isShowing());

        // Confirm reload in dialog
        latestDialog.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        Assert.assertTrue(
                mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));

        // Now verify loadUrl WAS called
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        ArgumentCaptor<Boolean> incognitoCaptor = ArgumentCaptor.forClass(Boolean.class);
        verify(mMockNativePageHost).loadUrl(paramsCaptor.capture(), incognitoCaptor.capture());

        LoadUrlParams capturedParams = paramsCaptor.getValue();
        Assert.assertEquals("Should load original PDF link", PDF_LINK, capturedParams.getUrl());
        Assert.assertTrue(
                "Should replace current entry", capturedParams.getShouldReplaceCurrentEntry());
        Assert.assertEquals(
                "Incognito state should match", false, incognitoCaptor.getValue().booleanValue());

        // Simulate download complete after reload
        pdfPage.onDownloadComplete(tempFileName, tempFilePath, true);

        // Verify dialog is NOT shown again
        latestDialog = (androidx.appcompat.app.AlertDialog) ShadowDialog.getLatestDialog();
        if (latestDialog != null) {
            Assert.assertFalse("Dialog should not be showing again", latestDialog.isShowing());
        }

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    public void testDestroy_WhenUserDataHostAlreadyDestroyed_DoesNotThrow() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Assert.assertNotNull(pdfPage);

        // Simulate Tab destroying its UserDataHost before destroying the native page.
        mUserDataHost.destroy();

        // Destroying the PdfPage should not throw IllegalStateException.
        pdfPage.destroy();
    }

    @Test
    public void testDownload_DelegatesToCoordinator() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.download();
        verify(mMockNativePageHost).downloadUrl(PDF_LINK);
    }

    @Test
    public void testOnStartingPrint_NoUnsavedChanges_ReturnsFalse() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        Runnable onReady = Mockito.mock(Runnable.class);
        Assert.assertFalse(pdfPage.onStartingPrint(onReady));
        verify(onReady, never()).run();
        verify(mMockNativePageHost, never()).print();
        pdfPage.destroy();
    }

    @Test
    public void testOnStartingPrint_WithUnsavedChanges_ReturnsTrueAndRunsCallbackAfterSave()
            throws Exception {
        File tempFile = File.createTempFile("test_pdf_print", ".pdf");
        tempFile.deleteOnExit();
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(tempFile.getName(), tempFile.getAbsolutePath(), true);
        PdfCoordinator pdfCoordinator = (PdfCoordinator) pdfPage.mPdfCoordinator;
        ((TestActivity) mActivity)
                .getSupportFragmentManager()
                .beginTransaction()
                .add(pdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();
        PdfCoordinatorUnitTest.ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(pdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        Assert.assertTrue(pdfPage.onStartingPrint(onReady));
        Assert.assertTrue(shadowFragment.wasApplyDraftEditsCalled());
        verify(onReady, never()).run();
        verify(mMockNativePageHost, never()).print();

        File savedTempFile = File.createTempFile("test_pdf_print_saved", ".pdf");
        savedTempFile.deleteOnExit();
        shadowFragment.setHasUnsavedChanges(false);
        pdfCoordinator.onPdfEditsSaved(
                savedTempFile, /* pfd= */ null, pdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(onReady).run();
        verify(mMockNativePageHost, never()).print();
        pdfPage.destroy();
    }

    @Test
    public void testOnDownloadFailed_NotifiesCoordinator() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadFailed();

        Assert.assertEquals(
                View.GONE,
                pdfPage.mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());
        Assert.assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_download_failed), R.id.toast_text));
        pdfPage.destroy();
    }

    @Test
    public void testTransientDownloadTime_RecordedOnceOnDownloadComplete() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher("Android.Pdf.DownloadTime.Transient");
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        // Calling onDownloadComplete again should not re-record the metric.
        HistogramWatcher noRecordsWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        noRecordsWatcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testTransientDownloadTime_ReusedPageWithUpdateForUrl() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);

        // Reusing the page with a new transient URL should reset the timestamp.
        pdfPage.updateForUrl(mPdfPageUrl + "&new=1");

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher("Android.Pdf.DownloadTime.Transient");
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testTransientDownloadTime_ConstructedWithFilepath_DoesNotRecord() {
        PdfInfo pdfInfoWithFile = new PdfInfo(FILE_NAME, FILE_PATH, true);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        pdfInfoWithFile,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        // NativePageFactory immediately calls updateForUrl before the view is attached.
        pdfPage.updateForUrl(mPdfPageUrl);

        // No download was in progress, so no metric should be recorded on completion.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testTransientDownloadTime_ReusedPage_SameUrl_PdfReuseFragmentEnabled() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        // Calling updateForUrl with identical URL without changes returns early and does not arm
        // download timestamp.
        pdfPage.updateForUrl(mPdfPageUrl);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH + "_new", true);
        watcher.assertExpected();

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testTransientDownloadTime_ReusedPage_SameUrl_PdfReuseFragmentDisabled() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);

        // When PdfReuseFragment is disabled, updateForUrl returns early at the feature check and
        // does not arm download timestamp.
        pdfPage.updateForUrl(mPdfPageUrl);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH + "_new", true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    public void testTransientDownloadTime_OnDownloadFailed_ResetsTimestamp() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadFailed();

        // After failure, unexpected onDownloadComplete should not record metric.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    public void testTransientDownloadTime_Destroy_ResetsTimestamp() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.destroy();

        // After destroy, late completion callback should not record metric.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testTransientDownloadTime_LocalPdf_DoesNotRecord() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        // Reusing the page with a local PDF while a transient download is pending should reset
        // timestamp to 0.
        String localPageUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        pdfPage.updateForUrl(localPageUrl);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testTransientDownloadTime_Reload_ResetsTimestamp() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);

        // Calling reload on a transient PDF initiates a navigation to redownload the document.
        // It does not set the download start timestamp prematurely before network navigation.
        pdfPage.reload();

        // Premature completion before response headers arrive / download starts should not record.
        HistogramWatcher prematureWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        prematureWatcher.assertExpected();

        // updateForUrl with identical URL does not arm the download start timestamp.
        pdfPage.updateForUrl(mPdfPageUrl);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testTransientDownloadTime_Reload_PendingDownload_ResetsTimestamp() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        // Calling reload while an initial transient download is pending resets the timestamp.
        pdfPage.reload();

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testTransientDownloadTime_Reload_ResetsTimestamp_PdfReuseFragmentEnabled() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);

        // Calling reload initiates re-download and clears mTransientDownloadStartTimestamp.
        pdfPage.reload();

        // When PdfReuseFragment is enabled, resetLoadState() allows updateForUrl with the same URL
        // to proceed into doUpdate, but identical URL does not arm the download timestamp.
        pdfPage.updateForUrl(mPdfPageUrl);

        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DownloadTime.Transient")
                        .build();
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        watcher.assertExpected();

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateForUrl_ContentUriWithFallbackFilePath_BeforeAttach_PreservesFallback() {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        String fallbackFilePath = "/data/user/10/com.google.android.apps.chrome/cache/fallback.pdf";
        PdfInfo pdfInfoWithFallback = new PdfInfo(FILE_NAME, fallbackFilePath, true);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        pdfInfoWithFallback,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        Assert.assertFalse(pdfPage.mPdfCoordinator.isPdfLoaded());
        Assert.assertEquals(fallbackFilePath, pdfPage.mPdfCoordinator.getFilepath());

        // NativePageFactory immediately calls updateForUrl before the view is attached.
        pdfPage.updateForUrl(encodedUrl);

        Assert.assertEquals(
                "Fallback annotated file path must not be overwritten by content:// URL",
                fallbackFilePath,
                pdfPage.mPdfCoordinator.getFilepath());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateForUrl_AfterResetLoadState_DoesNotSkipReload() {
        String encodedUrl = PdfUtils.encodePdfPageUrl(CONTENT_URL);
        String fallbackFilePath = "/data/user/10/com.google.android.apps.chrome/cache/fallback.pdf";
        PdfInfo pdfInfoWithFallback = new PdfInfo(FILE_NAME, fallbackFilePath, true);
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        encodedUrl,
                        pdfInfoWithFallback,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        Assert.assertTrue(pdfPage.mPdfCoordinator.hasPendingLoad());
        pdfPage.mPdfCoordinator.resetLoadState();
        Assert.assertFalse(pdfPage.mPdfCoordinator.hasPendingLoad());

        pdfPage.updateForUrl(encodedUrl);
        Assert.assertEquals(CONTENT_URL, pdfPage.mPdfCoordinator.getFilepath());

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateForUrl_DifferentTransientPdf_ClearsCanonicalFilepathForFreezeAndReparent()
            throws Exception {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Assert.assertEquals(FILE_PATH, pdfPage.getCanonicalFilepath());

        String victimEncodedUrl = PdfUtils.encodePdfPageUrl("https://victim.example/statement.pdf");
        pdfPage.updateForUrl(victimEncodedUrl);

        Assert.assertNull(
                "Stale filepath must be cleared on URL change", pdfPage.getCanonicalFilepath());
        Assert.assertNull(
                "PdfInfo for reparenting must not carry stale filepath",
                PdfUtils.getPdfInfo(pdfPage).filepath);

        contentView.removeView(view);
        FrozenNativePage frozenPage = FrozenNativePage.freeze(pdfPage);
        Assert.assertEquals(victimEncodedUrl, frozenPage.getUrl());
        Assert.assertNull(
                "FrozenNativePage must not snapshot stale filepath under new URL",
                frozenPage.getCanonicalFilepath());
        Assert.assertNull(PdfUtils.getPdfInfo(frozenPage).filepath);

        pdfPage.destroy();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateForUrl_IncognitoDifferentPdf_RebindsPdfTabHelperAndRemovesOldStream()
            throws Exception {
        doReturn(true).when(mMockProfile).isOffTheRecord();
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        File tempFile = File.createTempFile("incognito_a", ".pdf");
        tempFile.deleteOnExit();
        pdfPage.onDownloadComplete(FILE_NAME, tempFile.getAbsolutePath(), true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Uri oldUri = pdfPage.getUri();
        assertNotNull(oldUri);
        assertTrue(PdfContentProvider.hasStreamForTesting(oldUri.toString()));

        // Simulate TabObserver#onPageLoadStarted cleanup triggered when navigating to PDF B.
        String victimEncodedUrl = PdfUtils.encodePdfPageUrl("https://victim.example/statement.pdf");
        PdfTabHelper.from(mMockTab).onPageLoadStarted(mMockTab, new GURL(victimEncodedUrl));
        assertFalse(PdfContentProvider.hasStreamForTesting(oldUri.toString()));

        pdfPage.updateForUrl(victimEncodedUrl);

        Assert.assertNull(pdfPage.getUri());
        Assert.assertNull(pdfPage.getCanonicalFilepath());
        // PdfTabHelper must be rebound to the new URL so future navigation/close cleans up B.
        assertTrue(PdfTabHelper.from(mMockTab).isSamePdf(victimEncodedUrl));

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testUpdateForUrl_IncognitoDifferentPdf_RemovesOldStreamAndCleansUpNewStream()
            throws Exception {
        doReturn(true).when(mMockProfile).isOffTheRecord();
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        mPdfPageUrl,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);

        File fileA = File.createTempFile("incognito_a", ".pdf");
        fileA.deleteOnExit();
        pdfPage.onDownloadComplete(FILE_NAME, fileA.getAbsolutePath(), true);
        View view = pdfPage.mPdfCoordinator.getView();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        Uri oldUri = pdfPage.getUri();
        assertNotNull(oldUri);
        assertTrue(PdfContentProvider.hasStreamForTesting(oldUri.toString()));

        // updateForUrl() itself must remove PDF A's stream, without relying on PdfTabHelper
        // having observed the navigation first.
        String victimEncodedUrl = PdfUtils.encodePdfPageUrl("https://victim.example/statement.pdf");
        pdfPage.updateForUrl(victimEncodedUrl);

        assertFalse(PdfContentProvider.hasStreamForTesting(oldUri.toString()));
        Assert.assertNull(pdfPage.getUri());
        Assert.assertNull(pdfPage.getCanonicalFilepath());

        // PDF B finishes downloading and registers its own stream.
        File fileB = File.createTempFile("incognito_b", ".pdf");
        fileB.deleteOnExit();
        pdfPage.onDownloadComplete("statement.pdf", fileB.getAbsolutePath(), true);
        ShadowLooper.idleMainLooper();

        Uri newUri = pdfPage.getUri();
        assertNotNull(newUri);
        Assert.assertNotEquals(oldUri, newUri);
        assertTrue(PdfContentProvider.hasStreamForTesting(newUri.toString()));

        // Navigating away from PDF B cleans up its stream through the rebound PdfTabHelper.
        PdfTabHelper.from(mMockTab)
                .onPageLoadStarted(mMockTab, new GURL("https://www.example.com/"));
        assertFalse(PdfContentProvider.hasStreamForTesting(newUri.toString()));

        contentView.removeView(view);
        pdfPage.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    public void testUpdateForUrl_ResetsIsDownloadSafeOnlyForDifferentPdf() {
        PdfPage pdfPage =
                new PdfPage(
                        mMockNativePageHost,
                        mMockTab,
                        mActivity,
                        PDF_LINK,
                        mPdfInfo,
                        DEFAULT_TAB_TITLE,
                        mPdfFragmentViewTracker);
        pdfPage.onDownloadComplete(FILE_NAME, FILE_PATH, /* isDownloadSafe= */ false);
        assertFalse(pdfPage.isDownloadSafe());

        // Same PDF in encoded URL form preserves the insecure download state.
        pdfPage.updateForUrl(mPdfPageUrl);
        assertFalse(pdfPage.isDownloadSafe());

        // Navigating to a different PDF resets download safety to the fresh-page default.
        pdfPage.updateForUrl(PdfUtils.encodePdfPageUrl("https://victim.example/statement.pdf"));
        assertTrue(pdfPage.isDownloadSafe());

        pdfPage.destroy();
    }
}
