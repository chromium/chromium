// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNullableObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;

/** Unit tests for {@link CoBrowseCloseWatcherBackPressHandler}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CoBrowseCloseWatcherBackPressHandlerUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mFocusedFrame;

    private final SettableNullableObservableSupplier<WebContents> mWebContentsSupplier =
            ObservableSuppliers.createNullable();
    private CoBrowseCloseWatcherBackPressHandler mHandler;

    @Before
    public void setUp() {
        when(mWebContents.getFocusedFrame()).thenReturn(mFocusedFrame);
        when(mFocusedFrame.isCloseWatcherActive()).thenReturn(true);
        mWebContentsSupplier.set(mWebContents);
        mHandler = new CoBrowseCloseWatcherBackPressHandler(mWebContentsSupplier);
    }

    private boolean intercepts() {
        return mHandler.getBackPressStateSupplier().get();
    }

    @Test
    public void testInterceptsOnlyWhileActive() {
        assertFalse(intercepts());

        mHandler.setActive(true);
        assertTrue(intercepts());

        mHandler.setActive(false);
        assertFalse(intercepts());
    }

    @Test
    public void testCloseSignalInterceptStatusChange() {
        mHandler.setActive(true);
        when(mFocusedFrame.isCloseWatcherActive()).thenReturn(false);
        mHandler.didChangeCloseSignalInterceptStatus();
        assertFalse(intercepts());

        when(mFocusedFrame.isCloseWatcherActive()).thenReturn(true);
        mHandler.didChangeCloseSignalInterceptStatus();
        assertTrue(intercepts());
    }

    @Test
    public void testWebContentsChange() {
        mHandler.setActive(true);
        mWebContentsSupplier.set(null);
        assertFalse(intercepts());

        mWebContentsSupplier.set(mWebContents);
        assertTrue(intercepts());

        when(mWebContents.isDestroyed()).thenReturn(true);
        mHandler.didChangeCloseSignalInterceptStatus();
        assertFalse(intercepts());
    }

    @Test
    public void testHandleBackPress_SignalsCloseWatcher() {
        mHandler.setActive(true);
        assertTrue(mHandler.onBackPressed());
        verify(mFocusedFrame).signalCloseWatcherIfActive();
    }

    @Test
    public void testHandleBackPress_FailsAndResyncsWithoutCloseWatcher() {
        mHandler.setActive(true);
        // The CloseWatcher went away without a status update.
        when(mFocusedFrame.isCloseWatcherActive()).thenReturn(false);
        assertTrue(intercepts());

        assertFalse(mHandler.onBackPressed());
        verify(mFocusedFrame, never()).signalCloseWatcherIfActive();
        assertFalse(intercepts());
    }

    @Test
    public void testDestroy() {
        mHandler.setActive(true);
        mHandler.destroy();
        assertFalse(intercepts());

        // No longer observes the WebContents supplier or reactivates on late calls.
        mWebContentsSupplier.set(null);
        mWebContentsSupplier.set(mWebContents);
        mHandler.setActive(true);
        mHandler.didChangeCloseSignalInterceptStatus();
        assertFalse(intercepts());
        assertFalse(mHandler.onBackPressed());
        verify(mFocusedFrame, never()).signalCloseWatcherIfActive();
    }
}
