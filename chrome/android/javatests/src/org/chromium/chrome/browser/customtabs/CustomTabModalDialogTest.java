// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.test.platform.app.InstrumentationRegistry.getInstrumentation;

import static org.chromium.base.test.transit.Condition.whetherEquals;

import android.content.Context;
import android.content.Intent;

import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.library_loader.LibraryLoader;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Features;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.cc.input.BrowserControlsState;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.back_press.BackPressManager;
import org.chromium.chrome.browser.firstrun.FirstRunStatus;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.appmenu.AppMenuCoordinator;
import org.chromium.chrome.browser.ui.appmenu.AppMenuHandler;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.CctTransitTestRule;
import org.chromium.chrome.test.transit.page.CctPageStation;
import org.chromium.chrome.test.transit.ui.TabModalDialogFacility;
import org.chromium.chrome.test.util.ChromeTabUtils;
import org.chromium.components.browser_ui.widget.gesture.BackPressHandler;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

@Batch(Batch.PER_CLASS)
@RunWith(ChromeJUnit4ClassRunner.class)
@Features.EnableFeatures(ChromeFeatureList.CCT_TAB_MODAL_DIALOG)
public class CustomTabModalDialogTest {

    @Rule public CctTransitTestRule mCustomTabActivityTestRule = new CctTransitTestRule();

    private static final String TEST_PAGE = "/chrome/test/data/android/google.html";
    private static final String TEST_PAGE_2 = "/chrome/test/data/android/test.html";
    private String mTestPage;
    private String mTestPage2;
    private EmbeddedTestServer mTestServer;

    @Before
    public void setUp() throws Exception {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(true));
        Context appContext = getInstrumentation().getTargetContext().getApplicationContext();
        mTestServer = EmbeddedTestServer.createAndStartServer(appContext);
        mTestPage = mTestServer.getURL(TEST_PAGE);
        mTestPage2 = mTestServer.getURL(TEST_PAGE_2);
        LibraryLoader.getInstance().ensureInitialized();
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(() -> FirstRunStatus.setFirstRunFlowComplete(false));

        // finish() is called on a non-UI thread by the testing harness. Must hide the menu
        // first, otherwise the UI is manipulated on a non-UI thread.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (getActivity() == null) return;
                    AppMenuCoordinator coordinator =
                            mCustomTabActivityTestRule.getAppMenuCoordinator();
                    // CCT doesn't always have a menu (ex. in the media viewer).
                    if (coordinator == null) return;
                    AppMenuHandler handler = coordinator.getAppMenuHandler();
                    if (handler != null) handler.hideAppMenu();
                });
    }

    private CustomTabActivity getActivity() {
        return mCustomTabActivityTestRule.getActivity();
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/41483669")
    public void testShowAndDismissTabModalDialog() {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        CctPageStation page = mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        var visibilityDelegate =
                page.getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getAppBrowserControlsVisibilityDelegate();

        ModalDialogManager dialogManager = page.getActivity().getModalDialogManagerSupplier().get();
        TabModalDialogFacility dialogFacility =
                page.runOnUiThreadTo(
                                () ->
                                        dialogManager.showDialog(
                                                createTestDialog(context), ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility(context));

        Assert.assertEquals(
                "Browser Control should be SHOWN when dialog is being displayed.",
                BrowserControlsState.SHOWN,
                (int) ThreadUtils.runOnUiThreadBlocking(visibilityDelegate::get));

        dialogFacility
                .runOnUiThreadTo(
                        () ->
                                dialogManager.dismissAllDialogs(
                                        DialogDismissalCause.DISMISSED_BY_NATIVE))
                .waitForAnd(
                        SimpleConditions.uiThreadCondition(
                                "Browser controls state is BOTH",
                                () ->
                                        whetherEquals(
                                                BrowserControlsState.BOTH,
                                                (int) visibilityDelegate.get())))
                .exitFacility();
    }

    @Test
    @SmallTest
    public void testNavigationDismissTabModalDialog() {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        CctPageStation page = mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        ModalDialogManager dialogManager = page.getActivity().getModalDialogManagerSupplier().get();
        page.runOnUiThreadTo(
                        () ->
                                dialogManager.showDialog(
                                        createTestDialog(context), ModalDialogType.TAB))
                .enterFacility(newTestDialogFacility(context));

        CctPageStation page2 = page.loadPageProgrammatically(mTestPage2);
        Tab tab = page2.getTab();

        Assert.assertTrue(tab.canGoBack());
        Assert.assertFalse(tab.canGoForward());
        Assert.assertFalse(ThreadUtils.runOnUiThreadBlocking(dialogManager::isShowing));
    }

    @Test
    @SmallTest
    public void testBackPressDismissTabModalDialog() {
        Context context = getInstrumentation().getTargetContext().getApplicationContext();
        Intent intent = CustomTabsIntentTestUtils.createMinimalCustomTabIntent(context, mTestPage);
        CctPageStation page = mCustomTabActivityTestRule.startCustomTabActivityWithIntent(intent);

        ModalDialogManager dialogManager = page.getActivity().getModalDialogManagerSupplier().get();

        page = page.loadPageProgrammatically(mTestPage2);

        TabModalDialogFacility dialogFacility =
                page.runOnUiThreadTo(
                                () ->
                                        dialogManager.showDialog(
                                                createTestDialog(context), ModalDialogType.TAB))
                        .enterFacility(newTestDialogFacility(context));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "Android.BackPress.Intercept",
                        BackPressManager.getHistogramValue(
                                BackPressHandler.Type.TAB_MODAL_HANDLER));

        dialogFacility.pressBackToDismiss();

        Tab tab = page.getTab();
        Assert.assertTrue("Should be able to navigate back after navigation", tab.canGoBack());
        Assert.assertFalse("Should be unable to navigate forward", tab.canGoForward());
        Assert.assertEquals(
                "Tab should not be navigated when dialog is dismissed",
                mTestPage2,
                ChromeTabUtils.getUrlStringOnUiThread(tab));

        histogramWatcher.assertExpected("Dialog should be dismissed by back press");
        Assert.assertFalse(
                "Dialog should be dismissed by back press",
                ThreadUtils.runOnUiThreadBlocking(dialogManager::isShowing));
    }

    private static PropertyModel createTestDialog(Context context) {
        return new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                .with(ModalDialogProperties.TITLE, "test")
                .with(
                        ModalDialogProperties.POSITIVE_BUTTON_TEXT,
                        context.getString(R.string.delete))
                .with(
                        ModalDialogProperties.NEGATIVE_BUTTON_TEXT,
                        context.getString(R.string.cancel))
                .with(
                        ModalDialogProperties.CONTROLLER,
                        new ModalDialogProperties.Controller() {
                            @Override
                            public void onClick(PropertyModel model, int buttonType) {}

                            @Override
                            public void onDismiss(PropertyModel model, int dismissalCause) {}
                        })
                .build();
    }

    private static TabModalDialogFacility newTestDialogFacility(Context context) {
        TabModalDialogFacility facility = new TabModalDialogFacility();
        facility.declareTitle("test");
        facility.declarePositiveButton(context.getString(R.string.delete));
        facility.declareNegativeButton(context.getString(R.string.cancel));
        return facility;
    }
}
