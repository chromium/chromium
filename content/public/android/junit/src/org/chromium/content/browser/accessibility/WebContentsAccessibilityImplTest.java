// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.accessibility;

import static androidx.core.view.accessibility.AccessibilityNodeInfoCompat.AccessibilityActionCompat.ACTION_HIDE_TOOLTIP;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.content.Context;
import android.content.ContextWrapper;
import android.view.View;
import android.view.autofill.AutofillManager;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.content.common.ContentInternalFeatures;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for {@link WebContentsAccessibilityImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({
    ContentFeatures.ACCESSIBILITY_MANAGE_BROADCAST_RECEIVER_ON_BACKGROUND,
    ContentFeatures.ACCESSIBILITY_REQUEST_SCOPED_CONTENT_CHANGED_EVENTS,
    ContentInternalFeatures.CLANK_STARTUP_OPTIMIZATIONS,
})
public class WebContentsAccessibilityImplTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private AccessibilityDelegate mDelegate;
    @Mock private AutofillManager mAutofillManager;
    @Mock private WebContentsAccessibilityImpl.Natives mNatives;

    private Context mInitialContext;
    private WebContentsAccessibilityImpl mWebContentsAccessibility;

    @Before
    public void setUp() {
        mInitialContext = new ContextWrapper(ApplicationProvider.getApplicationContext());
        when(mDelegate.getContainerView()).thenReturn(new View(mInitialContext));
        mWebContentsAccessibility = new WebContentsAccessibilityImpl(mDelegate);
    }

    @After
    public void tearDown() {
        mWebContentsAccessibility.destroy();
    }

    @Test
    public void testOnWindowAndroidChangedUpdatesAndClearsContext() {
        assertSame(mInitialContext, mWebContentsAccessibility.mContext);

        mWebContentsAccessibility.onWindowAndroidChanged(null);
        assertSame(ContextUtils.getApplicationContext(), mWebContentsAccessibility.mContext);

        Context updatedContext = new ContextWrapper(ApplicationProvider.getApplicationContext());
        WindowAndroid windowWithContext = mock(WindowAndroid.class);
        when(windowWithContext.getContext()).thenReturn(new WeakReference<>(updatedContext));
        mWebContentsAccessibility.onWindowAndroidChanged(windowWithContext);
        assertSame(updatedContext, mWebContentsAccessibility.mContext);

        WindowAndroid windowWithoutContext = mock(WindowAndroid.class);
        when(windowWithoutContext.getContext()).thenReturn(new WeakReference<>(null));
        mWebContentsAccessibility.onWindowAndroidChanged(windowWithoutContext);
        assertSame(ContextUtils.getApplicationContext(), mWebContentsAccessibility.mContext);
    }

    @Test
    @DisableFeatures(ContentInternalFeatures.CLANK_STARTUP_OPTIMIZATIONS)
    public void testHasEnabledAutofillServices_flagDisabledDoesNotCache() {
        when(mAutofillManager.hasEnabledAutofillServices()).thenReturn(false, true);

        assertFalse(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        verify(mAutofillManager, times(2)).hasEnabledAutofillServices();
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.CLANK_STARTUP_OPTIMIZATIONS)
    public void testHasEnabledAutofillServices_cachesTrue() {
        when(mAutofillManager.hasEnabledAutofillServices()).thenReturn(true);

        assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        verify(mAutofillManager, times(1)).hasEnabledAutofillServices();
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.CLANK_STARTUP_OPTIMIZATIONS)
    public void testHasEnabledAutofillServices_cachesFalse() {
        when(mAutofillManager.hasEnabledAutofillServices()).thenReturn(false);

        assertFalse(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        assertFalse(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        verify(mAutofillManager, times(1)).hasEnabledAutofillServices();
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.CLANK_STARTUP_OPTIMIZATIONS)
    public void testHasEnabledAutofillServices_exceptionIsNotCached() {
        when(mAutofillManager.hasEnabledAutofillServices())
                .thenThrow(new RuntimeException("timeout"))
                .thenReturn(true);

        assertThrows(
                RuntimeException.class,
                () -> WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));
        verify(mAutofillManager, times(2)).hasEnabledAutofillServices();
    }

    @Test
    @EnableFeatures(ContentInternalFeatures.CLANK_STARTUP_OPTIMIZATIONS)
    public void testHasEnabledAutofillServices_invalidatedOnActivityPauseAndResume() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        try {
            when(mAutofillManager.hasEnabledAutofillServices()).thenReturn(false);
            assertFalse(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));

            when(mAutofillManager.hasEnabledAutofillServices()).thenReturn(true);
            assertFalse(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));

            activityController.pause();
            assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));

            when(mAutofillManager.hasEnabledAutofillServices()).thenReturn(false);
            assertTrue(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));

            activityController.resume();
            assertFalse(WebContentsAccessibilityImpl.hasEnabledAutofillServices(mAutofillManager));

            verify(mAutofillManager, times(3)).hasEnabledAutofillServices();
        } finally {
            activityController.pause().stop().destroy();
        }
    }

    @Test
    public void testPerformAction_hideTooltipBypassesNodeValidityAndTracksOnlyWhenHandled() {
        WebContentsAccessibilityImplJni.setInstanceForTesting(mNatives);
        when(mNatives.isAXModeChangeAllowed(1L)).thenReturn(true);
        WebContentsAccessibilityImpl wcax =
                new WebContentsAccessibilityImpl(mDelegate) {
                    @Override
                    public boolean isAccessibilityEnabled() {
                        return true;
                    }
                };
        wcax.mNativeObj = 1L;
        AccessibilityActionAndEventTracker tracker = mock(AccessibilityActionAndEventTracker.class);
        wcax.setAccessibilityTrackerForTesting(tracker);
        try {
            assertFalse(wcax.performAction(View.NO_ID, ACTION_HIDE_TOOLTIP.getId(), null));
            verify(mNatives, never()).hideTooltip(anyLong(), anyInt());
            verify(tracker, never()).addAction(ACTION_HIDE_TOOLTIP.getId(), null);

            when(mNatives.hideTooltip(1L, 42)).thenReturn(false);
            assertFalse(wcax.performAction(42, ACTION_HIDE_TOOLTIP.getId(), null));
            verify(tracker, never()).addAction(ACTION_HIDE_TOOLTIP.getId(), null);

            when(mNatives.hideTooltip(1L, 42)).thenReturn(true);
            assertTrue(wcax.performAction(42, ACTION_HIDE_TOOLTIP.getId(), null));
            verify(tracker, times(1)).addAction(ACTION_HIDE_TOOLTIP.getId(), null);
            verify(mNatives, never()).isNodeValid(anyLong(), anyInt());
        } finally {
            // Clear the fake native pointer so `deleteEarly()` does not hit
            // `assert mNativeObj == 0` when using a mocked `Natives` instance.
            wcax.mNativeObj = 0;
            wcax.destroy();
        }
    }
}
