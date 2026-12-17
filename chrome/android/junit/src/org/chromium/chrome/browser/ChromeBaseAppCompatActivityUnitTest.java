// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Insets;
import android.os.Build;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.MotionEvent;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.view.WindowMetrics;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;

import org.chromium.base.ContextUtils;
import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.PointerDownProvenanceRecorder.PointerDownProvenance;
import org.chromium.chrome.browser.ntp_customization.theme.NtpThemeStateProvider;
import org.chromium.chrome.test.OverrideContextWrapperTestRule;
import org.chromium.ui.display.DisplayUtil;

/** Unit tests for {@link ChromeBaseAppCompatActivity}. */
@RunWith(BaseRobolectricTestRunner.class)
public class ChromeBaseAppCompatActivityUnitTest {
    private static final float MOCK_REAL_DISPLAY_DENSITY = 1.0f;
    private static final int MOCK_REAL_DISPLAY_DENSITY_DPI = 160;
    private static final int MOCK_REAL_DISPLAY_WIDTH_PIXELS = 600;
    private static final int MOCK_REAL_DISPLAY_HEIGHT_PIXELS = 300;

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public OverrideContextWrapperTestRule mAutomotiveContextWrapperTestRule =
            new OverrideContextWrapperTestRule();

    @Mock private Context mContext;
    @Mock private WindowManager mWindowManager;
    @Mock private Display mDisplay;
    @Mock private WindowMetrics mWindowMetrics;
    @Mock private WindowInsets mWindowInsets;

