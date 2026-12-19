// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui.insets;

import static androidx.core.view.WindowInsetsCompat.Type.statusBars;
import static androidx.core.view.WindowInsetsCompat.Type.systemBars;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;

import android.app.Activity;
import android.content.Context;
import android.graphics.Rect;
import android.os.Build;
import android.os.Build.VERSION_CODES;
import android.view.WindowInsets;
import android.widget.LinearLayout;

import androidx.annotation.RequiresApi;
import androidx.core.graphics.Insets;
import androidx.core.view.DisplayCutoutCompat;
import androidx.core.view.WindowInsetsAnimationCompat;
import androidx.core.view.WindowInsetsAnimationCompat.BoundsCompat;
import androidx.core.view.WindowInsetsCompat;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.ui.base.ImmutableWeakReference;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.insets.InsetObserver.WindowInsetsAnimationListener;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer;
import org.chromium.ui.insets.InsetObserver.WindowInsetsConsumer.InsetConsumerSource;

import java.util.Collections;

/** Tests for {@link InsetObserver} class. */
@RunWith(BaseRobolectricTestRunner.class)
public class InsetObserverTest {
    private static class TestContentView extends LinearLayout {
        private boolean mHasWindowFocus = true;

        TestContentView() {
            super(ContextUtils.getApplicationContext());
        }

        // Prevents re-entry into InsetObserver#onApplyWindowInsets() via fitSystemWindows(), which
        // happens because tests call it directly rather than via dispatchApplyWindowInsets().
        @Override
        public WindowInsets onApplyWindowInsets(WindowInsets insets) {
            return WindowInsetsCompat.CONSUMED.toWindowInsets();
        }

        @Override
        public boolean hasWindowFocus() {
            return mHasWindowFocus;
        }

        void setHasWindowFocus(boolean hasWindowFocus) {
            mHasWindowFocus = hasWindowFocus;
        }
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    /** The rect values if the display cutout is present. */
    private static final Rect DISPLAY_CUTOUT_RECT = new Rect(1, 1, 1, 1);

    /** The rect values if there is no cutout. */
    private static final Rect NO_CUTOUT_RECT = new Rect(0, 0, 0, 0);

    private static final Rect CUTOUT_WITH_PARTIAL_SYSTEM_INSET_RECT = new Rect(1, 0, 1, 0);

    /* Extra insets that will be applied when e2e is enabled. */
    private static final int EDGE_TO_EDGE_LEFT_INSET = 2;
    private static final int EDGE_TO_EDGE_TOP_INSET = 2;
    private static final int EDGE_TO_EDGE_RIGHT_INSET = 2;
    private static final int EDGE_TO_EDGE_BOTTOM_INSET = 2;

    /** The rect values if the display cutout is present in edge-to-edge mode. */
    private static final Rect E2E_DISPLAY_CUTOUT_RECT = new Rect(1, 1, 1, 2);

    private static final Rect E2E_TOP_DISPLAY_CUTOUT_RECT = new Rect(1, 2, 1, 1);
    private static final Rect E2E_LEFT_DISPLAY_CUTOUT_RECT = new Rect(2, 1, 1, 1);
    private static final Rect E2E_RIGHT_DISPLAY_CUTOUT_RECT = new Rect(1, 1, 2, 1);

    /** The rect values if there is no cutout. */
    private static final Rect E2E_NO_CUTOUT_RECT = new Rect(0, 0, 0, 2);

    private static final Rect E2E_TOP_NO_CUTOUT_RECT = new Rect(0, 2, 0, 0);
    private static final Rect E2E_LEFT_NO_CUTOUT_RECT = new Rect(2, 0, 0, 0);
    private static final Rect E2E_RIGHT_NO_CUTOUT_RECT = new Rect(0, 0, 2, 0);

    private static final Insets SYSTEM_BAR_INSETS = Insets.of(1, 1, 1, 1);
    private static final Insets SYSTEM_BAR_INSETS_PARTIAL = Insets.of(0, 1, 0, 1);

    private static final Insets SYSTEM_BAR_INSETS_MODIFIED = Insets.of(1, 1, 1, 2);

    private static final Insets SYSTEM_GESTURES_INSETS = Insets.of(1, 1, 1, 1);
    private static final Insets SYSTEM_GESTURES_INSETS_MODIFIED = Insets.of(1, 1, 1, 2);

    private static final Insets MANDATORY_SYSTEM_GESTURES_INSETS = Insets.of(0, 1, 0, 1);
    private static final Insets MANDATORY_SYSTEM_GESTURES_INSETS_MODIFIED = Insets.of(0, 1, 0, 2);

    private static final Insets NAVIGATION_BAR_INSETS = Insets.of(0, 0, 0, 1);
    private static final Insets NAVIGATION_BAR_INSETS_MODIFIED = Insets.of(0, 0, 0, 2);

