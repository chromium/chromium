// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.pdf;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ProviderInfo;
import android.content.pm.ResolveInfo;
import android.database.Cursor;
import android.graphics.RectF;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.util.SparseArray;
import android.view.KeyEvent;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ListView;
import android.widget.TextView;

import androidx.appcompat.app.AlertDialog;
import androidx.fragment.app.Fragment;
import androidx.fragment.app.FragmentActivity;
import androidx.pdf.PdfDocument;
import androidx.pdf.PdfDocument.PageInfo;
import androidx.pdf.PdfPoint;
import androidx.pdf.PdfWriteHandle;
import androidx.pdf.content.ExternalLink;
import androidx.pdf.ink.EditablePdfViewerFragment;
import androidx.pdf.ink.model.ApplyInProgressException;
import androidx.pdf.ink.state.PdfEditMode;
import androidx.pdf.view.PdfView;
import androidx.pdf.view.search.PdfSearchView;
import androidx.pdf.viewer.fragment.PdfViewerFragment;
import androidx.test.ext.junit.rules.ActivityScenarioRule;

import kotlin.Unit;
import kotlin.coroutines.Continuation;
import kotlin.coroutines.intrinsics.IntrinsicsKt;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.annotation.RealObject;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowContentResolver;
import org.robolectric.shadows.ShadowDialog;
import org.robolectric.shadows.ShadowLooper;
import org.robolectric.shadows.ShadowParcelFileDescriptor;
import org.robolectric.shadows.ShadowToast;
import org.robolectric.shadows.ShadowView;

import org.chromium.base.TriState;
import org.chromium.base.UserDataHost;
import org.chromium.base.task.PostTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.pdf.PdfUtils.PdfHyperlinkClickResult;
import org.chromium.chrome.browser.pdf.PdfUtils.PdfLoadResult;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.native_page.BeforeUnloadCallback;
import org.chromium.chrome.browser.ui.native_page.NativePageHost;
import org.chromium.chrome.browser.util.ChromeFileProvider;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogManagerHolder;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.modaldialog.FakeModalDialogManager;
import org.chromium.ui.widget.ToastManager;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.FileWriter;
import java.io.IOException;
import java.lang.reflect.Field;
import java.lang.reflect.Proxy;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicReference;
import java.util.function.IntSupplier;

@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
@Config(
        sdk = 35,
        instrumentedPackages = {"androidx.fragment.app", "androidx.pdf"},
        shadows = {
            PdfCoordinatorUnitTest.ShadowPdfViewerFragment.class,
            PdfCoordinatorUnitTest.ShadowEditablePdfViewerFragment.class,
            PdfCoordinatorUnitTest.CustomShadowParcelFileDescriptor.class,
            ShadowToast.class
        })
