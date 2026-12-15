// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.modaldialog;

import static androidx.core.view.WindowInsetsCompat.Type.systemBars;
import static androidx.test.espresso.assertion.ViewAssertions.matches;

import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertEquals;

import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.checkCurrentPresenter;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.checkDialogDismissalCause;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.checkPendingSize;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.createDialog;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.createDialogWithDialogStyle;

import android.app.Activity;
import android.graphics.Color;
import android.os.Build;
import android.view.View;
import android.view.Window;
import android.widget.Button;

import androidx.activity.OnBackPressedCallback;
import androidx.core.graphics.Insets;
import androidx.core.view.ViewCompat;
import androidx.core.view.WindowInsetsCompat;
import androidx.test.espresso.Espresso;
import androidx.test.espresso.matcher.BoundedMatcher;
import androidx.test.filters.MediumTest;
import androidx.test.filters.SmallTest;

import org.hamcrest.Description;
import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableNonNullObservableSupplier;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.content_public.browser.test.ContentJUnit4ClassRunner;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.ImmutableWeakReference;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.test.util.BlankUiTestActivity;

import java.util.concurrent.TimeoutException;

/** Tests for {@link AppModalPresenter}. */
@RunWith(ContentJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@EnableFeatures(ModalDialogFeatureList.MODAL_DIALOG_LAYOUT_WITH_SYSTEM_INSETS)
public class AppModalPresenterTest {
    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> activityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    private class TestObserver implements ModalDialogTestUtils.TestDialogDismissedObserver {
        public final CallbackHelper onDialogDismissedCallback = new CallbackHelper();

        @Override
        public void onDialogDismissed(int dismissalCause) {
            onDialogDismissedCallback.notifyCalled();
            checkDialogDismissalCause(mExpectedDismissalCause, dismissalCause);
        }
    }

    private static Activity sActivity;
    private ModalDialogManager mManager;
    private InsetObserver mInsetObserver;
    private SettableNonNullObservableSupplier<Boolean> mEdgeToEdgeStateSupplier;
    private TestObserver mTestObserver;
    private Integer mExpectedDismissalCause;

    @BeforeClass
    public static void setupSuite() {
        activityTestRule.launchActivity(null);
        sActivity = activityTestRule.getActivity();
    }

    @Before
    public void setupTest() {
        mTestObserver = new TestObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mEdgeToEdgeStateSupplier = ObservableSuppliers.createNonNull(false);
                    mManager =
                            new ModalDialogManager(
                                    new AppModalPresenter(sActivity),
                                    ModalDialogManager.ModalDialogType.APP,
                                    mEdgeToEdgeStateSupplier,
                                    /* isEdgeToEdgeEverywhereEnabled= */ false);
                    View rootView = sActivity.getWindow().getDecorView().getRootView();
                    mInsetObserver =
                            new InsetObserver(
                                    new ImmutableWeakReference<>(rootView),
                                    new ImmutableWeakReference<>(sActivity),
                                    /* enableKeyboardOverlayMode= */ true,
                                    /* enableExtraEdgeToEdgeLogging= */ false);
                    ViewCompat.setOnApplyWindowInsetsListener(rootView, null);
                    mManager.setInsetObserver(mInsetObserver);
                });
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mManager != null) {
                        mManager.destroy();
                    }
                });
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_BackPressed() {
        PropertyModel dialog1 = createDialog(sActivity, mManager, "1", null);
        PropertyModel dialog2 = createDialog(sActivity, mManager, "2", null);

        // Initially there are no dialogs in the pending list.
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkCurrentPresenter(mManager, null);

        // Add two app modal dialogs available for showing. The first dialog should be shown first.
        ModalDialogState dialog1State =
                Triggers.runOnUiThreadTo(
                                () -> {
                                    mManager.showDialog(dialog1, ModalDialogType.APP);
                                    mManager.showDialog(dialog2, ModalDialogType.APP);
                                })
                        .enterState(newAppDialogState("1"));
        checkPendingSize(mManager, ModalDialogType.APP, 1);

        // Perform back press. The first app modal dialog should be dismissed, and the second one
        // should be shown.
        ModalDialogState dialog2State =
                dialog1State.pressBackTo().exitStateAnd().enterState(newAppDialogState("2"));
        checkPendingSize(mManager, ModalDialogType.APP, 0);

        // Perform a second back press. The second app modal dialog should be dismissed.
        dialog2State.pressBackTo().exitState();
        checkPendingSize(mManager, ModalDialogType.APP, 0);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_DismissalCause_BackPressed() throws Exception {
        PropertyModel dialog = createDialog(sActivity, mManager, "title", mTestObserver);
        mExpectedDismissalCause = DialogDismissalCause.NAVIGATE_BACK_OR_TOUCH_OUTSIDE;

        ModalDialogState dialogState =
                Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                        .enterState(newAppDialogState("title"));

        // Dismiss the app modal dialog and verify dismissal cause.
        int callCount = mTestObserver.onDialogDismissedCallback.getCallCount();
        dialogState.pressBackTo().exitState();
        mTestObserver.onDialogDismissedCallback.waitForCallback(callCount);

        mExpectedDismissalCause = null;
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testBackPressedCallback_ModalDialogProperty_IsFired() throws TimeoutException {
        PropertyModel dialog = createDialog(sActivity, mManager, "title", null);
        CallbackHelper callbackHelper = new CallbackHelper();
        final OnBackPressedCallback onBackPressedCallback =
                new OnBackPressedCallback(true) {
                    @Override
                    public void handleOnBackPressed() {
                        callbackHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    dialog.set(
                            ModalDialogProperties.APP_MODAL_DIALOG_BACK_PRESS_HANDLER,
                            onBackPressedCallback);
                });

        Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                .enterState(newAppDialogState("title"));

        Espresso.pressBack();
        callbackHelper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testBackPressedCallback_alreadyAddedToDispatcher_reboundSafely()
            throws TimeoutException {
        PropertyModel dialog1 = createDialog(sActivity, mManager, "title 1", null);
        PropertyModel dialog2 = createDialog(sActivity, mManager, "title 2", null);
        CallbackHelper callbackHelper = new CallbackHelper();
        final OnBackPressedCallback onBackPressedCallback =
                new OnBackPressedCallback(true) {
                    @Override
                    public void handleOnBackPressed() {
                        callbackHelper.notifyCalled();
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    dialog1.set(
                            ModalDialogProperties.APP_MODAL_DIALOG_BACK_PRESS_HANDLER,
                            onBackPressedCallback);
                });

        ModalDialogState dialog1State =
                Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.APP))
                        .enterState(newAppDialogState("title 1"));

        // Dismiss dialog1 so its OnBackPressedCallback is removed before rebinding to dialog2.
        dialog1State
                .runOnUiThreadTo(
                        () -> mManager.dismissDialog(dialog1, DialogDismissalCause.UNKNOWN))
                .exitState();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    dialog2.set(
                            ModalDialogProperties.APP_MODAL_DIALOG_BACK_PRESS_HANDLER,
                            onBackPressedCallback);
                });

        Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog2, ModalDialogType.APP))
                .enterState(newAppDialogState("title 2"));

        Espresso.pressBack();
        callbackHelper.waitForCallback(0);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/479879586
    public void testButton_negativeButtonFilled() {
        PropertyModel dialog =
                createDialog(
                        sActivity,
                        mManager,
                        "title",
                        mTestObserver,
                        ModalDialogProperties.ButtonStyles.PRIMARY_OUTLINE_NEGATIVE_FILLED);
        ModalDialogState dialogState = newAppDialogState("title");
        dialogState.declarePositiveButton();
        dialogState.declareNegativeButton();
        Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                .enterState(dialogState);
        dialogState.negativeButtonElement.check(matches(hasCurrentTextColor(Color.WHITE)));
        dialogState.positiveButtonElement.check(matches(not(hasCurrentTextColor(Color.WHITE))));
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/479879586
    public void testButton_primaryButtonFilled() {
        PropertyModel dialog =
                createDialog(
                        sActivity,
                        mManager,
                        "title",
                        mTestObserver,
                        ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE);
        ModalDialogState dialogState = newAppDialogState("title");
        dialogState.declarePositiveButton();
        dialogState.declareNegativeButton();
        Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                .enterState(dialogState);
        dialogState.negativeButtonElement.check(matches(not(hasCurrentTextColor(Color.WHITE))));
        dialogState.positiveButtonElement.check(matches(hasCurrentTextColor(Color.WHITE)));
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @DisableIf.Device(DeviceFormFactor.DESKTOP_FREEFORM) // crbug.com/479879586
    public void testButton_primaryAndNegativeButtonsFilled() {
        PropertyModel dialog =
                createDialog(
                        sActivity,
                        mManager,
                        "title",
                        mTestObserver,
                        ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_FILLED);
        ModalDialogState dialogState = newAppDialogState("title");
        dialogState.declarePositiveButton();
        dialogState.declareNegativeButton();
        Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                .enterState(dialogState);
        dialogState.negativeButtonElement.check(matches(hasCurrentTextColor(Color.WHITE)));
        dialogState.positiveButtonElement.check(matches(hasCurrentTextColor(Color.WHITE)));
    }

    @Test
    @MediumTest
    @Feature({"ModalDialog"})
    // TODO(crbug.com/428281050): Do not read color from system window bars on B+.
    @DisableIf.Build(
            sdk_is_greater_than = Build.VERSION_CODES.VANILLA_ICE_CREAM,
            message = "crbug.com/428281050")
    public void testFullscreenDarkStyle() {
        PropertyModel dialog =
                createDialogWithDialogStyle(
                        sActivity,
                        mManager,
                        "title",
                        mTestObserver,
                        ModalDialogProperties.DialogStyles.FULLSCREEN_DARK_DIALOG);
        Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                .enterState(newAppDialogState("title"));
        Window window = ((AppModalPresenter) mManager.getCurrentPresenterForTest()).getWindow();

        assertEquals(
                sActivity.getColor(R.color.toolbar_background_primary_dark),
                window.getStatusBarColor());
        assertEquals(
                sActivity.getColor(R.color.toolbar_background_primary_dark),
                window.getNavigationBarColor());
        assertEquals(
                sActivity.getColor(R.color.bottom_system_nav_divider_color_light),
                window.getNavigationBarDividerColor());
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDialogDimensionsWithNonZeroSystemBarsInsets() {
        doTestDialogDimensions(
                /* leftInset= */ 50,
                /* topInset= */ 80,
                /* rightInset= */ 40,
                /* bottomInset= */ 64);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDialogDimensionsWithNoSystemBarsInsets() {
        doTestDialogDimensions(
                /* leftInset= */ 0, /* topInset= */ 0, /* rightInset= */ 0, /* bottomInset= */ 0);
    }

    private void doTestDialogDimensions(
            int leftInset, int topInset, int rightInset, int bottomInset) {
        PropertyModel dialog =
                createDialog(
                        sActivity,
                        mManager,
                        "title",
                        mTestObserver,
                        ModalDialogProperties.ButtonStyles.PRIMARY_FILLED_NEGATIVE_OUTLINE);

        var displayMetrics = sActivity.getResources().getDisplayMetrics();
        var windowWidth = displayMetrics.widthPixels;
        var windowHeight = displayMetrics.heightPixels;

        // Set a minimum height / width for the dialog view so that it is considered large with
        // respect to the window size.
        var customView = new View(sActivity);
        customView.setMinimumHeight(windowHeight - 20);
        customView.setMinimumWidth(windowWidth - 20);
        ThreadUtils.runOnUiThreadBlocking(
                () -> dialog.set(ModalDialogProperties.CUSTOM_VIEW, customView));

        // Apply window insets before dialog is shown in a simulated edge-to-edge environment.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    var windowInsets =
                            new WindowInsetsCompat.Builder()
                                    .setInsets(
                                            systemBars(),
                                            Insets.of(leftInset, topInset, rightInset, bottomInset))
                                    .build();
                    mEdgeToEdgeStateSupplier.set(true);
                    mInsetObserver.onApplyWindowInsets(
                            sActivity.getWindow().getDecorView().getRootView(), windowInsets);
                });
        ModalDialogState dialogState =
                Triggers.runOnUiThreadTo(() -> mManager.showDialog(dialog, ModalDialogType.APP))
                        .enterState(newAppDialogState("title"));

        // Verify dialog edges don't draw into insets' regions.
        ModalDialogView view = dialogState.dialogElement.value();
        int maxExpectedWidth = windowWidth - 2 * Math.max(rightInset, leftInset);
        int maxExpectedHeight = windowHeight - 2 * Math.max(topInset, bottomInset);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(view.isLayoutRequested(), Matchers.is(false));
                    Criteria.checkThat(view.getWidth(), Matchers.greaterThan(0));
                    Criteria.checkThat(view.getHeight(), Matchers.greaterThan(0));
                    Criteria.checkThat(
                            "View is wider than expected.",
                            view.getWidth(),
                            Matchers.lessThanOrEqualTo(maxExpectedWidth));
                    Criteria.checkThat(
                            "View is taller than expected.",
                            view.getHeight(),
                            Matchers.lessThanOrEqualTo(maxExpectedHeight));
                });

        // Exit edge-to-edge state.
        ThreadUtils.runOnUiThreadBlocking(() -> mEdgeToEdgeStateSupplier.set(false));
    }

    private ModalDialogState newAppDialogState(String title) {
        ModalDialogState state = new ModalDialogState();
        state.declarePresenter(mManager, ModalDialogType.APP);
        state.declareTitle(title);
        return state;
    }

    private static Matcher<View> hasCurrentTextColor(int expected) {
        return new BoundedMatcher<>(Button.class) {
            private int mColor;

            @Override
            public boolean matchesSafely(Button button) {
                mColor = button.getCurrentTextColor();
                return expected == mColor;
            }

            @Override
            public void describeTo(final Description description) {
                description.appendText("Color did not match " + mColor);
            }
        };
    }
}