    private void setUpDisplayMetrics() {
        when(mContext.getSystemService(eq(Context.WINDOW_SERVICE))).thenReturn(mWindowManager);
        when(mContext.getResources())
                .thenReturn(ContextUtils.getApplicationContext().getResources());
        when(mWindowManager.getDefaultDisplay()).thenReturn(mDisplay);
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            when(mWindowManager.getCurrentWindowMetrics()).thenReturn(mWindowMetrics);
            when(mWindowMetrics.getWindowInsets()).thenReturn(mWindowInsets);
            when(mWindowInsets.getInsets(anyInt())).thenReturn(Insets.NONE);
        }
        doAnswer(
                        (invocation) -> {
                            DisplayMetrics realDisplayMetrics = invocation.getArgument(0);
                            realDisplayMetrics.density = MOCK_REAL_DISPLAY_DENSITY;
                            realDisplayMetrics.densityDpi = MOCK_REAL_DISPLAY_DENSITY_DPI;
                            realDisplayMetrics.widthPixels = MOCK_REAL_DISPLAY_WIDTH_PIXELS;
                            realDisplayMetrics.heightPixels = MOCK_REAL_DISPLAY_HEIGHT_PIXELS;
                            return null;
                        })
                .when(mDisplay)
                .getRealMetrics(any());
    }

    // Verifies that Clank's internal scaling works.
    @Test
    public void testApplyOverridesForAutomotive_onAutomotiveDevice_scaleUpUi() {
        setUpDisplayMetrics();
        DisplayUtil.setCarmaPhase1Version2ComplianceForTesting(true);
        DisplayUtil.setIsDisplayCompatAppForTesting(false);

        mAutomotiveContextWrapperTestRule.setIsAutomotive(true);

        Configuration config = new Configuration();
        config.densityDpi = MOCK_REAL_DISPLAY_DENSITY_DPI;
        config.screenWidthDp = MOCK_REAL_DISPLAY_WIDTH_PIXELS;
        config.screenHeightDp = MOCK_REAL_DISPLAY_HEIGHT_PIXELS;
        config.smallestScreenWidthDp = 0;
        ChromeBaseAppCompatActivity.applyOverridesForAutomotive(mContext, config);

        float automotiveScaleUpFactor =
                (float) DisplayMetrics.DENSITY_220 / (float) MOCK_REAL_DISPLAY_DENSITY_DPI;
        assertEquals(
                "Density dpi should be scaled up from the real display metric " + "on automotive.",
                DisplayMetrics.DENSITY_220,
                config.densityDpi);
        assertEquals(
                "Screen width in density pixels should be scaled down from the "
                        + "real display metric on automotive.",
                (int) (MOCK_REAL_DISPLAY_WIDTH_PIXELS / automotiveScaleUpFactor),
                config.screenWidthDp);
        assertEquals(
                "Screen height in density pixels should be scaled down from the "
                        + "real display metric on automotive.",
                (int) (MOCK_REAL_DISPLAY_HEIGHT_PIXELS / automotiveScaleUpFactor),
                config.screenHeightDp);
        assertEquals(
                "Smallest screen width should be overridden to match the screen height, "
                        + "as it is lower than the screen width.",
                config.screenHeightDp,
                config.smallestScreenWidthDp);
    }

    @Test
    public void testApplyOverridesForAutomotive_onNonAutomotiveDevice_noUiScaleUp() {
        Configuration config = new Configuration();
        config.densityDpi = MOCK_REAL_DISPLAY_DENSITY_DPI;
        config.screenWidthDp = MOCK_REAL_DISPLAY_WIDTH_PIXELS;
        config.screenHeightDp = MOCK_REAL_DISPLAY_HEIGHT_PIXELS;
        config.smallestScreenWidthDp = 0;
        ChromeBaseAppCompatActivity.applyOverridesForAutomotive(mContext, config);

        assertEquals(
                "Density dpi should not be scaled up from the real display metric "
                        + "on non-automotive devices.",
                MOCK_REAL_DISPLAY_DENSITY_DPI,
                config.densityDpi);
        assertEquals(
                "Screen width in density pixels should not be scaled down from the "
                        + "real display metric on non-automotive devices.",
                MOCK_REAL_DISPLAY_WIDTH_PIXELS,
                config.screenWidthDp);
        assertEquals(
                "Screen height in density pixels should not be scaled down from the "
                        + "real display metric on non-automotive devices.",
                MOCK_REAL_DISPLAY_HEIGHT_PIXELS,
                config.screenHeightDp);
        assertEquals(
                "Smallest screen width should not have changed.", 0, config.smallestScreenWidthDp);
    }

    @Test
    public void testApplyOverridesForXr_onXrDevice_uiScalesUp() {
        setUpDisplayMetrics();
        Configuration config = new Configuration();
        config.densityDpi = MOCK_REAL_DISPLAY_DENSITY_DPI;
        config.screenWidthDp = MOCK_REAL_DISPLAY_WIDTH_PIXELS;
        config.screenHeightDp = MOCK_REAL_DISPLAY_HEIGHT_PIXELS;
        config.smallestScreenWidthDp = 0;

        // Set XR environment.
        DeviceInfo.setIsXrForTesting(true);
        ChromeBaseAppCompatActivity.applyOverridesForXr(mContext, config);

        float xrScaleUpFactor =
                (float) DisplayUtil.getUiDensityForXr(mContext, MOCK_REAL_DISPLAY_DENSITY_DPI)
                        / (float) MOCK_REAL_DISPLAY_DENSITY_DPI;
        assertEquals(
                "Screen width in density pixels should be scaled down from the real display metric"
                        + " on XR.",
                Math.round((float) MOCK_REAL_DISPLAY_WIDTH_PIXELS / xrScaleUpFactor),
                config.screenWidthDp);
        assertEquals(
                "Screen height in density pixels should be scaled down from the real display metric"
                        + " on XR.",
                Math.round((float) MOCK_REAL_DISPLAY_HEIGHT_PIXELS / xrScaleUpFactor),
                config.screenHeightDp);
        assertEquals(
                "Smallest screen width should be overridden to match the screen height, as it is"
                        + " smaller than the screen width.",
                config.screenHeightDp,
                config.smallestScreenWidthDp);
        assertEquals(
                "Density dpi should be scaled up from the real display metric on XR device.",
                DisplayUtil.getUiDensityForXr(mContext, MOCK_REAL_DISPLAY_DENSITY_DPI),
                config.densityDpi);
    }

    @Test
    public void testApplyOverridesForXr_onNonXrDevice_noUiScaleUp() {
        Configuration config = new Configuration();
        config.densityDpi = MOCK_REAL_DISPLAY_DENSITY_DPI;
        config.screenWidthDp = MOCK_REAL_DISPLAY_WIDTH_PIXELS;
        config.screenHeightDp = MOCK_REAL_DISPLAY_HEIGHT_PIXELS;
        config.smallestScreenWidthDp = 0;

        // Set non-XR environment.
        DeviceInfo.setIsXrForTesting(false);
        ChromeBaseAppCompatActivity.applyOverridesForXr(mContext, config);

        assertEquals(
                "Density dpi should not be scaled up from the real display metric "
                        + "on non-Xr devices.",
                MOCK_REAL_DISPLAY_DENSITY_DPI,
                config.densityDpi);
        assertEquals(
                "Screen width in density pixels should not be scaled down from the "
                        + "real display metric on non-Xr devices.",
                MOCK_REAL_DISPLAY_WIDTH_PIXELS,
                config.screenWidthDp);
        assertEquals(
                "Screen height in density pixels should not be scaled down from the "
                        + "real display metric on non-Xr devices.",
                MOCK_REAL_DISPLAY_HEIGHT_PIXELS,
                config.screenHeightDp);
        assertEquals(
                "Smallest screen width should not have changed.", 0, config.smallestScreenWidthDp);
    }

    @Test
    public void testDispatchTouchEvent_recordsPointerDownProvenance() {
        ChromeBaseAppCompatActivity activity =
                Robolectric.buildActivity(ChromeBaseAppCompatActivity.class).get();
        // Activity.dispatchTouchEvent() needs the decor view to exist.
        activity.getWindow().getDecorView();
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.Input.PointerDownProvenance", PointerDownProvenance.DEVICE);

        activity.dispatchTouchEvent(
                MotionEvent.obtain(
                        /* downTime= */ 0,
                        /* eventTime= */ 0,
                        MotionEvent.ACTION_DOWN,
                        /* x= */ 0f,
                        /* y= */ 0f,
                        /* metaState= */ 0));

        watcher.assertExpected();
    }

    @Test
    public void testOnProvideAssistContent_clearsIntentExtras() {
        ChromeBaseAppCompatActivity activity =
                Robolectric.buildActivity(ChromeBaseAppCompatActivity.class).get();
        ActivityAssistContentUnitTest.assertOnProvideAssistContentSanitizesIntent(activity);
    }

    @Test
    public void testNtpThemeObserver_respectsDynamicColorAndNtpCustomizationPredicates() {
        for (boolean applyDynamic : new boolean[] {false, true}) {
            for (boolean applyNtp : new boolean[] {false, true}) {
                var controller = Robolectric.buildActivity(TestNtpThemeActivity.class);
                TestNtpThemeActivity activity = controller.get();
                activity.setTheme(R.style.Theme_BrowserUI_DayNight);
                activity.mShouldApplyDynamicColors = applyDynamic;
                activity.mShouldApplyNtpThemeCustomization = applyNtp;
                controller.create().start();

                NtpThemeStateProvider.getInstance().notifyApplyThemeChanges();
                assertEquals(applyDynamic && applyNtp ? 1 : 0, activity.mRecreateCount);

                controller.stop().destroy();
            }
        }
    }

    /** Test activity exposing theme predicates and counting {@link #recreateActivity()} calls. */
    public static class TestNtpThemeActivity extends ChromeBaseAppCompatActivity {
        boolean mShouldApplyDynamicColors = true;
        boolean mShouldApplyNtpThemeCustomization = true;
        int mRecreateCount;

        @Override
        protected boolean shouldApplyDynamicColors() {
            return mShouldApplyDynamicColors;
        }

        @Override
        protected boolean shouldApplyNtpThemeCustomization() {
            return mShouldApplyNtpThemeCustomization;
        }

        @Override
        protected void recreateActivity() {
            mRecreateCount++;
        }
    }
}
