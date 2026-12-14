// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.screenshotprovider;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.net.Uri;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.ContextUtils;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.JUnitTestGURLs;

import java.util.function.Supplier;

/** Unit tests for {@link ScreenshotUriProvider}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ScreenshotUriProviderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    private static final String TARGET_PACKAGE = "com.example.app";

    @Mock private Tab mTab;
    @Mock private WebContents mWebContents;
    @Mock private RenderCoordinatesImpl mRenderCoordinates;
    @Mock private Context mContext;
    private Supplier<@Nullable Tab> mTabSupplier;

    @Before
    public void setUp() {
        mTabSupplier = () -> mTab;
        RenderCoordinatesImpl.setInstanceForTesting(mRenderCoordinates);
        ContextUtils.initApplicationContextForTests(mContext);
    }

    @After
    public void tearDown() {
        ScreenshotUriProvider.clearCachedContent(null);
    }

    private void setUpScreenshotRequest() {
        doReturn(mWebContents).when(mTab).getWebContents();
        doReturn(JUnitTestGURLs.URL_1).when(mTab).getUrl();
        when(mRenderCoordinates.getScrollXPixInt()).thenReturn(100);
        when(mRenderCoordinates.getScrollYPixInt()).thenReturn(200);
        when(mContext.getPackageName()).thenReturn("org.chromium.chrome.test");
    }

    @Test
    public void testGetScreenshotUri_Success() {
        setUpScreenshotRequest();
        Uri uri = ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        assertNotNull(uri);
        verify(mContext).grantUriPermission(eq(TARGET_PACKAGE), eq(uri), anyInt());
    }

    @Test
    public void testGetScreenshotUri_Reuse() {
        setUpScreenshotRequest();
        Uri uri1 =
                ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        assertNotNull(uri1);

        Uri uri2 =
                ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        assertSame(uri1, uri2);

        verify(mContext, times(1)).grantUriPermission(any(), any(), anyInt());
    }

    @Test
    public void testGetScreenshotUri_NewStateOnUrlChange() {
        setUpScreenshotRequest();
        Uri uri1 =
                ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);

        doReturn(JUnitTestGURLs.URL_2).when(mTab).getUrl();
        Uri uri2 =
                ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);

        assertNotNull(uri2);
        assertNotNull(uri1);
        assertEquals(false, uri1.equals(uri2));
        verify(mContext, times(2)).grantUriPermission(eq(TARGET_PACKAGE), any(), anyInt());
    }

    @Test
    public void testGetInvocationState() {
        setUpScreenshotRequest();
        Uri uri = ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        String invocationId = uri.getLastPathSegment();

        ScreenshotInvocationState state = ScreenshotUriProvider.getInvocationState(invocationId);
        assertNotNull(state);
        assertEquals(invocationId, state.getInvocationId());
    }

    @Test
    public void testGetInvocationState_NotFound() {
        assertNull(ScreenshotUriProvider.getInvocationState("non-existent"));
    }

    @Test
    public void testClearCachedContent() {
        setUpScreenshotRequest();
        Uri uri = ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        String invocationId = uri.getLastPathSegment();

        ScreenshotUriProvider.clearCachedContent(invocationId);

        assertNull(ScreenshotUriProvider.getInvocationState(invocationId));
        verify(mContext).revokeUriPermission(eq(uri), anyInt());
    }

    @Test
    public void testGetScreenshotUriForCurrentTabLogsSuccessMetric() {
        setUpScreenshotRequest();
        ScreenshotUriProvider.clearCachedContent(null);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.ScreenshotUriProvider.Events",
                        ScreenshotContentProviderMetrics.ScreenshotUriProviderEvent
                                .GET_CONTENT_URI_SUCCESS);
        ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        watcher.assertExpected();
    }

    @Test
    public void testGetScreenshotUriForCurrentTabLogsReusedMetric() {
        setUpScreenshotRequest();
        ScreenshotUriProvider.clearCachedContent(null);
        ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.ScreenshotUriProvider.Events",
                        ScreenshotContentProviderMetrics.ScreenshotUriProviderEvent
                                .GET_CONTENT_URI_REUSED);
        ScreenshotUriProvider.getScreenshotUriForCurrentTab(mTabSupplier, TARGET_PACKAGE);
        watcher.assertExpected();
    }

    @Test
    public void testGetScreenshotUriForCurrentTabLogsFailedMetric() {
        ScreenshotUriProvider.clearCachedContent(null);
        var watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.ScreenshotUriProvider.Events",
                        ScreenshotContentProviderMetrics.ScreenshotUriProviderEvent
                                .GET_CONTENT_URI_FAILED);
        ScreenshotUriProvider.getScreenshotUriForCurrentTab(SupplierUtils.ofNull(), TARGET_PACKAGE);
        watcher.assertExpected();
    }
}
