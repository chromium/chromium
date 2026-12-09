// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.compositor;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.reset;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.ContextWrapper;
import android.content.res.Configuration;
import android.content.res.Resources;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.view.ContextThemeWrapper;
import android.view.View.MeasureSpec;
import android.widget.FrameLayout;

import androidx.core.view.WindowInsetsCompat;
import androidx.test.core.app.ApplicationProvider;

import org.jni_zero.JniUniquePtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.compositor.layouts.LayoutRenderHost;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab_ui.TabContentManager;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;

import java.lang.ref.WeakReference;

/** Unit tests for {@link CompositorView}. */
@RunWith(BaseRobolectricTestRunner.class)
public class CompositorViewUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private LayoutRenderHost mLayoutRenderHost;
    @Mock private CompositorSurfaceManager mCompositorSurfaceManager;
    @Mock private CompositorView.Natives mCompositorViewJni;
    @Mock private JniUniquePtr<CompositorView.NativeCompositorView> mNativeCompositorView;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private TabContentManager mTabContentManager;
    @Mock private KeyboardVisibilityDelegate mKeyboardDelegate;
    @Mock private InsetObserver mInsetObserver;

    private CompositorView mCompositorView;

    @Before
    public void setUp() {
        when(mCompositorViewJni.init(any(), any(), any())).thenReturn(mNativeCompositorView);
        CompositorViewJni.setInstanceForTesting(mCompositorViewJni);

        Context context =
                new ContextThemeWrapper(
                        ApplicationProvider.getApplicationContext(),
                        R.style.Theme_BrowserUI_DayNight);
        mCompositorView = new CompositorView(context, mLayoutRenderHost);
        mCompositorView.setCompositorSurfaceManagerForTesting(mCompositorSurfaceManager);
        mCompositorView.initNativeCompositor(mWindowAndroid, mTabContentManager);
        mCompositorView.setRootView(new FrameLayout(context));
    }

    private void setUpForMeasure() {
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<>(null));
        when(mWindowAndroid.getInsetObserver()).thenReturn(mInsetObserver);
        when(mInsetObserver.getLastRawWindowInsets())
                .thenReturn(new WindowInsetsCompat.Builder().build());
    }

    private void measure(int width, int height) {
        mCompositorView.measure(
                MeasureSpec.makeMeasureSpec(width, MeasureSpec.EXACTLY),
                MeasureSpec.makeMeasureSpec(height, MeasureSpec.EXACTLY));
    }

    @Test
    public void testSetXrFullSpaceMode() {
        // Reset the surface manager mock to ignore interactions during setup.
        reset(mCompositorSurfaceManager);

        // Initial state is false, no call to JNI.
        verify(mCompositorViewJni, never()).setOverlayXrFullScreenMode(any(), anyBoolean());

        mCompositorView.setXrFullSpaceMode(true);
        verify(mCompositorViewJni).setOverlayXrFullScreenMode(mNativeCompositorView, true);
        verify(mCompositorSurfaceManager).requestSurface(PixelFormat.TRANSLUCENT);

        mCompositorView.setXrFullSpaceMode(false);
        verify(mCompositorViewJni).setOverlayXrFullScreenMode(mNativeCompositorView, false);
        verify(mCompositorSurfaceManager).requestSurface(PixelFormat.OPAQUE);

        // Setting the mode again should not trigger another surface request or JNI call.
        mCompositorView.setXrFullSpaceMode(false);
        verify(mCompositorSurfaceManager, times(1)).requestSurface(PixelFormat.OPAQUE);
        verify(mCompositorViewJni, times(1))
                .setOverlayXrFullScreenMode(mNativeCompositorView, false);
    }

    @Test
    @EnableFeatures(ChromeFeatureList.COMPOSITOR_VIEW_SHRINK_WHEN_KEYBOARD_HIDDEN)
    public void testOnMeasure_shrinksWhenKeyboardHidden() {
        setUpForMeasure();
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);

        // Warm-up measure because mPreviousWindowTop starts at -1.
        measure(1080, 1704);
        mCompositorView.forceLayout();

        // The layout expands while the keyboard is showing (e.g. the bottom inset is dropped).
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(true);
        measure(1080, 1848);
        assertEquals(1848, mCompositorView.getMeasuredHeight());

        // Shrinks back down when requested once the keyboard is hidden.
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);
        mCompositorView.forceLayout();
        measure(1080, 1704);
        assertEquals(1704, mCompositorView.getMeasuredHeight());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.COMPOSITOR_VIEW_SHRINK_WHEN_KEYBOARD_HIDDEN)
    public void testOnMeasure_retainsHeightWhileKeyboardShowing() {
        setUpForMeasure();
        when(mWindowAndroid.getKeyboardDelegate()).thenReturn(mKeyboardDelegate);
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);

        // Warm-up measure.
        measure(1080, 1704);

        // Keyboard shows; height should be retained (legacy optimization).
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(true);
        mCompositorView.forceLayout();
        measure(1080, 1000);
        assertEquals(1704, mCompositorView.getMeasuredHeight());

        // Layout grows while the keyboard is up (e.g. the bottom inset is dropped); a larger spec
        // always wins.
        mCompositorView.forceLayout();
        measure(1080, 1848);
        assertEquals(1848, mCompositorView.getMeasuredHeight());

        // Keyboard hides; height shrinks back to requested size from the larger retained height.
        when(mKeyboardDelegate.isKeyboardObscuring(any())).thenReturn(false);
        mCompositorView.forceLayout();
        measure(1080, 1704);
        assertEquals(1704, mCompositorView.getMeasuredHeight());
    }

    @Test
    @DisableFeatures(ChromeFeatureList.COMPOSITOR_VIEW_SHRINK_WHEN_KEYBOARD_HIDDEN)
    public void testOnMeasure_legacyRetainsHeightWhenFlagDisabled() {
        setUpForMeasure();

        // Warm-up measure.
        measure(1080, 1704);
        mCompositorView.forceLayout();

        // Expands.
        measure(1080, 1848);
        assertEquals(1848, mCompositorView.getMeasuredHeight());

        // When flag is disabled, legacy behavior retains the larger height even with keyboard
        // hidden.
        mCompositorView.forceLayout();
        measure(1080, 1704);
        assertEquals(1848, mCompositorView.getMeasuredHeight());
    }

    @Test
    public void testUpdateTempBackgroundColor_updatesActiveBackground() {
        reset(mCompositorSurfaceManager);

        mCompositorView.updateTempBackgroundColor(Color.DKGRAY);

        assertEquals(Color.DKGRAY, ((ColorDrawable) mCompositorView.getBackground()).getColor());
        ArgumentCaptor<Drawable> drawableCaptor = ArgumentCaptor.forClass(Drawable.class);
        verify(mCompositorSurfaceManager).setBackgroundDrawable(drawableCaptor.capture());
        assertEquals(Color.DKGRAY, ((ColorDrawable) drawableCaptor.getValue()).getColor());
        verify(mCompositorViewJni).setBackgroundColor(mNativeCompositorView, Color.DKGRAY);
    }

    @Test
    public void testUpdateTempBackgroundColor_ignoresTransparent() {
        int initialColor = ((ColorDrawable) mCompositorView.getBackground()).getColor();
        reset(mCompositorSurfaceManager);
        clearInvocations(mCompositorViewJni);

        mCompositorView.updateTempBackgroundColor(Color.TRANSPARENT);

        assertEquals(initialColor, ((ColorDrawable) mCompositorView.getBackground()).getColor());
        verify(mCompositorSurfaceManager, never()).setBackgroundDrawable(any());
        verify(mCompositorViewJni, never()).setBackgroundColor(any(), anyInt());
    }

    @Test
    public void testUpdateTempBackgroundColor_noOpAfterRemoved() {
        mCompositorView.setBackgroundResource(0);
        assertNull(mCompositorView.getBackground());
        reset(mCompositorSurfaceManager);
        clearInvocations(mCompositorViewJni);

        mCompositorView.updateTempBackgroundColor(Color.DKGRAY);
        mCompositorView.refreshTempBackgroundColor();

        assertNull(mCompositorView.getBackground());
        verify(mCompositorSurfaceManager, never()).setBackgroundDrawable(any());
        verify(mCompositorViewJni, never()).setBackgroundColor(any(), anyInt());
    }

    @Test
    public void testRefreshTempBackgroundColor_updatesOnThemeChange() {
        Context appContext = ApplicationProvider.getApplicationContext();
        Configuration lightConfig = new Configuration(appContext.getResources().getConfiguration());
        lightConfig.uiMode =
                (lightConfig.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                        | Configuration.UI_MODE_NIGHT_NO;
        Context lightContext =
                new ContextThemeWrapper(
                        appContext.createConfigurationContext(lightConfig),
                        R.style.Theme_BrowserUI_DayNight);

        Configuration darkConfig = new Configuration(lightConfig);
        darkConfig.uiMode =
                (darkConfig.uiMode & ~Configuration.UI_MODE_NIGHT_MASK)
                        | Configuration.UI_MODE_NIGHT_YES;
        Context darkContext =
                new ContextThemeWrapper(
                        appContext.createConfigurationContext(darkConfig),
                        R.style.Theme_BrowserUI_DayNight);

        int expectedLightColor = ChromeColors.getPrimaryBackgroundColor(lightContext, false);
        int expectedDarkColor = ChromeColors.getPrimaryBackgroundColor(darkContext, false);
        assertNotEquals(expectedLightColor, expectedDarkColor);

        Context[] delegate = new Context[] {lightContext};
        Context rebasedContext =
                new ContextWrapper(lightContext) {
                    @Override
                    public Resources getResources() {
                        return delegate[0].getResources();
                    }

                    @Override
                    public Resources.Theme getTheme() {
                        return delegate[0].getTheme();
                    }
                };

        CompositorView view = new CompositorView(rebasedContext, mLayoutRenderHost);
        assertEquals(expectedLightColor, ((ColorDrawable) view.getBackground()).getColor());

        view.setCompositorSurfaceManagerForTesting(mCompositorSurfaceManager);
        reset(mCompositorSurfaceManager);

        delegate[0] = darkContext;
        view.refreshTempBackgroundColor();

        assertEquals(expectedDarkColor, ((ColorDrawable) view.getBackground()).getColor());
        ArgumentCaptor<Drawable> drawableCaptor = ArgumentCaptor.forClass(Drawable.class);
        verify(mCompositorSurfaceManager).setBackgroundDrawable(drawableCaptor.capture());
        assertEquals(expectedDarkColor, ((ColorDrawable) drawableCaptor.getValue()).getColor());

        // Clearing the temporary Java drawable must preserve the refreshed color for native init.
        view.setBackgroundResource(0);
        reset(mCompositorViewJni);
        when(mCompositorViewJni.init(any(), any(), any())).thenReturn(mNativeCompositorView);
        view.initNativeCompositor(mWindowAndroid, mTabContentManager);
        verify(mCompositorViewJni).setBackgroundColor(mNativeCompositorView, expectedDarkColor);
    }

    @Test
    public void testInitNativeCompositor_setsBackgroundColor() {
        int expectedColor =
                ChromeColors.getPrimaryBackgroundColor(mCompositorView.getContext(), false);
        verify(mCompositorViewJni).setBackgroundColor(mNativeCompositorView, expectedColor);
    }

    @Test
    public void testShutDown_removesSelectionHandlesObserverOnce() {
        verify(mWindowAndroid).addSelectionHandlesObserver(mCompositorView);

        mCompositorView.shutDown();
        verify(mWindowAndroid).removeSelectionHandlesObserver(mCompositorView);

        mCompositorView.shutDown();
        verify(mWindowAndroid, times(1)).removeSelectionHandlesObserver(mCompositorView);
    }
}