    private static final int STATUS_BAR_HEIGHT = 77;
    private static final int CUTOUT_SAFE_INSET_TOP = 80;

    @Mock private InsetObserver.WindowInsetObserver mObserver;

    @Mock private Context mContext;
    @Mock private WindowInsetsCompat mInsets;
    @Mock private WindowInsetsCompat mModifiedInsets;
    @Mock private WindowInsets mNonCompatInsets;
    @Mock private WindowInsets mModifiedNonCompatInsets;
    @Mock private WindowInsetsConsumer mInsetsConsumer1;
    @Mock private WindowInsetsConsumer mInsetsConsumer2;
    @Mock private WindowInsetsAnimationListener mInsetsAnimationListener;
    @Captor private ArgumentCaptor<WindowInsetsCompat> mInsetsCaptor;

    private TestContentView mContentView;
    private InsetObserver mInsetObserver;

    private void setCutout(boolean hasCutout) {
        DisplayCutoutCompat cutout =
                hasCutout ? new DisplayCutoutCompat(new Rect(1, 1, 1, 1), null) : null;
        doReturn(cutout).when(mInsets).getDisplayCutout();
        doReturn(Insets.of(DISPLAY_CUTOUT_RECT))
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.displayCutout());
    }

    @Before
    public void setUp() {
        mContentView = new TestContentView();
        doReturn(mNonCompatInsets).when(mInsets).toWindowInsets();
        doReturn(mModifiedNonCompatInsets).when(mModifiedInsets).toWindowInsets();

        doReturn(SYSTEM_BAR_INSETS).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        doReturn(NAVIGATION_BAR_INSETS)
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.navigationBars());
        doReturn(NAVIGATION_BAR_INSETS)
                .when(mInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());

        doReturn(MANDATORY_SYSTEM_GESTURES_INSETS)
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(MANDATORY_SYSTEM_GESTURES_INSETS_MODIFIED)
                .when(mModifiedInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());

