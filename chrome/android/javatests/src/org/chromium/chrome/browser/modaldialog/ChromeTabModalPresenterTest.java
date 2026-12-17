// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.modaldialog;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.doesNotExist;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.checkCurrentPresenter;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.checkDialogDismissalCause;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.checkPendingSize;
import static org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils.createDialog;

import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;

import androidx.activity.OnBackPressedCallback;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.SmallTest;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.DisplayedCondition;
import org.chromium.base.test.transit.RootSpec;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.RequiresRestart;
import org.chromium.base.test.util.Restriction;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.browser.omnibox.UrlFocusChangeListener;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tabmodel.TabClosingSource;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.ChromeTriggers;
import org.chromium.chrome.test.transit.SoftKeyboardFacility;
import org.chromium.chrome.test.transit.hub.RegularTabSwitcherStation;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.ModalDialogFacility;
import org.chromium.chrome.test.transit.ui.TabModalDialogFacility;
import org.chromium.chrome.test.util.OmniboxTestUtils;
import org.chromium.components.browser_ui.modaldialog.ModalDialogTestUtils;
import org.chromium.components.browser_ui.modaldialog.ModalDialogView;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.concurrent.atomic.AtomicInteger;

/** Tests for {@link ChromeTabModalPresenter}. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
// TODO(http://crbug.com/495529795): Enable side panel and fix this test.
@DisableFeatures({ChromeFeatureList.ENABLE_ANDROID_SIDE_PANEL})
public class ChromeTabModalPresenterTest {
    private class TestObserver
            implements TabObserver,
                    UrlFocusChangeListener,
                    ModalDialogTestUtils.TestDialogDismissedObserver {
        public final CallbackHelper onUrlFocusChangedCallback = new CallbackHelper();
        public final CallbackHelper onDialogDismissedCallback = new CallbackHelper();
        public final CallbackHelper onTabInteractabilityChangedCallback = new CallbackHelper();

        @Override
        public void onUrlFocusChange(boolean hasFocus) {
            onUrlFocusChangedCallback.notifyCalled();
        }

        @Override
        public void onInteractabilityChanged(Tab tab, boolean isInteractable) {
            onTabInteractabilityChangedCallback.notifyCalled();
        }

        @Override
        public void onDialogDismissed(int dismissalCause) {
            onDialogDismissedCallback.notifyCalled();
            checkDialogDismissalCause(mExpectedDismissalCause, dismissalCause);
        }
    }

    @Rule
    public AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    private WebPageStation mPage;
    private ChromeTabbedActivity mActivity;
    private ModalDialogManager mManager;
    private ChromeTabModalPresenter mTabModalPresenter;
    private TestObserver mTestObserver;
    private Integer mExpectedDismissalCause;
    private OmniboxTestUtils mOmnibox;

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnBlankPage();
        mActivity = mPage.getActivity();
        mOmnibox = new OmniboxTestUtils(mActivity);
        mManager = ThreadUtils.runOnUiThreadBlocking(mActivity::getModalDialogManager);
        mTestObserver = new TestObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mActivity
                            .getToolbarManager()
                            .getToolbarLayoutForTesting()
                            .getLocationBar()
                            .getOmniboxStub()
                            .addUrlFocusChangeListener(mTestObserver);
                });
        mTabModalPresenter =
                (ChromeTabModalPresenter) mManager.getPresenterForTest(ModalDialogType.TAB);
    }

    @After
    public void tearDown() {
        mExpectedDismissalCause = null;
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN);
                });
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShow_UrlBarFocused() throws Exception {
        // Show a tab modal dialog. The dialog should be shown on top of the toolbar.
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));

        final View dialogContainer = mTabModalPresenter.getDialogContainerForTest();
        final View controlContainer = mActivity.findViewById(R.id.control_container);
        final ViewGroup containerParent = mTabModalPresenter.getContainerParentForTest();
        final ViewGroup parent = (ViewGroup) controlContainer.getParent();
        final View dialogViewInParent =
                containerParent == parent ? dialogContainer : containerParent;

        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            parent.indexOfChild(dialogViewInParent),
                            Matchers.greaterThan(parent.indexOfChild(controlContainer)));
                });

        // When editing URL, it should be shown on top of the dialog.
        UrlBar urlBar = mActivity.findViewById(R.id.url_bar);
        int callCount = mTestObserver.onUrlFocusChangedCallback.getCallCount();
        mOmnibox.requestFocus();
        mTestObserver.onUrlFocusChangedCallback.waitForCallback(callCount);
        SoftKeyboardFacility softKeyboard =
                mPage.noopTo().enterFacility(new SoftKeyboardFacility());
        CriteriaHelper.pollUiThread(
                () -> {
                    View suggestionsContainer =
                            parent.findViewById(R.id.omnibox_suggestions_container);
                    if (suggestionsContainer == null) {
                        suggestionsContainer =
                                parent.findViewById(R.id.omnibox_suggestions_container_stub);
                    }
                    Criteria.checkThat(suggestionsContainer, Matchers.notNullValue());
                    Criteria.checkThat(
                            parent.indexOfChild(dialogViewInParent),
                            Matchers.lessThan(parent.indexOfChild(suggestionsContainer)));
                });

        // When URL bar is not focused, the dialog should be shown on top of the toolbar again.
        callCount = mTestObserver.onUrlFocusChangedCallback.getCallCount();
        boolean softKeyboardShown = softKeyboard.softKeyboardElement.value();
        mOmnibox.clearFocus();
        mTestObserver.onUrlFocusChangedCallback.waitForCallback(callCount);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            parent.indexOfChild(dialogViewInParent),
                            Matchers.greaterThan(parent.indexOfChild(controlContainer)));
                });

        // Dismiss the dialog by clicking OK. mOmnibox.clearFocus() already waits for client
        // WindowInsets to report the IME hidden; exit SoftKeyboardFacility and, when the keyboard
        // was shown, wait for the OK button to settle past Android 15's delayed InputDispatcher
        // InputMethod window teardown before clicking.
        if (softKeyboardShown) {
            var buttonSpec = dialog1Facility.positiveButtonElement.getViewSpec();
            mPage.noopTo()
                    .waitForAnd(
                            new DisplayedCondition<>(
                                    buttonSpec.getViewMatcher(),
                                    buttonSpec.getViewClass(),
                                    () -> RootSpec.activityRoot(mActivity),
                                    DisplayedCondition.newOptions().withSettleTimeMs(1000).build()))
                    .exitFacility(softKeyboard);
        } else {
            mPage.noopTo().exitFacility(softKeyboard);
        }
        dialog1Facility.positiveButtonElement.clickTo().exitFacility();
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    // Vertical Tabs eligibility selects main_forked_with_secondary_ui_container.xml. It requires a
    // tablet-sized display.
    @EnableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    @Restriction(DeviceFormFactor.TABLET_OR_DESKTOP)
    public void testShow_UrlBarFocusedDuringEnterAnimation_ForkedLayout() throws Exception {
        doTestUrlBarFocusedDuringEnterAnimation(/* expectForkedLayout= */ true);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    // With Side Panel (disabled for this class) and Vertical Tabs disabled, main.xml is used.
    @DisableFeatures({ChromeFeatureList.ANDROID_VERTICAL_TABS})
    public void testShow_UrlBarFocusedDuringEnterAnimation_LegacyLayout() throws Exception {
        doTestUrlBarFocusedDuringEnterAnimation(/* expectForkedLayout= */ false);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testSuspend_ToggleOverview() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivity.getActivityTab().addObserver(mTestObserver));
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        PropertyModel dialog2 = createDialog(mActivity, mManager, "2", null);
        PropertyModel dialog3 = createDialog(mActivity, mManager, "3", null);

        // Initially there are no dialogs in the pending list.
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);

        // Add two tab modal dialogs available for showing.
        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(
                                () -> {
                                    mManager.showDialog(dialog1, ModalDialogType.TAB);
                                    mManager.showDialog(dialog2, ModalDialogType.TAB);
                                })
                        .enterFacility(newTestDialogFacility("1"));
        checkPendingSize(mManager, ModalDialogType.TAB, 1);

        // Tab modal dialogs should be suspended on entering tab switcher.
        int callCount = mTestObserver.onTabInteractabilityChangedCallback.getCallCount();
        RegularTabSwitcherStation tabSwitcher = mPage.openRegularTabSwitcher();
        mTestObserver.onTabInteractabilityChangedCallback.waitForCallback(callCount);
        checkPendingSize(mManager, ModalDialogType.TAB, 2);
        onView(withId(R.id.tab_modal_dialog_container))
                .check(
                        matches(
                                allOf(
                                        not(hasDescendant(withText("1"))),
                                        not(hasDescendant(withText("2"))))));

        // An app modal dialog can be shown in tab switcher.
        ModalDialogFacility dialog3Facility =
                tabSwitcher
                        .runOnUiThreadTo(() -> mManager.showDialog(dialog3, ModalDialogType.APP))
                        .enterFacility(newAppDialogFacility("3"));
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 2);
        onView(withId(R.id.tab_modal_dialog_container)).check(doesNotExist());

        // Close the app modal dialog and verify that the tab modal dialog is still queued.
        dialog3Facility.positiveButtonElement.clickTo().exitFacility();
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 2);

        // Exit overview mode. The first dialog should be showing again, disabling the menu button,
        // so skip the default ToolbarFacility (which expects an enabled menu button).
        callCount = mTestObserver.onTabInteractabilityChangedCallback.getCallCount();
        dialog1Facility = newTestDialogFacility("1");
        mPage =
                tabSwitcher
                        .pressBackTo()
                        .reach(
                                WebPageStation.newBuilder()
                                        .withIncognito(false)
                                        .withFacility(dialog1Facility)
                                        .inSelectedTab()
                                        .withoutDefaultChild(CtaPageStation::getDefaultToolbar));
        mTestObserver.onTabInteractabilityChangedCallback.waitForCallback(callCount);
        checkPendingSize(mManager, ModalDialogType.TAB, 1);

        // Dismiss the first dialog. The second dialog should be shown.
        dialog1Facility.positiveButtonElement.clickTo().replaceFacility(newTestDialogFacility("2"));
        checkPendingSize(mManager, ModalDialogType.TAB, 0);

        // Reset states.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivity.getActivityTab().removeObserver(mTestObserver));
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testSuspend_LastTabClosed() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);

        // Initially there are no dialogs in the pending list.
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);

        // Add a tab modal dialog available for showing.
        mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("1"));
        checkPendingSize(mManager, ModalDialogType.TAB, 0);

        // Tab modal dialogs should be suspended on entering tab switcher.
        RegularTabSwitcherStation tabSwitcher = mPage.openRegularTabSwitcher();
        checkPendingSize(mManager, ModalDialogType.TAB, 1);

        // Close the only tab in the tab switcher. Verify that the queued tab modal dialogs are
        // cleared.
        ChromeTriggers.closeCurrentTabTo(tabSwitcher, TabClosingSource.GRID_TAB_SWITCHER)
                .reach(
                        RegularTabSwitcherStation.afterClosingTab(
                                tabSwitcher,
                                /* regularTabsExist= */ false,
                                /* incognitoTabsExist= */ false));
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    @Restriction(DeviceFormFactor.PHONE)
    public void testSuspend_TabClosed() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        PropertyModel dialog2 = createDialog(mActivity, mManager, "2", null);
        PropertyModel dialog3 = createDialog(mActivity, mManager, "3", null);
        WebPageStation blankPage = mPage.openNewTabFast().loadAboutBlank();

        // Initially there are no dialogs in the pending list.
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);

        // Add a tab modal dialog available for showing.
        blankPage
                .runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("1"));
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 0);

        // Tab modal dialogs should be suspended on entering tab switcher.
        RegularTabSwitcherStation tabSwitcher = blankPage.openRegularTabSwitcher();
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 1);

        // Close current tab in the tab switcher.
        tabSwitcher =
                ChromeTriggers.closeCurrentTabTo(tabSwitcher)
                        .reach(
                                RegularTabSwitcherStation.afterClosingTab(
                                        tabSwitcher,
                                        /* regularTabsExist= */ true,
                                        /* incognitoTabsExist= */ false));
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);

        // Show a new tab modal dialog, and it should be suspended in tab switcher without
        // restricting the browser controls.
        ThreadUtils.runOnUiThreadBlocking(() -> mManager.showDialog(dialog2, ModalDialogType.TAB));
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 1);
        checkCurrentPresenter(mManager, null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertFalse(
                            "Tab content should not be obscured",
                            mActivity.getTabObscuringHandler().isTabContentObscured());
                    assertTrue(
                            "Menu should be enabled",
                            mActivity.getToolbarManager().getMenuButtonView().isEnabled());
                });

        // Show an app modal dialog. The app modal dialog should be shown.
        tabSwitcher
                .runOnUiThreadTo(() -> mManager.showDialog(dialog3, ModalDialogType.APP))
                .enterFacility(newAppDialogFacility("3"));
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 1);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_SwitchTab() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        PropertyModel dialog2 = createDialog(mActivity, mManager, "2", null);

        // Open a new tab and make sure that the current tab is at index 0.
        Tab firstTab = mPage.getTab();
        WebPageStation blankPage = mPage.openNewTabFast().loadAboutBlank();
        Tab newTab = blankPage.getTab();
        WebPageStation page = blankPage.selectTabFast(firstTab, WebPageStation::newBuilder);

        // Initially there are no dialogs in the pending list.
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);

        // Add a tab modal dialog available for showing.
        page.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("1"));
        checkPendingSize(mManager, ModalDialogType.TAB, 0);

        // Dialog should be dismissed after switching to a different tab.
        // Exiting |page| also exits the dialog Facility, expecting the restrictions to be lifted.
        page = page.selectTabFast(newTab, WebPageStation::newBuilder);
        checkPendingSize(mManager, ModalDialogType.TAB, 0);

        // Open a tab modal dialog in the current tab. The dialog should be shown.
        page.runOnUiThreadTo(() -> mManager.showDialog(dialog2, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("2"));
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_BackPressed() {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        PropertyModel dialog2 = createDialog(mActivity, mManager, "2", null);

        // Initially there are no dialogs in the pending list.
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
        checkCurrentPresenter(mManager, null);

        // Add two tab modal dialogs available for showing. The first dialog should be shown first.
        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(
                                () -> {
                                    mManager.showDialog(dialog1, ModalDialogType.TAB);
                                    mManager.showDialog(dialog2, ModalDialogType.TAB);
                                })
                        .enterFacility(newTestDialogFacility("1"));
        checkPendingSize(mManager, ModalDialogType.TAB, 1);

        // Perform a back press. The first tab modal dialog should be dismissed and the second
        // one shown.
        TabModalDialogFacility dialog2Facility =
                dialog1Facility.runTo(this::pressBack).replaceFacility(newTestDialogFacility("2"));
        checkPendingSize(mManager, ModalDialogType.TAB, 0);

        // Perform a second back press. The second tab modal dialog should be dismissed.
        dialog2Facility.runTo(this::pressBack).exitFacility();
        checkPendingSize(mManager, ModalDialogType.APP, 0);
        checkPendingSize(mManager, ModalDialogType.TAB, 0);
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testBackPressed_BackPressHandler() {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        AtomicInteger handledBackPresses = new AtomicInteger();
        OnBackPressedCallback backPressHandler =
                new OnBackPressedCallback(/* enabled= */ true) {
                    @Override
                    public void handleOnBackPressed() {
                        handledBackPresses.incrementAndGet();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> dialog1.set(ModalDialogProperties.BACK_PRESS_HANDLER, backPressHandler));

        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));

        // Perform a back press. The enabled handler runs and the dialog stays.
        pressBack();
        Assert.assertEquals(1, handledBackPresses.get());
        onView(withId(R.id.tab_modal_dialog_container))
                .check(matches(hasDescendant(withText("1"))));
        checkCurrentPresenter(mManager, ModalDialogType.TAB);

        // Disable the handler and perform a second back press. The dialog should be dismissed.
        ThreadUtils.runOnUiThreadBlocking(() -> backPressHandler.setEnabled(false));
        dialog1Facility.runTo(this::pressBack).exitFacility();
        Assert.assertEquals(1, handledBackPresses.get());
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testEscapePressed_BackPressHandler() {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        AtomicInteger handledBackPresses = new AtomicInteger();
        OnBackPressedCallback backPressHandler =
                new OnBackPressedCallback(/* enabled= */ true) {
                    @Override
                    public void handleOnBackPressed() {
                        handledBackPresses.incrementAndGet();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> dialog1.set(ModalDialogProperties.BACK_PRESS_HANDLER, backPressHandler));

        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));

        // Perform an Escape key press. The dialog should be dismissed without running the back
        // press handler.
        dialog1Facility
                .runOnUiThreadTo(
                        () ->
                                mActivity.dispatchKeyEvent(
                                        new KeyEvent(
                                                KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_ESCAPE)))
                .exitFacility();
        Assert.assertEquals(0, handledBackPresses.get());
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_CancelOnTouchOutside() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);

        // Show a tab modal dialog and verify it shows.
        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));

        // Click dialog container and verify the dialog is not dismissed.
        final View dialogContainer = mTabModalPresenter.getDialogContainerForTest();
        assertTrue(dialogContainer.isClickable());
        ThreadUtils.runOnUiThreadBlocking(dialogContainer::performClick);
        onView(withId(R.id.tab_modal_dialog_container))
                .check(matches(hasDescendant(withText("1"))));
        checkCurrentPresenter(mManager, ModalDialogType.TAB);

        // Enable cancel on touch outside and verify the dialog is dismissed.
        ThreadUtils.runOnUiThreadBlocking(
                () -> dialog1.set(ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, true));
        assertTrue(dialogContainer.isClickable());
        dialog1Facility.runOnUiThreadTo(dialogContainer::performClick).exitFacility();
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_DismissalCause_BackPressed() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", mTestObserver);
        mExpectedDismissalCause = DialogDismissalCause.NAVIGATE_BACK;

        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));

        // Dismiss the tab modal dialog and verify dismissal cause.
        int callCount = mTestObserver.onDialogDismissedCallback.getCallCount();
        dialog1Facility.runTo(this::pressBack).exitFacility();
        mTestObserver.onDialogDismissedCallback.waitForCallback(callCount);

        mExpectedDismissalCause = null;
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_DismissalCause_TabSwitched() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", mTestObserver);
        mExpectedDismissalCause = DialogDismissalCause.TAB_SWITCHED;
        int callCount = mTestObserver.onDialogDismissedCallback.getCallCount();

        // Open a new tab and make sure that the current tab is at index 0.
        Tab firstTab = mPage.getTab();
        WebPageStation blankPage = mPage.openNewTabFast().loadAboutBlank();
        Tab newTab = blankPage.getTab();
        WebPageStation page = blankPage.selectTabFast(firstTab, WebPageStation::newBuilder);

        // Show a tab modal dialog and then switch tab.
        page.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("1"));
        page.selectTabFast(newTab, WebPageStation::newBuilder);
        mTestObserver.onDialogDismissedCallback.waitForCallback(callCount);

        mExpectedDismissalCause = null;
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_DismissalCause_TabDestroyed() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", mTestObserver);
        mExpectedDismissalCause = DialogDismissalCause.TAB_DESTROYED;
        int callCount = mTestObserver.onDialogDismissedCallback.getCallCount();

        // Show a tab modal dialog and then close tab.
        mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("1"));
        mPage.closeLastTabToTabSwitcherFast();
        mTestObserver.onDialogDismissedCallback.waitForCallback(callCount);

        mExpectedDismissalCause = null;
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_DismissalCause_TabNavigated() throws Exception {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", mTestObserver);
        mExpectedDismissalCause = DialogDismissalCause.NAVIGATE;
        int callCount = mTestObserver.onDialogDismissedCallback.getCallCount();

        // Show a tab modal dialog and then navigate to a different page.
        mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility("1"));
        EmbeddedTestServer server =
                EmbeddedTestServer.createAndStartServer(
                        ApplicationProvider.getApplicationContext());
        mPage.loadWebPageProgrammatically(server.getURL("/chrome/test/data/android/simple.html"));
        mTestObserver.onDialogDismissedCallback.waitForCallback(callCount);

        mExpectedDismissalCause = null;
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testBrowserControlContraints_ShowHide() {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        Assert.assertEquals(BrowserControlsState.BOTH, getBrowserControlsConstraints());
        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));
        Assert.assertEquals(BrowserControlsState.SHOWN, getBrowserControlsConstraints());
        dialog1Facility
                .runOnUiThreadTo(
                        () ->
                                mManager.dismissDialog(
                                        dialog1, DialogDismissalCause.NEGATIVE_BUTTON_CLICKED))
                .exitFacility();
        Assert.assertEquals(BrowserControlsState.BOTH, getBrowserControlsConstraints());
    }

    @Test
    @SmallTest
    @RequiresRestart("Removing views is global and cannot be reversed.")
    @Feature({"ModalDialog"})
    // Ensures an exception isn't thrown when a dialog is dismissed and the View is no longer
    // attached to a Window. See https://crbug.com/40718955 for the specifics.
    public void testDismissAfterRemovingView() throws Throwable {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mManager.showDialog(dialog1, ModalDialogType.TAB);
                    ViewGroup containerParent =
                            (ViewGroup) mTabModalPresenter.getContainerParentForTest();
                    // This is a bit hacky and intended to correspond to a case where the hosting
                    // ViewGroup is no longer attached to a Window.
                    containerParent.removeAllViews();
                    mManager.dismissAllDialogs(DialogDismissalCause.UNKNOWN);
                });
    }

    @Test
    @SmallTest
    @Feature({"ModalDialog"})
    public void testDismiss_NonClickableDuringDismissal() {
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);

        // Show a tab modal dialog and verify it shows.
        TabModalDialogFacility dialog1Facility =
                mPage.runOnUiThreadTo(() -> mManager.showDialog(dialog1, ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility("1"));

        final ModalDialogView dialogView = dialog1Facility.dialogElement.value();

        // Dismiss the dialog.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mManager.dismissDialog(dialog1, DialogDismissalCause.UNKNOWN));

        // Verify that the dialog view is blocking inputs.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertTrue(
                            "Dialog view should block inputs during dismissal",
                            dialogView.isBlockInputForTesting());
                });
    }

    /**
     * Verifies that a dialog stays behind the omnibox suggestions if the URL bar gains focus before
     * the dialog's enter animation ends.
     *
     * @param expectForkedLayout Whether the activity is expected to use the forked layout, in which
     *     the dialog container is nested in secondary_ui_container_tab_modal.
     */
    private void doTestUrlBarFocusedDuringEnterAnimation(boolean expectForkedLayout)
            throws Exception {
        final View controlContainer = mActivity.findViewById(R.id.control_container);
        final ViewGroup parent = (ViewGroup) controlContainer.getParent();
        final UrlBar urlBar = mActivity.findViewById(R.id.url_bar);

        // The URL bar is not focusable before its first draw.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(urlBar.isShown(), Matchers.is(true));
                    Criteria.checkThat(urlBar.isFocusable(), Matchers.is(true));
                });

        // Show a dialog and focus the URL bar in the same UI thread task, so that the URL bar is
        // focused before the dialog's enter animation ends.
        PropertyModel dialog1 = createDialog(mActivity, mManager, "1", null);
        int callCount = mTestObserver.onUrlFocusChangedCallback.getCallCount();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mManager.showDialog(dialog1, ModalDialogType.TAB);
                    urlBar.requestFocus();
                });
        mTestObserver.onUrlFocusChangedCallback.waitForCallback(callCount);

        final View dialogContainer = mTabModalPresenter.getDialogContainerForTest();
        final ViewGroup containerParent = mTabModalPresenter.getContainerParentForTest();
        final View dialogViewInParent =
                containerParent == parent ? dialogContainer : containerParent;
        if (expectForkedLayout) {
            Assert.assertEquals(
                    "Expected the forked layout.",
                    R.id.secondary_ui_container_tab_modal,
                    containerParent.getId());
        } else {
            Assert.assertEquals("Expected the legacy layout.", parent, containerParent);
        }

        // Wait for the enter animation to end. The animation end listener runs in the same frame
        // that applies the final alpha value.
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(dialogContainer.getVisibility(), Matchers.is(View.VISIBLE));
                    Criteria.checkThat(dialogContainer.getAlpha(), Matchers.is(1f));
                });

        // The dialog should still be behind the omnibox suggestions.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View suggestionsContainer =
                            parent.findViewById(R.id.omnibox_suggestions_container);
                    if (suggestionsContainer == null) {
                        suggestionsContainer =
                                parent.findViewById(R.id.omnibox_suggestions_container_stub);
                    }
                    Assert.assertNotNull(suggestionsContainer);
                    Assert.assertTrue(
                            "Dialog should be behind the omnibox suggestions.",
                            parent.indexOfChild(dialogViewInParent)
                                    < parent.indexOfChild(suggestionsContainer));
                });

        // When URL bar is not focused, the dialog should be shown on top of the toolbar.
        callCount = mTestObserver.onUrlFocusChangedCallback.getCallCount();
        mOmnibox.clearFocus();
        mTestObserver.onUrlFocusChangedCallback.waitForCallback(callCount);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            parent.indexOfChild(dialogViewInParent),
                            Matchers.greaterThan(parent.indexOfChild(controlContainer)));
                });

        // Dismiss the dialog by clicking OK.
        onView(withText(R.string.ok)).perform(click());
    }

    private @BrowserControlsState int getBrowserControlsConstraints() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> mTabModalPresenter.getBrowserControlsVisibilityDelegate().get());
    }

    private void pressBack() {
        ThreadUtils.runOnUiThreadBlocking(mActivity.getOnBackPressedDispatcher()::onBackPressed);
    }

    /**
     * Creates a Facility for a test dialog created by {@link ModalDialogTestUtils#createDialog} and
     * shown as tab modal.
     */
    private static TabModalDialogFacility newTestDialogFacility(String title) {
        TabModalDialogFacility facility = new TabModalDialogFacility();
        facility.declareTitle(title);
        facility.declarePositiveButton();
        return facility;
    }

    /**
     * Creates a Facility for a test dialog created by {@link ModalDialogTestUtils#createDialog} and
     * shown as app modal.
     */
    private static ModalDialogFacility newAppDialogFacility(String title) {
        ModalDialogFacility facility = new ModalDialogFacility();
        facility.declarePresenter(ModalDialogType.APP);
        facility.declareTitle(title);
        facility.declarePositiveButton();
        return facility;
    }
}
