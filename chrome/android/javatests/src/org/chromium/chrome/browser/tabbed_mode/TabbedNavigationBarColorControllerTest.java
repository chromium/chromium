// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tabbed_mode;

import static com.google.common.truth.Truth.assertThat;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.atLeastOnce;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import android.animation.ValueAnimator;
import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Color;
import android.os.Build;
import android.view.View;
import android.view.Window;

import androidx.annotation.ColorInt;
import androidx.core.graphics.ColorUtils;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mockito;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.MaxAndroidSdkLevel;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.base.test.util.TestAnimations.EnableAnimations;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.fullscreen.FullscreenManager;
import org.chromium.chrome.browser.fullscreen.FullscreenOptions;
import org.chromium.chrome.browser.layouts.LayoutTestUtils;
import org.chromium.chrome.browser.layouts.LayoutType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.edge_to_edge.EdgeToEdgeUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.ntp.IncognitoNewTabPageStation;
import org.chromium.chrome.test.transit.ntp.RegularNewTabPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.styles.SemanticColorUtils;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimProperties;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.edge_to_edge.EdgeToEdgeSystemBarColorHelper;
import org.chromium.ui.edge_to_edge.WindowSystemBarColorHelper;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.List;
import java.util.concurrent.TimeoutException;
import java.util.function.IntSupplier;