        doReturn(SYSTEM_BAR_INSETS_MODIFIED)
                .when(mModifiedInsets)
                .getInsets(WindowInsetsCompat.Type.systemBars());
        doReturn(SYSTEM_GESTURES_INSETS)
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(SYSTEM_GESTURES_INSETS_MODIFIED)
                .when(mModifiedInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(NAVIGATION_BAR_INSETS_MODIFIED)
                .when(mModifiedInsets)
                .getInsets(WindowInsetsCompat.Type.navigationBars());
        doReturn(NAVIGATION_BAR_INSETS_MODIFIED)
                .when(mModifiedInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());

        mInsetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(mContentView),
                        new ImmutableWeakReference<>(mContext),
                        /* enableKeyboardOverlayMode= */ true,
                        /* enableExtraEdgeToEdgeLogging= */ false);
        mInsetObserver.addObserver(mObserver);
    }

    /** Test that applying new insets notifies observers. */
    @Test
    public void applyInsets_NotifiesObservers() {
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, times(1)).onInsetChanged();
        verify(mObserver, times(1))
                .onSystemGestureInsetsChanged(
                        SYSTEM_GESTURES_INSETS.left,
                        SYSTEM_GESTURES_INSETS.top,
                        SYSTEM_GESTURES_INSETS.right,
                        SYSTEM_GESTURES_INSETS.bottom);
        clearInvocations(mObserver);

        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        // Apply the insets a second time; the insets observer should still be notified.
        verify(mObserver, times(1)).onInsetChanged();
        // The gesture insets observer should not be notified.
        verify(mObserver, never())
                .onSystemGestureInsetsChanged(anyInt(), anyInt(), anyInt(), anyInt());
        clearInvocations(mObserver);

        mInsetObserver.onApplyWindowInsets(mContentView, mModifiedInsets);
        verify(mObserver, times(1)).onInsetChanged();
        verify(mObserver, times(1))
                .onSystemGestureInsetsChanged(
                        SYSTEM_GESTURES_INSETS_MODIFIED.left,
                        SYSTEM_GESTURES_INSETS_MODIFIED.top,
                        SYSTEM_GESTURES_INSETS_MODIFIED.right,
                        SYSTEM_GESTURES_INSETS_MODIFIED.bottom);
    }

    @Test
    public void applyInsets_withInsetConsumer() {
        mInsetObserver.addInsetsConsumer(mInsetsConsumer1, InsetConsumerSource.TEST_SOURCE);

        doReturn(mModifiedInsets).when(mInsetsConsumer1).onApplyWindowInsets(mContentView, mInsets);
        doReturn(Insets.of(14, 17, 31, 43))
                .when(mModifiedInsets)
                .getInsets(WindowInsetsCompat.Type.systemBars());

        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mInsetsConsumer1).onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, times(1)).onInsetChanged();
    }

    /** Test that consumed insets do not trigger observers. */
    @Test
    public void applyInsets_retriggerOnApplyWindowInsets() {
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, times(1)).onInsetChanged();

        doReturn(mModifiedInsets).when(mInsetsConsumer1).onApplyWindowInsets(mContentView, mInsets);
        doReturn(Insets.NONE).when(mModifiedInsets).getInsets(anyInt());
        mInsetObserver.addInsetsConsumer(mInsetsConsumer1, InsetConsumerSource.TEST_SOURCE);
        mInsetObserver.retriggerOnApplyWindowInsets();

        // Observer should be notified by the consumer change.
        verify(mObserver, times(2)).onInsetChanged();
    }

    @Test
    public void applyInsets_withMultipleInsetConsumers() {
        // Add consumers in reverse order of priority.
        mInsetObserver.addInsetsConsumer(
                mInsetsConsumer1, InsetConsumerSource.EDGE_TO_EDGE_LAYOUT_COORDINATOR);
        mInsetObserver.addInsetsConsumer(
                mInsetsConsumer2,
                InsetConsumerSource.DEFERRED_IME_WINDOW_INSET_APPLICATION_CALLBACK);

        // Assume that the higher priority |mInsetsConsumer2| consumes the system bars insets.
        doReturn(mModifiedInsets).when(mInsetsConsumer2).onApplyWindowInsets(mContentView, mInsets);
        doReturn(Insets.NONE).when(mModifiedInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        doReturn(mModifiedInsets)
                .when(mInsetsConsumer1)
                .onApplyWindowInsets(mContentView, mModifiedInsets);

        // Verify that consumed insets are forwarded to the lower priority |mInsetsConsumer1|.
        var insets = mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        assertEquals(
                "System bar insets should be empty.",
                Insets.NONE,
                insets.getInsets(WindowInsetsCompat.Type.systemBars()));
        verify(mInsetsConsumer2).onApplyWindowInsets(mContentView, mInsets);
        verify(mInsetsConsumer1).onApplyWindowInsets(mContentView, mModifiedInsets);
    }

    @Test
    public void isKeyboardInOverlayMode() {
        mInsetObserver.setKeyboardInOverlayMode(true);
        assertTrue(mInsetObserver.isKeyboardInOverlayMode());

        mInsetObserver.setKeyboardInOverlayMode(false);
        assertFalse(mInsetObserver.isKeyboardInOverlayMode());
    }

    @Test
    public void insetAnimation() {
        mInsetObserver.addWindowInsetsAnimationListener(mInsetsAnimationListener);
        WindowInsetsAnimationCompat.Callback callback =
                mInsetObserver.getInsetAnimationProxyCallbackForTesting();
        WindowInsetsAnimationCompat animationCompat = new WindowInsetsAnimationCompat(8, null, 50);
        callback.onPrepare(animationCompat);
        verify(mInsetsAnimationListener).onPrepare(animationCompat);

        BoundsCompat bounds = new BoundsCompat(Insets.NONE, Insets.of(0, 0, 40, 40));
        callback.onStart(animationCompat, bounds);
        verify(mInsetsAnimationListener).onStart(animationCompat, bounds);

        WindowInsetsCompat insetsCompat = WindowInsetsCompat.CONSUMED;
        callback.onProgress(insetsCompat, Collections.emptyList());
        callback.onProgress(insetsCompat, Collections.emptyList());
        verify(mInsetsAnimationListener, times(2))
                .onProgress(insetsCompat, Collections.emptyList());

        callback.onEnd(animationCompat);
        verify(mInsetsAnimationListener).onEnd(animationCompat);
    }

    /** Test that applying new insets does not notify the observer. */
    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void applyInsets() {
        setCutout(false);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, never()).onSafeAreaChanged(any());
    }

    /** Test that applying new insets with a cutout notifies the observer. */
    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void applyInsets_WithCutout_WithSystemInsets() {
        setCutout(true);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, never()).onSafeAreaChanged(any());
    }

    /** Test that applying new insets with a cutout notifies the observer. */
    @Test
    public void applyInsets_WithCutout_NoSystemInsets() {
        setCutout(true);
        doReturn(Insets.NONE).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(DISPLAY_CUTOUT_RECT);
    }

    /** Test applying new insets with a cutout and then remove the cutout. */
    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void applyInsets_WithCutout_ChangeWindowInsets() {
        setCutout(true);
        doReturn(Insets.NONE).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(DISPLAY_CUTOUT_RECT);

        reset(mObserver);
        doReturn(SYSTEM_BAR_INSETS).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(NO_CUTOUT_RECT);
    }

    /** Test applying new insets with a cutout and then remove the cutout. */
    @Test
    public void applyInsets_WithCutout_PartialSystemInsets() {
        setCutout(true);
        doReturn(SYSTEM_BAR_INSETS_PARTIAL)
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(CUTOUT_WITH_PARTIAL_SYSTEM_INSET_RECT);
    }

    /** Test that applying new insets with a cutout but no observer is a no-op. */
    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void applyInsets_WithCutout_NoListener() {
        setCutout(true);
        mInsetObserver.removeObserver(mObserver);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
    }

    /** Test that applying new insets with no observer is a no-op. */
    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void applyInsets_NoListener() {
        setCutout(false);
        mInsetObserver.removeObserver(mObserver);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeBottomInset() {
        setCutout(true);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, 0, EDGE_TO_EDGE_BOTTOM_INSET));
        verify(mObserver).onSafeAreaChanged(E2E_NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, 0, EDGE_TO_EDGE_BOTTOM_INSET));
        verify(mObserver).onSafeAreaChanged(NO_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeBottomInset_NoSystemBars() {
        setCutout(true);
        doReturn(Insets.NONE).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, 0, EDGE_TO_EDGE_BOTTOM_INSET));
        verify(mObserver).onSafeAreaChanged(E2E_DISPLAY_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeInset_CutoutDeeperThanSystemBars() {
        DisplayCutoutCompat cutout = new DisplayCutoutCompat(new Rect(0, 80, 0, 80), null);
        doReturn(cutout).when(mInsets).getDisplayCutout();
        doReturn(Insets.of(0, 80, 0, 80))
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.displayCutout());
        doReturn(Insets.of(0, 50, 0, 50))
                .when(mInsets)
                .getInsets(WindowInsetsCompat.Type.systemBars());

        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(new Rect(0, 30, 0, 30));
        reset(mObserver);

        // When only systemBars.bottom (50) is pushed (e.g. top-E2E flag disabled and
        // shouldPadDisplayCutout is false), the full 80px bottom cutout must still be reported.
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.of(0, 0, 0, 50));
        verify(mObserver).onSafeAreaChanged(new Rect(0, 30, 0, 80));
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        verify(mObserver).onSafeAreaChanged(new Rect(0, 30, 0, 30));
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeBottomInset_NoCutout() {
        setCutout(false);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, 0, EDGE_TO_EDGE_BOTTOM_INSET));
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(E2E_NO_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeBottomInset_NoBottomInset() {
        setCutout(true);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, never()).onSafeAreaChanged(any());
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeTopInset() {
        setCutout(true);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, EDGE_TO_EDGE_TOP_INSET, 0, 0));
        verify(mObserver).onSafeAreaChanged(E2E_TOP_NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        verify(mObserver).onSafeAreaChanged(NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, EDGE_TO_EDGE_TOP_INSET, 0, 0));
        verify(mObserver).onSafeAreaChanged(E2E_TOP_NO_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeTopInset_NoSystemBars() {
        setCutout(true);
        doReturn(Insets.NONE).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, EDGE_TO_EDGE_TOP_INSET, 0, 0));
        verify(mObserver).onSafeAreaChanged(E2E_TOP_DISPLAY_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeTopInset_NoCutout() {
        setCutout(false);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, EDGE_TO_EDGE_TOP_INSET, 0, 0));
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(E2E_TOP_NO_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeTopInset_NoTopInset() {
        setCutout(true);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver, never()).onSafeAreaChanged(any());
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeLeftInset() {
        setCutout(true);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(EDGE_TO_EDGE_LEFT_INSET, 0, 0, 0));
        verify(mObserver).onSafeAreaChanged(E2E_LEFT_NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        verify(mObserver).onSafeAreaChanged(NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(EDGE_TO_EDGE_LEFT_INSET, 0, 0, 0));
        verify(mObserver).onSafeAreaChanged(E2E_LEFT_NO_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeLeftInset_NoSystemBars() {
        setCutout(true);
        doReturn(Insets.NONE).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(DISPLAY_CUTOUT_RECT);
        reset(mObserver);

        // Passing the existing cutout size (1) should not double-count when extraInsets did not
        // subtract the display cutout.
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(DISPLAY_CUTOUT_RECT.left, 0, 0, 0));
        verify(mObserver, never()).onSafeAreaChanged(any());

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(EDGE_TO_EDGE_LEFT_INSET, 0, 0, 0));
        verify(mObserver).onSafeAreaChanged(E2E_LEFT_DISPLAY_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeRightInset() {
        setCutout(true);
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, EDGE_TO_EDGE_RIGHT_INSET, 0));
        verify(mObserver).onSafeAreaChanged(E2E_RIGHT_NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(Insets.NONE);
        verify(mObserver).onSafeAreaChanged(NO_CUTOUT_RECT);
        reset(mObserver);

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, EDGE_TO_EDGE_RIGHT_INSET, 0));
        verify(mObserver).onSafeAreaChanged(E2E_RIGHT_NO_CUTOUT_RECT);
    }

    @Test
    @RequiresApi(Build.VERSION_CODES.P)
    public void addEdgeToEdgeRightInset_NoSystemBars() {
        setCutout(true);
        doReturn(Insets.NONE).when(mInsets).getInsets(WindowInsetsCompat.Type.systemBars());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        verify(mObserver).onSafeAreaChanged(DISPLAY_CUTOUT_RECT);
        reset(mObserver);

        // Passing the existing cutout size (1) should not double-count when extraInsets did not
        // subtract the display cutout.
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, DISPLAY_CUTOUT_RECT.right, 0));
        verify(mObserver, never()).onSafeAreaChanged(any());

        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, EDGE_TO_EDGE_RIGHT_INSET, 0));
        verify(mObserver).onSafeAreaChanged(E2E_RIGHT_DISPLAY_CUTOUT_RECT);
    }

    @Test
    public void checkLastSeenRawWindowInsets() {
        assertNull(
                "WindowInsets does not have initial value.",
                mInsetObserver.getLastRawWindowInsets());

        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);
        assertEquals(
                "WindowInsets is different.", mInsets, mInsetObserver.getLastRawWindowInsets());

        mInsetObserver.onApplyWindowInsets(mContentView, mModifiedInsets);
        assertEquals(
                "WindowInsets is different.",
                mModifiedInsets,
                mInsetObserver.getLastRawWindowInsets());
    }

    @Test
    @Config(sdk = VERSION_CODES.R)
    public void initializeWithLastSeenRawWindowInsets() {
        Activity activity = Robolectric.buildActivity(Activity.class).setup().get();
        activity.setContentView(mContentView);
        WindowInsets rootWindowInsets = mContentView.getRootWindowInsets();
        assertNotNull(rootWindowInsets);
        mInsetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(mContentView),
                        new ImmutableWeakReference<>(mContext),
                        /* enableKeyboardOverlayMode= */ true,
                        /* enableExtraEdgeToEdgeLogging= */ false);
        assertEquals(
                "WindowInsets is different.",
                WindowInsetsCompat.toWindowInsetsCompat(rootWindowInsets),
                mInsetObserver.getLastRawWindowInsets());
    }

    @Test
    public void verifyInsets_gestureNav_recordsAppropriateHistograms() {
        mInsetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(mContentView),
                        new ImmutableWeakReference<>(mContext),
                        /* enableKeyboardOverlayMode= */ true,
                        /* enableExtraEdgeToEdgeLogging= */ false);
        WindowInsetsCompat zeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.NONE)
                .when(zeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(25, 100, 25, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 0))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        WindowInsetsCompat nonZeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.of(0, 0, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(25, 100, 25, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 0))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState
                                        .GESTURE_NAV_FIRST_NAVBAR_MISSING)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.GESTURE_NAV_CORRECTION)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.GESTURE_NAV_REGRESSED)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();
    }

    @Test
    public void verifyInsets_tappableNav_recordsAppropriateHistograms() {
        mInsetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(mContentView),
                        new ImmutableWeakReference<>(mContext),
                        /* enableKeyboardOverlayMode= */ true,
                        /* enableExtraEdgeToEdgeLogging= */ false);
        WindowInsetsCompat zeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.NONE)
                .when(zeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        WindowInsetsCompat nonZeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.of(0, 0, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState
                                        .TAPPABLE_NAV_FIRST_NAVBAR_MISSING)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.TAPPABLE_NAV_CORRECTION)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.TAPPABLE_NAV_REGRESSED)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();
    }

    @Test
    public void verifyInsets_bothNav_recordsAppropriateHistograms() {
        mInsetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(mContentView),
                        new ImmutableWeakReference<>(mContext),
                        /* enableKeyboardOverlayMode= */ true,
                        /* enableExtraEdgeToEdgeLogging= */ false);
        WindowInsetsCompat zeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.NONE)
                .when(zeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(25, 100, 25, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        WindowInsetsCompat nonZeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.of(0, 0, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(25, 100, 25, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState
                                        .BOTH_NAV_FIRST_NAVBAR_MISSING)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.BOTH_NAV_CORRECTION)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.BOTH_NAV_REGRESSED)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();
    }

    @Test
    public void verifyInsets_neitherNav_recordsAppropriateHistograms() {
        mInsetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(mContentView),
                        new ImmutableWeakReference<>(mContext),
                        /* enableKeyboardOverlayMode= */ true,
                        /* enableExtraEdgeToEdgeLogging= */ false);
        WindowInsetsCompat zeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.NONE)
                .when(zeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 0))
                .when(zeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        WindowInsetsCompat nonZeroNavbarInsets = mock(WindowInsetsCompat.class);
        doReturn(Insets.of(0, 0, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.mandatorySystemGestures());
        doReturn(Insets.of(0, 100, 0, 75))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.systemGestures());
        doReturn(Insets.of(0, 100, 0, 0))
                .when(nonZeroNavbarInsets)
                .getInsets(WindowInsetsCompat.Type.tappableElement());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState
                                        .NEITHER_NAV_FIRST_NAVBAR_MISSING)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.NEITHER_NAV_CORRECTION)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(nonZeroNavbarInsets);
        histogramWatcher.assertExpected();

        histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Android.EdgeToEdge.NavigationBarMandatoryGesturesMismatch",
                                InsetObserver.HasSeenNonZeroNavBarState.NEITHER_NAV_REGRESSED)
                        .build();
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        // Ensure duplicate calls don't result in multiple histograms.
        mInsetObserver.verifyInsetsForEdgeToEdge(zeroNavbarInsets);
        histogramWatcher.assertExpected();
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void applyWindowInsets_PreserveStatusBarsWhenUnfocused() {
        setUpPassThroughInsetsConsumer();
        WindowInsetsCompat visibleStatusBarsInsets = buildStatusBarsInsets(/* visible= */ true);
        WindowInsetsCompat hiddenStatusBarsInsets = buildStatusBarsInsets(/* visible= */ false);

        // 1. Focused window with visible status bars.
        mContentView.setHasWindowFocus(true);
        WindowInsetsCompat consumerInsets =
                captureConsumerInsets(() -> applyWindowInsets(visibleStatusBarsInsets));
        assertStatusBarsVisible(consumerInsets);
        assertEquals(visibleStatusBarsInsets, mInsetObserver.getLastRawWindowInsets());

        // 2. Window loses focus to a translucent overlay activity (e.g. ChooserActivity) that hides
        // the status bars. Consumers should still see the status bars, while the raw insets are
        // left untouched.
        mContentView.setHasWindowFocus(false);
        consumerInsets = captureConsumerInsets(() -> applyWindowInsets(hiddenStatusBarsInsets));
        assertStatusBarsVisible(consumerInsets);
        assertEquals(STATUS_BAR_HEIGHT, consumerInsets.getInsets(systemBars()).top);
        WindowInsetsCompat rawInsets = mInsetObserver.getLastRawWindowInsets();
        assertEquals(hiddenStatusBarsInsets, rawInsets);
        assertStatusBarsHidden(rawInsets);

        // 3. When focused, if Chrome itself hides the status bars (e.g. fullscreen mode), status
        // bar insets should become 0 and remain 0 even if window focus is subsequently lost.
        mContentView.setHasWindowFocus(true);
        consumerInsets = captureConsumerInsets(() -> applyWindowInsets(hiddenStatusBarsInsets));
        assertStatusBarsHidden(consumerInsets);

        mContentView.setHasWindowFocus(false);
        consumerInsets = captureConsumerInsets(() -> applyWindowInsets(hiddenStatusBarsInsets));
        assertStatusBarsHidden(consumerInsets);

        // 4. If the status bars become visible while unfocused (e.g. Chrome exits fullscreen
        // during onStop()), a subsequent unfocused hidden status bar inset is preserved again.
        applyWindowInsets(visibleStatusBarsInsets);
        consumerInsets = captureConsumerInsets(() -> applyWindowInsets(hiddenStatusBarsInsets));
        assertStatusBarsVisible(consumerInsets);
        assertEquals(STATUS_BAR_HEIGHT, consumerInsets.getInsets(systemBars()).top);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @DisableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void applyWindowInsets_FeatureDisabled_DoesNotPreserveStatusBarsWhenUnfocused() {
        setUpPassThroughInsetsConsumer();
        Rect expectedSafeArea = new Rect(0, CUTOUT_SAFE_INSET_TOP - STATUS_BAR_HEIGHT, 0, 0);
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ true));
        assertEquals(expectedSafeArea, mInsetObserver.getCurrentSafeArea());

        // With the kill switch disabled, the hidden status bars are forwarded as-is while
        // unfocused.
        mContentView.setHasWindowFocus(false);
        WindowInsetsCompat hiddenStatusBarsInsets = buildStatusBarsInsets(/* visible= */ false);
        WindowInsetsCompat consumerInsets =
                captureConsumerInsets(() -> applyWindowInsets(hiddenStatusBarsInsets));
        assertEquals(hiddenStatusBarsInsets, consumerInsets);
        assertStatusBarsHidden(consumerInsets);
        assertEquals(0, consumerInsets.getInsets(systemBars()).top);
        assertEquals(hiddenStatusBarsInsets, mInsetObserver.getLastRawWindowInsets());
        assertEquals(new Rect(0, CUTOUT_SAFE_INSET_TOP, 0, 0), mInsetObserver.getCurrentSafeArea());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void retriggerOnApplyWindowInsets_ReevaluatesStatusBarsPreservation() {
        setUpPassThroughInsetsConsumer();
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ true));
        mContentView.setHasWindowFocus(false);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ false));

        // Replaying the raw insets while still unfocused keeps preserving the status bars.
        WindowInsetsCompat consumerInsets =
                captureConsumerInsets(mInsetObserver::retriggerOnApplyWindowInsets);
        assertStatusBarsVisible(consumerInsets);

        // Once Chrome has focus, replaying the raw insets reflects the actually hidden status bars.
        mContentView.setHasWindowFocus(true);
        consumerInsets = captureConsumerInsets(mInsetObserver::retriggerOnApplyWindowInsets);
        assertStatusBarsHidden(consumerInsets);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void applyWindowInsets_StatusBarsHiddenByApp_NotPreservedWhenUnfocused() {
        setUpPassThroughInsetsConsumer();
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ true));

        // Acquiring the token does not change what the last insets forwarded, so they are not
        // replayed.
        clearInvocations(mInsetsConsumer1);
        mInsetObserver.acquireStatusBarsHiddenByAppToken();
        verify(mInsetsConsumer1, never()).onApplyWindowInsets(any(), any());

        // Chrome hides the status bars (e.g. HTML fullscreen) after another window has taken
        // focus. The hidden status bars are forwarded as they are.
        mContentView.setHasWindowFocus(false);
        WindowInsetsCompat hiddenStatusBarsInsets = buildStatusBarsInsets(/* visible= */ false);
        WindowInsetsCompat consumerInsets =
                captureConsumerInsets(() -> applyWindowInsets(hiddenStatusBarsInsets));
        assertEquals(hiddenStatusBarsInsets, consumerInsets);
        assertStatusBarsHidden(consumerInsets);
        assertEquals(0, consumerInsets.getInsets(systemBars()).top);
        assertEquals(hiddenStatusBarsInsets, mInsetObserver.getLastRawWindowInsets());
        assertEquals(new Rect(0, CUTOUT_SAFE_INSET_TOP, 0, 0), mInsetObserver.getCurrentSafeArea());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void statusBarsHiddenByAppToken_ReplaysInsetsWhenPreservationChanges() {
        setUpPassThroughInsetsConsumer();
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ true));
        mContentView.setHasWindowFocus(false);
        WindowInsetsCompat consumerInsets =
                captureConsumerInsets(
                        () -> applyWindowInsets(buildStatusBarsInsets(/* visible= */ false)));
        assertStatusBarsVisible(consumerInsets);

        // The token can arrive after the insets that hid the status bars. The last insets are
        // replayed without the preserved status bars.
        int[] token = new int[1];
        consumerInsets =
                captureConsumerInsets(
                        () -> token[0] = mInsetObserver.acquireStatusBarsHiddenByAppToken());
        assertStatusBarsHidden(consumerInsets);

        // Releasing the token while still unfocused and hidden means the status bars are no longer
        // hidden by Chrome, so they are preserved again.
        consumerInsets =
                captureConsumerInsets(
                        () -> mInsetObserver.releaseStatusBarsHiddenByAppToken(token[0]));
        assertStatusBarsVisible(consumerInsets);
        assertEquals(STATUS_BAR_HEIGHT, consumerInsets.getInsets(systemBars()).top);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void statusBarsHiddenByAppToken_PreservationResumesOnlyWhenAllTokensReleased() {
        setUpPassThroughInsetsConsumer();
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ true));
        int token1 = mInsetObserver.acquireStatusBarsHiddenByAppToken();
        int token2 = mInsetObserver.acquireStatusBarsHiddenByAppToken();

        mContentView.setHasWindowFocus(false);
        WindowInsetsCompat consumerInsets =
                captureConsumerInsets(
                        () -> applyWindowInsets(buildStatusBarsInsets(/* visible= */ false)));
        assertStatusBarsHidden(consumerInsets);

        // One token is still held, so nothing changes.
        clearInvocations(mInsetsConsumer1);
        mInsetObserver.releaseStatusBarsHiddenByAppToken(token1);
        verify(mInsetsConsumer1, never()).onApplyWindowInsets(any(), any());

        consumerInsets =
                captureConsumerInsets(
                        () -> mInsetObserver.releaseStatusBarsHiddenByAppToken(token2));
        assertStatusBarsVisible(consumerInsets);
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void statusBarsHiddenByAppToken_FocusedWindow_DoesNotReplayInsets() {
        setUpPassThroughInsetsConsumer();
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ false));

        // While focused the status bars are never preserved, so the token changes nothing.
        clearInvocations(mInsetsConsumer1);
        int token = mInsetObserver.acquireStatusBarsHiddenByAppToken();
        mInsetObserver.releaseStatusBarsHiddenByAppToken(token);
        verify(mInsetsConsumer1, never()).onApplyWindowInsets(any(), any());
    }

    @Test
    @Config(sdk = Build.VERSION_CODES.R)
    @EnableFeatures(UiAndroidFeatures.ANDROID_PRESERVE_STATUS_BAR_INSETS_WHEN_UNFOCUSED)
    public void applyWindowInsets_PreserveStatusBarsWhenUnfocused_SafeAreaUnchanged() {
        Rect expectedSafeArea = new Rect(0, CUTOUT_SAFE_INSET_TOP - STATUS_BAR_HEIGHT, 0, 0);
        mContentView.setHasWindowFocus(true);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ true));
        assertEquals(expectedSafeArea, mInsetObserver.getCurrentSafeArea());
        clearInvocations(mObserver);

        // The display cutout is still covered by the preserved status bars, so the safe area
        // should not change while unfocused.
        mContentView.setHasWindowFocus(false);
        applyWindowInsets(buildStatusBarsInsets(/* visible= */ false));
        verify(mObserver, never()).onSafeAreaChanged(any());
        assertEquals(expectedSafeArea, mInsetObserver.getCurrentSafeArea());

        // Safe area updates outside of onApplyWindowInsets() also use the preserved status bars.
        mInsetObserver.updateSafeAreaInsetsForEdgeToEdge(
                Insets.of(0, 0, 0, EDGE_TO_EDGE_BOTTOM_INSET));
        expectedSafeArea.bottom = EDGE_TO_EDGE_BOTTOM_INSET;
        assertEquals(expectedSafeArea, mInsetObserver.getCurrentSafeArea());
    }

    @Test
    public void testImeVisibilitySupplier_zeroInsetTransitions() {
        assertFalse(mInsetObserver.getSupplierForImeVisibility().get());

        doReturn(true).when(mInsets).isVisible(WindowInsetsCompat.Type.ime());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);

        assertTrue(mInsetObserver.getSupplierForImeVisibility().get());

        doReturn(false).when(mModifiedInsets).isVisible(WindowInsetsCompat.Type.ime());
        mInsetObserver.onApplyWindowInsets(mContentView, mModifiedInsets);

        assertFalse(mInsetObserver.getSupplierForImeVisibility().get());
    }

    @Test
    public void testImeVisibilitySupplier_consumerConsumesIme_supplierReceivesRawVisibility() {
        mInsetObserver.addInsetsConsumer(
                mInsetsConsumer1,
                InsetConsumerSource.DEFERRED_IME_WINDOW_INSET_APPLICATION_CALLBACK);
        doReturn(mModifiedInsets).when(mInsetsConsumer1).onApplyWindowInsets(mContentView, mInsets);
        doReturn(false).when(mModifiedInsets).isVisible(WindowInsetsCompat.Type.ime());

        doReturn(true).when(mInsets).isVisible(WindowInsetsCompat.Type.ime());
        mInsetObserver.onApplyWindowInsets(mContentView, mInsets);

        assertTrue(mInsetObserver.getSupplierForImeVisibility().get());
    }

    private static WindowInsetsCompat buildStatusBarsInsets(boolean visible) {
        Insets statusBarInsets = Insets.of(0, STATUS_BAR_HEIGHT, 0, 0);
        return new WindowInsetsCompat.Builder()
                .setInsets(statusBars(), visible ? statusBarInsets : Insets.NONE)
                .setInsetsIgnoringVisibility(statusBars(), statusBarInsets)
                .setVisible(statusBars(), visible)
                .setDisplayCutout(
                        new DisplayCutoutCompat(new Rect(0, CUTOUT_SAFE_INSET_TOP, 0, 0), null))
                .build();
    }

    private static void assertStatusBarsVisible(WindowInsetsCompat insets) {
        assertEquals(STATUS_BAR_HEIGHT, insets.getInsets(statusBars()).top);
        assertTrue(insets.isVisible(statusBars()));
    }

    private static void assertStatusBarsHidden(WindowInsetsCompat insets) {
        assertEquals(0, insets.getInsets(statusBars()).top);
        assertFalse(insets.isVisible(statusBars()));
    }

    private void setUpPassThroughInsetsConsumer() {
        mInsetObserver.addInsetsConsumer(mInsetsConsumer1, InsetConsumerSource.TEST_SOURCE);
        doAnswer(invocation -> invocation.getArgument(1))
                .when(mInsetsConsumer1)
                .onApplyWindowInsets(any(), any());
    }

    private void applyWindowInsets(WindowInsetsCompat insets) {
        mInsetObserver.onApplyWindowInsets(mContentView, insets);
    }

    /** Runs {@code action} and returns the insets it caused to be forwarded to the consumer. */
    private WindowInsetsCompat captureConsumerInsets(Runnable action) {
        clearInvocations(mInsetsConsumer1);
        action.run();
        verify(mInsetsConsumer1).onApplyWindowInsets(eq(mContentView), mInsetsCaptor.capture());
        return mInsetsCaptor.getValue();
    }
}
