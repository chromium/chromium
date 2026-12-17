// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill.no_passkeys;

import static org.junit.Assert.assertNotNull;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.util.ApplicationTestUtils.finishActivity;
import static org.chromium.ui.base.LocalizationUtils.setRtlForTesting;

import android.app.Dialog;
import android.view.View;
import android.view.ViewGroup;

import androidx.test.filters.MediumTest;
import androidx.test.runner.lifecycle.Stage;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.DeviceInfo;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.ApplicationTestUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiController;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiControllerImpl;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.browser_ui.modaldialog.AppModalPresenter;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ImmutableWeakReference;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.ui.test.util.NightModeTestUtils;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;
import java.lang.ref.WeakReference;
import java.util.Arrays;
import java.util.List;

/**
 * These tests render screenshots of touch to fill for credit cards sheet and compare them to a gold
 * standard.
 */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
public class NoPasskeysBottomSheetRenderTest {
    private static final String TEST_ORIGIN = "origin.com";

    @ParameterAnnotations.ClassParameter
    private static final List<ParameterSet> sClassParams =
            Arrays.asList(
                    new ParameterSet().value(false, false).name("Default"),
                    new ParameterSet().value(false, true).name("RTL"),
                    new ParameterSet().value(true, false).name("NightMode"));

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(0)
                    .setBugComponent(Component.UI_BROWSER_PASSWORDS)
                    .build();

    @Rule
    public final BaseActivityTestRule<BlankUiTestActivity> mActivityRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Mock NoPasskeysBottomSheetCoordinator.NativeDelegate mNativeDelegate;

    private final boolean mNightModeEnabled;
    private final boolean mUseRtlLayout;
    private InsetObserver mInsetObserver;
    private BottomSheetController mBottomSheetController;
    private WindowAndroid mWindowAndroid;
    private AdaptiveUiControllerImpl mAdaptiveUiController;
    private NoPasskeysBottomSheetCoordinator mCoordinator;

    public NoPasskeysBottomSheetRenderTest(boolean nightModeEnabled, boolean useRtlLayout) {
        mNightModeEnabled = nightModeEnabled;
        mUseRtlLayout = useRtlLayout;
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setVariantPrefix(useRtlLayout ? "RTL" : "LTR");
    }

    @Before
    public void setUp() throws InterruptedException {
        setRtlForTesting(mUseRtlLayout);
        NightModeTestUtils.setUpNightModeForBlankUiTestActivity(mNightModeEnabled);
        mActivityRule.launchActivity(null);
        ApplicationTestUtils.waitForActivityState(mActivityRule.getActivity(), Stage.RESUMED);
        runOnUiThreadBlocking(
                () -> {
                    mInsetObserver =
                            new InsetObserver(
                                    new ImmutableWeakReference<>(
                                            getActivity().getWindow().getDecorView()),
                                    new ImmutableWeakReference<>(
                                            getActivity().getApplicationContext()),
                                    /* enableKeyboardOverlayMode= */ false,
                                    /* enableExtraEdgeToEdgeLogging= */ false);

                    mBottomSheetController = createBottomSheetController();
                    mWindowAndroid =
                            new WindowAndroid(getActivity(), /* occlusionTrackingAllowed= */ false);
                    mAdaptiveUiController =
                            new AdaptiveUiControllerImpl(
                                    mWindowAndroid,
                                    getActivity().getModalDialogManager(),
                                    mBottomSheetController);
                    mCoordinator =
                            new NoPasskeysBottomSheetCoordinator(
                                    new WeakReference<>(getActivity()),
                                    new WeakReference<>(mBottomSheetController),
                                    new WeakReference<>(null),
                                    mNativeDelegate);
                });
    }

    @After
    public void tearDown() {
        DeviceInfo.resetIsDesktopForTesting();
        setRtlForTesting(false);
        runOnUiThreadBlocking(
                () -> {
                    if (mAdaptiveUiController != null) {
                        mAdaptiveUiController.destroy();
                    }
                    if (mWindowAndroid != null) {
                        mWindowAndroid.destroy();
                    }
                });
        try { // Because activity may already be closed (e.g. during to last test's tear down).
            finishActivity(getActivity());
        } catch (Exception e) {
        }
        runOnUiThreadBlocking(NightModeTestUtils::tearDownNightModeForBlankUiTestActivity);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRendersAllButtons() throws IOException {
        runOnUiThreadBlocking(() -> mCoordinator.show(TEST_ORIGIN));
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        mRenderTestRule.render(
                getActivity().findViewById(R.id.bottom_sheet), "touch_to_fill_no_passkeys_sheet");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRendersAdaptiveUiSheet() throws IOException {
        DeviceInfo.setIsDesktopForTesting(false);
        NoPasskeysBottomSheetCoordinator coordinator =
                createAdaptiveUiCoordinator(mAdaptiveUiController);
        runOnUiThreadBlocking(() -> coordinator.show(TEST_ORIGIN));
        BottomSheetTestSupport.waitForOpen(mBottomSheetController);

        View sheetView = getActivity().findViewById(R.id.bottom_sheet);
        if (mUseRtlLayout) {
            runOnUiThreadBlocking(() -> sheetView.setLayoutDirection(View.LAYOUT_DIRECTION_RTL));
        }
        mRenderTestRule.render(sheetView, "touch_to_fill_no_passkeys_adaptive_sheet");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRendersAdaptiveUiDialog() throws IOException {
        DeviceInfo.setIsDesktopForTesting(true);
        NoPasskeysBottomSheetCoordinator coordinator =
                createAdaptiveUiCoordinator(mAdaptiveUiController);
        runOnUiThreadBlocking(() -> coordinator.show(TEST_ORIGIN));

        Dialog dialog =
                runOnUiThreadBlocking(
                        () ->
                                ((AppModalPresenter)
                                                getActivity()
                                                        .getModalDialogManager()
                                                        .getCurrentPresenterForTest())
                                        .getDialogForTesting());
        assertNotNull(dialog);
        assertNotNull(dialog.getWindow());
        View dialogView = dialog.getWindow().getDecorView();
        if (mUseRtlLayout) {
            // The window's first traversal resets the decor view's layout direction, so set it on
            // the content view to keep the RTL render deterministic.
            runOnUiThreadBlocking(
                    () ->
                            dialog.findViewById(android.R.id.content)
                                    .setLayoutDirection(View.LAYOUT_DIRECTION_RTL));
        }
        mRenderTestRule.render(dialogView, "touch_to_fill_no_passkeys_adaptive_dialog");
    }

    private NoPasskeysBottomSheetCoordinator createAdaptiveUiCoordinator(
            AdaptiveUiController adaptiveUiController) {
        return new NoPasskeysBottomSheetCoordinator(
                new WeakReference<>(getActivity()),
                new WeakReference<>(mBottomSheetController),
                new WeakReference<>(adaptiveUiController),
                mNativeDelegate);
    }

    private BlankUiTestActivity getActivity() {
        return mActivityRule.getActivity();
    }

    private BottomSheetController createBottomSheetController() {
        ViewGroup activityContentView = getActivity().findViewById(android.R.id.content);
        ScrimManager scrimManager =
                new ScrimManager(getActivity(), activityContentView, ScrimClient.NONE);
        return BottomSheetControllerFactory.createFullWidthBottomSheetController(
                () -> scrimManager,
                getActivity().getWindow(),
                KeyboardVisibilityDelegate.getInstance(),
                () -> activityContentView,
                mInsetObserver);
    }
}