public class PdfCoordinatorUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private NativePageHost mNativePageHost;
    @Mock private Profile mProfile;
    @Mock private PdfFragmentViewTracker mPdfFragmentViewTracker;
    @Mock private Tab mTab;

    private FragmentActivity mActivity;
    private PdfCoordinator mPdfCoordinator;
    private PdfView mPdfView;
    private static final String PDF_URL =
            "chrome-native://pdf/link?url=https%3A%2F%2Fwww.irs.gov%2Fpub%2Firs-pdf%2Ffw4.pdf";
    private static final String PDF_DOWNLOAD_URL = "https://www.irs.gov/pub/irs-pdf/fw4.pdf";
    private static final String PDF_TITLE = "fw4.pdf";
    private static final String LINK_URL = "https://www.bar.com";
    private String mFilePath;
    private static final String TEST_CONTENT_URI =
            "content://org.chromium.chrome.FileProvider/fw4.pdf";
    private static final int TAB_ID = 123;
    private static final int PDF_CONTENT_HEIGHT = 1000;

    private UserDataHost mUserDataHost;
    private UserActionTester mUserActionTester;

    @Before
    public void setUp() throws Exception {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        PdfCoordinator.skipLoadPdfForTesting(true);
        PdfUtils.setInlinePdfV2EditEnabledForTesting(true);
        ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(TEST_CONTENT_URI));
        PostTask.setPrenativeThreadPoolExecutorForTesting(Runnable::run);
        when(mTab.getId()).thenReturn(TAB_ID);
        mUserDataHost = new UserDataHost();
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);
        File tempFile = File.createTempFile("fw4", ".pdf");
        tempFile.deleteOnExit();
        mFilePath = tempFile.getPath();
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() {
        ShadowToast.reset();
        ToastManager.resetForTesting();
        ChromeFileProvider.setGeneratedUriForTesting(null);
        PdfContentProvider.cleanUpForTesting();
        PostTask.setPrenativeThreadPoolExecutorForTesting(null);
        if (mUserActionTester != null) {
            mUserActionTester.tearDown();
            new File(mFilePath).delete();
        }
    }

    private void createPdfCoordinator() {
        createPdfCoordinator(mFilePath);
    }

    private void createPdfCoordinator(@Nullable String filePath) {
        createPdfCoordinator(filePath, PDF_URL);
    }

    private void createPdfCoordinator(@Nullable String filePath, String url) {
        // For the purpose of testing, we are using the transient file path and url above when in
        // reality, the file path will not be available for a transient pdf when this constructor
        // is called.
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        filePath,
                        PDF_TITLE,
                        mTab,
                        url,
                        mPdfFragmentViewTracker);
        mPdfView = new PdfView(mActivity);
        mPdfView.layout(0, 0, /* width= */ 500, /* height= */ PDF_CONTENT_HEIGHT);
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(mPdfView);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        ShadowLooper.idleMainLooper();
        if (mPdfCoordinator.getUri() != null) {
            mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(mPdfCoordinator.getUri());
        }
    }

    private ShadowPdfView setMockPdfDocument(int pageCount) {
        return setMockPdfDocument(mPdfView, pageCount);
    }

    private static ShadowPdfView setMockPdfDocument(PdfView pdfView, int pageCount) {
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(pageCount);
        shadowPdfView.mPdfDocument = mockDocument;
        return shadowPdfView;
    }

    private void attachPdfFragment() {
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();
    }

    private void attachPdfViewForTesting(PdfView pdfView) {
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(pdfView, new ViewGroup.LayoutParams(500, PDF_CONTENT_HEIGHT));
        ShadowLooper.idleMainLooper();
        pdfView.layout(0, 0, /* width= */ 500, /* height= */ PDF_CONTENT_HEIGHT);
    }

    private static ParcelFileDescriptor createSavedPfd(byte[] content) throws IOException {
        File file = File.createTempFile("test_saved_incognito", ".pdf");
        file.deleteOnExit();
        try (FileOutputStream outputStream = new FileOutputStream(file)) {
            outputStream.write(content);
        }
        return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_WRITE);
    }

    private static byte[] readPdfContentProviderBytes(Uri uri) throws IOException {
        try (ParcelFileDescriptor pfd = new PdfContentProvider().openFile(uri, "r");
                FileInputStream inputStream = new FileInputStream(pfd.getFileDescriptor())) {
            byte[] buffer = new byte[64];
            int count = inputStream.read(buffer);
            return Arrays.copyOf(buffer, Math.max(count, 0));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLinkClicked() {
        createPdfCoordinator();
        Uri linkUri = Uri.parse(LINK_URL);
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.Hyperlink.ClickResult",
                        PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED);
        mPdfCoordinator.onLinkClicked(linkUri);
        histogramExpectation.assertExpected();
        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNativePageHost).openNewTab(captor.capture());
        LoadUrlParams params = captor.getValue();
        assertEquals("URL should match.", LINK_URL, params.getUrl());
        assertEquals(
                "Transition type should be LINK.", PageTransition.LINK, params.getTransitionType());
        assertTrue("isRendererInitiated should be true.", params.getIsRendererInitiated());
        assertEquals(
                Origin.create(new GURL(PDF_URL)).toString(),
                params.getInitiatorOrigin().toString());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testNavigateToPage() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(5);
        int pageIndex = 2;

        // Test
        mPdfCoordinator.navigateToPage(pageIndex);

        // Assert
        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / shadowPdfView.mZoom;
        assertEquals(new PdfPoint(pageIndex, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testNavigateToPage_OutOfRangePageIndexClampsToLastPage() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(5);

        mPdfCoordinator.navigateToPage(10);

        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / shadowPdfView.mZoom;
        assertEquals(new PdfPoint(4, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testNavigateToPage_PdfViewNull() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(null);

        // Verify that no exception is thrown when mPdfView is null.
        mPdfCoordinator.navigateToPage(2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testNavigateToPage_PdfDocumentNull() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        shadowPdfView.mPdfDocument = null;

        // Verify that no IllegalStateException is thrown when PdfDocument is not loaded yet.
        mPdfCoordinator.navigateToPage(2);

        assertNull(shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testNavigateToPage_DocumentClosedException() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenThrow(new PdfDocument.DocumentClosedException());
        shadowPdfView.mPdfDocument = mockDocument;

        mPdfCoordinator.navigateToPage(2);

        assertNull(shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testNavigateToPage_ZeroPageCount() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(0);

        mPdfCoordinator.navigateToPage(0);

        assertNull(shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testToggleFitToPage_DocumentClosedException() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenThrow(new PdfDocument.DocumentClosedException());
        shadowPdfView.mPdfDocument = mockDocument;

        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 0);
        ShadowLooper.idleMainLooper();

        assertNull(shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testToggleFitToPage_ZeroPageCount() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(0);

        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 0);
        ShadowLooper.idleMainLooper();

        assertNull(shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testChangeZoomLevel() {
        createPdfCoordinator();
        float zoomLevel = 2.0f;

        // Test
        mPdfCoordinator.changeZoomLevel(zoomLevel);

        // Assert
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        assertEquals(zoomLevel, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testChangeZoomLevel_PdfViewNull() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(null);

        // Verify that no exception is thrown when mPdfView is null.
        mPdfCoordinator.changeZoomLevel(2.0f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testChangeZoomLevel_Boolean() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);

        // Current zoom level is 1.0f.
        // Decrease zoom level (decrease = true) -> should go to 0.9f.
        assertTrue(mPdfCoordinator.changeZoomLevel(/* decrease= */ true));
        assertEquals(0.9f, shadowPdfView.mZoom, 0.001f);

        // Simulate viewport update so the model reflects the current zoom level.
        mPdfCoordinator.onViewportChanged(0, 0.9f);

        // Increase zoom level (decrease = false) -> should go back to 1.0f.
        assertTrue(mPdfCoordinator.changeZoomLevel(/* decrease= */ false));
        assertEquals(1.0f, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testResetZoomLevel() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);

        // Set default zoom level.
        mPdfCoordinator.getToolbarCoordinatorForTesting().setDefaultZoomLevel(1.5f);

        // Zoom into some other level.
        mPdfCoordinator.changeZoomLevel(2.0f);
        assertEquals(2.0f, shadowPdfView.mZoom, 0.001f);

        // Reset zoom level.
        assertTrue(mPdfCoordinator.resetZoomLevel());
        assertEquals(1.5f, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testResetZoomLevel_ToolbarNull() {
        createPdfCoordinator();
        assertNull(mPdfCoordinator.getToolbarCoordinatorForTesting());
        assertFalse(mPdfCoordinator.resetZoomLevel());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLinkClicked_RejectsDangerousSchemes() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        createPdfCoordinator();

        String[] blockedUris = {
            "javascript:alert('XSS-from-PDF')",
            "intent://scan/#Intent;scheme=zxing;package=com.evil.app;end",
            "file:///etc/hosts",
            "content://com.android.contacts/contacts",
            "chrome://settings/",
            "chrome-untrusted://feedback/",
            "devtools://devtools/bundled/inspector.html",
            "data:text/html,<script>alert(1)</script>",
            "about:blank",
            "market://details?id=com.evil.app",
        };

        for (String raw : blockedUris) {
            HistogramWatcher histogramExpectation =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.Pdf.Hyperlink.ClickResult",
                            PdfHyperlinkClickResult.BLOCKED_INVALID_SCHEME);
            mPdfCoordinator.onLinkClicked(Uri.parse(raw));
            histogramExpectation.assertExpected();
        }
        verify(mNativePageHost, never()).openNewTab(any(LoadUrlParams.class));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLinkClicked_RejectsSchemelessUri() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        createPdfCoordinator();

        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.Hyperlink.ClickResult",
                        PdfHyperlinkClickResult.BLOCKED_INVALID_SCHEME);
        mPdfCoordinator.onLinkClicked(Uri.parse("//www.example.com/foo"));
        histogramExpectation.assertExpected();
        verify(mNativePageHost, never()).openNewTab(any(LoadUrlParams.class));
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLinkClicked_V2Disabled() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        createPdfCoordinator();

        Uri linkUri = Uri.parse(LINK_URL);
        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.Hyperlink.ClickResult",
                        PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED);
        mPdfCoordinator.onLinkClicked(linkUri);
        histogramExpectation.assertExpected();
        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNativePageHost).openNewTab(captor.capture());
        LoadUrlParams params = captor.getValue();
        assertEquals("URL should match.", LINK_URL, params.getUrl());
        assertEquals(
                "Transition type should be LINK.", PageTransition.LINK, params.getTransitionType());
        assertTrue("isRendererInitiated should be true.", params.getIsRendererInitiated());
        assertEquals(
                Origin.create(new GURL(PDF_URL)).toString(),
                params.getInitiatorOrigin().toString());
    }

    @Test
    public void testFragmentOnLinkClicked_AlwaysConsumesEvent() {
        createPdfCoordinator();
        ExternalLink link = mock(ExternalLink.class);
        when(link.getUri()).thenReturn(Uri.parse(LINK_URL));

        boolean handled = mPdfCoordinator.mChromePdfViewerFragment.onLinkClicked(link);
        assertTrue("ChromePdfViewerFragment.onLinkClicked must always return true.", handled);

        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNativePageHost).openNewTab(captor.capture());
        assertEquals(LINK_URL, captor.getValue().getUrl());
        assertTrue(captor.getValue().getIsRendererInitiated());
        assertNull(
                "No external activity should be started directly",
                Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testFragmentOnLinkClicked_V2Disabled_LoadsThroughNativePageHost() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        createPdfCoordinator();
        ExternalLink link = mock(ExternalLink.class);
        when(link.getUri()).thenReturn(Uri.parse(LINK_URL));

        boolean handled = mPdfCoordinator.mChromePdfViewerFragment.onLinkClicked(link);
        assertTrue(
                "ChromePdfViewerFragment.onLinkClicked must return true when V2 is disabled.",
                handled);

        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNativePageHost).openNewTab(captor.capture());
        assertEquals(LINK_URL, captor.getValue().getUrl());
        assertTrue(captor.getValue().getIsRendererInitiated());
        assertNull(
                "No external activity should be started directly",
                Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testFragmentOnLinkClicked_DisallowedScheme_ConsumesEventAndDropsNavigation() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        createPdfCoordinator();

        String[] dangerousUris = {
            "javascript:alert('XSS')",
            "intent://scan/#Intent;scheme=zxing;package=com.evil.app;end",
            "file:///etc/hosts",
            "content://com.android.contacts/contacts",
            "chrome://flags",
            "data:text/html,test",
        };

        for (String raw : dangerousUris) {
            HistogramWatcher histogramExpectation =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.Pdf.Hyperlink.ClickResult",
                            PdfHyperlinkClickResult.BLOCKED_INVALID_SCHEME);
            ExternalLink link = mock(ExternalLink.class);
            when(link.getUri()).thenReturn(Uri.parse(raw));

            boolean handled = mPdfCoordinator.mChromePdfViewerFragment.onLinkClicked(link);
            assertTrue(
                    "ChromePdfViewerFragment.onLinkClicked must consume event even for dangerous"
                            + " URI: "
                            + raw,
                    handled);
            histogramExpectation.assertExpected();
        }
        verify(mNativePageHost, never()).openNewTab(any(LoadUrlParams.class));
        assertNull(
                "No external activity should be started directly",
                Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testFragmentOnLinkClicked_NoDelegate_ConsumesEventWithoutError() {
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        ExternalLink link = mock(ExternalLink.class);
        when(link.getUri()).thenReturn(Uri.parse(LINK_URL));

        boolean handled = fragment.onLinkClicked(link);
        assertTrue(
                "ChromePdfViewerFragment.onLinkClicked must return true even with null delegate.",
                handled);
        assertNull(
                "No external activity should be started directly",
                Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    public void testFragmentOnLinkClicked_DelegateSetAfterRecreation_Works() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        ExternalLink link = mock(ExternalLink.class);
        when(link.getUri()).thenReturn(Uri.parse(LINK_URL));

        // Before delegate is attached: consumes event, does not crash.
        assertTrue(fragment.onLinkClicked(link));
        verify(mNativePageHost, never()).openNewTab(any(LoadUrlParams.class));

        // Attach delegate.
        fragment.setDelegate(mPdfCoordinator);

        // After delegate is attached: consumes event and routes navigation.
        assertTrue(fragment.onLinkClicked(link));
        ArgumentCaptor<LoadUrlParams> captor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mNativePageHost).openNewTab(captor.capture());
        assertEquals(LINK_URL, captor.getValue().getUrl());
        assertNull(
                "No external activity should be started directly",
                Shadows.shadowOf(mActivity).getNextStartedActivity());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLinkClicked_AcceptsAllowedSchemes() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        createPdfCoordinator();

        String[] allowedUris = {
            "http://www.example.com/",
            "https://www.example.com/",
            "HTTPS://MixedCase.Example.com/",
            "mailto:user@example.com",
            "tel:+10000000000",
            "ftp://ftp.example.com/file",
        };

        for (String raw : allowedUris) {
            HistogramWatcher histogramExpectation =
                    HistogramWatcher.newSingleRecordWatcher(
                            "Android.Pdf.Hyperlink.ClickResult",
                            PdfHyperlinkClickResult.SUCCESS_LOAD_INITIATED);
            mPdfCoordinator.onLinkClicked(Uri.parse(raw));
            histogramExpectation.assertExpected();
        }
        verify(mNativePageHost, times(allowedUris.length)).openNewTab(any(LoadUrlParams.class));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testGetFileUri() {
        createPdfCoordinator();

        Uri uri =
                mPdfCoordinator.getFileUri(
                        /* isWorkProfile= */ false, "com.google.android.googlequicksearchbox");
        assertNotNull(uri);
        assertEquals(mPdfCoordinator.getUri(), uri);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testGetFileUri_NullUri() {
        when(mProfile.isOffTheRecord()).thenReturn(false);
        // Signature: NativePageHost, Profile, Activity, @Nullable String filepath, String title,
        // int tabId, String url
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        null,
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);

        Uri uri =
                mPdfCoordinator.getFileUri(
                        /* isWorkProfile= */ false, "com.google.android.googlequicksearchbox");
        assertEquals(null, uri);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testCalculateFitToPageZoom() {
        createPdfCoordinator();

        // Use real PageInfo since it is a final class (cannot mock). Pass empty list for
        // FormWidgetInfo.
        // mPdfView width = 500, height = 1000

        // 1. Equal aspect ratio: content 400 height, 200 width
        // zoomHeight = 1000 / 400 = 2.5f, zoomWidth = 500 / 200 = 2.5f
        PageInfo equalPageInfo = new PageInfo(0, 400, 200, Collections.emptyList());
        float zoomPage =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        equalPageInfo, /* fitToPage= */ true, mPdfView, /* zoomRatio= */ 1.0f);
        assertEquals(2.5f, zoomPage, 0.001f);

        // 2. Tall page (height-constrained): content 800 height, 200 width
        // zoomHeight = 1000 / 800 = 1.25f, zoomWidth = 500 / 200 = 2.5f -> min = 1.25f
        PageInfo tallPageInfo = new PageInfo(0, 800, 200, Collections.emptyList());
        float zoomTallPage =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        tallPageInfo, /* fitToPage= */ true, mPdfView, /* zoomRatio= */ 1.0f);
        assertEquals(1.25f, zoomTallPage, 0.001f);

        // 3. Wide page (width-constrained): content 400 height, 400 width
        // zoomHeight = 1000 / 400 = 2.5f, zoomWidth = 500 / 400 = 1.25f -> min = 1.25f
        PageInfo widePageInfo = new PageInfo(0, 400, 400, Collections.emptyList());
        float zoomWidePage =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        widePageInfo, /* fitToPage= */ true, mPdfView, /* zoomRatio= */ 1.0f);
        assertEquals(1.25f, zoomWidePage, 0.001f);

        // 4. Fit to width: content 800 height, 200 width -> zoom = 500 / 200 = 2.5f
        float zoomWidth =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        tallPageInfo, /* fitToPage= */ false, mPdfView, /* zoomRatio= */ 1.0f);
        assertEquals(2.5f, zoomWidth, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testCalculateFitToPageZoom_TwoPagesPerRow() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.setPagesPerRow(true);

        // mPdfView width = 500, height = 1000
        // Tall page: content width = 200, height = 800
        // Two pages per row -> total width = 200 * 2 = 400
        PageInfo tallPageInfo = new PageInfo(0, 800, 200, Collections.emptyList());

        // 1. Fit to width: total content width = 400 -> zoom = 500 / 400 = 1.25f
        float zoomWidth =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        tallPageInfo, /* fitToPage= */ false, mPdfView, /* zoomRatio= */ 1.0f);
        assertEquals(1.25f, zoomWidth, 0.001f);

        // 2. Fit to page: zoomWidth = 500 / 400 = 1.25f,
        // zoomHeight = 1000 / 800 = 1.25f => min = 1.25f
        float zoomPage =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        tallPageInfo, /* fitToPage= */ true, mPdfView, /* zoomRatio= */ 1.0f);
        assertEquals(1.25f, zoomPage, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testToggleFitToPage_PdfViewNull() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(null);
        // Should return gracefully without NullPointerException.
        mPdfCoordinator.toggleFitToPage(true, 0);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testToggleTwoPagesPerRow() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(5);
        float zoomLevel = 1.5f;
        int currentPageIndex = 2;

        // Test toggling to two pages per row.
        mPdfCoordinator.toggleTwoPagesPerRow(true, zoomLevel, currentPageIndex);

        // Assert
        assertEquals(2, shadowPdfView.mPagesPerRow);
        assertEquals(zoomLevel, shadowPdfView.mZoom, 0.001f);

        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / zoomLevel;
        assertEquals(
                new PdfPoint(currentPageIndex, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);

        // Test toggling back to one page per row.
        mPdfCoordinator.toggleTwoPagesPerRow(false, zoomLevel, currentPageIndex);

        // Assert
        assertEquals(1, shadowPdfView.mPagesPerRow);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testToggleTwoPagesPerRow_FitActive() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // First, toggle Fit to Width (fitToPage = false) in single page mode:
        // viewportWidth = 500, contentWidth = 200 => zoom = 500 / 200 = 2.5f
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ false, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);

        // When toggling to two pages per row with fit active, it should re-fit for two pages:
        // total content width = 200 * 2 = 400 => zoom = 500 / 400 = 1.25f (not 2.5f)
        mPdfCoordinator.toggleTwoPagesPerRow(true, 2.5f, 0);
        ShadowLooper.idleMainLooper();

        assertEquals(2, shadowPdfView.mPagesPerRow);
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testResetLoadState_ResetsTwoPagesPerRow() {
        createPdfCoordinator();
        mPdfCoordinator.setIsFitToPageActiveForTesting(TriState.TRUE);
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.5f, 2);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        assertEquals(2, shadowPdfView.mPagesPerRow);

        mPdfCoordinator.resetLoadState();

        assertEquals(1, shadowPdfView.mPagesPerRow);
        assertEquals(TriState.NOT_SET, mPdfCoordinator.getIsFitToPageActiveForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testToggleTwoPagesPerRow_PdfViewNull() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(null);

        // Verify that no exception is thrown when mPdfView is null.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.5f, 2);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testToggleTwoPagesPerRow_PdfDocumentNull() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        shadowPdfView.mPdfDocument = null;

        // Verify that no IllegalStateException is thrown when PdfDocument is not loaded yet.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.5f, 2);

        assertEquals(2, shadowPdfView.mPagesPerRow);
        assertNull(shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testToggleTwoPagesPerRow_negativePageIndex() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(5);
        float zoomLevel = 1.5f;

        // Negative page index should be clamped to 0 and not throw IllegalArgumentException.
        mPdfCoordinator.toggleTwoPagesPerRow(true, zoomLevel, -1);

        assertEquals(2, shadowPdfView.mPagesPerRow);
        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / zoomLevel;
        assertEquals(new PdfPoint(0, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testToggleFitToPage_negativePageIndex() {
        createPdfCoordinator();
        boolean[] getPageInfoCalled = new boolean[1];
        PdfDocument mockPdfDocument =
                (PdfDocument)
                        Proxy.newProxyInstance(
                                PdfDocument.class.getClassLoader(),
                                new Class[] {PdfDocument.class},
                                (proxy, method, args) -> {
                                    if (method.getName().equals("getPageInfo")
                                            && args != null
                                            && args.length == 2) {
                                        // Verify page index -1 was clamped to 0.
                                        assertEquals(0, args[0]);
                                        getPageInfoCalled[0] = true;
                                        return null;
                                    }
                                    if (method.getName().equals("getPageCount")) {
                                        return 5;
                                    }
                                    Class<?> returnType = method.getReturnType();
                                    if (returnType.equals(Void.TYPE)) return null;
                                    if (returnType.equals(Boolean.TYPE)) return false;
                                    if (returnType.equals(Integer.TYPE)) return 0;
                                    if (returnType.equals(Long.TYPE)) return 0L;
                                    if (returnType.equals(Float.TYPE)) return 0f;
                                    return null;
                                });
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        shadowPdfView.mPdfDocument = mockPdfDocument;

        // Negative page index should be clamped to 0 and not throw an exception.
        mPdfCoordinator.toggleFitToPage(true, -1);
        assertTrue("getPageInfo should be called with clamped index 0", getPageInfoCalled[0]);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testToggleFitToPage() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 800, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // Toggle Fit to Page (fitToPage = true) for page index 2 (height 800, width 200).
        // viewportWidth = 500, viewportHeight = 1000
        // zoomWidth = 500 / 200 = 2.5f, zoomHeight = 1000 / 800 = 1.25f => min = 1.25f
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 2);
        ShadowLooper.idleMainLooper();

        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / 1.25f;
        assertEquals(new PdfPoint(2, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testToggleFitToPage_FitToWidth() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // Toggle Fit to Width (fitToPage = false) for page index 2.
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ false, 2);
        ShadowLooper.idleMainLooper();

        // viewportWidth = 500, contentWidth = 200 => zoom = 500 / 200 = 2.5f
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / 2.5f;
        assertEquals(new PdfPoint(2, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
        assertEquals(TriState.FALSE, mPdfCoordinator.getIsFitToPageActiveForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testToggleFitToPage_TwoPagesPerRow_FitToWidth() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // Enable two-page view first
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);

        // Toggle Fit to Width (fitToPage = false) for page index 0.
        // In two-page view, total content width = 200 * 2 = 400.
        // viewportWidth = 500, totalWidth = 400 => zoom = 500 / 400 = 1.25f
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ false, 0);
        ShadowLooper.idleMainLooper();

        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.FALSE, mPdfCoordinator.getIsFitToPageActiveForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testToggleFitToPage_TwoPagesPerRow_FitToPage() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 800, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // Enable two-page view first
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);

        // Toggle Fit to Page (fitToPage = true) for page index 0.
        // In two-page view, total width = 200 * 2 = 400, height = 800.
        // viewportWidth = 500, viewportHeight = 1000.
        // zoomWidth = 500 / 400 = 1.25f, zoomHeight = 1000 / 800 = 1.25f => min = 1.25f
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 0);
        ShadowLooper.idleMainLooper();

        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.TRUE, mPdfCoordinator.getIsFitToPageActiveForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testChangeZoomLevel_ClearsFitActive() {
        createPdfCoordinator();
        mPdfCoordinator.setIsFitToPageActiveForTesting(TriState.TRUE);
        assertEquals(TriState.TRUE, mPdfCoordinator.getIsFitToPageActiveForTesting());

        mPdfCoordinator.changeZoomLevel(1.5f);

        assertEquals(TriState.NOT_SET, mPdfCoordinator.getIsFitToPageActiveForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testTwoPageView_FitToWidth_PinchZoom_ToggleSinglePageView_PreservesPinchZoom() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // 1. User enables two-page view.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);

        // 2. User enables fit to width (fitToPage = false).
        // Two pages: 200 * 2 = 400 content width in 500 viewport -> zoom = 500 / 400 = 1.25f.
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ false, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.FALSE, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 3. User manually pinches to zoom (e.g. zooms in to 1.8f).
        // Viewport listener triggers onViewportChanged with the new zoom.
        mPdfCoordinator.onViewportChanged(0, 1.8f);

        // Fit active is now cleared because zoom was manually adjusted.
        assertEquals(TriState.NOT_SET, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 4. User enables single page view.
        // The manual pinched zoom (1.8f) must be maintained!
        mPdfCoordinator.toggleTwoPagesPerRow(false, 1.8f, 0);
        ShadowLooper.idleMainLooper();

        assertEquals(1, shadowPdfView.mPagesPerRow);
        assertEquals(1.8f, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testTwoPageView_FitToWidth_ToggleSinglePageView_RefitsToWidth() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // 1. User enables two-page view.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);

        // 2. User enables fit to width (fitToPage = false).
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ false, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.FALSE, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 3. User scrolls (viewport changed with SAME zoom level).
        mPdfCoordinator.onViewportChanged(1, 1.25f);
        assertEquals(TriState.FALSE, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 4. User enables single page view (fit is still active).
        // It should re-fit to single-page width: 500 / 200 = 2.5f.
        mPdfCoordinator.toggleTwoPagesPerRow(false, 1.25f, 1);
        ShadowLooper.idleMainLooper();

        assertEquals(1, shadowPdfView.mPagesPerRow);
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testTwoPageView_FitToPage_ToggleSinglePageView_RefitsToPage() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        // Page: height 800, width 200. Viewport: width 500, height 1000.
        setupMockPdfDocumentForPageInfo(shadowPdfView, 800, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // 1. User enables two-page view.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);

        // 2. User enables fit to page (fitToPage = true).
        // Two pages: total width 200 * 2 = 400, height 800.
        // zoomWidth = 500 / 400 = 1.25f, zoomHeight = 1000 / 800 = 1.25f => zoom = 1.25f.
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.TRUE, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 3. User enables single page view without pinch zooming.
        // Single page: width 200, height 800.
        // zoomWidth = 500 / 200 = 2.5f, zoomHeight = 1000 / 800 = 1.25f
        // => min = 1.25f (100% viewport height).
        mPdfCoordinator.toggleTwoPagesPerRow(false, 1.25f, 0);
        ShadowLooper.idleMainLooper();

        assertEquals(1, shadowPdfView.mPagesPerRow);
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.TRUE, mPdfCoordinator.getIsFitToPageActiveForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testTwoPageView_FitToPage_PinchZoom_ToggleSinglePageView_PreservesPinchZoom() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 800, 200);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // 1. User enables two-page view.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);

        // 2. User enables fit to page (fitToPage = true).
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 0);
        ShadowLooper.idleMainLooper();
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(TriState.TRUE, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 3. User manually pinches to zoom (e.g. zooms to 2.2f).
        mPdfCoordinator.onViewportChanged(0, 2.2f);
        assertEquals(TriState.NOT_SET, mPdfCoordinator.getIsFitToPageActiveForTesting());

        // 4. User enables single page view -> pinched zoom (2.2f) is preserved!
        mPdfCoordinator.toggleTwoPagesPerRow(false, 2.2f, 0);
        ShadowLooper.idleMainLooper();

        assertEquals(1, shadowPdfView.mPagesPerRow);
        assertEquals(2.2f, shadowPdfView.mZoom, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testTwoPageView_ToggleSinglePageView_LandsOnFirstOfTwoPages() {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = setMockPdfDocument(5);

        // 1. User enables two-page view.
        mPdfCoordinator.toggleTwoPagesPerRow(true, 1.0f, 0);
        assertEquals(2, shadowPdfView.mPagesPerRow);

        // 2. Viewport changes where pages 2 and 3 (pages 3 and 4) are visible in row 1.
        SparseArray<RectF> twoPageLocations = new SparseArray<>();
        twoPageLocations.put(2, new RectF(0, 0, 400, 800));
        twoPageLocations.put(3, new RectF(400, 0, 800, 800));
        int calculatedPage =
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        mPdfView, 2, twoPageLocations);
        assertEquals(2, calculatedPage);

        mPdfCoordinator.onViewportChanged(calculatedPage, 1.0f);

        // 3. User toggles to single page view from toolbar using current page index 2 (page 3).
        mPdfCoordinator.toggleTwoPagesPerRow(false, 1.0f, calculatedPage);

        assertEquals(1, shadowPdfView.mPagesPerRow);
        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / 1.0f;
        assertEquals(new PdfPoint(2, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testCalculateFitToPageZoomWithRatio() {
        createPdfCoordinator();

        PageInfo realPageInfo = new PageInfo(0, 400, 200, Collections.emptyList());

        // mPdfView width = 500, height = 1000
        // Fit to page width with 0.8 ratio
        float zoomWidthRatio =
                mPdfCoordinator.mChromePdfViewerFragment.calculateFitToPageZoom(
                        realPageInfo, false, mPdfView, 0.8f);
        // viewportSize = 500, contentSize = 200. zoom = (500 * 0.8) / 200 = 400 / 200 = 2.0f
        assertEquals(2.0f, zoomWidthRatio, 0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testDefaultZoomLargeViewport() {
        // Need to create coordinator with larger width
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);
        mPdfView = new PdfView(mActivity);
        mPdfView.layout(0, 0, /* width= */ 1000, /* height= */ PDF_CONTENT_HEIGHT);
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(mPdfView);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        contentView.addView(mPdfView);

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        PdfDocument mockPdfDocument =
                (PdfDocument)
                        Proxy.newProxyInstance(
                                PdfDocument.class.getClassLoader(),
                                new Class[] {PdfDocument.class},
                                (proxy, method, args) -> {
                                    if (method.getName().equals("getPageInfo")
                                            && args != null
                                            && args.length == 2) {
                                        Continuation<PageInfo> continuation =
                                                (Continuation<PageInfo>) args[1];
                                        PageInfo realPageInfo =
                                                new PageInfo(0, 400, 200, Collections.emptyList());
                                        continuation.resumeWith(realPageInfo);
                                        return null;
                                    }
                                    if (method.getName().equals("getPageCount")) {
                                        return 1;
                                    }
                                    Class<?> returnType = method.getReturnType();
                                    if (returnType.equals(Void.TYPE)) return null;
                                    if (returnType.equals(Boolean.TYPE)) return false;
                                    if (returnType.equals(Integer.TYPE)) return 0;
                                    if (returnType.equals(Long.TYPE)) return 0L;
                                    if (returnType.equals(Float.TYPE)) return 0f;
                                    return null;
                                });
        shadowPdfView.mPdfDocument = mockPdfDocument;

        // Trigger default zoom
        mPdfCoordinator.onViewportChanged(0, 3.76f);

        // Simulate an intermediate unscaled viewport change arriving while default zoom is pending
        mPdfCoordinator.onViewportChanged(0, 1.0f);

        // Since setDefaultZoom posts to the UI thread, we must idle the looper.
        ShadowLooper.idleMainLooper();

        // viewportWidth = 1000. contentWidth = 200.
        // expectedZoom = (1000 * 0.5) / 200 = 500 / 200 = 2.5f
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
        assertEquals(2.5f * 0.25f, mPdfView.getMinZoom(), 0.001f);
        assertEquals(2.5f * 5.0f, mPdfView.getMaxZoom(), 0.001f);
        assertNotNull(mPdfCoordinator.getToolbarCoordinatorForTesting());
        assertEquals(
                2.5f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);

        // Verify minZoom is also set to 25% when 0.25f * defaultZoom is below
        // PdfView.MIN_PERMISSIBLE_ZOOM (0.5f):
        // viewportWidth = 1000, contentWidth = 400 -> defaultZoom = 500 / 400 = 1.25f
        // minZoom = 1.25f * 0.25f = 0.3125f (< 0.5f)
        setupMockPdfDocumentForPageInfo(shadowPdfView, 800, 400);
        mPdfView.layout(0, 0, /* width= */ 1000, /* height= */ PDF_CONTENT_HEIGHT);
        mPdfCoordinator.mIsInitialZoomPass = true;
        mPdfCoordinator.onViewportChanged(0, 1.0f);
        ShadowLooper.idleMainLooper();
        assertEquals(1.25f, shadowPdfView.mZoom, 0.001f);
        assertEquals(1.25f * 0.25f, mPdfView.getMinZoom(), 0.001f);
        assertEquals(1.25f * 5.0f, mPdfView.getMaxZoom(), 0.001f);

        // Verify maxZoom is also set to 500% when 5.0f * defaultZoom exceeds
        // PdfView.MAX_PERMISSIBLE_ZOOM (25.0f):
        // viewportWidth = 2400, contentWidth = 200 -> defaultZoom = 1200 / 200 = 6.0f
        // maxZoom = 6.0f * 5.0f = 30.0f (> 25.0f)
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        mPdfView.layout(0, 0, /* width= */ 2400, /* height= */ PDF_CONTENT_HEIGHT);
        mPdfCoordinator.mIsInitialZoomPass = true;
        mPdfCoordinator.onViewportChanged(0, 1.0f);
        ShadowLooper.idleMainLooper();
        assertEquals(6.0f, shadowPdfView.mZoom, 0.001f);
        assertEquals(6.0f * 0.25f, mPdfView.getMinZoom(), 0.001f);
        assertEquals(6.0f * 5.0f, mPdfView.getMaxZoom(), 0.001f);
    }

    private void setupMockPdfDocumentForPageInfo(
            ShadowPdfView shadowPdfView, int height, int width) {
        setupMockPdfDocumentForPageInfo(
                shadowPdfView, height, width, PdfDocument.LINEARIZATION_STATUS_LINEARIZED);
    }

    private void setupMockPdfDocumentForPageInfo(
            ShadowPdfView shadowPdfView, int height, int width, int linearizationStatus) {
        setupMockPdfDocumentForPageInfo(shadowPdfView, height, width, () -> linearizationStatus);
    }

    @SuppressWarnings("unchecked")
    private void setupMockPdfDocumentForPageInfo(
            ShadowPdfView shadowPdfView,
            int height,
            int width,
            IntSupplier linearizationStatusSupplier) {
        PdfDocument mockPdfDocument =
                (PdfDocument)
                        Proxy.newProxyInstance(
                                PdfDocument.class.getClassLoader(),
                                new Class[] {PdfDocument.class},
                                (proxy, method, args) -> {
                                    if (method.getName().equals("getPageInfo")
                                            && args != null
                                            && args.length == 2) {
                                        int pageIdx = (Integer) args[0];
                                        Continuation<PageInfo> continuation =
                                                (Continuation<PageInfo>) args[1];
                                        PageInfo realPageInfo =
                                                new PageInfo(
                                                        pageIdx,
                                                        height,
                                                        width,
                                                        Collections.emptyList());
                                        continuation.resumeWith(realPageInfo);
                                        return null;
                                    }
                                    if (method.getName().equals("getPageCount")) {
                                        return 5;
                                    }
                                    if (method.getName().equals("getLinearizationStatus")) {
                                        return linearizationStatusSupplier.getAsInt();
                                    }
                                    Class<?> returnType = method.getReturnType();
                                    if (returnType.equals(Void.TYPE)) return null;
                                    if (returnType.equals(Boolean.TYPE)) return false;
                                    if (returnType.equals(Integer.TYPE)) return 0;
                                    if (returnType.equals(Long.TYPE)) return 0L;
                                    if (returnType.equals(Float.TYPE)) return 0f;
                                    return null;
                                });
        shadowPdfView.mPdfDocument = mockPdfDocument;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testOnViewportChanged_ZeroWidthDoesNotBlockSubsequentDefaultZoom() {
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);
        mPdfView = new PdfView(mActivity);
        // Initially set layout width = 0 (before view measurement)
        mPdfView.layout(0, 0, /* width= */ 0, /* height= */ PDF_CONTENT_HEIGHT);
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(mPdfView);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        contentView.addView(mPdfView, new ViewGroup.LayoutParams(0, PDF_CONTENT_HEIGHT));

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);

        // Early viewport event while width == 0 should not initiate default zoom nor lock pending
        // state
        mPdfCoordinator.onViewportChanged(0, 1.0f);
        ShadowLooper.idleMainLooper();
        assertEquals(
                -1.0f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);

        // Resize layout width > 0 and fire viewport update; default zoom calculation should trigger
        mPdfView.layout(0, 0, /* width= */ 1000, /* height= */ PDF_CONTENT_HEIGHT);
        mPdfCoordinator.onViewportChanged(0, 1.0f);
        ShadowLooper.idleMainLooper();

        // viewportWidth = 1000. contentWidth = 200.
        // expectedZoom = (1000 * 0.5) / 200 = 500 / 200 = 2.5f
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
        assertEquals(
                2.5f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLoadDocumentError_MakesContainerVisible() {
        createPdfCoordinator();

        View container =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        assertEquals(View.INVISIBLE, container.getVisibility());

        // Set document load start timestamp to simulate that load started.
        mPdfCoordinator.mChromePdfViewerFragment.mDocumentLoadStartTimestamp = 12345L;

        // Trigger error.
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentError(
                new RuntimeException("Test error"));

        // Verify container is now VISIBLE.
        assertEquals(View.VISIBLE, container.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testPrint() {
        createPdfCoordinator();
        mPdfCoordinator.print();
        verify(mNativePageHost).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testFragmentOnEnterExitEditMode() {
        createPdfCoordinator();
        attachPdfFragment();

        View editButton = mPdfCoordinator.getView().findViewById(R.id.edit_button);
        assertNotNull("Edit button should exist", editButton);
        assertFalse("Edit button should not be selected initially", editButton.isSelected());

        // Simulate fragment entering edit mode without clicking the toolbar edit icon (e.g. from
        // typing in a form field).
        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertFalse(
                "Edit button should not be selected when edit mode was not triggered from toolbar",
                editButton.isSelected());
        assertFalse(mUserActionTester.getActions().contains("Android.Pdf.EditFab"));

        // Simulate user clicking edit icon in the toolbar.
        mPdfCoordinator.enterEditMode();
        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertTrue(
                "Edit button should be selected after toolbar enterEditMode",
                editButton.isSelected());
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.EditFab"));

        // Simulate fragment exiting edit mode
        mPdfCoordinator.mChromePdfViewerFragment.onExitEditMode();
        assertFalse(
                "Edit button should not be selected after onExitEditMode", editButton.isSelected());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFormFillingDisabledInEditModeAndReenabledOnExit() {
        createPdfCoordinator();
        attachPdfFragment();
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        assertTrue(
                "Form filling should be enabled initially", shadowPdfView.isFormFillingEnabled());

        // Simulate typing in a form field: onEnterEditMode is triggered, but edit mode is not
        // from toolbar. Form filling should remain enabled.
        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertTrue(
                "Form filling should remain enabled when not entered from toolbar",
                shadowPdfView.isFormFillingEnabled());
        View editButton = mPdfCoordinator.getView().findViewById(R.id.edit_button);
        assertFalse(editButton.isSelected());

        // User enters edit mode via top toolbar
        mPdfCoordinator.enterEditMode();
        assertFalse(
                "Form filling should be disabled when entering edit mode from toolbar",
                shadowPdfView.isFormFillingEnabled());
        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertTrue("Edit button should be selected", editButton.isSelected());

        // User exits edit mode
        mPdfCoordinator.mChromePdfViewerFragment.onExitEditMode();
        assertFalse("Edit button should not be selected", editButton.isSelected());
        assertTrue(
                "Form filling should be re-enabled after exiting edit mode",
                shadowPdfView.isFormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testEnterEditModeWhileAlreadyInFormFillingEditMode() {
        createPdfCoordinator();
        attachPdfFragment();
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        assertTrue(shadowPdfView.isFormFillingEnabled());

        // Simulate AndroidX entering form filling edit journey
        shadowFragment.setEditModeEnabled(true);
        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        View editButton = mPdfCoordinator.getView().findViewById(R.id.edit_button);
        assertFalse(editButton.isSelected());
        assertTrue(shadowPdfView.isFormFillingEnabled());

        shadowFragment.getEditModeHistory().clear();

        // User enters edit mode via toolbar while isEditModeEnabled() was already true.
        // It must not call setEditModeEnabled(false) which would discard unsaved form edits.
        mPdfCoordinator.enterEditMode();
        assertTrue(shadowFragment.getEditModeEnabled());
        assertFalse(shadowPdfView.isFormFillingEnabled());
        assertEquals(List.of(true), shadowFragment.getEditModeHistory());

        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertTrue(editButton.isSelected());

        // Exit edit mode
        mPdfCoordinator.mChromePdfViewerFragment.onExitEditMode();
        assertFalse(editButton.isSelected());
        assertTrue(shadowPdfView.isFormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testIsEditModeFromToolbarStateSavedAndRestored() {
        createPdfCoordinator();
        attachPdfFragment();
        mPdfCoordinator.enterEditMode();
        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertTrue(mPdfCoordinator.mChromePdfViewerFragment.isEditModeFromToolbar());
        assertEquals(1, mUserActionTester.getActionCount("Android.Pdf.EditFab"));

        Bundle bundle = new Bundle();
        mPdfCoordinator.mChromePdfViewerFragment.onSaveInstanceState(bundle);
        assertTrue(
                bundle.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_IS_EDIT_MODE_FROM_TOOLBAR));

        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), bundle);
        assertTrue(restoredFragment.isEditModeFromToolbar());

        // Re-entering edit mode after configuration change should not record a duplicate metric.
        restoredFragment.onEnterEditMode();
        assertEquals(1, mUserActionTester.getActionCount("Android.Pdf.EditFab"));

        // Discarding changes should reset toolbar edit mode state.
        mPdfCoordinator.discardChanges();
        assertFalse(mPdfCoordinator.mChromePdfViewerFragment.isEditModeFromToolbar());

        // Attaching the delegate to the restored fragment before mPdfView is created should sync
        // the coordinator and toolbar back into active edit mode without calling
        // setTextSearchActive(false) before pdfView is initialized.
        View editButton = mPdfCoordinator.getView().findViewById(R.id.edit_button);
        assertFalse(editButton.isSelected());
        restoredFragment.setTextSearchActive(true);
        restoredFragment.setDelegate(mPdfCoordinator);
        assertTrue(editButton.isSelected());
        assertTrue(restoredFragment.isTextSearchActive());

        // Once pdfView is initialized and onViewCreated runs, text search should be deactivated.
        restoredFragment.onPdfViewCreated(mPdfView);
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), bundle);
        assertFalse(restoredFragment.isTextSearchActive());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testMaybeRemoveFormEditModeListener() throws Exception {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        PdfView.OnFormWidgetInfoUpdatedListener mockListener =
                mock(PdfView.OnFormWidgetInfoUpdatedListener.class);

        Field listenerField =
                EditablePdfViewerFragment.class.getDeclaredField("onFormWidgetInfoUpdatedListener");
        listenerField.setAccessible(true);
        listenerField.set(mPdfCoordinator.mChromePdfViewerFragment, mockListener);

        mPdfCoordinator.mChromePdfViewerFragment.onViewCreated(mPdfCoordinator.getView(), null);
        assertSame(mockListener, shadowPdfView.mRemovedFormWidgetInfoUpdatedListener);
    }

    @SuppressWarnings({"unused", "UnusedMethod"})
    private static class FakeEditModeFlow {
        private Object mValue = new PdfEditMode.Enabled(PdfEditMode.EDITING_JOURNEY_FORM_FILLING);

        public Object getValue() {
            return mValue;
        }

        public void setValue(Object value) {
            mValue = value;
        }
    }

    @SuppressWarnings({"unused", "UnusedMethod", "UnusedVariable"})
    private static class FakeObfuscatedDocumentViewModel {
        private final FakeEditModeFlow mObfuscatedFlowField = new FakeEditModeFlow();

        private Boolean mInitialFormFillingState = Boolean.FALSE;

        public void obfuscatedSetInitialFormFillingState(Boolean state) {
            mInitialFormFillingState = state;
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testReflectionFallbacksForViewModelFlowAndInitialFormFillingState() {
        createPdfCoordinator();
        attachPdfFragment();
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        FakeObfuscatedDocumentViewModel fakeViewModel = new FakeObfuscatedDocumentViewModel();
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentViewModelForTesting(fakeViewModel);

        // Simulate AndroidX already in form-filling edit mode.
        shadowFragment.setEditModeEnabled(true);
        assertTrue(fakeViewModel.mObfuscatedFlowField.getValue() instanceof PdfEditMode.Enabled);

        // Entering toolbar edit mode should reset the flow to PdfEditMode.Disabled.INSTANCE via
        // the type-scanning reflection fallback before calling setEditModeEnabled(true).
        mPdfCoordinator.enterEditMode();
        assertSame(PdfEditMode.Disabled.INSTANCE, fakeViewModel.mObfuscatedFlowField.getValue());

        // Simulate corrupted initialFormFillingState = false and verify discardChanges() clears it
        // to null via the signature-scanning reflection fallback even when onExitEditMode() sees
        // mIsEditModeFromToolbar == false.
        fakeViewModel.mInitialFormFillingState = Boolean.FALSE;
        mPdfCoordinator.discardChanges();
        assertNull(fakeViewModel.mInitialFormFillingState);

        // Simulate form-only edits where hasUnsavedChanges() is true while isEditModeEnabled() is
        // false. Calling discardChanges() should set the flow to
        // PdfEditMode.Enabled(EDITING_JOURNEY_FORM_FILLING) before calling
        // setEditModeEnabled(false).
        shadowFragment.setEditModeEnabled(false);
        shadowFragment.setHasUnsavedChanges(true);
        fakeViewModel.mObfuscatedFlowField.setValue(PdfEditMode.Disabled.INSTANCE);

        mPdfCoordinator.discardChanges();
        assertEquals(
                new PdfEditMode.Enabled(PdfEditMode.EDITING_JOURNEY_FORM_FILLING),
                fakeViewModel.mObfuscatedFlowField.getValue());
        assertFalse(shadowFragment.isEditModeEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFinishExitingEditMode_WithFormOnlyEdits_EnablesFormFillingEditModeBeforeReset()
            throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        File tempFile = File.createTempFile("test_form_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_READ_WRITE);
        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_form_save_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        FakeObfuscatedDocumentViewModel fakeViewModel = new FakeObfuscatedDocumentViewModel();
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentViewModelForTesting(fakeViewModel);

        // Simulate form-only edits (hasUnsavedChanges() is true while isEditModeEnabled() is
        // false).
        shadowFragment.setEditModeEnabled(false);
        shadowFragment.setHasUnsavedChanges(true);
        fakeViewModel.mObfuscatedFlowField.setValue(PdfEditMode.Disabled.INSTANCE);
        shadowFragment.getEditModeHistory().clear();

        mPdfCoordinator.download();
        assertTrue(shadowFragment.wasApplyDraftEditsCalled());
        shadowFragment.mApplyDraftEditsCalled = false;

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        fakeHandle.mResult = Unit.INSTANCE;
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
        ShadowLooper.idleMainLooper();

        // finishExitingEditMode() should have enabled EDITING_JOURNEY_FORM_FILLING on the flow
        // before calling setEditModeEnabled(false), and onPdfEditsSaved() should have called
        // downloadLocalPdf() directly rather than calling applyDraftEdits() a second time.
        assertEquals(
                new PdfEditMode.Enabled(PdfEditMode.EDITING_JOURNEY_FORM_FILLING),
                fakeViewModel.mObfuscatedFlowField.getValue());
        assertEquals(List.of(false), shadowFragment.getEditModeHistory());
        assertFalse(
                "download() should not re-trigger applyDraftEdits() after save",
                shadowFragment.wasApplyDraftEditsCalled());
        verify(mNativePageHost)
                .downloadLocalFile(
                        "content://org.chromium.chrome.FileProvider/test.pdf", PDF_TITLE);
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFormFillingEnabledWhenInlinePdfV2IsEnabled() {
        createPdfCoordinator();

        // Initially, when view is created, form filling should be enabled
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        assertTrue(
                "Form filling should be enabled initially", shadowPdfView.isFormFillingEnabled());

        PdfDocument pdfDocument = Mockito.mock(PdfDocument.class);

        // Simulate document load success
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(pdfDocument);
        assertTrue(
                "Form filling should still be enabled after document load success",
                shadowPdfView.isFormFillingEnabled());

        // Simulate document reload success
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(pdfDocument);
        assertTrue(
                "Form filling should remain enabled after reload",
                shadowPdfView.isFormFillingEnabled());

        // Verify that if internal form-filling edit mode is true (not from toolbar), reload keeps
        // form filling enabled.
        mPdfCoordinator.mChromePdfViewerFragment.setEditModeEnabled(true);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(pdfDocument);
        assertTrue(
                "Form filling should remain enabled when edit mode is not from toolbar",
                shadowPdfView.isFormFillingEnabled());

        // Verify that if toolbar edit mode is true, document reload does not enable form filling.
        mPdfCoordinator.mChromePdfViewerFragment.setIsEditModeFromToolbar(true);
        shadowPdfView.setFormFillingEnabled(false);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(pdfDocument);
        assertFalse(
                "Form filling should not be enabled on reload when toolbar edit mode is true",
                shadowPdfView.isFormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/false")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFormFillingDisabledWhenFormFillingParamIsDisabled() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        assertFalse(
                "Form filling should not be enabled when enable_form_filling is" + " false",
                shadowPdfView.isFormFillingEnabled());

        PdfDocument pdfDocument = Mockito.mock(PdfDocument.class);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(pdfDocument);
        assertFalse(
                "Form filling should still not be enabled after document load success when"
                        + " enable_form_filling is false",
                shadowPdfView.isFormFillingEnabled());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFormFillingDisabledWhenInlinePdfV2IsDisabled() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        assertFalse(
                "Form filling should not be enabled when InlinePdfV2 is disabled",
                shadowPdfView.isFormFillingEnabled());

        PdfDocument pdfDocument = Mockito.mock(PdfDocument.class);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(pdfDocument);
        assertFalse(
                "Form filling should still not be enabled after document load success when"
                        + " InlinePdfV2 is disabled",
                shadowPdfView.isFormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnDestroyViewResetsPdfViewSetup() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(mPdfView);
        assertTrue(
                "mIsPdfViewSetup should be true after onPdfViewCreated",
                mPdfCoordinator.mChromePdfViewerFragment.mIsPdfViewSetup);
        assertNotNull(
                "mPdfView should be set after onPdfViewCreated",
                mPdfCoordinator.mChromePdfViewerFragment.mPdfView);

        mPdfCoordinator.mChromePdfViewerFragment.onDestroyView();
        assertFalse(
                "mIsPdfViewSetup should be false after onDestroyView",
                mPdfCoordinator.mChromePdfViewerFragment.mIsPdfViewSetup);
        assertNull(
                "mPdfView should be null after onDestroyView",
                mPdfCoordinator.mChromePdfViewerFragment.mPdfView);

        // Simulate navigating back and recreating the view.
        PdfView newPdfView = new PdfView(mActivity);
        mPdfCoordinator.mChromePdfViewerFragment.onPdfViewCreated(newPdfView);
        assertTrue(
                "mIsPdfViewSetup should be true after recreating PdfView",
                mPdfCoordinator.mChromePdfViewerFragment.mIsPdfViewSetup);
        assertEquals(
                "mPdfView should reference newPdfView",
                newPdfView,
                mPdfCoordinator.mChromePdfViewerFragment.mPdfView);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnPdfViewCreated_WithExistingDocument_CallsDocumentLoadedOnce() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment(mockDelegate);

        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(5);
        shadowPdfView.mPdfDocument = mockDocument;

        fragment.onPdfViewCreated(pdfView);

        verify(mockDelegate, times(1)).onDocumentLoaded(5);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnPdfViewCreated_WithExistingDocument_DocumentClosedException() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment(mockDelegate);

        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenThrow(new PdfDocument.DocumentClosedException());
        shadowPdfView.mPdfDocument = mockDocument;

        fragment.onPdfViewCreated(pdfView);

        verify(mockDelegate, never()).onDocumentLoaded(anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnLoadDocumentSuccess_CallsDocumentLoadedWithDocumentParam() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment(mockDelegate);

        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        // PdfViewerFragment attaches the document to PdfView only after onLoadDocumentSuccess()
        // returns, so getPdfDocument() is still null during the callback.
        shadowPdfView.mPdfDocument = null;
        fragment.onPdfViewCreated(pdfView);

        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(12);

        fragment.onLoadDocumentSuccess(mockDocument);

        verify(mockDelegate, times(1)).onDocumentLoaded(12);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnLoadDocumentSuccess_DocumentClosedException() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment(mockDelegate);

        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenThrow(new PdfDocument.DocumentClosedException());

        fragment.onLoadDocumentSuccess(mockDocument);

        verify(mockDelegate, never()).onDocumentLoaded(anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnLoadDocumentSuccess_NullDelegate_NoException() {
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(12);

        fragment.onLoadDocumentSuccess(mockDocument);
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnLoadDocumentSuccess_V2Disabled_DoesNotCallDocumentLoaded() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment(mockDelegate);

        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(12);

        fragment.onLoadDocumentSuccess(mockDocument);

        verify(mockDelegate, never()).onDocumentLoaded(anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnLoadDocumentSuccess_InPlaceReloadPreservesDefaultZoomAndLayoutState() {
        createPdfCoordinator();
        PdfDocument firstDoc = Mockito.mock(PdfDocument.class);
        when(firstDoc.getPageCount()).thenReturn(5);

        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(firstDoc);

        TextView pageCount = mPdfCoordinator.getView().findViewById(R.id.page_count);
        assertEquals("5", pageCount.getText().toString());

        mPdfCoordinator.getToolbarCoordinatorForTesting().setDefaultZoomLevel(0.6f);
        mPdfCoordinator.mIsInitialZoomPass = false;

        // Activate two-pages-per-row via toolbar overflow menu to verify layout state preservation.
        View moreMenuButton = mPdfCoordinator.getView().findViewById(R.id.more_menu_button);
        moreMenuButton.performClick();
        ListView listView =
                mPdfCoordinator
                        .getToolbarCoordinatorForTesting()
                        .getListMenuForTesting()
                        .getContentView()
                        .findViewById(R.id.menu_list);
        String twoPageViewLabel = mActivity.getString(R.string.pdf_two_page_view);
        for (int i = 0; i < listView.getAdapter().getCount(); i++) {
            View itemView = listView.getAdapter().getView(i, null, listView);
            TextView itemText = itemView.findViewById(R.id.menu_item_text);
            if (itemText != null && twoPageViewLabel.equals(itemText.getText().toString())) {
                itemView.performClick();
                break;
            }
        }
        assertTrue(
                mPdfCoordinator
                        .getToolbarCoordinatorForTesting()
                        .isTwoPagesPerRowActiveForTesting());

        // Simulate an in-place reload of the same document (e.g. after saving edits).
        PdfDocument reloadedDoc = Mockito.mock(PdfDocument.class);
        when(reloadedDoc.getPageCount()).thenReturn(5);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(reloadedDoc);

        assertEquals(
                "In-place reload must not reset normalized default zoom level",
                0.6f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);
        assertTrue(
                "In-place reload must not reset two-pages-per-row layout state",
                mPdfCoordinator
                        .getToolbarCoordinatorForTesting()
                        .isTwoPagesPerRowActiveForTesting());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void
            testOnLoadDocumentSuccess_ReusedFragmentNextDocumentUpdatesPageCountAndIgnoresStale()
                    throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator();

        Uri firstUri = mPdfCoordinator.getUri();
        PdfDocument firstDoc = Mockito.mock(PdfDocument.class);
        when(firstDoc.getUri()).thenReturn(firstUri);
        when(firstDoc.getPageCount()).thenReturn(3);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(firstDoc);

        TextView pageCount = mPdfCoordinator.getView().findViewById(R.id.page_count);
        TextView toolbarTitle = mPdfCoordinator.getView().findViewById(R.id.pdf_title);
        assertEquals("3", pageCount.getText().toString());
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());
        mPdfCoordinator.getToolbarCoordinatorForTesting().setDefaultZoomLevel(0.6f);

        // Navigate to a second PDF on the reused fragment.
        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();

        File nextFile = File.createTempFile("second_pdf", ".pdf");
        nextFile.deleteOnExit();
        ChromeFileProvider.setGeneratedUriForTesting(Uri.parse("content://test/second.pdf"));
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "second.pdf");
        ShadowLooper.idleMainLooper();
        Uri secondUri = mPdfCoordinator.getUri();
        assertNotNull(secondUri);
        assertNotEquals(firstUri, secondUri);

        // A stale callback from the first document must not latch or overwrite the toolbar state.
        PdfDocument staleFirstDoc = Mockito.mock(PdfDocument.class);
        when(staleFirstDoc.getUri()).thenReturn(firstUri);
        when(staleFirstDoc.getPageCount()).thenReturn(99);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(staleFirstDoc);
        assertEquals("3", pageCount.getText().toString());

        PdfDocument secondDoc = Mockito.mock(PdfDocument.class);
        when(secondDoc.getUri()).thenReturn(secondUri);
        when(secondDoc.getPageCount()).thenReturn(9);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(secondDoc);

        assertEquals("9", pageCount.getText().toString());
        assertEquals("second.pdf", toolbarTitle.getText().toString());
        assertEquals(
                -1f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testRestoredFragmentSameUri_InPlaceReloadPreservesDefaultZoom() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        Uri expectedUri = Uri.parse(TEST_CONTENT_URI);
        existingFragment.setFilePath(TEST_CONTENT_URI);
        existingFragment.setFileName(PDF_TITLE);
        existingFragment.setLoadedUrl(PDF_URL);
        existingFragment.setDocumentUri(expectedUri);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        pdfView.layout(0, 0, /* width= */ 500, /* height= */ PDF_CONTENT_HEIGHT);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        existingFragment.onPdfViewCreated(pdfView);

        // Restoring the coordinator triggers maybeSetupPdfView() -> setDefaultZoom(), then view
        // attach runs loadPdfInternal() with the same URI.
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        TEST_CONTENT_URI,
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        ShadowLooper.idleMainLooper();

        float defaultZoomAfterRestore =
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel();
        assertTrue("Default zoom should be initialized after restore", defaultZoomAfterRestore > 0);
        assertFalse(
                "loadPdfInternal() for matching URI must not reset initial zoom pass",
                mPdfCoordinator.mIsInitialZoomPass);

        // A subsequent in-place reload (e.g. after saving edits) must preserve the default zoom.
        PdfDocument reloadedDoc = Mockito.mock(PdfDocument.class);
        when(reloadedDoc.getUri()).thenReturn(expectedUri);
        when(reloadedDoc.getPageCount()).thenReturn(5);
        mPdfCoordinator.mChromePdfViewerFragment.onLoadDocumentSuccess(reloadedDoc);

        assertEquals(
                defaultZoomAfterRestore,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testCreatePdfCoordinator_ReusesFragmentWithLoadedDocument_NoAssertionError() {
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(3);
        shadowPdfView.mPdfDocument = mockDocument;
        existingFragment.onPdfViewCreated(pdfView);

        createPdfCoordinator();
        assertNotNull(mPdfCoordinator.getView());
        assertTrue(mPdfCoordinator.mChromePdfViewerFragment.mIsPdfViewSetup);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testRecoveredFragmentUriMatches_SameUri_RecordsTrue() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        Uri expectedUri = Uri.parse(TEST_CONTENT_URI);
        existingFragment.setDocumentUri(expectedUri);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(3);
        shadowPdfView.mPdfDocument = mockDocument;
        existingFragment.onPdfViewCreated(pdfView);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.RecoveredFragmentUriMatches", true);
        createPdfCoordinator(TEST_CONTENT_URI);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testRecoveredFragmentUriMatches_DifferentUri_RecordsFalse() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        Uri differentUri = Uri.parse("content://different/uri.pdf");
        existingFragment.setDocumentUri(differentUri);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(3);
        shadowPdfView.mPdfDocument = mockDocument;
        existingFragment.onPdfViewCreated(pdfView);

        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Pdf.RecoveredFragmentUriMatches", false);
        createPdfCoordinator(TEST_CONTENT_URI);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testRecoveredFragmentUriMatches_FreshLoad_DoesNotRecord() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.RecoveredFragmentUriMatches")
                        .build();
        createPdfCoordinator();
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(qualifiers = "w1000dp")
    public void testToolBoxViewVisibility() {
        createPdfCoordinator();

        // Inject test fragment
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = fragment;

        // Setup view hierarchy for fragment
        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);

        // Manually trigger onViewCreated (our overridden version that skips JNI)
        fragment.onViewCreated(fragmentView, null);

        // Initially, the toolbar edit button is visible (default), so toolBoxView should be removed
        // (hidden)
        assertNull(
                "ToolBoxView should be removed initially because top toolbar is visible",
                toolBoxView.getParent());

        // Hide toolbar edit button -> toolBoxView should be added (visible)
        mPdfCoordinator.onEditButtonVisibilityChanged(false);
        assertNotNull(
                "ToolBoxView should be added when top toolbar is hidden", toolBoxView.getParent());

        // Show toolbar edit button again -> toolBoxView should be removed (hidden)
        mPdfCoordinator.onEditButtonVisibilityChanged(true);
        assertNull(
                "ToolBoxView should be removed when top toolbar is visible",
                toolBoxView.getParent());

        // While edit mode is active, hiding the toolbar edit button must not re-attach
        // toolBoxView; exiting edit mode while still narrow attaches it.
        mPdfCoordinator.onEditModeChanged(true);
        mPdfCoordinator.onEditButtonVisibilityChanged(false);
        assertNull(
                "ToolBoxView should not be attached while edit mode is active",
                toolBoxView.getParent());
        mPdfCoordinator.onEditModeChanged(false);
        assertNotNull(
                "ToolBoxView should be attached after exiting edit mode while edit button is"
                        + " hidden",
                toolBoxView.getParent());
        mPdfCoordinator.onEditButtonVisibilityChanged(true);
        assertNull(toolBoxView.getParent());

        // Regression test: if onEditButtonVisibilityChanged(true) fires before onViewCreated(),
        // setUpToolBoxView() must still remove toolBoxView from the hierarchy.
        TestChromePdfViewerFragment newFragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = newFragment;
        mPdfCoordinator.onEditButtonVisibilityChanged(true);
        FrameLayout newFragmentView = new FrameLayout(mActivity);
        View newToolBoxView = new View(mActivity);
        newToolBoxView.setId(R.id.toolBoxView);
        newFragmentView.addView(newToolBoxView);
        newFragment.onViewCreated(newFragmentView, null);
        assertNull(
                "ToolBoxView should be removed when onEditButtonVisibilityChanged(true) fired"
                        + " before onViewCreated()",
                newToolBoxView.getParent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testToolBoxViewVisibility_RestoredInEditMode_RemovesToolBoxView() {
        createPdfCoordinator();
        mPdfCoordinator.onEditButtonVisibilityChanged(false);

        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = fragment;

        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);

        Bundle savedInstanceState = new Bundle();
        savedInstanceState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_IS_EDIT_MODE_FROM_TOOLBAR, true);

        // onViewCreated() calls mDelegate.onEditModeChanged(true) then setUpToolBoxView(view);
        // toolBoxView must stay removed even though the toolbar edit button is hidden.
        fragment.onViewCreated(fragmentView, savedInstanceState);
        assertNull(
                "ToolBoxView should be removed when view is created in active edit mode",
                toolBoxView.getParent());

        // Exiting edit mode while the edit button is still hidden should re-attach toolBoxView.
        fragment.onExitEditMode();
        assertNotNull(
                "ToolBoxView should be attached after exiting edit mode while edit button is"
                        + " hidden",
                toolBoxView.getParent());

        // Also verify when fragment is restored in edit mode with no delegate attached yet.
        PdfCoordinator.ChromePdfViewerFragment detachedFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        FrameLayout detachedView = new FrameLayout(mActivity);
        View detachedToolBoxView = new View(mActivity);
        detachedToolBoxView.setId(R.id.toolBoxView);
        detachedView.addView(detachedToolBoxView);
        detachedFragment.onViewCreated(detachedView, savedInstanceState);
        assertNull(
                "ToolBoxView should be removed without delegate when restored in edit mode",
                detachedToolBoxView.getParent());

        // Also verify when setUpToolBoxView() runs while delegate already reports active edit mode.
        mPdfCoordinator.onEditModeChanged(true);
        mPdfCoordinator.onEditButtonVisibilityChanged(false);
        TestChromePdfViewerFragment editModeFragment =
                new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = editModeFragment;
        FrameLayout editModeView = new FrameLayout(mActivity);
        View editModeToolBoxView = new View(mActivity);
        editModeToolBoxView.setId(R.id.toolBoxView);
        editModeView.addView(editModeToolBoxView);
        editModeFragment.onViewCreated(editModeView, null);
        assertNull(
                "ToolBoxView should be removed when delegate reports edit mode is active",
                editModeToolBoxView.getParent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(qualifiers = "w1000dp")
    public void testToolBoxViewVisibility_RestoredWithoutDelegate_SyncsOnSetDelegate() {
        createPdfCoordinator();

        // Fragment view is created before delegate is attached (e.g. restored by FragmentManager).
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment();
        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);

        fragment.onViewCreated(fragmentView, null);
        assertSame(
                "ToolBoxView remains attached until delegate provides visibility state",
                fragmentView,
                toolBoxView.getParent());

        // Default mEditButtonVisible is true -> attaching delegate should immediately remove
        // toolBoxView without waiting for a toolbar layout/measure pass.
        fragment.setDelegate(mPdfCoordinator);
        assertNull(
                "ToolBoxView should be removed immediately when delegate reports edit button"
                        + " visible",
                toolBoxView.getParent());

        // When delegate reports edit button hidden and not in edit mode, attaching delegate should
        // keep toolBoxView attached.
        mPdfCoordinator.onEditButtonVisibilityChanged(false);
        TestChromePdfViewerFragment narrowFragment = new TestChromePdfViewerFragment();
        FrameLayout narrowView = new FrameLayout(mActivity);
        View narrowToolBoxView = new View(mActivity);
        narrowToolBoxView.setId(R.id.toolBoxView);
        narrowView.addView(narrowToolBoxView);

        narrowFragment.onViewCreated(narrowView, null);
        narrowFragment.setDelegate(mPdfCoordinator);
        assertSame(
                "ToolBoxView should stay attached when delegate reports shouldShowToolBoxView",
                narrowView,
                narrowToolBoxView.getParent());

        // When delegate reports edit button hidden AND active edit mode, attaching delegate should
        // remove toolBoxView.
        mPdfCoordinator.onEditModeChanged(true);
        TestChromePdfViewerFragment activeEditFragment = new TestChromePdfViewerFragment();
        FrameLayout activeEditView = new FrameLayout(mActivity);
        View activeEditToolBoxView = new View(mActivity);
        activeEditToolBoxView.setId(R.id.toolBoxView);
        activeEditView.addView(activeEditToolBoxView);

        activeEditFragment.onViewCreated(activeEditView, null);
        activeEditFragment.setDelegate(mPdfCoordinator);
        assertNull(
                "ToolBoxView should be removed when delegate reports edit mode is active",
                activeEditToolBoxView.getParent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testToolBoxViewVisibility_EditDisabled() {
        PdfUtils.setInlinePdfV2EditEnabledForTesting(false);
        createPdfCoordinator();

        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = fragment;

        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);

        fragment.onViewCreated(fragmentView, null);
        assertNull("ToolBoxView should be removed when edit is disabled", toolBoxView.getParent());

        mPdfCoordinator.onEditButtonVisibilityChanged(false);
        assertNull(
                "ToolBoxView should remain removed when edit is disabled", toolBoxView.getParent());

        // Also verify when fragment has no delegate attached yet.
        TestChromePdfViewerFragment detachedFragment = new TestChromePdfViewerFragment();
        FrameLayout detachedView = new FrameLayout(mActivity);
        View detachedToolBoxView = new View(mActivity);
        detachedToolBoxView.setId(R.id.toolBoxView);
        detachedView.addView(detachedToolBoxView);

        detachedFragment.onViewCreated(detachedView, null);
        assertNull(
                "ToolBoxView should be removed even without delegate when edit is disabled",
                detachedToolBoxView.getParent());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testToolBoxViewVisibility_V1StaysAttachedAcrossResetLoadState() {
        // Clear setUp()'s testing override so PdfUtils.isInlinePdfV2EditEnabled() reflects V1
        // production behavior (returning false when INLINE_PDF_V2 is disabled).
        PdfUtils.setInlinePdfV2EditEnabledForTesting(null);
        assertFalse(PdfUtils.isInlinePdfV2EditEnabled());
        createPdfCoordinator();

        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = fragment;

        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);

        fragment.onViewCreated(fragmentView, null);
        assertSame(
                "ToolBoxView should stay attached in V1 after onViewCreated",
                fragmentView,
                toolBoxView.getParent());

        mPdfCoordinator.resetLoadState();
        assertSame(
                "ToolBoxView should stay attached in V1 across resetLoadState()",
                fragmentView,
                toolBoxView.getParent());

        mPdfCoordinator.discardChanges();
        assertSame(
                "ToolBoxView should stay attached in V1 across discardChanges()",
                fragmentView,
                toolBoxView.getParent());

        mPdfCoordinator.onEditModeChanged(true);
        assertSame(
                "ToolBoxView should stay attached in V1 when entering edit mode",
                fragmentView,
                toolBoxView.getParent());

        mPdfCoordinator.onEditModeChanged(false);
        assertSame(
                "ToolBoxView should stay attached in V1 when exiting edit mode",
                fragmentView,
                toolBoxView.getParent());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2 + ":enable_form_filling/true")
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testToolBoxViewClickInV2_RoutesThroughDelegateEnterEditMode() {
        createPdfCoordinator();

        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = fragment;
        attachPdfFragment();
        fragment.onPdfViewCreated(mPdfView);
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        ShadowEditablePdfViewerFragment shadowFragment = Shadow.extract(fragment);
        assertTrue(shadowPdfView.isFormFillingEnabled());

        FrameLayout fragmentView = new FrameLayout(mActivity);
        FrameLayout toolBoxView = new FrameLayout(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        View childView = new View(mActivity);
        toolBoxView.addView(childView);
        fragmentView.addView(toolBoxView);

        // Simulate narrow screen where toolbar edit button is hidden and mToolBoxView FAB is shown.
        mPdfCoordinator.onEditButtonVisibilityChanged(false);
        fragment.onViewCreated(fragmentView, null);
        assertNotNull(toolBoxView.getParent());

        // Clicking mToolBoxView (or its child) in V2 should route through mDelegate.enterEditMode()
        // rather than EditablePdfViewerFragment's internal listener or external editor intent.
        childView.performClick();
        assertTrue(fragment.isEditModeFromToolbar());
        assertTrue(shadowFragment.getEditModeEnabled());
        assertFalse(shadowPdfView.isFormFillingEnabled());
        assertNull(Shadows.shadowOf(mActivity).getNextStartedActivity());

        // Subsequent onEnterEditMode() should update the toolbar to show "Done" and record metric.
        fragment.setTextSearchActive(true);
        fragment.onEnterEditMode();
        View editButton = mPdfCoordinator.getView().findViewById(R.id.edit_button);
        assertTrue(editButton.isSelected());
        assertFalse(fragment.isTextSearchActive());
        assertEquals(1, mUserActionTester.getActionCount("Android.Pdf.EditFab"));

        // Exit edit mode and verify onResume() also re-applies the V2 click listener override.
        fragment.onExitEditMode();
        assertFalse(fragment.isEditModeFromToolbar());
        assertFalse(editButton.isSelected());
        assertTrue(shadowPdfView.isFormFillingEnabled());

        childView.setOnClickListener(null);
        fragment.onResume();
        childView.performClick();
        assertTrue(fragment.isEditModeFromToolbar());
        assertFalse(shadowPdfView.isFormFillingEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testFragmentLifecycleSetsClassLoader() {
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();

        // Test onAttach
        Bundle arguments = new Bundle();
        fragment.setArguments(arguments);
        try {
            fragment.onAttach(mActivity);
        } catch (Throwable t) {
            // Ignore exceptions to test classloader setup.
        }
        assertEquals(
                PdfCoordinator.ChromePdfViewerFragment.class.getClassLoader(),
                fragment.getArguments().getClassLoader());

        // Test onCreate
        Bundle savedInstanceState = new Bundle();
        try {
            fragment.onCreate(savedInstanceState);
        } catch (Throwable t) {
            // Ignore exceptions to test classloader setup.
        }
        assertEquals(
                PdfCoordinator.ChromePdfViewerFragment.class.getClassLoader(),
                savedInstanceState.getClassLoader());

        // Test onViewCreated
        Bundle savedInstanceState2 = new Bundle();
        View placeholderView = new View(mActivity);
        try {
            fragment.onViewCreated(placeholderView, savedInstanceState2);
        } catch (Throwable t) {
            // Ignore exceptions to test classloader setup.
        }
        assertEquals(
                PdfCoordinator.ChromePdfViewerFragment.class.getClassLoader(),
                savedInstanceState2.getClassLoader());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testReloadRestoresPosition() throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(true);
        createPdfCoordinator();

        // Set position on the initial fragment's pdfView.
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        shadowPdfView.mFirstVisiblePage = 5;
        shadowPdfView.mZoom = 2.5f;

        // Call reload. This should recreate the fragment and set arguments.
        mPdfCoordinator.reload();

        // Get the new fragment.
        PdfCoordinator.ChromePdfViewerFragment newFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        assertNotNull(newFragment);

        // Verify arguments were set on the new fragment.
        Bundle args = newFragment.getArguments();
        assertNotNull(args);
        assertEquals(5, args.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                2.5f, args.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM), 0.001f);
        assertTrue(
                args.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));

        // Now trigger onViewCreated manually on the new fragment and verify it restores the
        // position.
        View placeholderView = new View(mActivity);
        try {
            newFragment.onViewCreated(placeholderView, null);
        } catch (Throwable t) {
            // Ignore exceptions from super.onViewCreated.
        }

        // Verify new fragment has restored values using reflection.
        Field pageField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField("mSavedPageIndex");
        pageField.setAccessible(true);
        int savedPageIndex = (int) pageField.get(newFragment);
        assertEquals(5, savedPageIndex);

        Field zoomField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField("mSavedZoom");
        zoomField.setAccessible(true);
        float savedZoom = (float) zoomField.get(newFragment);
        assertEquals(2.5f, savedZoom, 0.001f);

        Field pendingField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField(
                        "mRestorePositionPending");
        pendingField.setAccessible(true);
        boolean restorePositionPending = (boolean) pendingField.get(newFragment);
        assertTrue(restorePositionPending);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testReloadRestoresCalculatedCurrentPage() {
        PdfCoordinator.skipLoadPdfForTesting(true);
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        // Page 3 is partially visible at the top (firstVisiblePage = 3), while page 4's top (450)
        // has crossed the 50% viewport threshold (500), so calculated current page is 4.
        SparseArray<RectF> pageLocations = new SparseArray<>();
        pageLocations.put(3, new RectF(0, -350, 500, 450));
        pageLocations.put(4, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(3, 2, pageLocations, 2.2f);

        mPdfCoordinator.reload();

        PdfCoordinator.ChromePdfViewerFragment newFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        assertNotNull(newFragment);
        Bundle args = newFragment.getArguments();
        assertNotNull(args);
        assertEquals(4, args.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                2.2f, args.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM), 0.001f);
        assertTrue(
                args.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testSaveInstanceState_SavesAndRestoresCalculatedCurrentPage() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        // firstVisiblePage is 1, but page 2 has crossed the 50% viewport threshold (500).
        SparseArray<RectF> pageLocations = new SparseArray<>();
        pageLocations.put(1, new RectF(0, -350, 500, 450));
        pageLocations.put(2, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(1, 2, pageLocations, 2.0f);

        Bundle outState = new Bundle();
        mPdfCoordinator.mChromePdfViewerFragment.onSaveInstanceState(outState);
        assertEquals(
                2, outState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                2.0f,
                outState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                outState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));

        // Restore into a new fragment and verify the calculated current page is restored.
        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), outState);
        restoredFragment.setDelegate(mPdfCoordinator);
        PdfView restoredPdfView = new PdfView(mActivity);
        attachPdfViewForTesting(restoredPdfView);
        restoredFragment.setPdfViewForTesting(restoredPdfView);

        ShadowPdfView restoredShadow = setMockPdfDocument(restoredPdfView, 5);
        SparseArray<RectF> initialLocations = new SparseArray<>();
        initialLocations.put(0, new RectF(0, 0, 500, 800));
        restoredShadow.notifyViewportChanged(0, 1, initialLocations, 1.0f);
        ShadowLooper.idleMainLooper();

        assertEquals(2.0f, restoredShadow.mZoom, 0.001f);
        float expectedYOffsetPoints = (restoredPdfView.getHeight() / 2f) / 2.0f;
        assertEquals(new PdfPoint(2, 0f, expectedYOffsetPoints), restoredShadow.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testSaveInstanceState_PreservesPendingRestorePosition() {
        createPdfCoordinator();

        Bundle initialState = new Bundle();
        initialState.putInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, 4);
        initialState.putFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM, 1.75f);
        initialState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, true);

        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), initialState);
        restoredFragment.setDelegate(mPdfCoordinator);
        PdfView restoredPdfView = new PdfView(mActivity);
        restoredPdfView.layout(0, 0, /* width= */ 500, /* height= */ PDF_CONTENT_HEIGHT);
        restoredFragment.setPdfViewForTesting(restoredPdfView);

        // Save instance state again before any viewport callback triggers maybeRestorePosition().
        Bundle secondState = new Bundle();
        restoredFragment.onSaveInstanceState(secondState);

        assertEquals(
                4, secondState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.75f,
                secondState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                secondState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testSaveInstanceState_BeforePostedRestoreRuns_PreservesPendingPosition() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        Bundle initialState = new Bundle();
        initialState.putInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, 4);
        initialState.putFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM, 1.75f);
        initialState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, true);

        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), initialState);
        restoredFragment.setDelegate(mPdfCoordinator);
        PdfView restoredPdfView = new PdfView(mActivity);
        attachPdfViewForTesting(restoredPdfView);
        restoredFragment.setPdfViewForTesting(restoredPdfView);

        // Initial viewport update posts the restore runnable, but do not drain the main looper yet.
        ShadowPdfView restoredShadow = setMockPdfDocument(restoredPdfView, 5);
        SparseArray<RectF> initialLocations = new SparseArray<>();
        initialLocations.put(0, new RectF(0, 0, 500, 800));
        restoredShadow.notifyViewportChanged(0, 1, initialLocations, 1.0f);

        Bundle secondState = new Bundle();
        restoredFragment.onSaveInstanceState(secondState);

        assertEquals(
                4, secondState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.75f,
                secondState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                secondState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));

        // Draining the looper applies the posted restore.
        ShadowLooper.idleMainLooper();
        assertEquals(1.75f, restoredShadow.mZoom, 0.001f);
        float expectedYOffsetPoints = (restoredPdfView.getHeight() / 2f) / 1.75f;
        assertEquals(new PdfPoint(4, 0f, expectedYOffsetPoints), restoredShadow.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testRestorePosition_DestroyViewBeforePostedRunnableRuns_PreservesPendingState() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        Bundle initialState = new Bundle();
        initialState.putInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, 4);
        initialState.putFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM, 1.75f);
        initialState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, true);

        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), initialState);
        restoredFragment.setDelegate(mPdfCoordinator);
        PdfView oldPdfView = new PdfView(mActivity);
        attachPdfViewForTesting(oldPdfView);
        restoredFragment.setPdfViewForTesting(oldPdfView);

        // Post the restore runnable, then destroy the view before the main looper drains.
        ShadowPdfView oldShadow = setMockPdfDocument(oldPdfView, 5);
        SparseArray<RectF> initialLocations = new SparseArray<>();
        initialLocations.put(0, new RectF(0, 0, 500, 800));
        oldShadow.notifyViewportChanged(0, 1, initialLocations, 1.0f);

        restoredFragment.onDestroyView();
        ShadowLooper.idleMainLooper();

        assertNull(oldShadow.mPdfPoint);
        assertEquals(1.0f, oldShadow.mZoom, 0.001f);

        Bundle savedState = new Bundle();
        restoredFragment.onSaveInstanceState(savedState);
        assertEquals(
                4, savedState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.75f,
                savedState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                savedState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));

        // Attaching a new PdfView still restores the pending position.
        PdfView newPdfView = new PdfView(mActivity);
        attachPdfViewForTesting(newPdfView);
        restoredFragment.setPdfViewForTesting(newPdfView);
        ShadowPdfView newShadow = setMockPdfDocument(newPdfView, 5);
        newShadow.notifyViewportChanged(0, 1, initialLocations, 1.0f);
        ShadowLooper.idleMainLooper();

        assertEquals(1.75f, newShadow.mZoom, 0.001f);
        float expectedYOffsetPoints = (newPdfView.getHeight() / 2f) / 1.75f;
        assertEquals(new PdfPoint(4, 0f, expectedYOffsetPoints), newShadow.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testRestorePosition_ReplacedPdfViewBeforePostedRunnableRuns_IgnoresStaleRunnable()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        Bundle initialState = new Bundle();
        initialState.putInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, 4);
        initialState.putFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM, 1.75f);
        initialState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, true);

        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), initialState);
        restoredFragment.setDelegate(mPdfCoordinator);
        PdfView oldPdfView = new PdfView(mActivity);
        PdfView newPdfView = new PdfView(mActivity);
        attachPdfViewForTesting(oldPdfView);
        attachPdfViewForTesting(newPdfView);
        restoredFragment.setPdfViewForTesting(oldPdfView);

        // Post the restore runnable on oldPdfView, then replace it before the looper drains.
        ShadowPdfView oldShadow = setMockPdfDocument(oldPdfView, 5);
        SparseArray<RectF> initialLocations = new SparseArray<>();
        initialLocations.put(0, new RectF(0, 0, 500, 800));
        oldShadow.notifyViewportChanged(0, 1, initialLocations, 1.0f);

        restoredFragment.onDestroyView();
        restoredFragment.setPdfViewForTesting(newPdfView);
        // Attach the mock document after setPdfViewForTesting() so maybeSetupPdfView() does not
        // post a separate restore runnable for newPdfView, while still ensuring the negative
        // assertion below would fail if the stale oldPdfView runnable were not ignored.
        ShadowPdfView newShadow = setMockPdfDocument(newPdfView, 5);

        // Simulate a restore already posted for newPdfView and verify the stale runnable does not
        // clobber mIsRestorePositionPosted or apply scroll/zoom to newPdfView.
        Field postedField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField(
                        "mIsRestorePositionPosted");
        postedField.setAccessible(true);
        postedField.setBoolean(restoredFragment, true);

        ShadowLooper.idleMainLooper();

        assertNull(newShadow.mPdfPoint);
        assertEquals(1.0f, newShadow.mZoom, 0.001f);
        assertTrue((boolean) postedField.get(restoredFragment));

        Bundle savedState = new Bundle();
        restoredFragment.onSaveInstanceState(savedState);
        assertEquals(
                4, savedState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.75f,
                savedState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                savedState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testSaveInstanceState_BackgroundAndResume_DoesNotStickPendingRestore() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;
        attachPdfViewForTesting(mPdfView);

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        SparseArray<RectF> page2Locations = new SparseArray<>();
        page2Locations.put(1, new RectF(0, -350, 500, 450));
        page2Locations.put(2, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(1, 2, page2Locations, 1.5f);

        // Simulate app backgrounding (onSaveInstanceState without destroying the fragment).
        Bundle firstState = new Bundle();
        mPdfCoordinator.mChromePdfViewerFragment.onSaveInstanceState(firstState);
        assertEquals(
                2, firstState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.5f,
                firstState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                firstState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));

        // Resume and scroll to calculated page 4 at zoom 2.5f; live fragment must not snap back.
        SparseArray<RectF> page4Locations = new SparseArray<>();
        page4Locations.put(3, new RectF(0, -350, 500, 450));
        page4Locations.put(4, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(3, 2, page4Locations, 2.5f);
        ShadowLooper.idleMainLooper();

        assertNull(
                "Resuming without destruction must not trigger scroll restore",
                shadowPdfView.mPdfPoint);
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);

        Bundle secondState = new Bundle();
        mPdfCoordinator.mChromePdfViewerFragment.onSaveInstanceState(secondState);
        assertEquals(
                4, secondState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                2.5f,
                secondState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                secondState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testSaveInstanceState_AfterDestroyView_SavesCalculatedCurrentPageAndZoom() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        // First perform a restore with an earlier zoom (3.0f) so stale mSavedZoom would be exposed
        // if not cleared when consumed.
        Bundle priorState = new Bundle();
        priorState.putInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, 0);
        priorState.putFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM, 3.0f);
        priorState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, true);
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        fragment.onViewCreated(mPdfCoordinator.getView(), priorState);
        fragment.setDelegate(mPdfCoordinator);
        PdfView pdfView = new PdfView(mActivity);
        attachPdfViewForTesting(pdfView);
        fragment.setPdfViewForTesting(pdfView);

        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        SparseArray<RectF> initialLocations = new SparseArray<>();
        initialLocations.put(0, new RectF(0, 0, 500, 800));
        shadowPdfView.notifyViewportChanged(0, 1, initialLocations, 1.0f);
        ShadowLooper.idleMainLooper();

        // User scrolls to calculated page 2 at zoom 1.5f.
        SparseArray<RectF> pageLocations = new SparseArray<>();
        pageLocations.put(1, new RectF(0, -350, 500, 450));
        pageLocations.put(2, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(1, 2, pageLocations, 1.5f);

        // Destroy the view before saving instance state.
        fragment.onDestroyView();
        assertNull(fragment.mPdfView);

        Bundle outState = new Bundle();
        fragment.onSaveInstanceState(outState);

        assertEquals(
                2, outState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.5f,
                outState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
        assertTrue(
                outState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnApplyEditsSuccess_SavesAndRestoresCalculatedCurrentPage() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;
        attachPdfViewForTesting(mPdfView);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_edit_page_restore_tag")
                .commitNow();

        ShadowPdfView shadowPdfView = setMockPdfDocument(5);
        // firstVisiblePage is 1, while calculated current page is 2.
        SparseArray<RectF> pageLocations = new SparseArray<>();
        pageLocations.put(1, new RectF(0, -350, 500, 450));
        pageLocations.put(2, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(1, 2, pageLocations, 1.8f);

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
        assertNotNull(fakeHandle.mContinuation);
        fakeHandle.mContinuation.resumeWith(Unit.INSTANCE);
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Simulate the PDF reloading at page 0 after edits are applied.
        SparseArray<RectF> reloadLocations = new SparseArray<>();
        reloadLocations.put(0, new RectF(0, 0, 500, 800));
        shadowPdfView.notifyViewportChanged(0, 1, reloadLocations, 1.0f);
        ShadowLooper.idleMainLooper();

        assertEquals(1.8f, shadowPdfView.mZoom, 0.001f);
        float expectedYOffsetPoints = (mPdfView.getHeight() / 2f) / 1.8f;
        assertEquals(new PdfPoint(2, 0f, expectedYOffsetPoints), shadowPdfView.mPdfPoint);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testOnApplyEditsSuccess_WriteFailure_ClearsRestorePositionPending() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;
        attachPdfViewForTesting(mPdfView);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_edit_write_fail_tag")
                .commitNow();

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        SparseArray<RectF> page2Locations = new SparseArray<>();
        page2Locations.put(1, new RectF(0, -350, 500, 450));
        page2Locations.put(2, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(1, 2, page2Locations, 1.8f);

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
        assertNotNull(fakeHandle.mContinuation);
        fakeHandle.mContinuation.resumeWith(new RuntimeException("write failed"));
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Scrolling afterward must not snap back to page 2 / zoom 1.8f, and state saves must
        // reflect the new position.
        SparseArray<RectF> page4Locations = new SparseArray<>();
        page4Locations.put(3, new RectF(0, -350, 500, 450));
        page4Locations.put(4, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(3, 2, page4Locations, 2.5f);
        ShadowLooper.idleMainLooper();

        assertNull("Failed edit write must not snap scroll position back", shadowPdfView.mPdfPoint);
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);

        Bundle outState = new Bundle();
        mPdfCoordinator.mChromePdfViewerFragment.onSaveInstanceState(outState);
        assertEquals(
                4, outState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                2.5f,
                outState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testResetLoadState_ResetsCalculatedCurrentPage() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        SparseArray<RectF> pageLocations = new SparseArray<>();
        pageLocations.put(1, new RectF(0, -350, 500, 450));
        pageLocations.put(2, new RectF(0, 450, 500, 1250));
        shadowPdfView.notifyViewportChanged(1, 2, pageLocations, 1.5f);
        assertEquals(2, mPdfCoordinator.mChromePdfViewerFragment.getCurrentPageIndex());

        mPdfCoordinator.resetLoadState();
        shadowPdfView.mFirstVisiblePage = 0;

        assertEquals(0, mPdfCoordinator.mChromePdfViewerFragment.getCurrentPageIndex());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowPdfView.class})
    public void testOnUrlChanged_DifferentUrl_ResetsPositionState() {
        createPdfCoordinator();
        mPdfCoordinator.mIsInitialZoomPass = false;

        // Arm both tracked current page and a pending restore position.
        Bundle pendingState = new Bundle();
        pendingState.putInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX, 5);
        pendingState.putFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM, 2.4f);
        pendingState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_RESTORE_POSITION_PENDING, true);
        mPdfCoordinator.mChromePdfViewerFragment.onViewCreated(
                mPdfCoordinator.getView(), pendingState);

        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        shadowPdfView.mFirstVisiblePage = 0;
        shadowPdfView.mZoom = 1.0f;

        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fexample.com%2Fother.pdf");

        assertEquals(0, mPdfCoordinator.mChromePdfViewerFragment.getCurrentPageIndex());
        Bundle outState = new Bundle();
        mPdfCoordinator.mChromePdfViewerFragment.onSaveInstanceState(outState);
        assertEquals(
                0, outState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_PAGE_INDEX));
        assertEquals(
                1.0f,
                outState.getFloat(PdfCoordinator.ChromePdfViewerFragment.KEY_SAVED_ZOOM),
                0.001f);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testSaveInstanceState_PersistsInitialPageState() throws Exception {
        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        fragment.setInitialPageNumber(10);

        Field scrolledField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField(
                        "mHasScrolledToInitialPage");
        scrolledField.setAccessible(true);
        scrolledField.setBoolean(fragment, true);

        Bundle outState = new Bundle();
        try {
            fragment.onSaveInstanceState(outState);
        } catch (Throwable t) {
            // Ignore exceptions from super.onSaveInstanceState (JNI).
        }

        assertEquals(
                10,
                outState.getInt(PdfCoordinator.ChromePdfViewerFragment.KEY_INITIAL_PAGE_NUMBER));
        assertTrue(
                outState.getBoolean(
                        PdfCoordinator.ChromePdfViewerFragment.KEY_HAS_SCROLLED_TO_INITIAL_PAGE));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnViewCreated_RestoresInitialPageState() throws Exception {
        Bundle savedInstanceState = new Bundle();
        savedInstanceState.putInt(
                PdfCoordinator.ChromePdfViewerFragment.KEY_INITIAL_PAGE_NUMBER, 10);
        savedInstanceState.putBoolean(
                PdfCoordinator.ChromePdfViewerFragment.KEY_HAS_SCROLLED_TO_INITIAL_PAGE, true);

        PdfCoordinator.ChromePdfViewerFragment fragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        View placeholderView = new View(mActivity);
        try {
            fragment.onViewCreated(placeholderView, savedInstanceState);
        } catch (Throwable t) {
            // Ignore exceptions from super.onViewCreated.
        }

        Field pageField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField("mInitialPageNumber");
        pageField.setAccessible(true);
        assertEquals(10, pageField.getInt(fragment));

        Field scrolledField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField(
                        "mHasScrolledToInitialPage");
        scrolledField.setAccessible(true);
        assertTrue(scrolledField.getBoolean(fragment));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_NoChanges() {
        createPdfCoordinator();
        BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
        assertNotNull(callback);

        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(false).when(spyFragment).hasUnsavedChanges();

        boolean[] proceedCalled = new boolean[1];
        boolean[] cancelCalled = new boolean[1];
        Runnable onProceed = () -> proceedCalled[0] = true;
        Runnable onCancel = () -> cancelCalled[0] = true;

        boolean intercepted = callback.handleBeforeUnload(onProceed, onCancel);
        assertFalse(intercepted);
        assertFalse(proceedCalled[0]);
        assertFalse(cancelCalled[0]);
        verify(mNativePageHost, never()).selectTab();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_WithUnsavedChanges_Proceed() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(TEST_CONTENT_URI));
            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
            assertNotNull(callback);

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            boolean[] proceedCalled = new boolean[1];
            boolean[] cancelCalled = new boolean[1];
            Runnable onProceed = () -> proceedCalled[0] = true;
            Runnable onCancel = () -> cancelCalled[0] = true;

            boolean intercepted = callback.handleBeforeUnload(onProceed, onCancel);
            assertTrue(intercepted);
            verify(mNativePageHost).selectTab();

            PropertyModel dialogModel = fakeModalDialogManager.getShownDialogModel();
            assertNotNull("Modal dialog should be shown", dialogModel);
            assertEquals("Leave site?", dialogModel.get(ModalDialogProperties.TITLE));

            fakeModalDialogManager.clickPositiveButton();

            assertTrue(proceedCalled[0]);
            assertFalse(cancelCalled[0]);
            assertNull(fakeModalDialogManager.getShownDialogModel());
            assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_WithAppliedChanges_Proceed() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
            assertNotNull(callback);

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(false).when(spyFragment).hasUnsavedChanges();

            pdfCoordinator.onEditsApplied();
            ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

            boolean[] proceedCalled = new boolean[1];
            boolean[] cancelCalled = new boolean[1];
            Runnable onProceed = () -> proceedCalled[0] = true;
            Runnable onCancel = () -> cancelCalled[0] = true;

            boolean intercepted = callback.handleBeforeUnload(onProceed, onCancel);
            assertTrue(intercepted);

            PropertyModel dialogModel = fakeModalDialogManager.getShownDialogModel();
            assertNotNull("Modal dialog should be shown", dialogModel);
            assertEquals("Leave site?", dialogModel.get(ModalDialogProperties.TITLE));

            fakeModalDialogManager.clickPositiveButton();

            assertTrue(proceedCalled[0]);
            assertFalse(cancelCalled[0]);
            assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
            assertFalse(pdfCoordinator.hasChanges());
            assertFalse(pdfCoordinator.isPdfLoaded());
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_WithUnsavedChanges_Cancel() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(TEST_CONTENT_URI));
            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
            assertNotNull(callback);

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            boolean[] proceedCalled = new boolean[1];
            boolean[] cancelCalled = new boolean[1];
            Runnable onProceed = () -> proceedCalled[0] = true;
            Runnable onCancel = () -> cancelCalled[0] = true;

            boolean intercepted = callback.handleBeforeUnload(onProceed, onCancel);
            assertTrue(intercepted);
            verify(mNativePageHost).selectTab();

            PropertyModel dialogModel = fakeModalDialogManager.getShownDialogModel();
            assertNotNull("Modal dialog should be shown", dialogModel);

            fakeModalDialogManager.clickNegativeButton();

            assertFalse(proceedCalled[0]);
            assertTrue(cancelCalled[0]);
            assertNull(fakeModalDialogManager.getShownDialogModel());
            assertFalse(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_DestroyDismissesModalDialog() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
            assertNotNull(callback);

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            boolean intercepted = callback.handleBeforeUnload(() -> {}, () -> {});
            assertTrue(intercepted);
            assertNotNull(fakeModalDialogManager.getShownDialogModel());

            pdfCoordinator.destroy();
            assertNull(fakeModalDialogManager.getShownDialogModel());
        }
    }

    @Test
    public void testBeforeUnload_DestroyRemovesCallbackFromUserDataHost() {
        createPdfCoordinator();
        assertNotNull(mUserDataHost.getUserData(BeforeUnloadCallback.class));

        mPdfCoordinator.destroy();
        assertNull(mUserDataHost.getUserData(BeforeUnloadCallback.class));
    }

    @Test
    public void testBeforeUnload_DestroyWhenTabDestroyed_DoesNotThrow() {
        createPdfCoordinator();
        when(mTab.isDestroyed()).thenReturn(true);
        mUserDataHost.destroy();

        // Should not throw IllegalStateException when destroying while tab is destroyed.
        mPdfCoordinator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_DestroyDoesNotCallCancelRunnable() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
            assertNotNull(callback);

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            boolean[] cancelCalled = new boolean[1];
            boolean intercepted =
                    callback.handleBeforeUnload(() -> {}, () -> cancelCalled[0] = true);
            assertTrue(intercepted);
            assertNotNull(fakeModalDialogManager.getShownDialogModel());

            pdfCoordinator.destroy();
            assertFalse(
                    "onCancel should not be called when activity/tab is destroyed",
                    cancelCalled[0]);
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_MultipleInvocations_ReplacesDialogAndCancelsPrevious()
            throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
            assertNotNull(callback);

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            boolean[] proceed1Called = new boolean[1];
            boolean[] cancel1Called = new boolean[1];
            boolean[] proceed2Called = new boolean[1];
            boolean[] cancel2Called = new boolean[1];

            // First beforeunload trigger
            callback.handleBeforeUnload(
                    () -> proceed1Called[0] = true, () -> cancel1Called[0] = true);
            assertNotNull(fakeModalDialogManager.getShownDialogModel());

            // Second beforeunload trigger while first is still showing
            callback.handleBeforeUnload(
                    () -> proceed2Called[0] = true, () -> cancel2Called[0] = true);
            assertTrue(
                    "Previous invocation onCancel should be called when replaced",
                    cancel1Called[0]);
            assertFalse(proceed1Called[0]);

            // Now confirm the second dialog
            fakeModalDialogManager.clickPositiveButton();
            assertTrue("Second invocation onProceed should be called", proceed2Called[0]);
            assertFalse(cancel2Called[0]);
            assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_WithUnsavedChanges_AlertDialog() {
        createPdfCoordinator();
        BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
        assertNotNull(callback);

        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(true).when(spyFragment).isAdded();
        doReturn(true).when(spyFragment).hasUnsavedChanges();

        boolean[] proceedCalled = new boolean[1];
        boolean[] cancelCalled = new boolean[1];
        Runnable onProceed = () -> proceedCalled[0] = true;
        Runnable onCancel = () -> cancelCalled[0] = true;

        boolean intercepted = callback.handleBeforeUnload(onProceed, onCancel);
        assertTrue(intercepted);

        AlertDialog alertDialog = mPdfCoordinator.getAlertDialogForTesting();
        assertNotNull(alertDialog);
        assertTrue(alertDialog.isShowing());

        alertDialog.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
        ShadowLooper.idleMainLooper();

        assertTrue(proceedCalled[0]);
        assertFalse(cancelCalled[0]);
        assertNull(mPdfCoordinator.getAlertDialogForTesting());
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testBeforeUnload_WithUnsavedChanges_AlertDialog_Cancel() {
        createPdfCoordinator();
        BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
        assertNotNull(callback);

        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(true).when(spyFragment).isAdded();
        doReturn(true).when(spyFragment).hasUnsavedChanges();

        boolean[] proceedCalled = new boolean[1];
        boolean[] cancelCalled = new boolean[1];
        Runnable onProceed = () -> proceedCalled[0] = true;
        Runnable onCancel = () -> cancelCalled[0] = true;

        boolean intercepted = callback.handleBeforeUnload(onProceed, onCancel);
        assertTrue(intercepted);

        AlertDialog alertDialog = mPdfCoordinator.getAlertDialogForTesting();
        assertNotNull(alertDialog);
        assertTrue(alertDialog.isShowing());

        alertDialog.getButton(DialogInterface.BUTTON_NEGATIVE).performClick();
        ShadowLooper.idleMainLooper();

        assertFalse(proceedCalled[0]);
        assertTrue(cancelCalled[0]);
        assertNull(mPdfCoordinator.getAlertDialogForTesting());
        assertFalse(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void
            testBeforeUnload_MultipleInvocations_AlertDialog_ReplacesDialogAndCancelsPrevious() {
        createPdfCoordinator();
        BeforeUnloadCallback callback = mUserDataHost.getUserData(BeforeUnloadCallback.class);
        assertNotNull(callback);

        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(true).when(spyFragment).isAdded();
        doReturn(true).when(spyFragment).hasUnsavedChanges();

        boolean[] proceed1Called = new boolean[1];
        boolean[] cancel1Called = new boolean[1];
        boolean[] proceed2Called = new boolean[1];
        boolean[] cancel2Called = new boolean[1];

        // First beforeunload trigger
        callback.handleBeforeUnload(() -> proceed1Called[0] = true, () -> cancel1Called[0] = true);
        AlertDialog alertDialog1 = mPdfCoordinator.getAlertDialogForTesting();
        assertNotNull(alertDialog1);
        assertTrue(alertDialog1.isShowing());

        // Second beforeunload trigger while first is still showing
        callback.handleBeforeUnload(() -> proceed2Called[0] = true, () -> cancel2Called[0] = true);
        assertTrue("Previous invocation onCancel should be called when replaced", cancel1Called[0]);
        assertFalse(proceed1Called[0]);

        AlertDialog alertDialog2 = mPdfCoordinator.getAlertDialogForTesting();
        assertNotNull(alertDialog2);
        assertTrue(alertDialog2.isShowing());

        // Now confirm the second dialog
        alertDialog2.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
        ShadowLooper.idleMainLooper();

        assertTrue("Second invocation onProceed should be called", proceed2Called[0]);
        assertFalse(cancel2Called[0]);
        assertNull(mPdfCoordinator.getAlertDialogForTesting());
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDiscardChanges_ResetsChanges() {
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());

        boolean[] observerNotified = new boolean[1];
        PdfCoordinatorInterface.Observer observer = () -> observerNotified[0] = true;
        mPdfCoordinator.addObserver(observer);

        mPdfCoordinator.onEditsApplied();
        assertTrue(mPdfCoordinator.hasChanges());
        assertTrue(observerNotified[0]);

        observerNotified[0] = false;
        mPdfCoordinator.discardChanges();

        assertFalse(
                "hasChanges should be false after discardChanges", mPdfCoordinator.hasChanges());
        assertTrue(
                "isPdfLoaded should remain true after discardChanges",
                mPdfCoordinator.isPdfLoaded());
        assertTrue("Observer should be notified on discardChanges", observerNotified[0]);
        assertTrue("File should not be deleted by discardChanges", new File(mFilePath).exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testResetLoadState_ResetsEditMode() {
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());

        PdfCoordinator.ChromePdfViewerFragment spyFragment =
                spy(mPdfCoordinator.mChromePdfViewerFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(true).when(spyFragment).isAdded();

        mPdfCoordinator.onEditModeChanged(true);
        assertFalse(
                "hasChanges should be false when entering edit mode without edits",
                mPdfCoordinator.hasChanges());

        mPdfCoordinator.onEditsApplied();
        assertTrue("hasChanges should be true after edits applied", mPdfCoordinator.hasChanges());

        mPdfCoordinator.resetLoadState();

        assertFalse(
                "isPdfLoaded should be false after resetLoadState", mPdfCoordinator.isPdfLoaded());
        assertFalse(
                "hasChanges should be false after resetLoadState", mPdfCoordinator.hasChanges());
        InOrder inOrder = inOrder(spyFragment);
        inOrder.verify(spyFragment).setEditModeEnabled(false);
        inOrder.verify(spyFragment).setDocumentUri(null);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testResetLoadState_ClearsSuccessStateForReloadMetrics() {
        createPdfCoordinator();
        PdfDocument pdfDocument = Mockito.mock(PdfDocument.class);
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;

        HistogramWatcher firstLoadWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.Pdf.DocumentLoadResult.Detail", PdfLoadResult.SUCCESS)
                        .expectAnyRecord("Android.Pdf.DocumentLoadTime.FirstPaired")
                        .build();
        fragment.mDocumentLoadStartTimestamp = 1L;
        fragment.onLoadDocumentSuccess(pdfDocument);
        firstLoadWatcher.assertExpected();

        HistogramWatcher resetWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DocumentLoadResult.Detail")
                        .build();
        mPdfCoordinator.resetLoadState();
        resetWatcher.assertExpected();
        assertEquals(0L, fragment.mDocumentLoadStartTimestamp);
        assertFalse(fragment.mIsLoadDocumentSuccess);
        assertFalse(fragment.mIsLoadDocumentError);

        HistogramWatcher reloadWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.Pdf.DocumentLoadResult.Detail", PdfLoadResult.SUCCESS)
                        .expectAnyRecord("Android.Pdf.DocumentLoadTime.FirstPaired")
                        .build();
        fragment.mDocumentLoadStartTimestamp = 1L;
        fragment.onLoadDocumentSuccess(pdfDocument);
        reloadWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testResetLoadState_ClearsErrorStateForReloadMetrics() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;

        HistogramWatcher firstErrorWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.Pdf.DocumentLoadResult.Detail", PdfLoadResult.ERROR)
                        .build();
        fragment.mDocumentLoadStartTimestamp = 1L;
        fragment.onLoadDocumentError(new RuntimeException("Initial error"));
        firstErrorWatcher.assertExpected();

        HistogramWatcher resetWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DocumentLoadResult.Detail")
                        .build();
        mPdfCoordinator.resetLoadState();
        resetWatcher.assertExpected();
        assertEquals(0L, fragment.mDocumentLoadStartTimestamp);
        assertFalse(fragment.mIsLoadDocumentSuccess);
        assertFalse(fragment.mIsLoadDocumentError);

        HistogramWatcher reloadErrorWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.Pdf.DocumentLoadResult.Detail", PdfLoadResult.ERROR)
                        .build();
        fragment.mDocumentLoadStartTimestamp = 1L;
        fragment.onLoadDocumentError(new RuntimeException("Reload error"));
        reloadErrorWatcher.assertExpected();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testResetLoadState_RecordsAbortWhenLoadInProgress() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;
        fragment.mDocumentLoadStartTimestamp = 1L;

        HistogramWatcher abortWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.Pdf.DocumentLoadResult.Detail", PdfLoadResult.ABORT)
                        .build();
        mPdfCoordinator.resetLoadState();
        abortWatcher.assertExpected();
        assertEquals(0L, fragment.mDocumentLoadStartTimestamp);
        assertFalse(fragment.mIsLoadDocumentSuccess);
        assertFalse(fragment.mIsLoadDocumentError);

        // Subsequent destroy must not record a duplicate ABORT.
        HistogramWatcher destroyWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Android.Pdf.DocumentLoadResult.Detail")
                        .build();
        mPdfCoordinator.destroy();
        destroyWatcher.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnUrlChanged_UpdatesCoordinatorUrl() {
        createPdfCoordinator();
        String newUrl = "https://www.example.com/new.pdf";
        mPdfCoordinator.onUrlChanged(newUrl);
        assertEquals(newUrl, mPdfCoordinator.getUrlForTesting());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testOnUrlChanged_DifferentUrl_DropsPreviousDocumentStateAndPreventsReattachLoad() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator();
        mPdfCoordinator.onDocumentLoaded(/* pageCount= */ 3);
        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertEquals(mFilePath, mPdfCoordinator.getFilepath());
        assertNotNull(mPdfCoordinator.getUri());
        assertEquals(PDF_URL, mPdfCoordinator.getLoadedUrlForTesting());
        assertEquals(PDF_URL, mPdfCoordinator.mChromePdfViewerFragment.getLoadedUrl());

        TextView toolbarTitle = mPdfCoordinator.getView().findViewById(R.id.pdf_title);
        TextView pageCount = mPdfCoordinator.getView().findViewById(R.id.page_count);
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());

        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        mPdfCoordinator.onUrlChanged(victimUrl);
        mPdfCoordinator.resetLoadState();

        assertEquals(victimUrl, mPdfCoordinator.getUrlForTesting());
        assertFalse(
                "Transient file of the previous document should be deleted",
                new File(mFilePath).exists());
        assertNull(mPdfCoordinator.getFilepath());
        assertNull(mPdfCoordinator.getUri());
        assertNull(mPdfCoordinator.getLoadedUrlForTesting());
        assertFalse(mPdfCoordinator.hasPendingLoad());
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getLoadedUrl());
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals("", toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());
        // Late document-loaded callbacks from the superseded document must be ignored.
        mPdfCoordinator.onDocumentLoaded(/* pageCount= */ 7);
        assertEquals("", toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());
        assertEquals(
                View.INVISIBLE,
                mPdfCoordinator
                        .getView()
                        .findViewById(mPdfCoordinator.mFragmentContainerViewId)
                        .getVisibility());
        assertEquals(
                View.VISIBLE,
                mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());

        // Detach and re-attach the view (e.g. tab switch): stale document A must not reload.
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        View view = mPdfCoordinator.getView();
        contentView.removeView(view);
        contentView.addView(view);
        ShadowLooper.idleMainLooper();

        assertFalse(mPdfCoordinator.isPdfLoaded());
        assertNull(mPdfCoordinator.getUri());
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnUrlChanged_DifferentUrl_V2Disabled_RestoresContainerVisibilityOnNextLoad()
            throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator();
        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        View progressBar = mPdfCoordinator.getView().findViewById(R.id.progress_bar);
        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());

        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        mPdfCoordinator.onUrlChanged(victimUrl);
        mPdfCoordinator.resetLoadState();

        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());
        assertEquals(View.VISIBLE, progressBar.getVisibility());

        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        ShadowLooper.idleMainLooper();

        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertEquals(nextFile.getAbsolutePath(), mPdfCoordinator.getFilepath());
        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());
        assertEquals(View.GONE, progressBar.getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testOnUrlChanged_SamePdfRawToEncodedUrl_PreservesDocumentStateAndFile() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator(mFilePath, PDF_DOWNLOAD_URL);
        mPdfCoordinator.onDocumentLoaded(/* pageCount= */ 3);
        assertTrue(new File(mFilePath).exists());

        Uri initialUri = mPdfCoordinator.getUri();
        assertNotNull(initialUri);
        TextView toolbarTitle = mPdfCoordinator.getView().findViewById(R.id.pdf_title);
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());

        // Reparented pages hold the raw HTTP(S) URL while re-navigations arrive encoded;
        // onUrlChanged() should treat them as the same PDF and avoid clearing or deleting the file.
        mPdfCoordinator.onUrlChanged(PDF_URL);

        assertEquals(PDF_URL, mPdfCoordinator.getUrlForTesting());
        assertEquals(mFilePath, mPdfCoordinator.getFilepath());
        assertEquals(initialUri, mPdfCoordinator.getUri());
        assertEquals(PDF_DOWNLOAD_URL, mPdfCoordinator.getLoadedUrlForTesting());
        assertTrue(
                "Transient file should not be deleted when switching raw to encoded URL for same"
                        + " PDF",
                new File(mFilePath).exists());
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());
        assertEquals(
                View.GONE,
                mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnUrlChanged_DifferentUrl_ResetsPendingSaveStateAndDropsStaleCallbacks()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        int staleGeneration = mPdfCoordinator.getSaveGeneration();

        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        mPdfCoordinator.onUrlChanged(victimUrl);
        assertTrue(mPdfCoordinator.getSaveGeneration() != staleGeneration);

        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        byte[] nextFileBytes = {10, 20, 30};
        Files.write(nextFile.toPath(), nextFileBytes);
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");

        ShadowToast.reset();
        ToastManager.resetForTesting();

        // Late callbacks from the superseded document's save must be dropped.
        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(staleHandle);
        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertNull(ShadowToast.getLatestToast());

        File staleTempFile = File.createTempFile("test_url_changed_stale", ".pdf");
        staleTempFile.deleteOnExit();
        Files.write(staleTempFile.toPath(), new byte[] {1, 2, 3, 4, 5});
        AtomicBoolean staleOnDoneCalled = new AtomicBoolean(false);
        mPdfCoordinator.onPdfEditsSaved(
                staleTempFile, /* pfd= */ null, staleGeneration, () -> staleOnDoneCalled.set(true));
        mPdfCoordinator.onPdfEditsSaveFailed(staleGeneration);
        ShadowLooper.idleMainLooper();

        assertFalse(staleTempFile.exists());
        assertFalse(staleOnDoneCalled.get());
        assertArrayEquals(nextFileBytes, Files.readAllBytes(nextFile.toPath()));
        assertNull(ShadowToast.getLatestToast());
        verify(firstOnReady, never()).run();

        // mIsSaveInProgress was cleared, so a new save on the retargeted document runs.
        shadowFragment.setHasUnsavedChanges(true);
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());

        File currentTempFile = File.createTempFile("test_url_changed_current", ".pdf");
        currentTempFile.deleteOnExit();
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.onPdfEditsSaved(
                currentTempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(firstOnReady, never()).run();
        verify(secondOnReady).run();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnUrlChanged_DifferentUrl_DropsStaleOnApplyEditsFailedWithoutToast() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        addFragmentWithUnsavedChanges();

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        int staleGeneration = mPdfCoordinator.getSaveGeneration();

        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        assertTrue(mPdfCoordinator.getSaveGeneration() != staleGeneration);

        ShadowToast.reset();
        ToastManager.resetForTesting();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsFailed(new RuntimeException("stale"));
        assertNull(ShadowToast.getLatestToast());
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnUrlChanged_SamePdfRawToEncodedUrl_PreservesPendingSaveState()
            throws Exception {
        createPdfCoordinator(mFilePath, PDF_DOWNLOAD_URL);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        int saveGeneration = mPdfCoordinator.getSaveGeneration();

        mPdfCoordinator.onUrlChanged(PDF_URL);
        assertEquals(saveGeneration, mPdfCoordinator.getSaveGeneration());

        // The in-flight save was preserved, so a subsequent onStartingPrint() does not re-apply
        // edits and replaces the queued callback.
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        File tempFile = File.createTempFile("test_same_url_saved", ".pdf");
        tempFile.deleteOnExit();
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.onPdfEditsSaved(tempFile, /* pfd= */ null, saveGeneration, () -> {});
        ShadowLooper.idleMainLooper();

        verify(firstOnReady, never()).run();
        verify(secondOnReady).run();
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFragmentRestored_DifferentLoadedUrl_DoesNotAdoptStaleFilePath() {
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(mFilePath);
        existingFragment.setFileName(PDF_TITLE);
        existingFragment.setLoadedUrl(PDF_URL);
        existingFragment.setDocumentUri(Uri.parse(TEST_CONTENT_URI));
        existingFragment.setIsEditModeFromToolbar(true);
        existingFragment.setEditModeEnabled(true);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();

        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        createPdfCoordinator(/* filePath= */ null, victimUrl);

        ShadowEditablePdfViewerFragment shadowFragment = Shadow.extract(existingFragment);
        assertNull(mPdfCoordinator.getFilepath());
        assertNull(mPdfCoordinator.getUri());
        assertNull(mPdfCoordinator.getLoadedUrlForTesting());
        assertFalse(mPdfCoordinator.hasPendingLoad());
        assertNull(existingFragment.getFilePath());
        assertNull(existingFragment.getFileName());
        assertNull(existingFragment.getLoadedUrl());
        assertNull(existingFragment.getDocumentUri());
        assertFalse(existingFragment.isEditModeFromToolbar());
        assertFalse(shadowFragment.getEditModeEnabled());
        assertEquals(
                View.INVISIBLE,
                mPdfCoordinator.getView().findViewById(R.id.done_button).getVisibility());
        assertEquals(
                View.VISIBLE,
                mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFragmentRestored_NullLoadedUrl_DownloadInProgress_FailsClosed() {
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(mFilePath);
        existingFragment.setFileName(PDF_TITLE);
        existingFragment.setDocumentUri(Uri.parse(TEST_CONTENT_URI));
        existingFragment.setIsEditModeFromToolbar(true);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();

        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        createPdfCoordinator(/* filePath= */ null, victimUrl);

        assertNull(mPdfCoordinator.getFilepath());
        assertNull(mPdfCoordinator.getUri());
        assertNull(mPdfCoordinator.getLoadedUrlForTesting());
        assertFalse(mPdfCoordinator.hasPendingLoad());
        assertNull(existingFragment.getFilePath());
        assertNull(existingFragment.getFileName());
        assertNull(existingFragment.getDocumentUri());
        assertFalse(existingFragment.isEditModeFromToolbar());
        assertEquals(
                View.VISIBLE,
                mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void
            testFragmentRestored_DifferentLoadedUrl_IgnoresRestoredDocumentCallbacksUntilNextLoad()
                    throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(mFilePath);
        existingFragment.setFileName(PDF_TITLE);
        existingFragment.setLoadedUrl(PDF_URL);
        existingFragment.setDocumentUri(Uri.parse(TEST_CONTENT_URI));
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        pdfView.layout(0, 0, /* width= */ 500, /* height= */ PDF_CONTENT_HEIGHT);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        existingFragment.onPdfViewCreated(pdfView);

        // Creating the coordinator calls setDelegate(this) -> maybeSetupPdfView(), which
        // synchronously reports the restored document's page count and viewport. Both must be
        // ignored so the stale document stays hidden under the new URL.
        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        /* filepath= */ null,
                        PDF_TITLE,
                        mTab,
                        victimUrl,
                        mPdfFragmentViewTracker);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        ShadowLooper.idleMainLooper();

        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        TextView toolbarTitle = mPdfCoordinator.getView().findViewById(R.id.pdf_title);
        TextView pageCount = mPdfCoordinator.getView().findViewById(R.id.page_count);
        assertEquals(
                "Restored document callbacks must not reveal the hidden container",
                View.INVISIBLE,
                fragmentContainer.getVisibility());
        assertEquals(1.0f, shadowPdfView.mZoom, 0.001f);
        assertEquals(
                -1f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);
        assertEquals("", toolbarTitle.getText().toString());
        assertEquals("", pageCount.getText().toString());

        // Once the new document downloads and loads, its title and viewport callbacks apply.
        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        mPdfCoordinator.onViewportChanged(0, 3.76f);
        ShadowLooper.idleMainLooper();

        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());
        assertEquals("victim.pdf", toolbarTitle.getText().toString());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFragmentRestored_MatchingLoadedUrl_PreservesRestoredFilePath() {
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(mFilePath);
        existingFragment.setFileName(PDF_TITLE);
        existingFragment.setLoadedUrl(PDF_URL);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();

        createPdfCoordinator(/* filePath= */ null, PDF_URL);

        assertEquals(mFilePath, mPdfCoordinator.getFilepath());
        assertEquals(PDF_URL, mPdfCoordinator.getLoadedUrlForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.PDF_REUSE_FRAGMENT)
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFragmentRestored_DifferentLoadedUrl_V2Disabled_HidesContainerUntilNextLoad()
            throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(mFilePath);
        existingFragment.setFileName(PDF_TITLE);
        existingFragment.setLoadedUrl(PDF_URL);
        existingFragment.setDocumentUri(Uri.parse(TEST_CONTENT_URI));
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();

        String victimUrl = "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf";
        createPdfCoordinator(/* filePath= */ null, victimUrl);

        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        View progressBar = mPdfCoordinator.getView().findViewById(R.id.progress_bar);
        assertNull(mPdfCoordinator.getUri());
        assertNull(existingFragment.getDocumentUri());
        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());
        assertEquals(View.VISIBLE, progressBar.getVisibility());

        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        ShadowLooper.idleMainLooper();

        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertEquals(nextFile.getAbsolutePath(), mPdfCoordinator.getFilepath());
        assertEquals(victimUrl, existingFragment.getLoadedUrl());
        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());
        assertEquals(View.GONE, progressBar.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFragmentLoadedUrl_SavedAndRestoredWithInstanceState() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;
        fragment.setFilePath(mFilePath);
        fragment.setFileName(PDF_TITLE);
        fragment.setLoadedUrl(PDF_URL);

        Bundle bundle = new Bundle();
        fragment.onSaveInstanceState(bundle);

        PdfCoordinator.ChromePdfViewerFragment restoredFragment =
                new PdfCoordinator.ChromePdfViewerFragment();
        assertNull(restoredFragment.getLoadedUrl());
        restoredFragment.onViewCreated(mPdfCoordinator.getView(), bundle);

        assertEquals(mFilePath, restoredFragment.getFilePath());
        assertEquals(PDF_TITLE, restoredFragment.getFileName());
        assertEquals(PDF_URL, restoredFragment.getLoadedUrl());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowPdfView.class})
    public void testOnUrlChanged_DifferentUrl_IgnoresPendingDefaultZoomOfPreviousDocument()
            throws Exception {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());

        // Start the initial default zoom pass for the current document. Its completion is posted
        // to the UI thread.
        mPdfCoordinator.mIsInitialZoomPass = true;
        mPdfCoordinator.onViewportChanged(0, 3.76f);

        // The page is retargeted to a different PDF before the completion runs.
        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();
        ShadowLooper.idleMainLooper();

        // The default zoom computed for the previous document was applied to its PdfView
        // (viewportWidth = 500, contentWidth = 200 -> 2.5f), so the completion did run...
        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
        // ...but it must not affect the page that now belongs to a different document.
        assertEquals(
                "Stale default zoom completion must not reveal the hidden container",
                View.INVISIBLE,
                fragmentContainer.getVisibility());
        assertEquals(
                -1f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);

        // Loading the next document must still run default zoom and reveal the container (the
        // pending flag cleared by onUrlChanged() must not stay stuck).
        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        mPdfCoordinator.onViewportChanged(0, 3.76f);
        ShadowLooper.idleMainLooper();

        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());
        assertEquals(
                2.5f,
                mPdfCoordinator.getToolbarCoordinatorForTesting().getDefaultZoomLevel(),
                0.001f);
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowPdfView.class})
    public void testOnUrlChanged_DifferentUrl_IgnoresViewportChangesOfPreviousDocument()
            throws Exception {
        createPdfCoordinator();
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);
        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);

        // The page is retargeted to a different PDF before the previous document has run its
        // initial default zoom pass. The real PdfViewerFragment ignores setDocumentUri(null), so
        // the previous document stays in the PdfView and keeps reporting viewport changes.
        mPdfCoordinator.mIsInitialZoomPass = true;
        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();
        mPdfCoordinator.onViewportChanged(0, 3.76f);
        ShadowLooper.idleMainLooper();

        assertEquals(
                "Viewport changes of the previous document must not reveal the container",
                View.INVISIBLE,
                fragmentContainer.getVisibility());
        assertEquals(1.0f, shadowPdfView.mZoom, 0.001f);

        // Once the new document is loaded, its viewport changes are handled again
        // (viewportWidth = 500, contentWidth = 200 -> default zoom 2.5f).
        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        mPdfCoordinator.onViewportChanged(0, 3.76f);
        ShadowLooper.idleMainLooper();

        assertEquals(2.5f, shadowPdfView.mZoom, 0.001f);
        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnUrlChanged_BackToLocalPdfStillHeldByFragment_RevealsContainer() {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        mPdfCoordinator.onDocumentLoaded(/* pageCount= */ 3);
        Uri localUri = Uri.parse(TEST_CONTENT_URI);
        assertEquals(localUri, mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        TextView toolbarTitle = mPdfCoordinator.getView().findViewById(R.id.pdf_title);
        TextView pageCount = mPdfCoordinator.getView().findViewById(R.id.page_count);
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());

        // Navigate to another PDF that never finishes loading, then back to the local PDF.
        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();
        assertEquals("", toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());
        mPdfCoordinator.onUrlChanged(TEST_CONTENT_URI);
        mPdfCoordinator.resetLoadState();
        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getLoadedUrl());

        // The real PdfViewerFragment ignores setDocumentUri(null) and keeps the previous
        // document, whereas the test shadow clears it. Mimic the real behavior.
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(localUri);
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.resetSetDocumentUriCallCount();

        mPdfCoordinator.onDownloadComplete(TEST_CONTENT_URI, PDF_TITLE);
        ShadowLooper.idleMainLooper();

        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertEquals(
                "The document URI is unchanged, so it should not be set again",
                0,
                shadowFragment.getSetDocumentUriCallCount());
        assertEquals(
                "No viewport change will follow, so the container must be revealed directly",
                View.VISIBLE,
                fragmentContainer.getVisibility());
        // The metadata cleared by onUrlChanged() is recorded again for fragment restoration.
        assertEquals(TEST_CONTENT_URI, mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertEquals(TEST_CONTENT_URI, mPdfCoordinator.mChromePdfViewerFragment.getLoadedUrl());
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnUrlChanged_DifferentUrl_UpdatesToolbarTitleOnNextLoad() throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator();
        mPdfCoordinator.onDocumentLoaded(/* pageCount= */ 3);
        TextView toolbarTitle = mPdfCoordinator.getView().findViewById(R.id.pdf_title);
        TextView pageCount = mPdfCoordinator.getView().findViewById(R.id.page_count);
        assertEquals(PDF_TITLE, toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());

        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();
        assertEquals("", toolbarTitle.getText().toString());

        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        ChromeFileProvider.setGeneratedUriForTesting(Uri.parse("content://test/victim.pdf"));
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        ShadowLooper.idleMainLooper();

        assertEquals("victim.pdf", toolbarTitle.getText().toString());
        assertEquals("3", pageCount.getText().toString());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnUrlChanged_DifferentUrl_CollidingUriDoesNotRevealPreviousDocument()
            throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator();
        Uri initialUri = mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri();
        assertNotNull(initialUri);
        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);

        // Navigate to a different PDF whose generated URI matches the still-retained URI of PDF A.
        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();
        // Mimic real PdfViewerFragment retaining the previous documentUri across
        // setDocumentUri(null) and force the exact same URI string so
        // mUri.equals(getDocumentUri()).
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(initialUri);
        mPdfCoordinator.onDownloadComplete(initialUri.toString(), "victim.pdf");
        ShadowLooper.idleMainLooper();

        assertEquals(
                "Equal URI for a different PDF URL must not reveal the previously rendered"
                        + " document",
                View.INVISIBLE,
                fragmentContainer.getVisibility());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnDocumentLoadFailed_IgnoresStaleGenerationAndRevealsCurrentDocument()
            throws Exception {
        PdfCoordinator.skipLoadPdfForTesting(false);
        createPdfCoordinator();
        View fragmentContainer =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);

        mPdfCoordinator.onUrlChanged(
                "chrome-native://pdf/link?url=https%3A%2F%2Fvictim.example%2Fdoc.pdf");
        mPdfCoordinator.resetLoadState();
        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());

        // A load failure for the superseded document must not reveal the hidden container.
        mPdfCoordinator.onDocumentLoadFailed();
        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());

        // Once the new document is loaded into the fragment, a failure for it reveals the error UI.
        File nextFile = File.createTempFile("victim_pdf", ".pdf");
        nextFile.deleteOnExit();
        ChromeFileProvider.setGeneratedUriForTesting(Uri.parse("content://test/victim.pdf"));
        mPdfCoordinator.onDownloadComplete(nextFile.getAbsolutePath(), "victim.pdf");
        ShadowLooper.idleMainLooper();
        assertEquals(View.INVISIBLE, fragmentContainer.getVisibility());

        mPdfCoordinator.onDocumentLoadFailed();
        assertEquals(View.VISIBLE, fragmentContainer.getVisibility());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testLoadedUrl_SetOnlyAfterLoaded() {
        createPdfCoordinator(null);
        assertNull(mPdfCoordinator.getLoadedUrlForTesting());

        String newUrl = "https://www.example.com/new.pdf";
        mPdfCoordinator.onUrlChanged(newUrl);
        assertNull(mPdfCoordinator.getLoadedUrlForTesting());

        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        assertEquals(newUrl, mPdfCoordinator.getLoadedUrlForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testLoadedUrl_SetInConstructorWhenFilePathProvided() {
        createPdfCoordinator(mFilePath);
        assertEquals(PDF_URL, mPdfCoordinator.getLoadedUrlForTesting());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testLoadedUrl_FragmentRestored_DownloadInProgress_NotSetUntilDownloadComplete() {
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(mFilePath);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(3);
        shadowPdfView.mPdfDocument = mockDocument;
        existingFragment.onPdfViewCreated(pdfView);

        String newUrl = "https://www.example.com/new.pdf";
        createPdfCoordinator(null, newUrl);
        // Even though mPdfFilePath is non-null from the restored fragment, filepath is null
        // because the new web PDF is still downloading. mLoadedUrl should not be set yet.
        assertNull(mPdfCoordinator.getLoadedUrlForTesting());

        String newFilePath = "/data/user/10/com.google.android.apps.chrome/cache/pdfs/new_fw4.pdf";
        String newFileName = "new_fw4.pdf";
        mPdfCoordinator.onDownloadComplete(newFilePath, newFileName);
        assertEquals(newUrl, mPdfCoordinator.getLoadedUrlForTesting());
        assertTrue("Restored local file should not be deleted", new File(mFilePath).exists());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFragmentRestored_PreservesSavedFallbackFilePathOverDerivedContentUrl()
            throws Exception {
        File fallbackFile = File.createTempFile("fallback", ".pdf");
        fallbackFile.deleteOnExit();
        String fallbackFilePath = fallbackFile.getAbsolutePath();
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(fallbackFilePath);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(3);
        shadowPdfView.mPdfDocument = mockDocument;
        existingFragment.onPdfViewCreated(pdfView);

        // Simulate Activity recreation for a local content:// PDF where PdfPage derives
        // TEST_CONTENT_URI as filepath while the restored fragment holds the fallback annotated
        // file path.
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        assertEquals(fallbackFilePath, mPdfCoordinator.getFilepath());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    @Config(shadows = {ShadowEditablePdfViewerFragment.class, ShadowPdfView.class})
    public void testFragmentRestored_DeletedFallbackFilePath_FallsBackToDerivedContentUrl() {
        String missingFallbackPath =
                new File(mActivity.getCacheDir(), "missing_fallback.pdf").getAbsolutePath();
        TestChromePdfViewerFragment existingFragment = new TestChromePdfViewerFragment();
        existingFragment.setFilePath(missingFallbackPath);
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(existingFragment, String.valueOf(TAB_ID))
                .commitNow();
        PdfView pdfView = new PdfView(mActivity);
        ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
        PdfDocument mockDocument = Mockito.mock(PdfDocument.class);
        when(mockDocument.getPageCount()).thenReturn(3);
        shadowPdfView.mPdfDocument = mockDocument;
        existingFragment.onPdfViewCreated(pdfView);

        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        assertEquals(TEST_CONTENT_URI, mPdfCoordinator.getFilepath());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testHasPendingLoad_ResetAndFailureTransitionsToFalse() {
        PdfCoordinator coordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);
        assertFalse(coordinator.isPdfLoaded());
        assertTrue(coordinator.hasPendingLoad());

        coordinator.resetLoadState();
        assertFalse(coordinator.hasPendingLoad());

        coordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        assertTrue(coordinator.hasPendingLoad());

        coordinator.onDocumentLoadFailed();
        assertFalse(coordinator.hasPendingLoad());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnDownloadComplete_WhenLoaded_ReloadsWithContentUri() {
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());

        String newFilePath = "/data/user/10/com.google.android.apps.chrome/cache/pdfs/new_fw4.pdf";
        String newFileName = "new_fw4.pdf";
        mPdfCoordinator.onDownloadComplete(newFilePath, newFileName);

        assertEquals(newFilePath, mPdfCoordinator.getFilepath());
        Uri expectedUri =
                PdfUtils.getContentUri(newFilePath, newFileName, String.valueOf(TAB_ID), false);
        assertEquals(expectedUri, mPdfCoordinator.getUri());
        assertFalse("Old transient file should be deleted on reload", new File(mFilePath).exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnDownloadFailed_HidesProgressBarAndShowsToast() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadFailed();

        assertEquals(
                View.GONE,
                mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_download_failed), R.id.toast_text));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testLoadPdf_WhenUriIsNull_HidesProgressBarAndDoesNotShowDownloadFailedToast() {
        ChromeFileProvider.setGeneratedUriForTesting(null);
        ShadowToast.reset();

        createPdfCoordinator();

        assertEquals(
                View.GONE,
                mPdfCoordinator.getView().findViewById(R.id.progress_bar).getVisibility());
        View container =
                mPdfCoordinator.getView().findViewById(mPdfCoordinator.mFragmentContainerViewId);
        assertEquals(View.VISIBLE, container.getVisibility());
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testOnDownloadComplete_WhenLoaded_FragmentReuseEnabled_ReusesFragment() {
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());
        PdfCoordinator.ChromePdfViewerFragment fragmentBefore =
                mPdfCoordinator.mChromePdfViewerFragment;

        String newFilePath = "/data/user/10/com.google.android.apps.chrome/cache/pdfs/new_fw4.pdf";
        String newFileName = "new_fw4.pdf";
        mPdfCoordinator.onDownloadComplete(newFilePath, newFileName);

        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertSame(
                "Fragment should be reused when fragment reuse is enabled",
                fragmentBefore,
                mPdfCoordinator.mChromePdfViewerFragment);
        assertEquals(newFilePath, mPdfCoordinator.getFilepath());
        Uri expectedUri =
                PdfUtils.getContentUri(newFilePath, newFileName, String.valueOf(TAB_ID), false);
        assertEquals(expectedUri, mPdfCoordinator.getUri());
        assertFalse("Old transient file should be deleted on reload", new File(mFilePath).exists());
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void
            testOnDownloadComplete_WhenLoaded_FragmentReuseEnabled_Incognito_CleansUpContentUri()
                    throws IOException {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertTrue(mPdfCoordinator.isIncognito());

        Uri oldUri = mPdfCoordinator.getUri();
        assertNotNull(oldUri);
        String oldStreamId = oldUri.getLastPathSegment();
        assertNotNull(oldStreamId);
        assertTrue(PdfContentProvider.hasStreamForTesting(oldStreamId));

        File newTempFile = File.createTempFile("new_fw4", ".pdf");
        newTempFile.deleteOnExit();
        String newFilePath = newTempFile.getPath();
        String newFileName = "new_fw4.pdf";
        try {
            mPdfCoordinator.onDownloadComplete(newFilePath, newFileName);

            assertTrue(mPdfCoordinator.isPdfLoaded());
            assertEquals(newFilePath, mPdfCoordinator.getFilepath());
            assertFalse(
                    "Old content URI stream should be removed on reload in incognito",
                    PdfContentProvider.hasStreamForTesting(oldStreamId));
            assertFalse(
                    "Old transient file should be deleted on reload in incognito",
                    new File(mFilePath).exists());
        } finally {
            newTempFile.delete();
        }
    }

    @Test
    @EnableFeatures({ChromeFeatureList.INLINE_PDF_V2, ChromeFeatureList.PDF_REUSE_FRAGMENT})
    public void testOnDownloadComplete_WhenLocalFile_DoesNotDeleteOldFile() {
        createPdfCoordinator(mFilePath, TEST_CONTENT_URI);
        assertTrue(mPdfCoordinator.isPdfLoaded());

        String newFilePath = "/data/user/10/com.google.android.apps.chrome/cache/pdfs/new_fw4.pdf";
        String newFileName = "new_fw4.pdf";
        mPdfCoordinator.onDownloadComplete(newFilePath, newFileName);

        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertEquals(newFilePath, mPdfCoordinator.getFilepath());
        assertTrue(
                "Local/content file should not be deleted on reload", new File(mFilePath).exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testLoadPdfFile_SameUri_SetsDocumentUri() {
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());
        Uri originalUri = mPdfCoordinator.getUri();

        mPdfCoordinator.resetLoadState();
        assertFalse(mPdfCoordinator.isPdfLoaded());

        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(mPdfCoordinator.getUri());
        assertTrue(mPdfCoordinator.isPdfLoaded());
        assertEquals(originalUri, mPdfCoordinator.getUri());
        assertEquals(originalUri, mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReloadWhenViewDetached() {
        createPdfCoordinator();
        assertTrue(mPdfCoordinator.isPdfLoaded());

        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.removeView(mPdfCoordinator.getView());
        assertNull(mPdfCoordinator.getView().getParent());

        mPdfCoordinator.reload();
        assertFalse(mPdfCoordinator.isPdfLoaded());

        contentView.addView(mPdfCoordinator.getView());
        ShadowLooper.idleMainLooper();
        assertTrue(mPdfCoordinator.isPdfLoaded());
    }

    public static class TestModalDialogActivity extends TestActivity
            implements ModalDialogManagerHolder {
        private ModalDialogManager mModalDialogManager;

        public void setModalDialogManager(ModalDialogManager manager) {
            mModalDialogManager = manager;
        }

        @Override
        public ModalDialogManager getModalDialogManager() {
            return mModalDialogManager;
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    @SuppressWarnings("unchecked")
    public void testShowDocumentProperties_AlertDialog() throws Exception {
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        FileWriter writer = new FileWriter(tempFile);
        writer.write("test pdf content");
        writer.close();

        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        tempFile.getAbsolutePath(),
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);
        mPdfView = new PdfView(mActivity);
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(mPdfView);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);

        // Run posted tasks (loadPdfFile) before showing properties
        ShadowLooper.idleMainLooper();

        mPdfCoordinator.showDocumentProperties();

        // Run background thread properties loader and then post to UI thread
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        ShadowLooper.idleMainLooper();

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Dialog should be shown", latestDialog);
        assertTrue("Dialog should be showing", latestDialog.isShowing());

        TextView fileNameValue = latestDialog.findViewById(R.id.file_name_value);
        TextView fileSizeValue = latestDialog.findViewById(R.id.file_size_value);
        TextView pageCountValue = latestDialog.findViewById(R.id.page_count_value);
        TextView pageSizeValue = latestDialog.findViewById(R.id.page_size_value);
        TextView fastWebViewValue = latestDialog.findViewById(R.id.fast_web_view_value);

        assertNotNull(fileNameValue);
        assertNotNull(fileSizeValue);
        assertNotNull(pageCountValue);
        assertNotNull(pageSizeValue);
        assertNotNull(fastWebViewValue);

        assertEquals(tempFile.getName(), fileNameValue.getText().toString());
        assertEquals("5", pageCountValue.getText().toString());
        assertEquals("16 B", fileSizeValue.getText().toString());
        assertEquals("2.78 × 5.56 in (71 × 141 mm)", pageSizeValue.getText().toString());
        assertEquals("Yes", fastWebViewValue.getText().toString());

        mPdfCoordinator.destroy();
        assertFalse("Dialog should be dismissed on destroy", latestDialog.isShowing());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testShowDocumentProperties_ModalDialog() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            File tempFile = File.createTempFile("test_pdf", ".pdf");
            tempFile.deleteOnExit();
            FileWriter writer = new FileWriter(tempFile);
            writer.write("test pdf content");
            writer.close();

            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            tempFile.getAbsolutePath(),
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowPdfView shadowPdfView = Shadow.extract(pdfView);
            setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200);

            // Run posted tasks (loadPdfFile) before showing properties
            ShadowLooper.idleMainLooper();

            pdfCoordinator.showDocumentProperties();

            // Run background thread properties loader and then post to UI thread
            ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
            ShadowLooper.idleMainLooper();

            PropertyModel dialogModel = fakeModalDialogManager.getShownDialogModel();
            assertNotNull("Modal dialog should be shown", dialogModel);
            assertEquals(
                    customActivity.getString(R.string.pdf_document_properties),
                    dialogModel.get(ModalDialogProperties.TITLE));

            View dialogCustomView = dialogModel.get(ModalDialogProperties.CUSTOM_VIEW);
            assertNotNull(dialogCustomView);

            TextView fileNameValue = dialogCustomView.findViewById(R.id.file_name_value);
            TextView fileSizeValue = dialogCustomView.findViewById(R.id.file_size_value);
            TextView pageCountValue = dialogCustomView.findViewById(R.id.page_count_value);
            TextView pageSizeValue = dialogCustomView.findViewById(R.id.page_size_value);
            TextView fastWebViewValue = dialogCustomView.findViewById(R.id.fast_web_view_value);

            assertNotNull(fileNameValue);
            assertNotNull(fileSizeValue);
            assertNotNull(pageCountValue);
            assertNotNull(pageSizeValue);
            assertNotNull(fastWebViewValue);

            assertEquals(tempFile.getName(), fileNameValue.getText().toString());
            assertEquals("5", pageCountValue.getText().toString());
            assertEquals("16 B", fileSizeValue.getText().toString());
            assertEquals("2.78 × 5.56 in (71 × 141 mm)", pageSizeValue.getText().toString());
            assertEquals("Yes", fastWebViewValue.getText().toString());
        }
    }

    private AlertDialog showDocumentPropertiesWithLinearizationStatus(
            IntSupplier linearizationStatusSupplier) throws Exception {
        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        try (FileWriter writer = new FileWriter(tempFile)) {
            writer.write("test pdf content");
        }

        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        tempFile.getAbsolutePath(),
                        PDF_TITLE,
                        mTab,
                        PDF_URL,
                        mPdfFragmentViewTracker);
        mPdfView = new PdfView(mActivity);
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(mPdfView);
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfCoordinator.getView());
        ShadowPdfView shadowPdfView = Shadow.extract(mPdfView);
        setupMockPdfDocumentForPageInfo(shadowPdfView, 400, 200, linearizationStatusSupplier);

        ShadowLooper.idleMainLooper();
        mPdfCoordinator.showDocumentProperties();
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();
        ShadowLooper.idleMainLooper();

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Dialog should be shown", latestDialog);
        assertTrue("Dialog should be showing", latestDialog.isShowing());
        return latestDialog;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testShowDocumentProperties_FastWebViewNotLinearized() throws Exception {
        AlertDialog dialog =
                showDocumentPropertiesWithLinearizationStatus(
                        () -> PdfDocument.LINEARIZATION_STATUS_NOT_LINEARIZED);
        TextView fastWebViewValue = dialog.findViewById(R.id.fast_web_view_value);
        assertNotNull(fastWebViewValue);
        assertEquals("No", fastWebViewValue.getText().toString());
        mPdfCoordinator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testShowDocumentProperties_FastWebViewUnknown() throws Exception {
        AlertDialog dialog =
                showDocumentPropertiesWithLinearizationStatus(
                        () -> PdfDocument.LINEARIZATION_STATUS_UNKNOWN);
        TextView fastWebViewValue = dialog.findViewById(R.id.fast_web_view_value);
        assertNotNull(fastWebViewValue);
        assertEquals("Unknown", fastWebViewValue.getText().toString());
        mPdfCoordinator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testShowDocumentProperties_FastWebViewUnsupportedOperationException()
            throws Exception {
        AlertDialog dialog =
                showDocumentPropertiesWithLinearizationStatus(
                        () -> {
                            throw new UnsupportedOperationException("Unsupported");
                        });
        TextView pageCountValue = dialog.findViewById(R.id.page_count_value);
        TextView fastWebViewValue = dialog.findViewById(R.id.fast_web_view_value);
        assertNotNull(pageCountValue);
        assertNotNull(fastWebViewValue);
        assertEquals("5", pageCountValue.getText().toString());
        assertEquals("Unknown", fastWebViewValue.getText().toString());
        mPdfCoordinator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowPdfView.class})
    public void testShowDocumentProperties_FastWebViewDocumentClosedException() throws Exception {
        AlertDialog dialog =
                showDocumentPropertiesWithLinearizationStatus(
                        () -> {
                            throw new PdfDocument.DocumentClosedException();
                        });
        TextView pageCountValue = dialog.findViewById(R.id.page_count_value);
        TextView fastWebViewValue = dialog.findViewById(R.id.fast_web_view_value);
        assertNotNull(pageCountValue);
        assertNotNull(fastWebViewValue);
        assertEquals("5", pageCountValue.getText().toString());
        assertEquals("Unknown", fastWebViewValue.getText().toString());
        mPdfCoordinator.destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testEnterEditMode() {
        createPdfCoordinator();
        attachPdfFragment();
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);

        mPdfCoordinator.enterEditMode();

        assertTrue(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());

        mPdfCoordinator.mChromePdfViewerFragment.onEnterEditMode();
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.EditFab"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testEnterEditMode_DetachedFragment_NoOp() {
        createPdfCoordinator();
        // Fragment is not attached to FragmentManager (isAdded() == false).
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);

        mPdfCoordinator.enterEditMode();

        assertFalse(mPdfCoordinator.mChromePdfViewerFragment.isEditModeFromToolbar());
        assertNull(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testEnterExitEditMode_EditDisabled() {
        PdfUtils.setInlinePdfV2EditEnabledForTesting(false);
        createPdfCoordinator();
        attachPdfFragment();
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.enterEditMode();
        assertNull(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());

        mPdfCoordinator.exitEditMode();
        assertNull(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testExitEditMode_NoUnsavedChanges() {
        createPdfCoordinator();
        attachPdfFragment();
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(false);

        mPdfCoordinator.exitEditMode();

        assertFalse(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testExitEditMode_DetachedFragment_NoOp() {
        createPdfCoordinator();
        // Fragment is not attached to FragmentManager (isAdded() == false).
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(false);

        mPdfCoordinator.exitEditMode();

        assertNull(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());

        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.exitEditMode();

        assertNull(shadowFragment.getEditModeEnabled());
        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsFailed_DetachedFragment_DoesNotDisableEditMode() {
        createPdfCoordinator();
        // Fragment is not attached to FragmentManager (isAdded() == false).
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);

        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsFailed(new RuntimeException("error"));

        assertNull(shadowFragment.getEditModeEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_DetachedFragment_DoesNotDisableEditMode() {
        createPdfCoordinator();
        // Fragment is not attached to FragmentManager (getContext() == null, isAdded() == false).
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();

        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        assertTrue(fakeHandle.mClosed);
        assertNull(shadowFragment.getEditModeEnabled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_DetachedFragment_ResetsPendingSaveState() throws Exception {
        createPdfCoordinator();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        int inFlightGeneration = mPdfCoordinator.getSaveGeneration();

        // Detach fragment so getContext() == null while the save generation is still current.
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .remove(mPdfCoordinator.mChromePdfViewerFragment)
                .commitNow();
        assertNull(mPdfCoordinator.mChromePdfViewerFragment.getContext());
        assertFalse(mPdfCoordinator.mChromePdfViewerFragment.isAdded());

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        assertTrue(fakeHandle.mClosed);
        assertNull(shadowFragment.getEditModeEnabled());
        assertNotEquals(inFlightGeneration, mPdfCoordinator.getSaveGeneration());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));

        // mIsSaveInProgress was cleared, so onStartingPrint() does not queue behind a stuck save.
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertFalse(mPdfCoordinator.onStartingPrint(secondOnReady));
        verify(firstOnReady, never()).run();
        verify(secondOnReady, never()).run();

        // Verify mPostSaveAction and mPendingPrintRunnable were also cleared.
        File tempFile = File.createTempFile("test_detached_save_reset", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(firstOnReady, never()).run();
        verify(secondOnReady, never()).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFinishExitingEditMode_DetachedBeforeAsyncCompletion_DoesNotDisableEditMode()
            throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        createPdfCoordinator();

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_WRITE_ONLY);
        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
        assertNotNull(fakeHandle.mContinuation);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .remove(mPdfCoordinator.mChromePdfViewerFragment)
                .commitNow();
        assertFalse(mPdfCoordinator.mChromePdfViewerFragment.isAdded());

        fakeHandle.mContinuation.resumeWith(Unit.INSTANCE);
        ShadowLooper.idleMainLooper();

        assertTrue(fakeHandle.mClosed);
        assertNull(shadowFragment.getEditModeEnabled());
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testToolbarActions_NullFragment_NoOp() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment = null;

        mPdfCoordinator.navigateToPage(0);
        mPdfCoordinator.changeZoomLevel(1.5f);
        assertFalse(mPdfCoordinator.changeZoomLevel(/* decrease= */ false));
        assertFalse(mPdfCoordinator.resetZoomLevel());
        mPdfCoordinator.toggleFitToPage(/* fitToPage= */ true, 0);
        mPdfCoordinator.toggleTwoPagesPerRow(/* twoPagesPerRowEnabled= */ true, 1.5f, 0);
        mPdfCoordinator.enterEditMode();
        mPdfCoordinator.exitEditMode();
        assertFalse(mPdfCoordinator.findInPage());
        assertFalse(mPdfCoordinator.findNext(/* forward= */ true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testExitEditMode_WithUnsavedChanges_Flow() throws Exception {
        // Use a content URI to test the save flow
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        createPdfCoordinator();

        // Manually attach the fragment because loadPdfInternal skips it in tests due to
        // sSkipLoadPdfForTesting.
        // This is now safe because setupTouchListeners is shadowed to do nothing.
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_WRITE_ONLY);

        // Register TestContentProvider
        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        mPdfCoordinator.exitEditMode();

        assertTrue(shadowFragment.wasApplyDraftEditsCalled());
        assertEquals(null, shadowFragment.getEditModeEnabled());

        // Simulate success callback with fake
        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        assertTrue(fakeHandle.mWriteToCalled);
        assertNotNull(fakeHandle.mContinuation);

        // Resume continuation to finish write
        fakeHandle.mContinuation.resumeWith(Unit.INSTANCE);

        // Run posted tasks on UI thread (finishExitingEditMode is posted)
        ShadowLooper.idleMainLooper();

        // Now it should be disabled
        assertFalse(shadowFragment.getEditModeEnabled());
        assertTrue(fakeHandle.mClosed);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testExitEditMode_WithUnsavedChanges_AsyncFailureFlow() throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        createPdfCoordinator();

        // Manually attach the fragment because loadPdfInternal skips it in tests due to
        // sSkipLoadPdfForTesting.
        // This is now safe because setupTouchListeners is shadowed to do nothing.
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_WRITE_ONLY);

        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        mPdfCoordinator.exitEditMode();

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        // Resume continuation with failure
        Object failure = new IOException("Test exception");
        fakeHandle.mContinuation.resumeWith(failure);

        ShadowLooper.idleMainLooper();

        // It should still disable edit mode, close handles, and show a failure toast
        assertFalse(shadowFragment.getEditModeEnabled());
        assertTrue(fakeHandle.mClosed);
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testExitEditMode_WithUnsavedChanges_SyncSuccessFlow() throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        createPdfCoordinator();

        // Manually attach the fragment because loadPdfInternal skips it in tests due to
        // sSkipLoadPdfForTesting.
        // This is now safe because setupTouchListeners is shadowed to do nothing.
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_WRITE_ONLY);

        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        mPdfCoordinator.exitEditMode();

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        // Make it return Unit.INSTANCE to simulate sync completion
        fakeHandle.mResult = Unit.INSTANCE;

        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        // Run posted tasks (finishExitingEditMode is posted)
        ShadowLooper.idleMainLooper();

        // For sync completion, it should finish immediately
        assertFalse(shadowFragment.getEditModeEnabled());
        assertTrue(fakeHandle.mClosed);
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_NoUnsavedChanges() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(false).when(spyFragment).hasUnsavedChanges();

        mPdfCoordinator.reload();

        assertNotSame(originalFragment, mPdfCoordinator.mChromePdfViewerFragment);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_WithUnsavedChanges_Dismiss() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(TEST_CONTENT_URI));
            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            pdfCoordinator.reload();

            // Dialog should be shown
            PropertyModel dialogModel = fakeModalDialogManager.getShownDialogModel();
            assertNotNull("Modal dialog should be shown", dialogModel);
            assertEquals(
                    customActivity.getString(R.string.pdf_unsaved_changes_dialog_reload_title),
                    dialogModel.get(ModalDialogProperties.TITLE));
            assertEquals(
                    customActivity.getString(R.string.pdf_unsaved_changes_dialog_message),
                    dialogModel.get(ModalDialogProperties.MESSAGE_PARAGRAPH_1));

            // Click Cancel (Negative button)
            fakeModalDialogManager.clickNegativeButton();

            // Verify dialog is dismissed and reload did NOT happen
            assertNull(fakeModalDialogManager.getShownDialogModel());
            assertSame(spyFragment, pdfCoordinator.mChromePdfViewerFragment);
            assertFalse(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_WithUnsavedChanges_Confirm() throws Exception {
        try (var controller = Robolectric.buildActivity(TestModalDialogActivity.class)) {
            TestModalDialogActivity customActivity = controller.get();
            customActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
            controller.setup();
            FakeModalDialogManager fakeModalDialogManager =
                    new FakeModalDialogManager(ModalDialogType.TAB);
            customActivity.setModalDialogManager(fakeModalDialogManager);

            ChromeFileProvider.setGeneratedUriForTesting(Uri.parse(TEST_CONTENT_URI));
            PdfCoordinator pdfCoordinator =
                    new PdfCoordinator(
                            mNativePageHost,
                            mProfile,
                            customActivity,
                            mFilePath,
                            PDF_TITLE,
                            mTab,
                            PDF_URL,
                            mPdfFragmentViewTracker);
            PdfView pdfView = new PdfView(customActivity);
            pdfView.layout(0, 0, 500, PDF_CONTENT_HEIGHT);
            pdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(pdfView);
            ViewGroup contentView = customActivity.findViewById(android.R.id.content);
            contentView.addView(pdfCoordinator.getView());
            ShadowLooper.idleMainLooper();

            PdfCoordinator.ChromePdfViewerFragment originalFragment =
                    pdfCoordinator.mChromePdfViewerFragment;
            PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
            pdfCoordinator.mChromePdfViewerFragment = spyFragment;
            doReturn(true).when(spyFragment).isAdded();
            doReturn(true).when(spyFragment).hasUnsavedChanges();

            pdfCoordinator.reload();

            // Dialog should be shown
            PropertyModel dialogModel = fakeModalDialogManager.getShownDialogModel();
            assertNotNull("Modal dialog should be shown", dialogModel);

            // Click Reload (Positive button)
            fakeModalDialogManager.clickPositiveButton();

            // Verify dialog is dismissed and reload DID happen (fragment changed)
            assertNull(fakeModalDialogManager.getShownDialogModel());
            assertNotSame(spyFragment, pdfCoordinator.mChromePdfViewerFragment);
            assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_WithUnsavedChanges_AlertDialog_Confirm() {
        createPdfCoordinator();
        AtomicBoolean confirmed = new AtomicBoolean(false);
        mPdfCoordinator.showReloadConfirmationDialog(() -> confirmed.set(true));

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Dialog should be shown", latestDialog);
        assertTrue("Dialog should be showing", latestDialog.isShowing());

        latestDialog.getButton(DialogInterface.BUTTON_POSITIVE).performClick();
        ShadowLooper.idleMainLooper();

        assertTrue(confirmed.get());
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
        assertFalse(mPdfCoordinator.hasChanges());
        assertTrue(mPdfCoordinator.isPdfLoaded());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_WithUnsavedChanges_AlertDialog_Cancel() {
        createPdfCoordinator();
        AtomicBoolean confirmed = new AtomicBoolean(false);
        mPdfCoordinator.showReloadConfirmationDialog(() -> confirmed.set(true));

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Dialog should be shown", latestDialog);
        assertTrue("Dialog should be showing", latestDialog.isShowing());

        latestDialog.getButton(DialogInterface.BUTTON_NEGATIVE).performClick();
        ShadowLooper.idleMainLooper();

        assertFalse(confirmed.get());
        assertFalse(mUserActionTester.getActions().contains("Android.Pdf.DiscardAnnotations"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testSetEditMode_False_WithUnsavedChanges_RuntimeExceptionFlow() throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        createPdfCoordinator();

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_WRITE_ONLY);

        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        mPdfCoordinator.exitEditMode();

        FakePdfWriteHandle fakeHandle =
                new FakePdfWriteHandle() {
                    @Override
                    public Object writeTo(
                            ParcelFileDescriptor destination,
                            Continuation<? super Unit> continuation) {
                        super.writeTo(destination, continuation);
                        throw new RuntimeException("Test runtime exception during writeTo");
                    }
                };

        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        // Run posted tasks on UI thread (finishExitingEditMode is posted)
        ShadowLooper.idleMainLooper();

        // Even with RuntimeException, it should close handles, disable edit mode, and show toast
        assertTrue(fakeHandle.mClosed);
        assertFalse(shadowFragment.getEditModeEnabled());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));

        // Also check if destination pfd is closed.
        boolean pfdClosed = false;
        try {
            if (fakeHandle.mDestination != null) {
                fakeHandle.mDestination.getFd();
            }
        } catch (IllegalStateException e) {
            pfdClosed = true;
        }
        assertTrue("ParcelFileDescriptor should be closed", pfdClosed);
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDownload_WithUnsavedChanges_TriggersApplyDraftEdits() {
        createPdfCoordinator();

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.download();

        assertTrue(shadowFragment.wasApplyDraftEditsCalled());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testPrint_WithUnsavedChanges_DelegatesToNativePageHostWithoutFlushingEdits() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.print();

        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
        verify(mNativePageHost).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testPrint_WhileDownloadSaveInProgress_DelegatesWithoutOverwritingDownloadAction()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Toolbar print() delegates to host so PrintHelper pre-checks run before mutating save
        // state; if host rejects printing, the queued download remains intact.
        mPdfCoordinator.print();
        verify(mNativePageHost).print();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        File tempFile = File.createTempFile("test_download_not_overwritten_by_print", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(mNativePageHost).downloadLocalFile(any(), eq(PDF_TITLE));
        verify(mNativePageHost).print();
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_V2Disabled_ReturnsFalseWithoutFlushingEdits() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertFalse(mPdfCoordinator.onStartingPrint(onReady));

        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_WithUnsavedChanges_FlushesEditsBeforeRunningCallback()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));

        assertTrue(shadowFragment.wasApplyDraftEditsCalled());
        verify(firstOnReady, never()).run();
        verify(mNativePageHost, never()).print();

        // Repeated onStartingPrint() while save is in progress does not re-apply edits or print
        // early; the latest callback replaces the earlier one so printing triggers once.
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(firstOnReady, never()).run();
        verify(secondOnReady, never()).run();

        File tempFile = File.createTempFile("test_print_saved_pdf", ".pdf");
        tempFile.deleteOnExit();
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(firstOnReady, never()).run();
        verify(secondOnReady).run();
        verify(mNativePageHost, never()).print();
        assertFalse(mPdfCoordinator.onStartingPrint(Mockito.mock(Runnable.class)));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_WithUnsavedChanges_SaveFailed_ClearsPrintAfterSave()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        mPdfCoordinator.onPdfEditsSaveFailed(mPdfCoordinator.getSaveGeneration());

        // Retrying onStartingPrint() right after onPdfEditsSaveFailed() (before any
        // onPdfEditsSaved() call) must invoke applyDraftEdits() again, proving
        // onPdfEditsSaveFailed() cleared mIsSaveInProgress.
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());
        verify(firstOnReady, never()).run();
        verify(secondOnReady, never()).run();

        // Fail the retried save and verify a subsequent non-print save does not invoke callbacks.
        mPdfCoordinator.onPdfEditsSaveFailed(mPdfCoordinator.getSaveGeneration());

        File tempFile = File.createTempFile("test_print_saved_after_fail", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(firstOnReady, never()).run();
        verify(secondOnReady, never()).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_WithUnsavedChanges_DiscardChanges_ClearsPrintAfterSave()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        int saveGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(false);
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.onStartingPrint(onReady));

        File tempFile = File.createTempFile("test_print_saved_after_discard", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(tempFile, /* pfd= */ null, saveGeneration, () -> {});
        ShadowLooper.idleMainLooper();
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(tempFile.exists());

        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();

        assertFalse(mPdfCoordinator.onStartingPrint(onReady));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_WithUnsavedChanges_PerformReload_ClearsPrintAfterSave()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        shadowFragment.setHasUnsavedChanges(false);
        int saveGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.reload();
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.onStartingPrint(onReady));

        File tempFile = File.createTempFile("test_print_saved_after_reload", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(tempFile, /* pfd= */ null, saveGeneration, () -> {});
        ShadowLooper.idleMainLooper();
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(tempFile.exists());

        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();

        assertFalse(mPdfCoordinator.onStartingPrint(onReady));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testResetLoadState_ClearsPendingDownloadAndPrintAfterSave() throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        int saveGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.resetLoadState();
        shadowFragment.setHasUnsavedChanges(false);
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.onStartingPrint(onReady));

        File tempFile = File.createTempFile("test_saved_after_reset_load_state", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(tempFile, /* pfd= */ null, saveGeneration, () -> {});
        ShadowLooper.idleMainLooper();
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(tempFile.exists());

        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();

        assertFalse(mPdfCoordinator.onStartingPrint(onReady));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDestroy_ClearsPendingDownloadAndPrintAfterSave() throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable onReady = Mockito.mock(Runnable.class);
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        int saveGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.destroy();
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.onStartingPrint(onReady));

        File tempFile = File.createTempFile("test_saved_after_destroy", ".pdf");
        tempFile.deleteOnExit();
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, saveGeneration, () -> onDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertFalse(onDoneCalled.get());
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(tempFile.exists());
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDestroy_BeforeUiSaveCompletion_DropsPrintAndDeletesTempFile() throws Exception {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        int saveGeneration = mPdfCoordinator.getSaveGeneration();
        File tempFile = File.createTempFile("test_saved_destroy_before_ui", ".pdf");
        tempFile.deleteOnExit();
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        // Save generation is current here, so updatePdfAfterSave() posts the UI completion task...
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, saveGeneration, () -> onDoneCalled.set(true));
        // ...and destroy() runs before the UI task executes.
        mPdfCoordinator.destroy();
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.onStartingPrint(onReady));
        ShadowLooper.idleMainLooper();

        assertFalse(onDoneCalled.get());
        assertFalse(mPdfCoordinator.hasChanges());
        assertFalse(tempFile.exists());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testOnStartingPrint_BackgroundWriteFailure_PostsFailureToUiThreadAndClearsSaveState()
                    throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        ExecutorService backgroundExecutor = Executors.newSingleThreadExecutor();
        CountDownLatch backgroundTaskDone = new CountDownLatch(1);
        AtomicReference<Throwable> backgroundFailure = new AtomicReference<>();
        PostTask.setPrenativeThreadPoolExecutorForTesting(
                command ->
                        backgroundExecutor.execute(
                                () -> {
                                    try {
                                        command.run();
                                    } catch (Throwable t) {
                                        backgroundFailure.set(t);
                                    } finally {
                                        backgroundTaskDone.countDown();
                                    }
                                }));
        try {
            Runnable onReady = Mockito.mock(Runnable.class);
            assertTrue(mPdfCoordinator.onStartingPrint(onReady));
            assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
            shadowFragment.setEditModeEnabled(true);

            FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
            mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
            assertNotNull(fakeHandle.mContinuation);

            ShadowToast.reset();
            ToastManager.resetForTesting();
            fakeHandle.mContinuation.resumeWith(new IOException("write failed"));

            assertTrue(backgroundTaskDone.await(5, TimeUnit.SECONDS));
            assertNull(backgroundFailure.get());
            assertTrue(fakeHandle.mClosed);
            // Failure handling must be posted to the UI thread rather than run inline on the
            // background worker.
            assertNull(ShadowToast.getLatestToast());
            assertTrue(shadowFragment.isEditModeEnabled());

            ShadowLooper.idleMainLooper();

            assertFalse(shadowFragment.isEditModeEnabled());
            assertTrue(
                    ShadowToast.showedCustomToast(
                            mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));
            verify(onReady, never()).run();

            // Retrying onStartingPrint() right after the UI-posted failure callback must call
            // applyDraftEdits() a second time, proving mIsSaveInProgress was cleared.
            assertTrue(mPdfCoordinator.onStartingPrint(onReady));
            assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());
            verify(onReady, never()).run();
        } finally {
            PostTask.setPrenativeThreadPoolExecutorForTesting(Runnable::run);
            backgroundExecutor.shutdownNow();
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_BackgroundWriteFailure_InvalidatedBeforeUiTask_DropsFailure()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        ExecutorService backgroundExecutor = Executors.newSingleThreadExecutor();
        CountDownLatch backgroundTaskDone = new CountDownLatch(1);
        AtomicReference<Throwable> backgroundFailure = new AtomicReference<>();
        PostTask.setPrenativeThreadPoolExecutorForTesting(
                command ->
                        backgroundExecutor.execute(
                                () -> {
                                    try {
                                        command.run();
                                    } catch (Throwable t) {
                                        backgroundFailure.set(t);
                                    } finally {
                                        backgroundTaskDone.countDown();
                                    }
                                }));
        try {
            Runnable onReady = Mockito.mock(Runnable.class);
            assertTrue(mPdfCoordinator.onStartingPrint(onReady));
            assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
            shadowFragment.setEditModeEnabled(true);

            FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
            mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
            assertNotNull(fakeHandle.mContinuation);

            ShadowToast.reset();
            ToastManager.resetForTesting();
            fakeHandle.mContinuation.resumeWith(new IOException("write failed"));

            assertTrue(backgroundTaskDone.await(5, TimeUnit.SECONDS));
            assertNull(backgroundFailure.get());
            assertTrue(fakeHandle.mClosed);

            // Invalidate the save before the posted UI failure callback runs.
            mPdfCoordinator.discardChanges();
            shadowFragment.setHasUnsavedChanges(false);
            shadowFragment.getEditModeHistory().clear();

            ShadowLooper.idleMainLooper();

            assertNull(ShadowToast.getLatestToast());
            assertTrue(shadowFragment.getEditModeHistory().isEmpty());
            assertFalse(mPdfCoordinator.hasChanges());
            assertFalse(mPdfCoordinator.onStartingPrint(onReady));
            verify(onReady, never()).run();
        } finally {
            PostTask.setPrenativeThreadPoolExecutorForTesting(Runnable::run);
            backgroundExecutor.shutdownNow();
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_WhileExitEditModeSaveInProgress_DoesNotReapplyDraftEdits()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.exitEditMode();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(firstOnReady, never()).run();

        // Simulate async write still in progress after onApplyEditsSuccess() cleared draft edits.
        shadowFragment.setHasUnsavedChanges(false);
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(secondOnReady, never()).run();

        File tempFile = File.createTempFile("test_print_after_exit", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(firstOnReady, never()).run();
        verify(secondOnReady).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnStartingPrint_WhileDownloadSaveInProgress_DoesNotReapplyDraftEdits()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(onReady, never()).run();

        File tempFile = File.createTempFile("test_print_after_download", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(onReady).run();
        verify(mNativePageHost, never()).print();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDownloadAndExitEditMode_WhilePrintSaveInProgress_DoesNotReapplyDraftEdits()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        mPdfCoordinator.exitEditMode();
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(onReady, never()).run();

        File tempFile = File.createTempFile("test_save_reentrancy", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(mNativePageHost).downloadLocalFile(any(), eq(PDF_TITLE));
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDownload_WhileFirstSaveInProgressAfterDraftCleared_WaitsForSaveCompletion()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Simulate async write still in progress after onApplyEditsSuccess() cleared draft edits
        // (before onEditsApplied() has set mHasMadeAnyChanges = true).
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        verify(onReady, never()).run();

        File tempFile = File.createTempFile("test_download_first_save_window", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(any(), eq(PDF_TITLE));
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDownload_WhileSubsequentSaveInProgressAfterDraftCleared_WaitsForSaveCompletion()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditsApplied();

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Simulate async write still in progress after onApplyEditsSuccess() cleared draft edits
        // while mHasMadeAnyChanges is already true from an earlier save.
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        verify(onReady, never()).run();

        File tempFile = File.createTempFile("test_download_subsequent_save_window", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(any(), eq(PDF_TITLE));
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDownload_InEditModeWithoutChanges_CallsHostDownloadUrl() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditModeChanged(true);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(false);

        mPdfCoordinator.download();

        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
        verify(mNativePageHost).downloadUrl(PDF_DOWNLOAD_URL);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testDownload_WithUnsavedChanges_IncludeAnnotationsFalse_DoesNotApplyEdits() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.download(/* includeAnnotations= */ false);

        assertFalse(shadowFragment.wasApplyDraftEditsCalled());
        verify(mNativePageHost).downloadUrl(PDF_DOWNLOAD_URL);
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_IncludeAnnotationsFalse_CallsHostDownloadUrl() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download(/* includeAnnotations= */ false);

        verify(mNativePageHost).downloadUrl(PDF_DOWNLOAD_URL);
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_IncludeAnnotationsTrue_CallsDownloadLocalFile() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download(/* includeAnnotations= */ true);

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(TEST_CONTENT_URI, PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_StripsReloadQueryAndCallsDownloadLocalFile() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditsApplied();
        assertNotNull(mPdfCoordinator.getUri());
        assertNotNull(mPdfCoordinator.getUri().getQueryParameter("reload"));

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(TEST_CONTENT_URI, PDF_TITLE);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_Incognito_UsesPdfContentProviderUri() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();
        mPdfCoordinator.onEditsApplied();
        Uri expectedUri = mPdfCoordinator.getUri();
        assertNotNull(expectedUri);
        assertTrue(expectedUri.getAuthority().endsWith(".PdfContentProvider"));

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(expectedUri.toString(), PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_ThirdPartyContentUri_UsesOriginalUri() {
        String thirdPartyUri = "content://com.third-party.provider/my_doc.pdf?token=abc";
        createPdfCoordinator(thirdPartyUri, thirdPartyUri);
        assertEquals(Uri.parse(thirdPartyUri), mPdfCoordinator.getUri());
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(thirdPartyUri, PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_ThirdPartyContentUriWithReloadParam_UsesOriginalUri() {
        String thirdPartyUri = "content://com.third-party.provider/my_doc.pdf?token=abc&reload=1";
        createPdfCoordinator(thirdPartyUri, thirdPartyUri);
        assertEquals(Uri.parse(thirdPartyUri), mPdfCoordinator.getUri());
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(thirdPartyUri, PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_OpaqueUri_UsesOriginalUri() {
        String opaqueUri = "content:opaque_data";
        createPdfCoordinator(opaqueUri, opaqueUri);
        assertEquals(Uri.parse(opaqueUri), mPdfCoordinator.getUri());
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(opaqueUri, PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_NullUriRawPath_UsesFileUri() {
        ChromeFileProvider.setGeneratedUriForTesting(null);
        createPdfCoordinator(mFilePath, PDF_URL);
        assertNull(mPdfCoordinator.getUri());
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost)
                .downloadLocalFile(Uri.fromFile(new File(mFilePath)).toString(), PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoAnnotations_CallsHostDownload() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mPdfCoordinator.download();

        verify(mNativePageHost).downloadUrl(PDF_DOWNLOAD_URL);
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoChanges_LocalFilePdf_CallsDownloadLocalFile() {
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        TEST_CONTENT_URI,
                        mPdfFragmentViewTracker);
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        assertFalse(mPdfCoordinator.hasChanges());
        assertNull(mPdfCoordinator.getDownloadUrl());
        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost)
                .downloadLocalFile(Uri.fromFile(new File(mFilePath)).toString(), PDF_TITLE);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoChanges_ContentUriPdf_CallsDownloadLocalFile() {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);

        assertFalse(mPdfCoordinator.hasChanges());
        assertNull(mPdfCoordinator.getDownloadUrl());
        assertEquals(Uri.parse(TEST_CONTENT_URI), mPdfCoordinator.getUri());
        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(TEST_CONTENT_URI, PDF_TITLE);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoAnnotations_LocalPdf_CallsDownloadLocalFile() {
        createPdfCoordinator(mFilePath, TEST_CONTENT_URI);
        mPdfCoordinator.onEditsApplied();

        // Local PDFs are saved in place, so the on-device file is the only copy even when
        // annotations are excluded.
        assertNull(mPdfCoordinator.getDownloadUrl());
        mPdfCoordinator.download(/* includeAnnotations= */ false);

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost).downloadLocalFile(TEST_CONTENT_URI, PDF_TITLE);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoAnnotations_BlobPdf_CallsHostDownload() {
        String blobUrl = "blob:https://www.irs.gov/1234-5678";
        String encodedBlobPdfUrl = PdfUtils.encodePdfPageUrl(blobUrl);
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        encodedBlobPdfUrl,
                        mPdfFragmentViewTracker);
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mPdfCoordinator.download();

        verify(mNativePageHost).downloadUrl(blobUrl);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoAnnotations_DataPdf_CallsHostDownload() {
        String dataUrl = "data:application/pdf;base64,JVBERi0xLjc=";
        String encodedDataPdfUrl = PdfUtils.encodePdfPageUrl(dataUrl);
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        encodedDataPdfUrl,
                        mPdfFragmentViewTracker);
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mPdfCoordinator.download();

        verify(mNativePageHost).downloadUrl(dataUrl);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_NoAnnotations_DisallowedScheme_FallsBackToLocalFile() {
        String disallowedUrl = "javascript:alert(1)";
        String encodedUrl = PdfUtils.encodePdfPageUrl(disallowedUrl);
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        encodedUrl,
                        mPdfFragmentViewTracker);
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mPdfCoordinator.download();

        // Disallowed origin URLs are never passed to downloadUrl(); since mFilePath is populated,
        // the coordinator falls back to downloading the local file.
        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost)
                .downloadLocalFile(Uri.fromFile(new File(mFilePath)).toString(), PDF_TITLE);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_WithAnnotations_LocalPdf_CallsDownloadLocalFile() {
        mPdfCoordinator =
                new PdfCoordinator(
                        mNativePageHost,
                        mProfile,
                        mActivity,
                        mFilePath,
                        PDF_TITLE,
                        mTab,
                        TEST_CONTENT_URI,
                        mPdfFragmentViewTracker);
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditsApplied();

        assertNull(mPdfCoordinator.getDownloadUrl());
        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost)
                .downloadLocalFile(Uri.fromFile(new File(mFilePath)).toString(), PDF_TITLE);
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testGetDownloadUrl_ReturnsUrlForDownloadableSchemesAndNullForLocalPdf() {
        createPdfCoordinator();
        assertEquals(PDF_DOWNLOAD_URL, mPdfCoordinator.getDownloadUrl());

        mPdfCoordinator.onUrlChanged(TEST_CONTENT_URI);
        assertNull(mPdfCoordinator.getDownloadUrl());

        mPdfCoordinator.onUrlChanged(Uri.fromFile(new File(mFilePath)).toString());
        assertNull(mPdfCoordinator.getDownloadUrl());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_FeatureDisabled_CallsHostDownload() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mPdfCoordinator.onEditsApplied();

        mPdfCoordinator.download();

        verify(mNativePageHost).downloadUrl(PDF_DOWNLOAD_URL);
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDownload_FeatureDisabled_LocalPdf_IsNoOp() {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        assertNull(mPdfCoordinator.getDownloadUrl());

        mPdfCoordinator.download();

        verify(mNativePageHost, never()).downloadUrl(any());
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_TriggersDownloadIfDownloadAfterSave() throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.download();
        assertTrue(shadowFragment.wasApplyDraftEditsCalled());
        shadowFragment.setHasUnsavedChanges(false);

        File tempFile = File.createTempFile("test_saved_pdf", ".pdf");
        tempFile.deleteOnExit();
        java.util.concurrent.atomic.AtomicBoolean onDoneCalled =
                new java.util.concurrent.atomic.AtomicBoolean(false);

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> onDoneCalled.set(true));

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        verify(mNativePageHost).downloadLocalFile(TEST_CONTENT_URI, PDF_TITLE);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaveFailed_ResetsDownloadAfterSave() throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        mPdfCoordinator.download();
        assertTrue(shadowFragment.wasApplyDraftEditsCalled());

        ShadowToast.reset();
        ToastManager.resetForTesting();
        mPdfCoordinator.onPdfEditsSaveFailed(mPdfCoordinator.getSaveGeneration());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));

        // Subsequent save without download flag should not trigger download
        File tempFile = File.createTempFile("test_saved_pdf2", ".pdf");
        tempFile.deleteOnExit();
        ShadowToast.reset();
        ToastManager.resetForTesting();

        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaveFailed_DoesNotShowToastWhenDestroyedOrFinishing() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowToast.reset();
        ToastManager.resetForTesting();

        int saveGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.destroy();
        mPdfCoordinator.onPdfEditsSaveFailed(saveGeneration);
        assertNull(ShadowToast.getLatestToast());

        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        mActivity.finish();
        mPdfCoordinator.onPdfEditsSaveFailed(mPdfCoordinator.getSaveGeneration());
        assertNull(ShadowToast.getLatestToast());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsFailed_DisablesEditModeAndShowsToast() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setEditModeEnabled(true);
        ShadowToast.reset();
        ToastManager.resetForTesting();

        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsFailed(
                new RuntimeException("Test apply edits failed"));

        assertFalse(shadowFragment.getEditModeEnabled());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFindInPage_DocumentNotLoaded_ReturnsFalse() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = false;

        assertFalse(mPdfCoordinator.findInPage());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFindInPage_DetachedFragment_ReturnsFalse() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = true;
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);

        assertFalse(mPdfCoordinator.findInPage());
        assertFalse(shadowFragment.isTextSearchActive());
        assertFalse(mPdfCoordinator.findNext(/* forward= */ true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFindInPage_ViewDestroyed_ReturnsFalse() {
        createPdfCoordinator();
        attachPdfFragment();
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = true;
        mPdfCoordinator.mChromePdfViewerFragment.setPdfViewForTesting(null);
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);

        assertFalse(mPdfCoordinator.findInPage());
        assertFalse(shadowFragment.isTextSearchActive());
        assertFalse(mPdfCoordinator.findNext(/* forward= */ true));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFindInPage_NotInEditMode_ActivatesTextSearch() {
        createPdfCoordinator();
        attachPdfFragment();
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = true;
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);

        HistogramWatcher histogramExpectation =
                HistogramWatcher.newSingleRecordWatcher("Android.Pdf.FindInPageCounts", 0);

        assertTrue(mPdfCoordinator.findInPage());
        assertTrue(shadowFragment.isTextSearchActive());
        histogramExpectation.assertExpected();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testFindInPage_InEditModeNoUnsavedChanges_ExitsEditModeAndActivatesTextSearch() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = true;
        mPdfCoordinator.onEditModeChanged(true);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(false);

        assertTrue(mPdfCoordinator.findInPage());
        assertFalse(shadowFragment.isEditModeEnabled());
        assertTrue(shadowFragment.isTextSearchActive());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testFindInPage_InEditModeWithUnsavedChanges_ShowsToastAndDoesNotActivateTextSearch() {
        createPdfCoordinator();
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = true;
        mPdfCoordinator.onEditModeChanged(true);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);
        ShadowToast.reset();
        ToastManager.resetForTesting();

        assertFalse(mPdfCoordinator.findInPage());
        assertFalse(shadowFragment.isTextSearchActive());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_find_in_page_disabled_unsaved_changes),
                        R.id.toast_text));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testFindNext() {
        createPdfCoordinator();
        attachPdfFragment();
        ViewGroup contentView = mActivity.findViewById(android.R.id.content);
        contentView.addView(mPdfView);
        PdfSearchView searchView = new PdfSearchView(mActivity);
        contentView.addView(searchView);

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.mPdfSearchView = searchView;

        // Document not loaded: returns false.
        assertFalse(mPdfCoordinator.findNext(/* forward= */ true));

        // Search inactive or edit mode active: delegates to findInPage().
        mPdfCoordinator.mChromePdfViewerFragment.mIsLoadDocumentSuccess = true;
        assertTrue(mPdfCoordinator.findNext(/* forward= */ true));
        assertTrue(shadowFragment.isTextSearchActive());

        mPdfCoordinator.onEditModeChanged(true);
        assertTrue(mPdfCoordinator.findNext(/* forward= */ true));
        assertFalse(shadowFragment.isEditModeEnabled());
        mPdfCoordinator.onEditModeChanged(false);

        int[] clicks = new int[2];
        var queryBox = searchView.getSearchQueryBox();
        searchView.getFindNextButton().setOnClickListener(v -> clicks[0]++);
        searchView.getFindPrevButton().setOnClickListener(v -> clicks[1]++);

        // Search active with empty query: focuses query input without clicking buttons.
        mPdfView.requestFocus();
        assertTrue(mPdfCoordinator.findNext(/* forward= */ true));
        assertTrue(queryBox.hasFocus());
        assertEquals(0, clicks[0]);

        // Non-empty query with disabled buttons (0 matches): handled without clicking.
        queryBox.setText("tax");
        searchView.getFindNextButton().setEnabled(false);
        assertTrue(mPdfCoordinator.findNext(/* forward= */ true));
        assertEquals(0, clicks[0]);

        // Enabled buttons: moves focus to PdfView and steps forward/backward.
        searchView.getFindNextButton().setEnabled(true);
        searchView.getFindPrevButton().setEnabled(true);
        assertTrue(mPdfCoordinator.findNext(/* forward= */ true));
        assertEquals(1, clicks[0]);
        assertTrue(mPdfView.hasFocus());

        assertTrue(mPdfCoordinator.findNext(/* forward= */ false));
        assertEquals(1, clicks[1]);
    }

    @Test
    public void testHandleFindInPageKey_CtrlFPressed_TriggersFindInPage() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mockDelegate);

        KeyEvent ctrlFDown =
                new KeyEvent(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_F,
                        /* repeat= */ 0,
                        KeyEvent.META_CTRL_ON);
        assertTrue(fragment.handleFindInPageKey(null, KeyEvent.KEYCODE_F, ctrlFDown));
        verify(mockDelegate).findInPage();

        KeyEvent ctrlFUp =
                new KeyEvent(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        KeyEvent.ACTION_UP,
                        KeyEvent.KEYCODE_F,
                        /* repeat= */ 0,
                        KeyEvent.META_CTRL_ON);
        assertTrue(fragment.handleFindInPageKey(null, KeyEvent.KEYCODE_F, ctrlFUp));
        verify(mockDelegate, times(1)).findInPage();
    }

    @Test
    public void testHandleFindInPageKey_OtherKeysOrModifiers_Ignored() {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mockDelegate);

        // Ctrl + Shift + F
        KeyEvent ctrlShiftF =
                new KeyEvent(
                        0,
                        0,
                        KeyEvent.ACTION_DOWN,
                        KeyEvent.KEYCODE_F,
                        0,
                        KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);
        assertFalse(fragment.handleFindInPageKey(null, KeyEvent.KEYCODE_F, ctrlShiftF));

        // Just F without Ctrl
        KeyEvent justF = new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_F, 0, 0);
        assertFalse(fragment.handleFindInPageKey(null, KeyEvent.KEYCODE_F, justF));

        // Ctrl + G
        KeyEvent ctrlG =
                new KeyEvent(
                        0, 0, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_G, 0, KeyEvent.META_CTRL_ON);
        assertFalse(fragment.handleFindInPageKey(null, KeyEvent.KEYCODE_G, ctrlG));

        verify(mockDelegate, never()).findInPage();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_CallsDelegateOnPdfEditsSaved() throws Exception {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mockDelegate);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(fragment, "test_custom_delegate_tag")
                .commitNow();

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        fakeHandle.mResult = Unit.INSTANCE;

        fragment.onApplyEditsSuccess(fakeHandle);

        ShadowLooper.idleMainLooper();
        verify(mockDelegate)
                .onPdfEditsSaved(any(File.class), isNull(), anyInt(), any(Runnable.class));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_Incognito_UsesMemfdAndNoTempFileOnDisk() throws Exception {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        when(mockDelegate.isIncognito()).thenReturn(true);
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mockDelegate);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(fragment, "test_incognito_custom_delegate_tag")
                .commitNow();

        File pdfsDir = new File(mActivity.getCacheDir(), "pdfs");
        int fileCountBefore =
                pdfsDir.exists() && pdfsDir.list() != null ? pdfsDir.list().length : 0;

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        fakeHandle.mResult = Unit.INSTANCE;

        fragment.onApplyEditsSuccess(fakeHandle);

        ShadowLooper.idleMainLooper();
        assertTrue(fakeHandle.mWriteToCalled);
        assertNotNull(fakeHandle.mDestination);
        verify(mockDelegate)
                .onPdfEditsSaved(
                        isNull(), any(ParcelFileDescriptor.class), anyInt(), any(Runnable.class));

        // Ensure no temporary file was created on disk in Incognito.
        int fileCountAfter = pdfsDir.exists() && pdfsDir.list() != null ? pdfsDir.list().length : 0;
        assertEquals(fileCountBefore, fileCountAfter);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            shadows = {
                ShadowEditablePdfViewerFragment.class,
                CustomShadowParcelFileDescriptor.class
            })
    public void testOnPdfEditsSaved_Incognito_RegistersStream() throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();

        byte[] savedBytes = {1, 2, 3, 4};
        ParcelFileDescriptor pfd = createSavedPfd(savedBytes);

        Uri initialUri = Uri.parse("content://test.PdfContentProvider/initial_stream");
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(initialUri);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        AtomicReference<Uri> uriDuringOnDone = new AtomicReference<>();

        mPdfCoordinator.onPdfEditsSaved(
                null,
                pfd,
                mPdfCoordinator.getSaveGeneration(),
                () -> {
                    uriDuringOnDone.set(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
                    onDoneCalled.set(true);
                });

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertEquals(
                "Document URI must not be updated before onDone (finishExitingEditMode()) executes",
                initialUri,
                uriDuringOnDone.get());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertTrue(mPdfCoordinator.getUri().getAuthority().endsWith(".PdfContentProvider"));
        assertEquals(
                mPdfCoordinator.getUri(),
                mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertArrayEquals(
                "The registered stream must serve the saved descriptor",
                savedBytes,
                readPdfContentProviderBytes(mPdfCoordinator.getUri()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_Incognito_SecondSaveRegistersNewStream() throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();

        byte[] firstBytes = {1, 2, 3};
        mPdfCoordinator.onPdfEditsSaved(
                null, createSavedPfd(firstBytes), mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();
        Uri firstUri = mPdfCoordinator.getUri();
        assertNotNull(firstUri);
        assertArrayEquals(firstBytes, readPdfContentProviderBytes(firstUri));

        byte[] secondBytes = {4, 5, 6, 7};
        mPdfCoordinator.onPdfEditsSaved(
                null, createSavedPfd(secondBytes), mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();
        Uri secondUri = mPdfCoordinator.getUri();
        assertNotNull(secondUri);
        assertNotEquals("Each save must get its own stream", firstUri, secondUri);
        assertFalse(PdfContentProvider.hasStreamForTesting(firstUri.toString()));
        assertTrue(PdfContentProvider.hasStreamForTesting(secondUri.toString()));
        assertArrayEquals(secondBytes, readPdfContentProviderBytes(secondUri));
        assertEquals(secondUri, mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_Incognito_TempFile_RegistersStreamAndDeletesFile()
            throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();
        Uri initialUri = mPdfCoordinator.getUri();

        File tempFile = File.createTempFile("test_saved_incognito_file", ".pdf");
        tempFile.deleteOnExit();
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> onDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertTrue(onDoneCalled.get());
        assertFalse("Incognito must not leave the saved PDF on disk", tempFile.exists());
        Uri savedUri = mPdfCoordinator.getUri();
        assertNotNull(savedUri);
        assertNotEquals(initialUri, savedUri);
        assertTrue(savedUri.getAuthority().endsWith(".PdfContentProvider"));
        assertTrue(PdfContentProvider.hasStreamForTesting(savedUri.toString()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_Incognito_NullPfd_ReportsSaveFailedAndExitsEditMode()
            throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();
        Uri initialUri = mPdfCoordinator.getUri();
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setEditModeEnabled(true);
        shadowFragment.setHasUnsavedChanges(true);
        Field pendingField =
                PdfCoordinator.ChromePdfViewerFragment.class.getDeclaredField(
                        "mRestorePositionPending");
        pendingField.setAccessible(true);
        pendingField.setBoolean(mPdfCoordinator.mChromePdfViewerFragment, true);

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        ShadowToast.reset();
        ToastManager.resetForTesting();
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        File missingTempFile = new File(mActivity.getCacheDir(), "missing_incognito.pdf");
        assertFalse(missingTempFile.exists());

        mPdfCoordinator.onPdfEditsSaved(
                missingTempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> onDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertFalse(onDoneCalled.get());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).print();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
        assertEquals(initialUri, mPdfCoordinator.getUri());
        assertFalse(mPdfCoordinator.mChromePdfViewerFragment.isEditModeEnabled());
        assertFalse(pendingField.getBoolean(mPdfCoordinator.mChromePdfViewerFragment));
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));

        // Verify onEditsApplied() was not invoked (mHasMadeAnyChanges remains false).
        shadowFragment.setHasUnsavedChanges(false);
        assertFalse(mPdfCoordinator.hasChanges());

        // Verify mIsSaveInProgress was cleared so a subsequent save request proceeds.
        shadowFragment.setHasUnsavedChanges(true);
        assertTrue(mPdfCoordinator.onStartingPrint(Mockito.mock(Runnable.class)));
        assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_NonIncognito_FallbackUpdatesFragmentUri() throws Exception {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        File tempFile = File.createTempFile("test_saved_local_fallback", ".pdf");
        tempFile.deleteOnExit();

        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        AtomicReference<Uri> uriDuringOnDone = new AtomicReference<>();

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> {
                    uriDuringOnDone.set(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
                    onDoneCalled.set(true);
                });

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertEquals(
                "Document URI must not be updated before onDone (finishExitingEditMode()) executes",
                Uri.parse(TEST_CONTENT_URI),
                uriDuringOnDone.get());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertEquals(
                mPdfCoordinator.getUri(),
                mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertEquals(
                tempFile.getAbsolutePath(), mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_NonIncognito_OverwriteOriginalFileUpdatesFragmentUri()
            throws Exception {
        File originalFile = File.createTempFile("test_original_pdf", ".pdf");
        originalFile.deleteOnExit();
        createPdfCoordinator(originalFile.getAbsolutePath());

        Uri initialUri = Uri.parse("content://initial.test/pdf");
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(initialUri);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        File tempFile = File.createTempFile("test_saved_pdf_overwrite", ".pdf");
        tempFile.deleteOnExit();

        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        AtomicReference<Uri> uriDuringOnDone = new AtomicReference<>();

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> {
                    uriDuringOnDone.set(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
                    onDoneCalled.set(true);
                });

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertEquals(
                "Document URI must not be updated before onDone (finishExitingEditMode()) executes",
                initialUri,
                uriDuringOnDone.get());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertEquals(
                mPdfCoordinator.getUri(),
                mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertEquals(
                originalFile.getAbsolutePath(),
                mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_NonIncognito_OverwriteOriginalContentUriUpdatesFragmentUri()
            throws Exception {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);

        Uri initialUri = Uri.parse("content://initial.test/pdf");
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(initialUri);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        File targetFile = File.createTempFile("test_target_content_pdf", ".pdf");
        targetFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(targetFile, ParcelFileDescriptor.MODE_READ_WRITE);

        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        File tempFile = File.createTempFile("test_saved_pdf_overwrite_content", ".pdf");
        tempFile.deleteOnExit();

        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        AtomicReference<Uri> uriDuringOnDone = new AtomicReference<>();

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> {
                    uriDuringOnDone.set(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
                    onDoneCalled.set(true);
                });

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertEquals(
                "Document URI must not be updated before onDone (finishExitingEditMode()) executes",
                initialUri,
                uriDuringOnDone.get());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertEquals(
                Uri.parse(TEST_CONTENT_URI),
                mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertEquals(TEST_CONTENT_URI, mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
        assertFalse(tempFile.exists());
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_RunsFinishExitingEditModeBeforeUpdatingDocumentUri()
            throws Exception {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_apply_edits_finish_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setEditModeEnabled(true);
        shadowFragment.getEditModeHistory().clear();

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        fakeHandle.mResult = Unit.INSTANCE;

        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        ShadowLooper.idleMainLooper();
        assertEquals(List.of(false), shadowFragment.getEditModeHistory());
        assertFalse(shadowFragment.isEditModeEnabled());
        assertEquals(
                "finishExitingEditMode() must run before setDocumentUri() updates the URI",
                Uri.parse(TEST_CONTENT_URI),
                shadowFragment.getDocumentUriOnExitEditMode());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertNotEquals(
                Uri.parse(TEST_CONTENT_URI),
                mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(
                mPdfCoordinator.getUri(),
                mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
    }

    private static final String ACTION_ANNOTATE = "android.intent.action.ANNOTATE";

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLoadDocumentSuccess_V2Disabled_HidesToolboxWhenNoAnnotator() {
        createPdfCoordinator();

        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        mPdfCoordinator.mChromePdfViewerFragment = fragment;
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(fragment, "test_pdf_tag_1")
                .commitNow();

        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);
        fragment.onViewCreated(fragmentView, null);

        assertEquals(View.VISIBLE, toolBoxView.getVisibility());

        PdfDocument pdfDocument = Mockito.mock(PdfDocument.class);
        fragment.onLoadDocumentSuccess(pdfDocument);

        assertEquals(View.GONE, toolBoxView.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOnLoadDocumentSuccess_V2Disabled_KeepsToolboxWhenAnnotatorExists() {
        createPdfCoordinator();

        Intent intent = new Intent(ACTION_ANNOTATE);
        intent.addCategory(Intent.CATEGORY_DEFAULT);
        intent.setDataAndType(mPdfCoordinator.getUri(), "application/pdf");

        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = "com.example.pdfannotator";
        resolveInfo.activityInfo.name = "com.example.pdfannotator.AnnotateActivity";
        Shadows.shadowOf(mActivity.getPackageManager())
                .addResolveInfoForIntent(intent, resolveInfo);

        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        fragment.setDocumentUri(mPdfCoordinator.getUri());
        mPdfCoordinator.mChromePdfViewerFragment = fragment;
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(fragment, "test_pdf_tag_2")
                .commitNow();

        FrameLayout fragmentView = new FrameLayout(mActivity);
        View toolBoxView = new View(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        fragmentView.addView(toolBoxView);
        fragment.onViewCreated(fragmentView, null);

        PdfDocument pdfDocument = Mockito.mock(PdfDocument.class);
        fragment.onLoadDocumentSuccess(pdfDocument);

        assertEquals(View.VISIBLE, toolBoxView.getVisibility());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testOpenPdfInExternalEditor_OnClick() {
        createPdfCoordinator();

        Intent intent = new Intent(ACTION_ANNOTATE);
        intent.addCategory(Intent.CATEGORY_DEFAULT);
        intent.setDataAndType(mPdfCoordinator.getUri(), "application/pdf");

        ResolveInfo resolveInfo = new ResolveInfo();
        resolveInfo.activityInfo = new ActivityInfo();
        resolveInfo.activityInfo.packageName = "com.example.pdfannotator";
        resolveInfo.activityInfo.name = "com.example.pdfannotator.AnnotateActivity";
        Shadows.shadowOf(mActivity.getPackageManager())
                .addResolveInfoForIntent(intent, resolveInfo);

        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mPdfCoordinator);
        fragment.setDocumentUri(mPdfCoordinator.getUri());
        mPdfCoordinator.mChromePdfViewerFragment = fragment;
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(fragment, "test_pdf_tag_3")
                .commitNow();

        FrameLayout fragmentView = new FrameLayout(mActivity);
        FrameLayout toolBoxView = new FrameLayout(mActivity);
        toolBoxView.setId(R.id.toolBoxView);
        View childView = new View(mActivity);
        toolBoxView.addView(childView);
        fragmentView.addView(toolBoxView);
        fragment.onViewCreated(fragmentView, null);

        childView.performClick();
        assertTrue(mUserActionTester.getActions().contains("Android.Pdf.EditFab"));

        Intent startedIntent = Shadows.shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertEquals(ACTION_ANNOTATE, startedIntent.getAction());
        assertEquals(mPdfCoordinator.getUri(), startedIntent.getData());
        assertEquals("application/pdf", startedIntent.getType());
    }

    @Test
    public void testCalculateCurrentPage() {
        PdfView pdfView = new PdfView(mActivity);
        pdfView.layout(0, 0, 500, 1000); // 50% threshold is y = 500

        // Case 1: pageLocations is null - fallback to firstVisiblePage
        assertEquals(
                0, PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(pdfView, 0, null));

        // Case 2: Page 1 top (rect.top = 600) is below 50% viewport height (threshold 500)
        SparseArray<RectF> pageLocations = new SparseArray<>();
        pageLocations.put(0, new RectF(0, -200, 800, 600));
        pageLocations.put(1, new RectF(0, 600, 800, 1400));
        assertEquals(
                0,
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        pdfView, 0, pageLocations));

        // Case 3: Page 1 top (rect.top = 450) crosses 50% viewport height (threshold 500)
        pageLocations.put(0, new RectF(0, -350, 800, 450));
        pageLocations.put(1, new RectF(0, 450, 800, 1250));
        assertEquals(
                1,
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        pdfView, 0, pageLocations));

        // Case 4: Multiple pages visible, page 2 crosses threshold, page 3 is below threshold
        SparseArray<RectF> multiPageLocations = new SparseArray<>();
        multiPageLocations.put(1, new RectF(0, -600, 800, 200));
        multiPageLocations.put(2, new RectF(0, 200, 800, 1000));
        multiPageLocations.put(3, new RectF(0, 1000, 800, 1800));
        assertEquals(
                2,
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        pdfView, 1, multiPageLocations));

        // Case 5: Two pages per row, pages 0 and 1 visible at the top (top = 0)
        SparseArray<RectF> twoPageLocations = new SparseArray<>();
        twoPageLocations.put(0, new RectF(0, 0, 400, 800));
        twoPageLocations.put(1, new RectF(400, 0, 800, 800));
        assertEquals(
                0,
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        pdfView, 0, twoPageLocations));

        // Case 6: Two pages per row, pages 2 and 3 (pages 3 and 4) visible and crossing threshold
        SparseArray<RectF> twoPageRow1Locations = new SparseArray<>();
        twoPageRow1Locations.put(0, new RectF(0, -600, 400, 200));
        twoPageRow1Locations.put(1, new RectF(400, -600, 800, 200));
        twoPageRow1Locations.put(2, new RectF(0, 200, 400, 1000));
        twoPageRow1Locations.put(3, new RectF(400, 200, 800, 1000));
        twoPageRow1Locations.put(4, new RectF(0, 1000, 400, 1800));
        twoPageRow1Locations.put(5, new RectF(400, 1000, 800, 1800));
        assertEquals(
                2,
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        pdfView, 0, twoPageRow1Locations));

        // Case 7: Two pages per row, row 1 has not crossed threshold
        SparseArray<RectF> twoPageRow0Locations = new SparseArray<>();
        twoPageRow0Locations.put(0, new RectF(0, -200, 400, 600));
        twoPageRow0Locations.put(1, new RectF(400, -200, 800, 600));
        twoPageRow0Locations.put(2, new RectF(0, 600, 400, 1400));
        twoPageRow0Locations.put(3, new RectF(400, 600, 800, 1400));
        assertEquals(
                0,
                PdfCoordinator.ChromePdfViewerFragment.calculateCurrentPage(
                        pdfView, 0, twoPageRow0Locations));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_WithAppliedChanges_ShowsConfirmation() throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(
                Uri.parse("content://org.chromium.chrome.FileProvider/test.pdf"));
        createPdfCoordinator();

        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);

        File tempFile = File.createTempFile("test_pdf", ".pdf");
        tempFile.deleteOnExit();
        ParcelFileDescriptor pfd =
                ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_WRITE_ONLY);

        TestContentProvider provider = new TestContentProvider(pfd);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        // Exit edit mode, which calls applyDraftEdits
        mPdfCoordinator.exitEditMode();

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();

        // Trigger onApplyEditsSuccess
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);

        // Resume continuation to simulate success
        assertNotNull(fakeHandle.mContinuation);
        fakeHandle.mContinuation.resumeWith(Unit.INSTANCE);

        // Wait for post tasks to run (finishExitingEditMode is posted)
        ShadowLooper.runUiThreadTasksIncludingDelayedTasks();

        // Now reload should show confirmation dialog.
        mPdfCoordinator.reload();

        // Verify dialog is shown.
        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Dialog should be shown", latestDialog);
        assertTrue("Dialog should be showing", latestDialog.isShowing());
        pfd.close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testReload_WithoutChanges_DoesNotShowConfirmation() throws Exception {
        createPdfCoordinator();
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(false);

        mPdfCoordinator.reload();

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        if (latestDialog != null) {
            assertFalse("Dialog should not be showing", latestDialog.isShowing());
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testDestroy_DismissesAlertDialog() {
        createPdfCoordinator();
        mPdfCoordinator.showReloadConfirmationDialog(() -> {});

        AlertDialog latestDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Dialog should be shown", latestDialog);
        assertTrue("Dialog should be showing", latestDialog.isShowing());
        assertSame(latestDialog, mPdfCoordinator.getAlertDialogForTesting());

        mPdfCoordinator.destroy();

        assertFalse("Dialog should be dismissed on destroy", latestDialog.isShowing());
        assertNull(mPdfCoordinator.getAlertDialogForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testShowAlertDialog_DismissesPreviousAlertDialog() {
        createPdfCoordinator();
        mPdfCoordinator.showReloadConfirmationDialog(() -> {});

        AlertDialog firstDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("First dialog should be shown", firstDialog);
        assertTrue("First dialog should be showing", firstDialog.isShowing());
        assertSame(firstDialog, mPdfCoordinator.getAlertDialogForTesting());

        mPdfCoordinator.showReloadConfirmationDialog(() -> {});

        AlertDialog secondDialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull("Second dialog should be shown", secondDialog);
        assertNotSame(firstDialog, secondDialog);
        assertFalse("First dialog should be dismissed", firstDialog.isShowing());
        assertTrue("Second dialog should be showing", secondDialog.isShowing());
        assertSame(secondDialog, mPdfCoordinator.getAlertDialogForTesting());

        mPdfCoordinator.destroy();

        assertFalse("Second dialog should be dismissed on destroy", secondDialog.isShowing());
        assertNull(mPdfCoordinator.getAlertDialogForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testAlertDialog_DismissResetsAlertDialogField() {
        createPdfCoordinator();
        mPdfCoordinator.showReloadConfirmationDialog(() -> {});

        AlertDialog dialog = (AlertDialog) ShadowDialog.getLatestDialog();
        assertNotNull(dialog);
        assertSame(dialog, mPdfCoordinator.getAlertDialogForTesting());

        dialog.dismiss();
        ShadowLooper.idleMainLooper();
        assertNull(mPdfCoordinator.getAlertDialogForTesting());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testHasUnsavedChanges_FragmentNotAdded_ReturnsFalse() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(false).when(spyFragment).isAdded();

        assertFalse(mPdfCoordinator.hasUnsavedChanges());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testHasUnsavedChanges_ThrowsIllegalStateException_ReturnsFalse() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(true).when(spyFragment).isAdded();
        doThrow(new IllegalStateException("Fragment not attached"))
                .when(spyFragment)
                .hasUnsavedChanges();

        assertFalse(mPdfCoordinator.hasUnsavedChanges());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    public void testHasUnsavedChanges_WithUnsavedChanges_ReturnsTrue() {
        createPdfCoordinator();
        PdfCoordinator.ChromePdfViewerFragment originalFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        PdfCoordinator.ChromePdfViewerFragment spyFragment = spy(originalFragment);
        mPdfCoordinator.mChromePdfViewerFragment = spyFragment;
        doReturn(true).when(spyFragment).isAdded();
        doReturn(true).when(spyFragment).hasUnsavedChanges();

        assertTrue(mPdfCoordinator.hasUnsavedChanges());
    }

    @Implements(PdfView.class)
    public static class ShadowPdfView extends ShadowView {
        public PdfPoint mPdfPoint;
        public float mZoom = 1.0f;
        public PdfDocument mPdfDocument;
        public int mPagesPerRow = 1;
        public int mFirstVisiblePage;
        public boolean mFormFillingEnabled;
        public PdfView.OnFormWidgetInfoUpdatedListener mRemovedFormWidgetInfoUpdatedListener;
        public final List<PdfView.OnViewportChangedListener> mViewportChangedListeners =
                new ArrayList<>();

        public ShadowPdfView() {}

        @Implementation
        public void addOnViewportChangedListener(PdfView.OnViewportChangedListener listener) {
            mViewportChangedListeners.add(listener);
        }

        @Implementation
        public void removeOnViewportChangedListener(PdfView.OnViewportChangedListener listener) {
            mViewportChangedListeners.remove(listener);
        }

        public void notifyViewportChanged(
                int firstVisiblePage,
                int visiblePagesCount,
                SparseArray<RectF> pageLocations,
                float zoomLevel) {
            mFirstVisiblePage = firstVisiblePage;
            mZoom = zoomLevel;
            for (PdfView.OnViewportChangedListener listener :
                    new ArrayList<>(mViewportChangedListeners)) {
                listener.onViewportChanged(
                        firstVisiblePage, visiblePagesCount, pageLocations, zoomLevel);
            }
        }

        @Implementation
        public void removeOnFormWidgetInfoUpdatedListener(
                PdfView.OnFormWidgetInfoUpdatedListener listener) {
            mRemovedFormWidgetInfoUpdatedListener = listener;
        }

        @Implementation
        public void setFormFillingEnabled(boolean enabled) {
            mFormFillingEnabled = enabled;
        }

        @Implementation
        public boolean isFormFillingEnabled() {
            return mFormFillingEnabled;
        }

        @Implementation
        public int getFirstVisiblePage() {
            return mFirstVisiblePage;
        }

        @Implementation
        public void scrollToPosition(PdfPoint pdfPoint) {
            if (mPdfDocument == null || mPdfDocument.getPageCount() <= 0) {
                throw new IllegalStateException("Can't scrollToPosition without PdfDocument");
            }
            mPdfPoint = pdfPoint;
        }

        @Implementation
        public void setZoom(float zoomLevel) {
            mZoom = zoomLevel;
        }

        @Implementation
        public void setPagesPerRow(int pagesPerRow) {
            mPagesPerRow = pagesPerRow;
        }

        @Implementation
        public float getZoom() {
            return mZoom;
        }

        @Implementation
        public PdfDocument getPdfDocument() {
            return mPdfDocument;
        }
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnPdfEditsSaved_NonIncognito_OverwriteOriginalFileUriPreservesFileScheme()
            throws Exception {
        ChromeFileProvider.setGeneratedUriForTesting(null);

        File originalFile = File.createTempFile("test_original_file_uri_pdf", ".pdf");
        originalFile.deleteOnExit();
        try (FileOutputStream fos = new FileOutputStream(originalFile)) {
            fos.write(new byte[] {9, 8, 7, 6, 5});
        }
        Uri expectedFileUri = Uri.fromFile(originalFile);
        String fileUriString = expectedFileUri.toString();
        createPdfCoordinator(fileUriString, fileUriString);

        Uri initialUri = Uri.parse("content://initial.test/pdf");
        mPdfCoordinator.mChromePdfViewerFragment.setDocumentUri(initialUri);
        mPdfCoordinator.mChromePdfViewerFragment.setFilePath(null);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        File tempFile = File.createTempFile("test_saved_file_uri_overwrite", ".pdf");
        tempFile.deleteOnExit();
        byte[] savedBytes = new byte[] {1, 2, 3};
        try (FileOutputStream fos = new FileOutputStream(tempFile)) {
            fos.write(savedBytes);
        }

        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        AtomicReference<Uri> uriDuringOnDone = new AtomicReference<>();

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> {
                    uriDuringOnDone.set(mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
                    onDoneCalled.set(true);
                });

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertEquals(
                "Document URI must not be updated before onDone (finishExitingEditMode()) executes",
                initialUri,
                uriDuringOnDone.get());
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertEquals(expectedFileUri, mPdfCoordinator.getUri());
        assertEquals(expectedFileUri, mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertEquals(fileUriString, mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
        assertFalse(tempFile.exists());
        assertEquals(savedBytes.length, originalFile.length());
        assertArrayEquals(savedBytes, Files.readAllBytes(originalFile.toPath()));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testOnPdfEditsSaved_NonIncognito_OverwriteOriginalContentUriTruncatesAndSkipsSameUriSet()
                    throws Exception {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);

        Uri initialUri = Uri.parse(TEST_CONTENT_URI);
        assertEquals(initialUri, mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        mPdfCoordinator.mChromePdfViewerFragment.setFilePath(null);
        mPdfCoordinator.mChromePdfViewerFragment.setFileName(null);

        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.resetSetDocumentUriCallCount();

        File targetFile = File.createTempFile("test_target_content_truncate_pdf", ".pdf");
        targetFile.deleteOnExit();
        try (FileOutputStream fos = new FileOutputStream(targetFile)) {
            fos.write(new byte[] {10, 20, 30, 40, 50, 60, 70, 80, 90, 100});
        }
        assertEquals(10L, targetFile.length());

        TestContentProvider provider = new TestContentProvider(targetFile);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        File tempFile = File.createTempFile("test_saved_pdf_smaller_content", ".pdf");
        tempFile.deleteOnExit();
        byte[] smallerSavedBytes = new byte[] {1, 2, 3, 4};
        try (FileOutputStream fos = new FileOutputStream(tempFile)) {
            fos.write(smallerSavedBytes);
        }

        AtomicBoolean onDoneCalled = new AtomicBoolean(false);

        mPdfCoordinator.onPdfEditsSaved(
                tempFile,
                /* pfd= */ null,
                mPdfCoordinator.getSaveGeneration(),
                () -> onDoneCalled.set(true));

        ShadowLooper.idleMainLooper();
        assertTrue(onDoneCalled.get());
        assertEquals("wt", provider.getLastOpenMode());
        assertEquals(smallerSavedBytes.length, targetFile.length());
        assertArrayEquals(smallerSavedBytes, Files.readAllBytes(targetFile.toPath()));
        assertTrue(mPdfCoordinator.hasChanges());
        assertFalse(mPdfCoordinator.hasUnsavedChanges());
        assertNotNull(mPdfCoordinator.getUri());
        assertEquals(initialUri, mPdfCoordinator.getUri());
        assertEquals(initialUri, mPdfCoordinator.mChromePdfViewerFragment.getDocumentUri());
        assertEquals(
                "setDocumentUri() should be skipped when saved URI matches current document URI",
                0,
                shadowFragment.getSetDocumentUriCallCount());
        assertEquals(PDF_TITLE, mPdfCoordinator.mChromePdfViewerFragment.getFileName());
        assertEquals(TEST_CONTENT_URI, mPdfCoordinator.mChromePdfViewerFragment.getFilePath());
        assertFalse(tempFile.exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOverwriteOriginalFile_StaleGeneration_DoesNotOverwriteOrDeleteTempFile()
            throws Exception {
        File originalFile = File.createTempFile("test_original_stale_pdf", ".pdf");
        originalFile.deleteOnExit();
        byte[] originalBytes = new byte[] {9, 8, 7, 6, 5};
        try (FileOutputStream fos = new FileOutputStream(originalFile)) {
            fos.write(originalBytes);
        }
        createPdfCoordinator(originalFile.getAbsolutePath());

        File tempFile = File.createTempFile("test_saved_stale_pdf", ".pdf");
        tempFile.deleteOnExit();
        try (FileOutputStream fos = new FileOutputStream(tempFile)) {
            fos.write(new byte[] {1, 2, 3});
        }

        int staleGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.discardChanges();

        assertFalse(mPdfCoordinator.overwriteOriginalFile(tempFile, originalFile, staleGeneration));
        assertArrayEquals(originalBytes, Files.readAllBytes(originalFile.toPath()));
        assertTrue(tempFile.exists());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOverwriteOriginalContentUri_StaleGeneration_DoesNotOpenOrOverwrite()
            throws Exception {
        createPdfCoordinator(TEST_CONTENT_URI, TEST_CONTENT_URI);

        File targetFile = File.createTempFile("test_target_content_stale_pdf", ".pdf");
        targetFile.deleteOnExit();
        byte[] originalBytes = new byte[] {10, 20, 30, 40, 50};
        try (FileOutputStream fos = new FileOutputStream(targetFile)) {
            fos.write(originalBytes);
        }

        TestContentProvider provider = new TestContentProvider(targetFile);
        ProviderInfo providerInfo = new ProviderInfo();
        providerInfo.authority = "org.chromium.chrome.FileProvider";
        provider.attachInfo(mActivity, providerInfo);
        ShadowContentResolver.registerProviderInternal(
                "org.chromium.chrome.FileProvider", provider);

        File tempFile = File.createTempFile("test_saved_content_stale_pdf", ".pdf");
        tempFile.deleteOnExit();
        try (FileOutputStream fos = new FileOutputStream(tempFile)) {
            fos.write(new byte[] {1, 2, 3});
        }

        int staleGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.discardChanges();

        assertFalse(
                mPdfCoordinator.overwriteOriginalContentUri(
                        tempFile, Uri.parse(TEST_CONTENT_URI), staleGeneration));
        assertNull(provider.getLastOpenMode());
        assertArrayEquals(originalBytes, Files.readAllBytes(targetFile.toPath()));
        assertTrue(tempFile.exists());
    }

    public static class TestChromePdfViewerFragment extends PdfCoordinator.ChromePdfViewerFragment {
        public TestChromePdfViewerFragment() {
            super();
        }

        public TestChromePdfViewerFragment(PdfActionsDelegate delegate) {
            super(delegate);
        }

        @Override
        public void onViewCreated(View view, Bundle savedInstanceState) {
            // Skip super.onViewCreated to avoid JNI initialization.
            setUpToolBoxView(view);
        }
    }

    @Implements(EditablePdfViewerFragment.class)
    public static class ShadowEditablePdfViewerFragment extends ShadowPdfViewerFragment {
        @RealObject private EditablePdfViewerFragment mRealFragment;
        private boolean mUnsavedChanges;
        private boolean mApplyDraftEditsCalled;
        private int mApplyDraftEditsCallCount;
        private boolean mThrowApplyInProgress;
        private boolean mThrowIllegalStateOnApply;
        private Boolean mEditModeEnabled;
        private @Nullable Uri mDocumentUriOnExitEditMode;
        private final List<Boolean> mEditModeHistory = new ArrayList<>();

        @Implementation
        public View onCreateView(
                LayoutInflater inflater, ViewGroup container, Bundle savedInstanceState) {
            return new FrameLayout(inflater.getContext());
        }

        @Implementation
        public void onViewCreated(View view, Bundle savedInstanceState) {
            // Do nothing to avoid findViewById crashes on placeholder view
        }

        @Implementation
        public boolean hasUnsavedChanges() {
            return mUnsavedChanges;
        }

        @Implementation
        public void applyDraftEdits() {
            if (mThrowApplyInProgress) {
                throw new ApplyInProgressException();
            }
            if (mThrowIllegalStateOnApply) {
                throw new IllegalStateException("Fragment cannot apply edits");
            }
            mApplyDraftEditsCalled = true;
            mApplyDraftEditsCallCount++;
        }

        public void setThrowApplyInProgress(boolean throwApplyInProgress) {
            mThrowApplyInProgress = throwApplyInProgress;
        }

        public void setThrowIllegalStateOnApply(boolean throwIllegalStateOnApply) {
            mThrowIllegalStateOnApply = throwIllegalStateOnApply;
        }

        @Implementation
        public void setEditModeEnabled(boolean enabled) {
            if (!enabled) {
                mDocumentUriOnExitEditMode = getDocumentUri();
            }
            mEditModeEnabled = enabled;
            mEditModeHistory.add(enabled);
        }

        public @Nullable Uri getDocumentUriOnExitEditMode() {
            return mDocumentUriOnExitEditMode;
        }

        public List<Boolean> getEditModeHistory() {
            return mEditModeHistory;
        }

        @Implementation
        public boolean isEditModeEnabled() {
            return mEditModeEnabled != null ? mEditModeEnabled : false;
        }

        @Implementation
        public void setupTouchListeners() {
            // Do nothing to avoid native Ink initialization
        }

        @Implementation
        public void onDestroyView() {
            // Bypass EditablePdfViewerFragment.onDestroyView to avoid lateinit crash.
            // This requires "androidx.fragment.app" to be in instrumentedPackages in class Config.
            Shadow.directlyOn(mRealFragment, Fragment.class, "onDestroyView");
        }

        public void setHasUnsavedChanges(boolean hasChanges) {
            mUnsavedChanges = hasChanges;
        }

        public boolean wasApplyDraftEditsCalled() {
            return mApplyDraftEditsCalled;
        }

        public int getApplyDraftEditsCallCount() {
            return mApplyDraftEditsCallCount;
        }

        public Boolean getEditModeEnabled() {
            return mEditModeEnabled;
        }
    }

    @Implements(PdfViewerFragment.class)
    public static class ShadowPdfViewerFragment {
        @RealObject private PdfViewerFragment mRealFragment;
        private Uri mDocumentUri;
        private int mSetDocumentUriCallCount;
        private boolean mIsTextSearchActive;
        @Nullable PdfSearchView mPdfSearchView;

        @Implementation
        protected PdfSearchView getPdfSearchView() {
            return mPdfSearchView;
        }

        @Implementation
        public void setTextSearchActive(boolean active) {
            mIsTextSearchActive = active;
        }

        @Implementation
        public boolean isTextSearchActive() {
            return mIsTextSearchActive;
        }

        @Implementation
        public void setDocumentUri(Uri uri) {
            mDocumentUri = uri;
            mSetDocumentUriCallCount++;
        }

        @Implementation
        public Uri getDocumentUri() {
            return mDocumentUri;
        }

        public int getSetDocumentUriCallCount() {
            return mSetDocumentUriCallCount;
        }

        public void resetSetDocumentUriCallCount() {
            mSetDocumentUriCallCount = 0;
        }

        @Implementation
        public void onStart() {
            Shadow.directlyOn(mRealFragment, Fragment.class, "onStart");
        }

        @Implementation
        public void onResume() {
            Shadow.directlyOn(mRealFragment, Fragment.class, "onResume");
        }

        @Implementation
        public void onPause() {
            Shadow.directlyOn(mRealFragment, Fragment.class, "onPause");
        }

        @Implementation
        public void onStop() {
            Shadow.directlyOn(mRealFragment, Fragment.class, "onStop");
        }
    }

    private ShadowEditablePdfViewerFragment addFragmentWithUnsavedChanges() {
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(mPdfCoordinator.mChromePdfViewerFragment, "test_pdf_tag")
                .commitNow();
        ShadowEditablePdfViewerFragment shadowFragment =
                Shadow.extract(mPdfCoordinator.mChromePdfViewerFragment);
        shadowFragment.setHasUnsavedChanges(true);
        return shadowFragment;
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testStaleOnApplyEditsSuccess_AfterDiscardChanges_DroppedAndClosesHandle()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertTrue(shadowFragment.wasApplyDraftEditsCalled());

        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(false);

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(fakeHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(fakeHandle.mClosed);
        assertFalse(fakeHandle.mWriteToCalled);
        assertFalse(mPdfCoordinator.hasChanges());
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testStaleOnApplyEditsFailed_AfterDiscardChanges_DroppedWithoutToastOrClobberingNewSave()
                    throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        // Save 1.
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        int staleGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(false);
        ShadowToast.reset();
        ToastManager.resetForTesting();

        // A late failure from the discarded save is dropped without a toast.
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsFailed(new RuntimeException("stale"));
        assertNull(ShadowToast.getLatestToast());

        // Save 2.
        shadowFragment.setHasUnsavedChanges(true);
        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());
        int currentGeneration = mPdfCoordinator.getSaveGeneration();
        assertTrue(currentGeneration != staleGeneration);

        mPdfCoordinator.onPdfEditsSaveFailed(staleGeneration);
        assertNull(ShadowToast.getLatestToast());

        // Save 2 was not clobbered: it is still in progress, so onStartingPrint() does not
        // re-apply edits.
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());
        verify(firstOnReady, never()).run();
        verify(secondOnReady, never()).run();

        File tempFile = File.createTempFile("test_stale_failed_save2", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(tempFile, /* pfd= */ null, currentGeneration, () -> {});
        ShadowLooper.idleMainLooper();
        verify(firstOnReady, never()).run();
        verify(secondOnReady).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testStaleOnPdfEditsSaved_WhileSubsequentSaveInProgress_DoesNotClobberOrFirePrematurePrint()
                    throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        // Save 1.
        mPdfCoordinator.download();
        int staleGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(false);

        // Save 2.
        shadowFragment.setHasUnsavedChanges(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        int currentGeneration = mPdfCoordinator.getSaveGeneration();

        File staleTempFile = File.createTempFile("test_stale_saved", ".pdf");
        staleTempFile.deleteOnExit();
        AtomicBoolean staleOnDoneCalled = new AtomicBoolean(false);
        mPdfCoordinator.onPdfEditsSaved(
                staleTempFile, /* pfd= */ null, staleGeneration, () -> staleOnDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertFalse(staleTempFile.exists());
        assertFalse(staleOnDoneCalled.get());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());

        File tempFile = File.createTempFile("test_current_saved", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(tempFile, /* pfd= */ null, currentGeneration, () -> {});
        ShadowLooper.idleMainLooper();

        verify(onReady).run();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testStaleOnPdfEditsSaved_AfterResetLoadStateAndFragmentReuse_DoesNotOverwriteNewPdf()
                    throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        int staleGeneration = mPdfCoordinator.getSaveGeneration();

        File fileB = File.createTempFile("test_pdf_b", ".pdf");
        fileB.deleteOnExit();
        byte[] fileBBytes = {10, 20, 30};
        Files.write(fileB.toPath(), fileBBytes);
        mPdfCoordinator.resetLoadState();
        shadowFragment.setHasUnsavedChanges(false);
        mPdfCoordinator.onDownloadComplete(fileB.getAbsolutePath(), "B.pdf");

        File staleTempFile = File.createTempFile("test_stale_after_reuse", ".pdf");
        staleTempFile.deleteOnExit();
        Files.write(staleTempFile.toPath(), new byte[] {1, 2, 3, 4, 5});
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        mPdfCoordinator.onPdfEditsSaved(
                staleTempFile, /* pfd= */ null, staleGeneration, () -> onDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertArrayEquals(fileBBytes, Files.readAllBytes(fileB.toPath()));
        assertFalse(staleTempFile.exists());
        assertFalse(onDoneCalled.get());
        assertFalse(mPdfCoordinator.hasChanges());
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            shadows = {
                ShadowEditablePdfViewerFragment.class,
                CustomShadowParcelFileDescriptor.class
            })
    public void testStaleOnPdfEditsSaved_IncognitoAfterDestroy_ClosesPfdWithoutLeakingStream()
            throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();

        int staleGeneration = mPdfCoordinator.getSaveGeneration();
        mPdfCoordinator.destroy();
        Uri uriAfterDestroy = mPdfCoordinator.getUri();

        ParcelFileDescriptor pfd = Mockito.spy(createSavedPfd(new byte[] {1, 2, 3, 4}));
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        mPdfCoordinator.onPdfEditsSaved(null, pfd, staleGeneration, () -> onDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertFalse(onDoneCalled.get());
        verify(pfd).close();
        assertEquals(uriAfterDestroy, mPdfCoordinator.getUri());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            shadows = {
                ShadowEditablePdfViewerFragment.class,
                CustomShadowParcelFileDescriptor.class
            })
    public void testStaleOnPdfEditsSaved_IncognitoDestroyedBeforeUiTask_ClosesPfd()
            throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();

        int generation = mPdfCoordinator.getSaveGeneration();
        ParcelFileDescriptor pfd = Mockito.spy(createSavedPfd(new byte[] {1, 2, 3, 4}));
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        // The generation is current here, so the UI task is queued...
        mPdfCoordinator.onPdfEditsSaved(null, pfd, generation, () -> onDoneCalled.set(true));
        // ...and the coordinator is destroyed before the UI task runs.
        mPdfCoordinator.destroy();
        Uri uriAfterDestroy = mPdfCoordinator.getUri();
        ShadowLooper.idleMainLooper();

        assertFalse(onDoneCalled.get());
        verify(pfd).close();
        assertEquals(uriAfterDestroy, mPdfCoordinator.getUri());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testApplyDraftEdits_WhilePreviousApplyInProgress_DefersNewSaveAndDropsStaleResult()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        // Save 1 starts and remains in-flight inside EditablePdfViewerFragment.
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        shadowFragment.setThrowApplyInProgress(true);

        // User discards Save 1, then makes a new edit and requests Print (Save 2).
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Save 1's applyDraftEdits() finishes: its handle must be dropped and Save 2 deferred
        // applyDraftEdits() must be triggered once the fragment is idle again.
        shadowFragment.setThrowApplyInProgress(false);
        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(staleHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertEquals(2, shadowFragment.getApplyDraftEditsCallCount());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());

        // Save 2 finishes and fires the queued print.
        FakePdfWriteHandle currentHandle = new FakePdfWriteHandle();
        currentHandle.mResult = Unit.INSTANCE;
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(currentHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(currentHandle.mWriteToCalled);
        assertTrue(currentHandle.mClosed);
        verify(onReady).run();
        verify(mNativePageHost, never()).print();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(
            shadows = {
                ShadowEditablePdfViewerFragment.class,
                CustomShadowParcelFileDescriptor.class
            })
    public void testDestroy_DropsCallbackEvenWithCurrentGeneration() throws Exception {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        createPdfCoordinator();

        mPdfCoordinator.destroy();

        // Even if a caller passes the post-destroy save generation, the destroyed coordinator
        // drops the callback and closes the pfd without registering a PdfContentProvider stream.
        ParcelFileDescriptor pfd = Mockito.spy(createSavedPfd(new byte[] {1, 2, 3, 4}));
        AtomicBoolean onDoneCalled = new AtomicBoolean(false);
        mPdfCoordinator.onPdfEditsSaved(
                null, pfd, mPdfCoordinator.getSaveGeneration(), () -> onDoneCalled.set(true));
        ShadowLooper.idleMainLooper();

        assertFalse(onDoneCalled.get());
        verify(pfd).close();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testApplyDraftEdits_WhileUntrackedApplyInProgress_DropsUntrackedAndRunsDeferred()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        // Simulate an untracked apply already in progress inside EditablePdfViewerFragment.
        shadowFragment.setThrowApplyInProgress(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(0, shadowFragment.getApplyDraftEditsCallCount());

        // When the untracked apply finishes, its handle must be dropped (not attributed to the
        // deferred save) and the deferred save must run.
        shadowFragment.setThrowApplyInProgress(false);
        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(staleHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(onReady, never()).run();

        // The deferred save finishes and triggers print.
        FakePdfWriteHandle currentHandle = new FakePdfWriteHandle();
        currentHandle.mResult = Unit.INSTANCE;
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(currentHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(currentHandle.mWriteToCalled);
        assertTrue(currentHandle.mClosed);
        verify(onReady).run();
        verify(mNativePageHost, never()).print();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testLateApplyCallbacks_AfterDestroy_ClosesHandleAndDoesNotCallSetEditMode() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        mPdfCoordinator.destroy();
        ShadowLooper.idleMainLooper();
        assertFalse(fragment.isAdded());
        int editModeHistoryBefore = shadowFragment.getEditModeHistory().size();

        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        fragment.onApplyEditsSuccess(staleHandle);
        fragment.onApplyEditsFailed(new RuntimeException("late failure"));

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertEquals(editModeHistoryBefore, shadowFragment.getEditModeHistory().size());
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testStaleOnApplyEditsSuccess_AfterDelegateReplaced_DroppedAndClosesHandle() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        addFragmentWithUnsavedChanges();
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;

        assertTrue(mPdfCoordinator.onStartingPrint(Mockito.mock(Runnable.class)));
        PdfActionsDelegate newDelegate = Mockito.mock(PdfActionsDelegate.class);
        fragment.setDelegate(newDelegate);

        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        fragment.onApplyEditsSuccess(staleHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        verify(newDelegate, never()).onPdfEditsSaved(any(), any(), anyInt(), any());
        verify(newDelegate, never()).onPdfEditsSaveFailed(anyInt());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testApplyDraftEdits_DeferredSaveInvalidatedBeforeInFlightFinishes_DoesNotRun() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        // Save 1 starts and stays in-flight inside EditablePdfViewerFragment.
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        shadowFragment.setThrowApplyInProgress(true);

        // Save 2 is queued as deferred behind Save 1.
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Invalidate Save 2 before Save 1 finishes.
        mPdfCoordinator.discardChanges();
        shadowFragment.setThrowApplyInProgress(false);

        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(staleHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void
            testApplyDraftEdits_DeferredSaveInvalidatedAfterInFlightFinishesBeforeUiTask_DoesNotRun() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        // Save 1 starts and stays in-flight inside EditablePdfViewerFragment.
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        shadowFragment.setThrowApplyInProgress(true);

        // Save 2 is queued as deferred behind Save 1.
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Save 1 finishes and posts the deferred save runnable, then Save 2 is invalidated before
        // that UI runnable executes.
        shadowFragment.setThrowApplyInProgress(false);
        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(staleHandle);
        mPdfCoordinator.discardChanges();
        ShadowLooper.idleMainLooper();

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(onReady, never()).run();
        verify(mNativePageHost, never()).downloadLocalFile(any(), any());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testApplyDraftEdits_DeferredSaveClearedWhenDelegateReplaced_DoesNotRun() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();
        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;

        // Save 1 starts and stays in-flight inside EditablePdfViewerFragment.
        mPdfCoordinator.download();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        shadowFragment.setThrowApplyInProgress(true);

        // Save 2 is queued as deferred behind Save 1.
        mPdfCoordinator.discardChanges();
        shadowFragment.setHasUnsavedChanges(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        int deferredGeneration = mPdfCoordinator.getSaveGeneration();
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        // Replace delegate even with a matching generation; setDelegate() clears the deferred save.
        PdfActionsDelegate newDelegate = Mockito.mock(PdfActionsDelegate.class);
        when(newDelegate.getSaveGeneration()).thenReturn(deferredGeneration);
        fragment.setDelegate(newDelegate);

        shadowFragment.setThrowApplyInProgress(false);
        FakePdfWriteHandle staleHandle = new FakePdfWriteHandle();
        fragment.onApplyEditsSuccess(staleHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(staleHandle.mClosed);
        assertFalse(staleHandle.mWriteToCalled);
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        verify(newDelegate, never()).onPdfEditsSaved(any(), any(), anyInt(), any());
        verify(newDelegate, never()).onPdfEditsSaveFailed(anyInt());
        verify(onReady, never()).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testApplyDraftEdits_ThrowsIllegalStateException_FailsSaveAndAllowsRetry() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        shadowFragment.setThrowIllegalStateOnApply(true);
        ShadowToast.reset();
        ToastManager.resetForTesting();

        Runnable firstOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(firstOnReady));
        assertEquals(0, shadowFragment.getApplyDraftEditsCallCount());
        assertTrue(
                ShadowToast.showedCustomToast(
                        mActivity.getString(R.string.pdf_apply_edits_failed), R.id.toast_text));

        // mIsSaveInProgress was cleared, so retrying after IllegalStateException starts a new save.
        shadowFragment.setThrowIllegalStateOnApply(false);
        Runnable secondOnReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(secondOnReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());

        FakePdfWriteHandle currentHandle = new FakePdfWriteHandle();
        currentHandle.mResult = Unit.INSTANCE;
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(currentHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(currentHandle.mWriteToCalled);
        assertTrue(currentHandle.mClosed);
        verify(firstOnReady, never()).run();
        verify(secondOnReady).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testApplyDraftEdits_ThrowsIllegalStateExceptionForStaleGen_PreservesPendingSave() {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);
        ShadowEditablePdfViewerFragment shadowFragment = addFragmentWithUnsavedChanges();

        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertEquals(1, shadowFragment.getApplyDraftEditsCallCount());
        int currentGeneration = mPdfCoordinator.getSaveGeneration();

        // A stale applyDraftEditsForGeneration() that throws IllegalStateException must restore
        // the tracked pending save generation and must not report a save failure.
        shadowFragment.setThrowIllegalStateOnApply(true);
        ShadowToast.reset();
        ToastManager.resetForTesting();
        mPdfCoordinator.mChromePdfViewerFragment.applyDraftEditsForGeneration(
                currentGeneration - 1);
        assertNull(ShadowToast.getLatestToast());

        shadowFragment.setThrowIllegalStateOnApply(false);
        FakePdfWriteHandle currentHandle = new FakePdfWriteHandle();
        currentHandle.mResult = Unit.INSTANCE;
        mPdfCoordinator.mChromePdfViewerFragment.onApplyEditsSuccess(currentHandle);
        ShadowLooper.idleMainLooper();

        assertTrue(currentHandle.mWriteToCalled);
        assertTrue(currentHandle.mClosed);
        verify(onReady).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_NullContext_NotifiesSaveFailed() throws Exception {
        PdfActionsDelegate mockDelegate = Mockito.mock(PdfActionsDelegate.class);
        when(mockDelegate.getSaveGeneration()).thenReturn(7);
        TestChromePdfViewerFragment fragment = new TestChromePdfViewerFragment(mockDelegate);
        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();

        fragment.onApplyEditsSuccess(fakeHandle);

        verify(mockDelegate).onPdfEditsSaveFailed(7);
        assertTrue(fakeHandle.mClosed);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_AfterPerformReload_DetachedFragmentDoesNotNotifySaveFailed()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        PdfCoordinator.ChromePdfViewerFragment oldFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(oldFragment, "test_pdf_tag")
                .commitNow();

        mPdfCoordinator.reload();
        assertNull(oldFragment.getDelegate());

        // Start a new save on the replacement fragment to confirm a stale callback does not reset
        // its pending print state or show a spurious toast.
        PdfCoordinator.ChromePdfViewerFragment newFragment =
                mPdfCoordinator.mChromePdfViewerFragment;
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(newFragment, "test_pdf_tag_reloaded")
                .commitNow();
        ShadowEditablePdfViewerFragment newShadowFragment = Shadow.extract(newFragment);
        newShadowFragment.setHasUnsavedChanges(true);
        Runnable onReady = Mockito.mock(Runnable.class);
        assertTrue(mPdfCoordinator.onStartingPrint(onReady));
        assertTrue(newShadowFragment.wasApplyDraftEditsCalled());
        verify(onReady, never()).run();

        ShadowToast.reset();
        ToastManager.resetForTesting();

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        oldFragment.onApplyEditsSuccess(fakeHandle);

        assertTrue(fakeHandle.mClosed);
        assertNull(ShadowToast.getLatestToast());

        File tempFile = File.createTempFile("test_reload_new_save", ".pdf");
        tempFile.deleteOnExit();
        mPdfCoordinator.onPdfEditsSaved(
                tempFile, /* pfd= */ null, mPdfCoordinator.getSaveGeneration(), () -> {});
        ShadowLooper.idleMainLooper();

        verify(onReady).run();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INLINE_PDF_V2)
    @Config(shadows = {ShadowEditablePdfViewerFragment.class})
    public void testOnApplyEditsSuccess_AfterDestroy_DetachedFragmentDoesNotNotifySaveFailed()
            throws Exception {
        createPdfCoordinator();
        mPdfCoordinator.onDownloadComplete(mFilePath, PDF_TITLE);

        PdfCoordinator.ChromePdfViewerFragment fragment = mPdfCoordinator.mChromePdfViewerFragment;
        mActivity
                .getSupportFragmentManager()
                .beginTransaction()
                .add(fragment, "test_pdf_tag")
                .commitNow();

        ShadowToast.reset();
        ToastManager.resetForTesting();

        mPdfCoordinator.destroy();
        assertNull(fragment.getDelegate());

        FakePdfWriteHandle fakeHandle = new FakePdfWriteHandle();
        fragment.onApplyEditsSuccess(fakeHandle);

        assertTrue(fakeHandle.mClosed);
        assertNull(ShadowToast.getLatestToast());
    }

    public static class FakePdfWriteHandle implements PdfWriteHandle {
        public boolean mClosed;
        public boolean mWriteToCalled;
        public ParcelFileDescriptor mDestination;
        public Continuation<? super Unit> mContinuation;
        public Object mResult = IntrinsicsKt.getCOROUTINE_SUSPENDED();

        @Override
        public Object writeTo(
                ParcelFileDescriptor destination, Continuation<? super Unit> continuation) {
            mWriteToCalled = true;
            mDestination = destination;
            mContinuation = continuation;
            try {
                new FileOutputStream(destination.getFileDescriptor()).write(new byte[] {1, 2, 3});
            } catch (Exception ignored) {
            }
            return mResult;
        }

        @Override
        public void close() throws IOException {
            mClosed = true;
        }
    }

    @Implements(ParcelFileDescriptor.class)
    public static class CustomShadowParcelFileDescriptor extends ShadowParcelFileDescriptor {
        @Implementation
        protected static ParcelFileDescriptor fromFd(int fd) throws IOException {
            File tempFile = File.createTempFile("shadow_pfd", ".pdf");
            tempFile.deleteOnExit();
            return ParcelFileDescriptor.open(tempFile, ParcelFileDescriptor.MODE_READ_ONLY);
        }

        @Implementation
        public int detachFd() {
            return 1023;
        }
    }

    private static class TestContentProvider extends ContentProvider {
        private final @Nullable ParcelFileDescriptor mPfd;
        private final @Nullable File mFile;
        private @Nullable String mLastOpenMode;

        TestContentProvider(ParcelFileDescriptor pfd) {
            mPfd = pfd;
            mFile = null;
        }

        TestContentProvider(File file) {
            mPfd = null;
            mFile = file;
        }

        @Nullable String getLastOpenMode() {
            return mLastOpenMode;
        }

        @Override
        public boolean onCreate() {
            return true;
        }

        @Override
        public Cursor query(
                Uri uri,
                String[] projection,
                String selection,
                String[] selectionArgs,
                String sortOrder) {
            return null;
        }

        @Override
        public String getType(Uri uri) {
            return null;
        }

        @Override
        public Uri insert(Uri uri, ContentValues values) {
            return null;
        }

        @Override
        public int delete(Uri uri, String selection, String[] selectionArgs) {
            return 0;
        }

        @Override
        public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
            return 0;
        }

        @Override
        public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
            mLastOpenMode = mode;
            if (mFile != null) {
                if ("wt".equals(mode) || "rwt".equals(mode)) {
                    try {
                        new FileOutputStream(mFile, /* append= */ false).close();
                    } catch (IOException e) {
                        throw new FileNotFoundException(e.getMessage());
                    }
                    return ParcelFileDescriptor.open(mFile, ParcelFileDescriptor.MODE_READ_WRITE);
                }
                if ("w".equals(mode) || "rw".equals(mode)) {
                    return ParcelFileDescriptor.open(mFile, ParcelFileDescriptor.MODE_READ_WRITE);
                }
                if ("r".equals(mode)) {
                    return ParcelFileDescriptor.open(mFile, ParcelFileDescriptor.MODE_READ_ONLY);
                }
            }
            if ("w".equals(mode)
                    || "wt".equals(mode)
                    || "rw".equals(mode)
                    || "rwt".equals(mode)
                    || "r".equals(mode)) {
                return mPfd;
            }
            return super.openFile(uri, mode);
        }
    }
}
