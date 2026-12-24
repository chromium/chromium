// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.offscreen_rendering;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.Manifest;
import android.content.pm.PackageManager;
import android.util.DisplayMetrics;

import org.jni_zero.JniUniquePtr;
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
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;

/** Unit tests for {@link OffscreenRenderingManager}. */
@RunWith(BaseRobolectricTestRunner.class)
public class OffscreenRenderingManagerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private OffscreenRenderingManager.Natives mNativeMock;

    @Mock(extraInterfaces = WebContentsObserver.Observable.class)
    private WebContents mWebContents1;

    @Mock(extraInterfaces = WebContentsObserver.Observable.class)
    private WebContents mWebContents2;

    @Mock private Tab mTab;
    @Mock private ViewAndroidDelegate mViewAndroidDelegate;
    @Mock private WindowAndroid mOtherWindow;

    @Mock
    private JniUniquePtr<OffscreenRenderingManager.NativeOffscreenRenderingManagerAndroid>
            mNativePtr;

    @Captor private ArgumentCaptor<TabObserver> mTabObserverCaptor;
    @Captor private ArgumentCaptor<WebContentsObserver> mWebContentsObserverCaptor;

    private OffscreenRenderingManager mManager;

    @Before
    public void setUp() {
        OffscreenRenderingManagerJni.setInstanceForTesting(mNativeMock);
        when(mNativeMock.init(any(), anyInt(), anyInt())).thenReturn(mNativePtr);

        mManager = OffscreenRenderingManager.getInstance();
    }

    @After
    public void tearDown() {
        mManager.resetForTesting();
    }

    @Test
    public void testAcquireAndCloseForStandaloneWebContents() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);

        OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(hold);
        assertTrue(hold.isActive());

        WindowAndroid window = mManager.getOffscreenWindow();
        verify(mNativeMock).init(eq(window), eq(1), eq(1));
        verify(mWebContents1).setSize(800, 600);
        verify(mNativeMock)
                .startOffscreenRendering(eq(mNativePtr), eq(mWebContents1), eq(800), eq(600));
        verify(mWebContents1).setTopLevelNativeWindow(window);
        verify(mWebContents1).updateWebContentsVisibility(Visibility.VISIBLE);

        when(mWebContents1.getTopLevelNativeWindow()).thenReturn(window);
        hold.close();
        assertFalse(hold.isActive());

        verify(mNativeMock).stopOffscreenRendering(eq(mNativePtr), eq(mWebContents1));
        verify(mWebContents1).setTopLevelNativeWindow(isNull());
        verify(mNativePtr).destroy();
        // Offscreen window remains alive after compositor teardown for future tab builders.
        assertSame(window, mManager.getOffscreenWindow());
    }

    @Test
    public void testCloseForStandaloneWebContents_skipsClearingDifferentWindow() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);

        OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(hold);

        when(mWebContents1.getTopLevelNativeWindow()).thenReturn(mOtherWindow);
        hold.close();
        assertFalse(hold.isActive());

        verify(mNativeMock).stopOffscreenRendering(eq(mNativePtr), eq(mWebContents1));
        verify(mWebContents1, never()).setTopLevelNativeWindow(isNull());
        verify(mNativePtr).destroy();
    }

    @Test
    public void testAcquireForStandaloneWebContents_setsDelegatesWhenNull() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(null);

        try (OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 400, 300)) {
            assertNotNull(hold);
            verify(mWebContents1).setDelegates(eq(""), any(), isNull(), any(), any());
            verify(mNativeMock)
                    .startOffscreenRendering(eq(mNativePtr), eq(mWebContents1), eq(400), eq(300));
        }
    }

    @Test
    public void testAcquire_nullDestroyedOrStaleTabWebContentsReturnsNull() {
        assertNull(mManager.acquire(null, 400, 300));

        when(mWebContents1.isDestroyed()).thenReturn(true);
        assertNull(mManager.acquire(mWebContents1, 400, 300));

        when(mWebContents1.isDestroyed()).thenReturn(false);
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.isDestroyed()).thenReturn(true);
        assertNull(mManager.acquire(mWebContents1, 400, 300));

        // Live Tab whose current WebContents no longer matches the requested WebContents.
        when(mTab.isDestroyed()).thenReturn(false);
        when(mTab.getWebContents()).thenReturn(mWebContents2);
        assertNull(mManager.acquire(mWebContents1, 400, 300));

        verify(mNativeMock, never()).startOffscreenRendering(any(), any(), anyInt(), anyInt());
        verify(mTab, never()).startOffscreenRendering();
    }

    @Test
    public void testAcquire_nonPositiveDimensionsFallBackToDisplayMetrics() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);
        DisplayMetrics metrics =
                ContextUtils.getApplicationContext().getResources().getDisplayMetrics();
        int expectedWidth = Math.max(1, metrics.widthPixels);
        int expectedHeight = Math.max(1, metrics.heightPixels);

        try (OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 0, 0)) {
            assertNotNull(hold);
            verify(mWebContents1).setSize(expectedWidth, expectedHeight);
            verify(mNativeMock)
                    .startOffscreenRendering(
                            eq(mNativePtr),
                            eq(mWebContents1),
                            eq(expectedWidth),
                            eq(expectedHeight));
        }
    }

    @Test
    public void testMultipleCallersOnSamePage_refCountsAndRestoresSize() {
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);

        OffscreenRenderingManager.Hold hold1 = mManager.acquire(mWebContents1, 800, 600);
        OffscreenRenderingManager.Hold hold2 = mManager.acquire(mWebContents1, 1080, 1920);
        assertNotNull(hold1);
        assertNotNull(hold2);

        verify(mTab, times(1)).startOffscreenRendering();
        verify(mWebContents1).setSize(1080, 1920);
        verify(mNativeMock)
                .startOffscreenRendering(eq(mNativePtr), eq(mWebContents1), eq(1080), eq(1920));

        // Closing newest hold restores previous active hold's size.
        hold2.close();
        verify(mTab, never()).stopOffscreenRendering();
        verify(mNativePtr, never()).destroy();
        verify(mWebContents1, times(2)).setSize(800, 600);

        hold1.close();
        verify(mTab, times(1)).stopOffscreenRendering();
        verify(mNativePtr, times(1)).destroy();
    }

    @Test
    public void testClosingNonLatestHold_doesNotReapplySize() {
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);

        OffscreenRenderingManager.Hold hold1 = mManager.acquire(mWebContents1, 800, 600);
        OffscreenRenderingManager.Hold hold2 = mManager.acquire(mWebContents1, 1080, 1920);
        assertNotNull(hold1);
        assertNotNull(hold2);

        // Closing the older hold keeps the newer hold's size active without re-applying it.
        hold1.close();
        verify(mTab, never()).stopOffscreenRendering();
        verify(mNativePtr, never()).destroy();
        verify(mWebContents1, times(1)).setSize(800, 600);
        verify(mWebContents1, times(1)).setSize(1080, 1920);
        verify(mNativeMock, times(1))
                .startOffscreenRendering(eq(mNativePtr), eq(mWebContents1), eq(1080), eq(1920));

        hold2.close();
        verify(mTab, times(1)).stopOffscreenRendering();
        verify(mNativePtr, times(1)).destroy();
    }

    @Test
    public void testMultiplePages_compositorStaysAliveUntilLastPageCloses() {
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);
        when(mWebContents2.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);

        OffscreenRenderingManager.Hold standaloneHold = mManager.acquire(mWebContents2, 800, 600);
        OffscreenRenderingManager.Hold tabHold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(standaloneHold);
        assertNotNull(tabHold);

        tabHold.close();
        verify(mNativePtr, never()).destroy();

        when(mWebContents2.getTopLevelNativeWindow()).thenReturn(mManager.getOffscreenWindow());
        standaloneHold.close();
        verify(mNativePtr, times(1)).destroy();
    }

    @Test
    public void testAcquire_promotesStandalonePageToTabOnReacquire() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);
        when(mWebContents1.getTopLevelNativeWindow()).thenReturn(mOtherWindow);

        OffscreenRenderingManager.Hold standaloneHold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(standaloneHold);
        verify(mTab, never()).startOffscreenRendering();

        // Adopt the standalone WebContents into a Tab, then re-acquire with matching size.
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);
        OffscreenRenderingManager.Hold tabHold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(tabHold);
        verify(mTab, times(1)).startOffscreenRendering();
        verify(mWebContents1, times(2)).setTopLevelNativeWindow(mManager.getOffscreenWindow());

        when(mWebContents1.getTopLevelNativeWindow()).thenReturn(mManager.getOffscreenWindow());
        standaloneHold.close();
        verify(mTab, never()).stopOffscreenRendering();

        tabHold.close();
        verify(mTab, times(1)).stopOffscreenRendering();
        verify(mWebContents1, never()).setTopLevelNativeWindow(isNull());
        verify(mNativePtr, times(1)).destroy();
    }

    @Test
    public void testAcquire_bouncesTopLevelWindowWhenAlreadyOffscreenWindow() {
        WindowAndroid offscreenWindow = mManager.getOffscreenWindow();
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);
        when(mWebContents1.getTopLevelNativeWindow()).thenReturn(offscreenWindow);

        try (OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 800, 600)) {
            assertNotNull(hold);
            InOrder inOrder = inOrder(mWebContents1);
            inOrder.verify(mWebContents1).setTopLevelNativeWindow(isNull());
            inOrder.verify(mWebContents1).setTopLevelNativeWindow(offscreenWindow);
        }
    }

    @Test
    public void testWebContentsDestroyed_autoRevokesHold() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);

        OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(hold);
        verify((WebContentsObserver.Observable) mWebContents1)
                .addObserver(mWebContentsObserverCaptor.capture());

        when(mWebContents1.isDestroyed()).thenReturn(true);
        mWebContentsObserverCaptor.getValue().webContentsDestroyed();

        assertFalse(hold.isActive());
        verify(mNativePtr).destroy();
        hold.close();
    }

    @Test
    public void testTabDestroyed_autoRevokesHold() {
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);

        OffscreenRenderingManager.Hold hold = mManager.acquire(mWebContents1, 800, 600);
        assertNotNull(hold);
        verify(mTab).addObserver(mTabObserverCaptor.capture());

        when(mTab.isDestroyed()).thenReturn(true);
        mTabObserverCaptor.getValue().onDestroyed(mTab);

        assertFalse(hold.isActive());
        verify(mTab, never()).stopOffscreenRendering();
        verify(mNativePtr).destroy();
        hold.close();
    }

    @Test
    public void testReentrantTabDestructionDuringAttach_returnsNullAndCleansUp() {
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);
        doAnswer(
                        invocation -> {
                            when(mTab.isDestroyed()).thenReturn(true);
                            mTabObserverCaptor.getValue().onDestroyed(mTab);
                            return null;
                        })
                .when(mTab)
                .startOffscreenRendering();

        doAnswer(invocation -> null).when(mTab).addObserver(mTabObserverCaptor.capture());

        assertNull(mManager.acquire(mWebContents1, 800, 600));
        verify(mWebContents1, never()).setTopLevelNativeWindow(any());
        verify(mNativePtr).destroy();
    }

    @Test
    public void testCompositorReinitializesWithSameWindowAfterIdleTeardown() {
        when(mWebContents1.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);

        WindowAndroid firstWindow;
        try (OffscreenRenderingManager.Hold hold1 = mManager.acquire(mWebContents1, 800, 600)) {
            assertNotNull(hold1);
            firstWindow = mManager.getOffscreenWindow();
        }
        verify(mNativePtr, times(1)).destroy();

        try (OffscreenRenderingManager.Hold hold2 = mManager.acquire(mWebContents1, 800, 600)) {
            assertNotNull(hold2);
            assertSame(firstWindow, mManager.getOffscreenWindow());
            verify(mNativeMock, times(2)).init(eq(firstWindow), eq(1), eq(1));
        }
    }

    @Test
    @SuppressWarnings("deprecation")
    public void testLegacyShims_startStopDestroyAndEvictOnTabDestruction() {
        when(mNativeMock.getTabForWebContents(mWebContents1)).thenReturn(mTab);
        when(mTab.getWebContents()).thenReturn(mWebContents1);
        when(mWebContents2.getViewAndroidDelegate()).thenReturn(mViewAndroidDelegate);

        // Repeat startOffscreenRendering on an active Tab is a no-op; stop closes it.
        mManager.startOffscreenRendering(mTab, 800, 600);
        mManager.startOffscreenRendering(mTab, 1080, 1920);
        verify(mTab, times(1)).startOffscreenRendering();
        verify(mWebContents1, never()).setSize(1080, 1920);
        mManager.stopOffscreenRendering(mTab);
        verify(mTab, times(1)).stopOffscreenRendering();
        verify(mNativePtr, times(1)).destroy();

        // Destroying the Tab revokes and evicts the legacy hold without needing stop.
        mManager.startOffscreenRendering(mTab, 800, 600);
        verify(mTab, times(2)).addObserver(mTabObserverCaptor.capture());
        when(mTab.isDestroyed()).thenReturn(true);
        mTabObserverCaptor.getValue().onDestroyed(mTab);
        verify(mNativePtr, times(2)).destroy();

        // Standalone legacy start/stop + destroy() delegating to resetForTesting().
        mManager.startOffscreenRenderingForWebContents(mWebContents2, 400, 300);
        mManager.stopOffscreenRendering(mWebContents2);
        verify(mNativePtr, times(3)).destroy();

        mManager.startOffscreenRenderingForWebContents(mWebContents2, 400, 300);
        mManager.destroy();
        verify(mNativePtr, times(4)).destroy();
    }

    @Test
    public void testOffscreenWindowAndroidPermissionDelegate() {
        WindowAndroid window = mManager.getOffscreenWindow();
        assertNotNull(window);

        assertFalse(window.hasPermission(Manifest.permission.ACCESS_FINE_LOCATION));
        Shadows.shadowOf(RuntimeEnvironment.getApplication())
                .grantPermissions(Manifest.permission.ACCESS_FINE_LOCATION);
        assertTrue(window.hasPermission(Manifest.permission.ACCESS_FINE_LOCATION));

        assertFalse(window.canRequestPermission(Manifest.permission.ACCESS_FINE_LOCATION));

        boolean expectedPolicyRevoked =
                ContextUtils.getApplicationContext()
                        .getPackageManager()
                        .isPermissionRevokedByPolicy(
                                Manifest.permission.ACCESS_FINE_LOCATION,
                                ContextUtils.getApplicationContext().getPackageName());
        assertEquals(
                expectedPolicyRevoked,
                window.isPermissionRevokedByPolicy(Manifest.permission.ACCESS_FINE_LOCATION));

        int[] grantedResults = new int[1];
        window.requestPermissions(
                new String[] {Manifest.permission.ACCESS_FINE_LOCATION},
                (permissions, grantResults) -> grantedResults[0] = grantResults[0]);
        assertEquals(PackageManager.PERMISSION_DENIED, grantedResults[0]);
        assertFalse(window.handlePermissionResult(0, new String[0], new int[0]));
    }
}