/** Tests for {@link TabbedNavigationBarColorController}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@Features.DisableFeatures({
    ChromeFeatureList.EDGE_TO_EDGE_MONITOR_CONFIGURATIONS,
    ChromeFeatureList.ANDROID_BOTTOM_BAR
})
@SuppressLint("NewApi")
public class TabbedNavigationBarColorControllerTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final int ANIMATION_CHECK_INTERVAL_MS = 100;
    private static final int ANIMATION_MAX_TIMEOUT_MS = 2000;

    private WebPageStation mPage;
    private Window mWindow;
    private @ColorInt int mRegularNavigationColor;
    private @ColorInt int mDarkNavigationColor;
    private TabbedNavigationBarColorController mTabbedNavigationBarColorController;
    private EdgeToEdgeSystemBarColorHelper mEdgeToEdgeSystemBarColorHelper;
    private WindowSystemBarColorHelper mWindowSystemBarColorHelper;

    // This should be called directly from tests to allow for settings 3-button mode via
    // EdgeToEdgeUtils.
    public void initialize() {
        mPage = mActivityTestRule.startOnBlankPage();
        mWindow = mActivityTestRule.getActivity().getWindow();
        Context context = mActivityTestRule.getActivity();
        mRegularNavigationColor = SemanticColorUtils.getBottomSystemNavColor(context);
        mDarkNavigationColor = context.getColor(R.color.default_bg_color_dark);
        TabbedRootUiCoordinator tabbedRootUiCoordinator =
                (TabbedRootUiCoordinator)
                        mActivityTestRule.getActivity().getRootUiCoordinatorForTesting();
        mTabbedNavigationBarColorController =
                tabbedRootUiCoordinator
                        .getTabbedSystemUiCoordinatorForTesting()
                        .getNavigationBarColorController();
        mEdgeToEdgeSystemBarColorHelper =
                mActivityTestRule
                        .getActivity()
                        .getEdgeToEdgeManager()
                        .getEdgeToEdgeSystemBarColorHelper();
        mWindowSystemBarColorHelper = mEdgeToEdgeSystemBarColorHelper.getWindowHelperForTesting();
    }

    private int getNavigationBarColor() {
        // TODO(crbug.com/571073808): Clean up E2E check
        return EdgeToEdgeUtils.isEdgeToEdgeEverywhereEnabled()
                ? mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor()
                : mWindow.getNavigationBarColor();
    }

    private void assertNavigationBarColor(
            IntSupplier expectedColorSupplier, String failureMessage) {
        CriteriaHelper.pollUiThread(
                () ->
                        Criteria.checkThat(
                                failureMessage,
                                getNavigationBarColor(),
                                Matchers.is(expectedColorSupplier.getAsInt())));
    }

    @Test
    @SmallTest
    public void testToggleOverview() {
        initialize();

        assertNavigationBarColor(
                () -> mActivityTestRule.getActivityTab().getBackgroundColor(),
                "Navigation bar should match the tab background before entering overview mode.");

        LayoutTestUtils.startShowingAndWaitForLayout(
                mActivityTestRule.getActivity().getLayoutManager(), LayoutType.HUB, false);

        assertNavigationBarColor(
                () -> mRegularNavigationColor,
                "Navigation bar should be colorSurface in overview mode.");

        LayoutTestUtils.startShowingAndWaitForLayout(
                mActivityTestRule.getActivity().getLayoutManager(), LayoutType.BROWSING, false);

        assertNavigationBarColor(
                () -> mActivityTestRule.getActivityTab().getBackgroundColor(),
                "Navigation bar should match the tab background after exiting overview mode.");
    }

    @Test
    @SmallTest
    @MaxAndroidSdkLevel(29)
    public void testToggleIncognitoPreEdgeToEdge() {
        initialize();

        IncognitoNewTabPageStation incognitoNtp = mPage.openNewIncognitoTabOrWindowFast();

        assertEquals(
                mDarkNavigationColor,
                incognitoNtp.getActivity().getWindow().getNavigationBarColor());

        if (!incognitoNtp.getActivity().isIncognitoWindow()) {
            RegularNewTabPageStation regularNtp = incognitoNtp.openNewTabOrWindowFast();
            assertEquals(
                    mActivityTestRule.getActivityTab().getBackgroundColor(),
                    regularNtp.getActivity().getWindow().getNavigationBarColor());
        }
    }

    @Test
    @SmallTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.R)
    @Restriction(DeviceFormFactor.PHONE)
    public void testToggleIncognitoEdgeToEdge() {
        initialize();

        IncognitoNewTabPageStation incognitoNtp = mPage.openNewIncognitoTabOrWindowFast();
        assertEquals(mDarkNavigationColor, mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor());

        if (!incognitoNtp.getActivity().isIncognitoWindow()) {
            RegularNewTabPageStation regularNtp = incognitoNtp.openNewTabOrWindowFast();
            CriteriaHelper.pollUiThread(
                    () ->
                            mActivityTestRule.getActivityTab().getBackgroundColor()
                                    == mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor());
        }
    }

    @Test
    @MediumTest
    @DisabledTest(message = "crbug.com/40876827")
    public void testToggleFullscreen() throws TimeoutException {
        initialize();

        assertEquals(
                "Navigation bar should be colorSurface before entering fullscreen mode.",
                mRegularNavigationColor,
                getNavigationBarColor());

        String url =
                mActivityTestRule
                        .getTestServer()
                        .getURL("/content/test/data/media/video-player.html");
        mActivityTestRule.loadUrl(url);
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        FullscreenToggleObserver observer = new FullscreenToggleObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> activity.getFullscreenManager().addObserver(observer));

        enterFullscreen(observer, activity.getCurrentWebContents());

        assertEquals(
                "Navigation bar should be dark in fullscreen mode.",
                mDarkNavigationColor,
                getNavigationBarColor());

        exitFullscreen(observer, activity.getCurrentWebContents());

        assertEquals(
                "Navigation bar should be colorSurface after exiting fullscreen mode.",
                mRegularNavigationColor,
                getNavigationBarColor());
    }

    @Test
    @MediumTest
    @MaxAndroidSdkLevel(29)
    public void testSetNavigationBarScrimFractionPreEdgeToEdge() {
        initialize();

        assertEquals(
                "Navigation bar should match the tab background on normal tabs.",
                mActivityTestRule.getActivityTab().getBackgroundColor(),
                mWindow.getNavigationBarColor());

        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        View rootView = activity.findViewById(R.id.tab_switcher_view_holder_stub);
        ScrimManager scrimManager = activity.getRootUiCoordinatorForTesting().getScrimManager();

        PropertyModel outerPropertyModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                                            .with(ScrimProperties.ANCHOR_VIEW, rootView)
                                            .with(ScrimProperties.AFFECTS_NAVIGATION_BAR, true)
                                            .build();
                            scrimManager.showScrim(propertyModel);
                            scrimManager.forceAnimationToFinish(propertyModel);
                            return propertyModel;
                        });

        double regularBrightness = ColorUtils.calculateLuminance(mRegularNavigationColor);
        @ColorInt int withScrim = mWindow.getNavigationBarColor();
        assertNotEquals(mActivityTestRule.getActivityTab().getBackgroundColor(), withScrim);
        assertTrue(regularBrightness > ColorUtils.calculateLuminance(withScrim));

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        scrimManager.hideScrim(
                                outerPropertyModel, /* animate= */ false, /* duration= */ 0));
        assertEquals(
                mActivityTestRule.getActivityTab().getBackgroundColor(),
                mWindow.getNavigationBarColor());
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.R)
    @Restriction(DeviceFormFactor.PHONE)
    public void testSetNavigationBarScrimFractionNotEdgeToEdge() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(true);
        initialize();

        assertEquals(
                "Navigation bar should match the tab background on normal tabs.",
                mActivityTestRule.getActivityTab().getBackgroundColor(),
                mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor());

        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        View rootView = activity.findViewById(R.id.tab_switcher_view_holder_stub);
        ScrimManager scrimManager = activity.getRootUiCoordinatorForTesting().getScrimManager();

        PropertyModel outerPropertyModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                                            .with(ScrimProperties.ANCHOR_VIEW, rootView)
                                            .with(ScrimProperties.AFFECTS_NAVIGATION_BAR, true)
                                            .build();
                            scrimManager.showScrim(propertyModel);
                            scrimManager.forceAnimationToFinish(propertyModel);
                            return propertyModel;
                        });

        double regularBrightness = ColorUtils.calculateLuminance(mRegularNavigationColor);
        CriteriaHelper.pollUiThread(
                () -> {
                    return mActivityTestRule.getActivityTab().getBackgroundColor()
                            != mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor();
                },
                "Navigation bar color should change due to the scrim.");
        @ColorInt int withScrim = mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor();
        assertTrue(regularBrightness > ColorUtils.calculateLuminance(withScrim));

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        scrimManager.hideScrim(
                                outerPropertyModel, /* animate= */ false, /* duration= */ 0));
        CriteriaHelper.pollUiThread(
                () -> {
                    return mActivityTestRule.getActivityTab().getBackgroundColor()
                            == mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor();
                },
                "Navigation bar color should reset after hiding the scrim.");
    }

    @Test
    @MediumTest
    @MinAndroidSdkLevel(Build.VERSION_CODES.R)
    @Restriction(DeviceFormFactor.PHONE)
    public void testSetNavigationBarScrimFractionEdgeToEdge() {
        EdgeToEdgeUtils.setHas3ButtonNavBarForTesting(false);
        initialize();

        assertEquals(
                "Navigation bar should match the tab background on normal tabs.",
                mActivityTestRule.getActivityTab().getBackgroundColor(),
                mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor());

        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        View rootView = activity.findViewById(R.id.tab_switcher_view_holder_stub);
        ScrimManager scrimManager = activity.getRootUiCoordinatorForTesting().getScrimManager();

        PropertyModel outerPropertyModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            PropertyModel propertyModel =
                                    new PropertyModel.Builder(ScrimProperties.ALL_KEYS)
                                            .with(ScrimProperties.ANCHOR_VIEW, rootView)
                                            .with(ScrimProperties.AFFECTS_NAVIGATION_BAR, true)
                                            .build();
                            scrimManager.showScrim(propertyModel);
                            scrimManager.forceAnimationToFinish(propertyModel);
                            return propertyModel;
                        });

        assertEquals(
                "The scrim will show over the edge-to-edge bottom chin, so no color change is"
                        + " expected.",
                mActivityTestRule.getActivityTab().getBackgroundColor(),
                mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        scrimManager.hideScrim(
                                outerPropertyModel, /* animate= */ false, /* duration= */ 0));
        assertEquals(
                mActivityTestRule.getActivityTab().getBackgroundColor(),
                mEdgeToEdgeSystemBarColorHelper.getNavigationBarColor());
    }

    @Test
    @MediumTest
    @EnableAnimations
    @Restriction({DeviceFormFactor.PHONE, DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    @MinAndroidSdkLevel(Build.VERSION_CODES.R)
    public void testNavBarColorAnimationsEdgeToEdgeEverywhere() throws InterruptedException {
        initialize();
        testNavBarColorAnimations();
    }

    private void enterFullscreen(FullscreenToggleObserver observer, WebContents webContents)
            throws TimeoutException {
        String video = "video";
        int onEnterCallCount = observer.getOnEnterFullscreenHelper().getCallCount();

        // Start playback to guarantee it's properly loaded.
        assertTrue("Failed to load video", DOMUtils.isMediaPaused(webContents, video));

        // Trigger requestFullscreen() via a click on a button.
        assertTrue(
                "Failed to click fullscreen node", DOMUtils.clickNode(webContents, "fullscreen"));
        observer.getOnEnterFullscreenHelper()
                .waitForCallback("Failed to enter full screen", onEnterCallCount);
    }

    private void exitFullscreen(FullscreenToggleObserver observer, WebContents webContents)
            throws TimeoutException {
        int onExitCallCount = observer.getOnExitFullscreenHelper().getCallCount();
        DOMUtils.exitFullscreen(webContents);
        observer.getOnExitFullscreenHelper()
                .waitForCallback("Failed to exit full screen", onExitCallCount);
    }

    private static class FullscreenToggleObserver implements FullscreenManager.Observer {
        private final CallbackHelper mOnEnterFullscreenHelper;
        private final CallbackHelper mOnExitFullscreenHelper;

        public FullscreenToggleObserver() {
            mOnEnterFullscreenHelper = new CallbackHelper();
            mOnExitFullscreenHelper = new CallbackHelper();
        }

        public CallbackHelper getOnEnterFullscreenHelper() {
            return mOnEnterFullscreenHelper;
        }

        public CallbackHelper getOnExitFullscreenHelper() {
            return mOnExitFullscreenHelper;
        }

        @Override
        public void onEnterFullscreen(Tab tab, FullscreenOptions options) {
            mOnEnterFullscreenHelper.notifyCalled();
        }

        @Override
        public void onExitFullscreen(Tab tab) {
            mOnExitFullscreenHelper.notifyCalled();
        }
    }

    private void testNavBarColorAnimations() {
        assertThat(mTabbedNavigationBarColorController).isNotNull();

        // Wait for any initial nav bar color transition animation from activity startup to finish
        // before attaching spies.
        CriteriaHelper.pollUiThread(
                () -> {
                    ValueAnimator valueAnimator =
                            mTabbedNavigationBarColorController
                                    .getNavbarColorTransitionAnimationForTesting();

                    return valueAnimator == null || !valueAnimator.isRunning();
                },
                "Initial nav bar color animations did not finish.",
                ANIMATION_MAX_TIMEOUT_MS,
                ANIMATION_CHECK_INTERVAL_MS);

        // Create spies from real instances and inject the spies back on the UI thread.
        EdgeToEdgeSystemBarColorHelper spyEdgeToEdgeSystemBarColorHelper =
                Mockito.spy(mEdgeToEdgeSystemBarColorHelper);
        WindowSystemBarColorHelper spyWindowSystemBarColorHelper =
                Mockito.spy(mWindowSystemBarColorHelper);

        // The initial nav bar color.
        int startColor = Color.BLUE;

        // The target nav bar color after animations.
        int endColor = Color.RED;

        // Trigger the spy injection and initial color change on the UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mTabbedNavigationBarColorController.setEdgeToEdgeSystemBarColorHelperForTesting(
                            spyEdgeToEdgeSystemBarColorHelper);
                    spyEdgeToEdgeSystemBarColorHelper.setWindowHelperForTesting(
                            spyWindowSystemBarColorHelper);
                    Mockito.clearInvocations(spyEdgeToEdgeSystemBarColorHelper);

                    // Set the initial navigation bar color to blue.
                    mTabbedNavigationBarColorController.onBottomAttachedColorChanged(
                            startColor, false, /* disableAnimation= */ true);
                });

        verify(spyEdgeToEdgeSystemBarColorHelper, atLeastOnce())
                .setNavigationBarColor(eq(Color.BLUE));

        // Trigger the color change on the UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    // Change navigation color from blue to red with nav bar color animations
                    // enabled.
                    mTabbedNavigationBarColorController.onBottomAttachedColorChanged(
                            endColor, false, /* disableAnimation= */ false);
                });

        // Poll on the UI thread to ensure that the asserts are called only after the animations are
        // fully over.
        CriteriaHelper.pollUiThread(
                () -> {
                    ValueAnimator valueAnimator =
                            mTabbedNavigationBarColorController
                                    .getNavbarColorTransitionAnimationForTesting();

                    return valueAnimator == null || !valueAnimator.isRunning();
                },
                "Nav bar color animations did not finish.",
                ANIMATION_MAX_TIMEOUT_MS,
                ANIMATION_CHECK_INTERVAL_MS);

        ArgumentCaptor<Integer> argumentCaptor = ArgumentCaptor.forClass(Integer.class);

        verify(spyEdgeToEdgeSystemBarColorHelper, atLeastOnce())
                .setNavigationBarColor(argumentCaptor.capture());
        List<Integer> capturedColors = argumentCaptor.getAllValues();

        assertEquals(
                "The first animation color should match the start color.",
                startColor,
                (int) capturedColors.get(0));

        assertEquals(
                "The last animation color should match the end color.",
                endColor,
                (int) capturedColors.get(capturedColors.size() - 1));

        // Ensure that triggering animations don't change the window color.
        verify(spyWindowSystemBarColorHelper, never()).applyNavBarColor();
    }
}
