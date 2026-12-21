// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.stylus_handwriting;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.Mockito.doCallRealMethod;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.content.Context;
import android.os.Build;
import android.view.PointerIcon;

import androidx.annotation.RequiresApi;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Feature;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.ViewAndroidDelegate;

/**
 * Tests for StylusWritingController. Specifically how it handles whether to show a stylus hover
 * icon or not.
 */
@RunWith(BaseRobolectricTestRunner.class)
@RequiresApi(api = Build.VERSION_CODES.TIRAMISU)
public class StylusWritingControllerTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private final Context mContext =
            InstrumentationRegistry.getInstrumentation().getTargetContext();
    private StylusWritingController mStylusWritingController;
    private ViewAndroidDelegate mViewAndroidDelegate;
    private PointerIcon mPointerIcon;
    @Mock private WebContents mWebContents;

    @Before
    public void setUp() {
        // Use a pointer type different to the default and different to what's used in production.
        mPointerIcon = PointerIcon.getSystemIcon(mContext, PointerIcon.TYPE_GRAB);
        mStylusWritingController =
                StylusWritingController.createControllerForTests(mContext, mPointerIcon);

        mViewAndroidDelegate = ViewAndroidDelegate.createBasicDelegate(null);
        mViewAndroidDelegate = spy(mViewAndroidDelegate);
        doCallRealMethod().when(mViewAndroidDelegate).notifyHoverActionStylusWritable(anyBoolean());
        doCallRealMethod().when(mViewAndroidDelegate).setShouldShowStylusHoverIconCallback(any());

        doReturn(mViewAndroidDelegate).when(mWebContents).getViewAndroidDelegate();
        mStylusWritingController.onWebContentsChanged(mWebContents);
        // onWebContentsChanged causes this to be posted. Use RobolectricUtil to wait until it has
        // been run.
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mViewAndroidDelegate).setShouldShowStylusHoverIconCallback(any());
    }

    @Test
    @Feature({"Stylus Handwriting"})
    public void testStylusWritableUpdatesIcon() {
        mViewAndroidDelegate.notifyHoverActionStylusWritable(true);
        assertEquals(mPointerIcon, mStylusWritingController.resolvePointerIcon());
        mViewAndroidDelegate.notifyHoverActionStylusWritable(false);
        assertNull(mStylusWritingController.resolvePointerIcon());
    }

    @Test
    @Feature({"Stylus Handwriting"})
    public void testWindowFocusChangeUpdatesCallback() {
        mStylusWritingController.onWindowFocusChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mViewAndroidDelegate, times(2)).setShouldShowStylusHoverIconCallback(any());
    }

    @Test
    @Feature({"Stylus Handwriting"})
    public void testWebContentsDestroyedBeforeCallbackRuns_doesNotSetCallback() {
        WebContents webContents = org.mockito.Mockito.mock(WebContents.class);
        ViewAndroidDelegate delegate = spy(ViewAndroidDelegate.createBasicDelegate(null));
        doReturn(delegate).when(webContents).getViewAndroidDelegate();

        mStylusWritingController.onWebContentsChanged(webContents);
        doReturn(true).when(webContents).isDestroyed();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(delegate, never()).setShouldShowStylusHoverIconCallback(any());
    }

    @Test
    @Feature({"Stylus Handwriting"})
    public void testViewAndroidDelegateBecomesNullBeforeCallbackRuns_doesNotThrow() {
        doReturn(null).when(mWebContents).getViewAndroidDelegate();

        mStylusWritingController.onWindowFocusChanged(true);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mViewAndroidDelegate, times(1)).setShouldShowStylusHoverIconCallback(any());
    }

    @Test
    @Feature({"Stylus Handwriting"})
    public void testDestroy_skipsPendingCallback() {
        mStylusWritingController.onWindowFocusChanged(true);
        mStylusWritingController.destroy();
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mViewAndroidDelegate, times(1)).setShouldShowStylusHoverIconCallback(any());
    }
}
