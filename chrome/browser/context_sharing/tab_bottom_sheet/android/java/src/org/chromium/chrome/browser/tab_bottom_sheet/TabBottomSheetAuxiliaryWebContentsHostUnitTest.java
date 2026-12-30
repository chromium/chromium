// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab_bottom_sheet;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.graphics.Color;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.components.thinwebview.ThinWebView;
import org.chromium.components.thinwebview.ThinWebViewFactory;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.KeyEventPreHandleResult;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.base.WindowAndroid.KeyboardShortcutsDelegate;

import java.lang.ref.WeakReference;

/** Unit tests for {@link TabBottomSheetAuxiliaryWebContentsHost}. */
@RunWith(BaseRobolectricTestRunner.class)
public class TabBottomSheetAuxiliaryWebContentsHostUnitTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private WindowAndroid mWindowAndroid;
    @Mock private WindowAndroid mThinWindowAndroid;
    @Mock private ThinWebView mThinWebView;
    @Mock private WebContents mWebContents;

    private ActivityController<KeyboardShortcutsActivity> mActivityController;
    private KeyboardShortcutsActivity mActivity;
    private ContentView mContentView;
    private View mThinView;
    private TestAuxiliaryWebContentsHost mHost;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(KeyboardShortcutsActivity.class).setup();
        mActivity = mActivityController.get();
        mContentView = ContentView.createContentView(mActivity, /* webContents= */ null);
        mThinView = new View(mActivity);

        ThinWebViewFactory.setInstanceForTesting(mThinWebView);

        TabBottomSheetWebUi.setInTestModeForTesting();
        mHost =
                new TestAuxiliaryWebContentsHost(
                        mActivity, mWindowAndroid, Color.WHITE, mContentView);
    }

    @Test
    public void testAttach_ForwardsKeyboardShortcutsAndDisablesActionMode() {
        when(mThinWebView.getView()).thenReturn(mThinView);
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(mThinWindowAndroid);

        mHost.setWebContents(mWebContents);

        assertEquals(mWebContents, mHost.getWebContents());
        assertEquals(mThinView, mHost.getView());
        verify(mThinWebView).attachWebContents(eq(mWebContents), eq(mContentView), any());
        assertTrue(mHost.mDisableActionModeCalled);
        verify(mThinWindowAndroid).setKeyboardShortcutsDelegate(mActivity);
    }

    @Test
    public void testAttach_ReusesExistingViewAndroidDelegate() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        ViewGroup initialContainer = new FrameLayout(mActivity);
        ViewAndroidDelegate viewDelegate =
                ViewAndroidDelegate.createBasicDelegate(initialContainer);
        when(mWebContents.getViewAndroidDelegate()).thenReturn(viewDelegate);

        mHost.setWebContents(mWebContents);

        verify(mWebContents).setTopLevelNativeWindow(mWindowAndroid);
        assertEquals(mContentView, viewDelegate.getContainerView());
    }

    @Test
    public void testAttach_FinishingActivitySkipsCreation() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        mActivity.finish();

        mHost.setWebContents(mWebContents);

        assertNull(mHost.getWebContents());
        assertNull(mHost.getView());
        assertFalse(mHost.mCreateContentViewCalled);
        verify(mThinWebView, never()).attachWebContents(any(), any(), any());
    }

    @Test
    public void testDetach_ClearsWindowWhenStillOwned() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        ViewAndroidDelegate viewDelegate = ViewAndroidDelegate.createBasicDelegate(mContentView);
        when(mWebContents.getViewAndroidDelegate()).thenReturn(viewDelegate);

        mHost.setWebContents(mWebContents);
        mHost.setWebContents(null);

        assertNull(mHost.getWebContents());
        assertNull(mHost.getView());
        verify(mWebContents).setTopLevelNativeWindow(null);
        verify(mThinWebView).destroy();
    }

    @Test
    public void testDetach_DoesNotClearWindowWhenOwnedByAnotherView() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        ViewGroup otherContainer = new FrameLayout(mActivity);
        ViewAndroidDelegate viewDelegate = ViewAndroidDelegate.createBasicDelegate(mContentView);
        when(mWebContents.getViewAndroidDelegate()).thenReturn(viewDelegate);

        mHost.setWebContents(mWebContents);
        // Simulate another host taking ownership of the WebContents before detach.
        viewDelegate.setContainerView(otherContainer);
        mHost.setWebContents(null);

        verify(mWebContents, never()).setTopLevelNativeWindow(null);
        verify(mThinWebView).destroy();
    }

    @Test
    public void testDestroy_ReleasesWebContentsAndDestroysThinWebView() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(mActivity));
        mHost.setWebContents(mWebContents);
        mHost.destroy();

        assertNull(mHost.getWebContents());
        assertNull(mHost.getView());
        verify(mWebContents).setTopLevelNativeWindow(null);
        verify(mThinWebView).destroy();
    }

    @Test
    public void testAttach_IgnoredAfterDestroy() {
        mHost.destroy();
        mHost.setWebContents(mWebContents);

        assertNull(mHost.getWebContents());
        assertNull(mHost.getView());
        assertFalse(mHost.mCreateContentViewCalled);
        verify(mThinWebView, never()).attachWebContents(any(), any(), any());
    }

    @Test
    public void testAttach_DestroyedWebContentsSkipsCreation() {
        when(mWebContents.isDestroyed()).thenReturn(true);

        mHost.setWebContents(mWebContents);

        assertNull(mHost.getWebContents());
        assertNull(mHost.getView());
        assertFalse(mHost.mCreateContentViewCalled);
        verify(mThinWebView, never()).attachWebContents(any(), any(), any());
    }

    private static class KeyboardShortcutsActivity extends Activity
            implements KeyboardShortcutsDelegate {
        @Override
        public int preHandleKeyboardEvent(KeyEvent event) {
            return KeyEventPreHandleResult.NOT_HANDLED;
        }

        @Override
        public boolean handleKeyboardEvent(KeyEvent event) {
            return false;
        }
    }

    private static class TestAuxiliaryWebContentsHost
            extends TabBottomSheetAuxiliaryWebContentsHost {
        private final ContentView mContentView;
        boolean mCreateContentViewCalled;
        boolean mDisableActionModeCalled;

        TestAuxiliaryWebContentsHost(
                Context context,
                WindowAndroid windowAndroid,
                int backgroundColor,
                ContentView contentView) {
            super(context, windowAndroid, backgroundColor);
            mContentView = contentView;
        }

        @Override
        ContentView createContentView(Context context, WebContents webContents) {
            mCreateContentViewCalled = true;
            return mContentView;
        }

        @Override
        void disableActionModeSelectionMenu(WebContents webContents) {
            mDisableActionModeCalled = true;
        }
    }
}
