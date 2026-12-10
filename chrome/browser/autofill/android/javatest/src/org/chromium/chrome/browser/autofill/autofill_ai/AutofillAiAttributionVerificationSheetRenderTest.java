// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.ui.base.LocalizationUtils.setRtlForTesting;

import android.app.Activity;
import android.view.View;
import android.view.ViewGroup;

import androidx.core.view.ViewCompat;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.params.ParameterAnnotations.ClassParameter;
import org.chromium.base.test.params.ParameterAnnotations.UseRunnerDelegate;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.autofill.R;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.autofill.autofill_ai.EntityAttributeUpdateType;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager;
import org.chromium.components.browser_ui.widget.scrim.ScrimManager.ScrimClient;
import org.chromium.ui.KeyboardVisibilityDelegate;
import org.chromium.ui.base.ImmutableWeakReference;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.test.util.AutoResetBlankUiTestActivityRule;
import org.chromium.ui.test.util.RenderTestRule.Component;

import java.io.IOException;
import java.util.List;

/** Render tests for the Autofill AI attribution verification bottom sheet. */
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@RunWith(ParameterizedRunner.class)
@UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
public class AutofillAiAttributionVerificationSheetRenderTest {
    @ClassParameter
    private static final List<ParameterSet> sClassParams =
            List.of(
                    new ParameterSet().value(false, false).name("Default"),
                    new ParameterSet().value(false, true).name("RTL"),
                    new ParameterSet().value(true, false).name("NightMode"));

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AutoResetBlankUiTestActivityRule mActivityTestRule =
            new AutoResetBlankUiTestActivityRule();

    @Rule
    public final ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(8)
                    .setDescription("Use BlankUiTestActivity for deterministic sheet height")
                    .setBugComponent(Component.UI_BROWSER_AUTOFILL)
                    .build();

    @Mock private AutofillAiAttributionVerificationSheetCoordinator.Delegate mDelegate;

    private ScrimManager mScrimManager;
    private ManagedBottomSheetController mBottomSheetController;
    private AutofillAiAttributionVerificationSheetCoordinator mCoordinator;

    public AutofillAiAttributionVerificationSheetRenderTest(
            boolean nightModeEnabled, boolean useRtlLayout) {
        setRtlForTesting(useRtlLayout);
        mActivityTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setNightModeEnabled(nightModeEnabled);
        mRenderTestRule.setVariantPrefix(useRtlLayout ? "RTL" : "LTR");
    }

    @Before
    public void setUp() {
        mActivityTestRule.launchActivity(null);
        runOnUiThreadBlocking(() -> setUpBottomSheetController(mActivityTestRule.getActivity()));
    }

    @After
    public void tearDown() {
        setRtlForTesting(false);
        runOnUiThreadBlocking(
                () -> {
                    if (mCoordinator != null) {
                        mCoordinator.destroy();
                    }
                    if (mBottomSheetController != null) {
                        mBottomSheetController.destroy();
                    }
                    if (mScrimManager != null) {
                        mScrimManager.destroy();
                    }
                    Activity activity = mActivityTestRule.getActivity();
                    if (activity != null) {
                        // InsetObserver has no destroy(); clear the listeners installed on
                        // decorView.
                        View decorView = activity.getWindow().getDecorView();
                        ViewCompat.setWindowInsetsAnimationCallback(decorView, null);
                        ViewCompat.setOnApplyWindowInsetsListener(decorView, null);
                    }
                });
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testPassportEntityAttributes() throws IOException {
        showBottomSheet(
                "Passport filled with Gemini",
                "From your Photos. To stop seeing this suggestion, remove it from Chrome.",
                List.of(
                        createAttribute("Name", "Alex Park"),
                        createAttribute("Country", "United States"),
                        createAttribute("Number", "E12345678"),
                        createAttribute("Issue date", "Oct. 10, 2019"),
                        createAttribute("Expiration date", "Oct. 10, 2029")));

        View bottomSheetView = mActivityTestRule.getActivity().findViewById(R.id.bottom_sheet);
        CriteriaHelper.pollUiThread(bottomSheetView::isLaidOut);
        ChromeRenderTestRule.sanitize(bottomSheetView);
        mRenderTestRule.render(
                bottomSheetView, "autofill_ai_attribution_verification_sheet_passport");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testLongLabelsAndValuesWrapWithoutTruncation() throws IOException {
        showBottomSheet(
                "National identification document filled with Gemini",
                "From your Photos. To stop seeing this suggestion, remove it from Chrome. Verify"
                        + " every field below against the original document before submitting.",
                List.of(
                        createAttribute(
                                "Issuing authority and registration office",
                                "Department of State National Passport Information Center"),
                        createAttribute(
                                "Document identification number",
                                "US-PASSPORT-9876543210-LONG-ID-VERIFICATION")));

        View bottomSheetView = mActivityTestRule.getActivity().findViewById(R.id.bottom_sheet);
        CriteriaHelper.pollUiThread(bottomSheetView::isLaidOut);
        ChromeRenderTestRule.sanitize(bottomSheetView);
        mRenderTestRule.render(
                bottomSheetView, "autofill_ai_attribution_verification_sheet_long_values");
    }

    private void setUpBottomSheetController(Activity activity) {
        ViewGroup contentView = activity.findViewById(android.R.id.content);
        mScrimManager = new ScrimManager(activity, contentView, ScrimClient.NONE);
        InsetObserver insetObserver =
                new InsetObserver(
                        new ImmutableWeakReference<>(activity.getWindow().getDecorView()),
                        new ImmutableWeakReference<>(activity.getApplicationContext()),
                        false,
                        false);
        mBottomSheetController =
                BottomSheetControllerFactory.createBottomSheetController(
                        () -> mScrimManager,
                        activity.getWindow(),
                        KeyboardVisibilityDelegate.getInstance(),
                        () -> contentView,
                        () -> 0,
                        null,
                        insetObserver,
                        false);
    }

    private void showBottomSheet(
            String title, String subtitle, List<EntityAttributeUpdateDetails> attributes) {
        runOnUiThreadBlocking(
                () -> {
                    mCoordinator =
                            new AutofillAiAttributionVerificationSheetCoordinator(
                                    mActivityTestRule.getActivity(),
                                    mBottomSheetController,
                                    mDelegate);
                    mCoordinator.requestShowContent(title, subtitle, attributes);
                });
        BottomSheetTestSupport.waitForState(mBottomSheetController, SheetState.FULL);
    }

    private static EntityAttributeUpdateDetails createAttribute(String name, String value) {
        return new EntityAttributeUpdateDetails(
                name,
                value,
                /* oldAttributeValue= */ "",
                EntityAttributeUpdateType.NEW_ENTITY_ATTRIBUTE_ADDED);
    }
}
