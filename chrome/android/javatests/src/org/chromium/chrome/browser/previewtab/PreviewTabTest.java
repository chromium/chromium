// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.previewtab;

import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.test.filters.MediumTest;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.contextmenu.ContextMenuCoordinator;
import org.chromium.chrome.browser.contextualsearch.ContextualSearchManager;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabObserver;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabSheetContent;
import org.chromium.chrome.browser.firstrun.DisableFirstRun;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabContextMenuItemDelegate;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.browser.tabmodel.IncognitoTabHostUtils;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.transit.ui.BottomSheetStateCondition;
import org.chromium.chrome.test.util.browser.contextmenu.ContextMenuUtils;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.transit.FrameInfoUpdatedCondition;
import org.chromium.content_public.browser.test.transit.HtmlElement;
import org.chromium.content_public.browser.test.transit.WebContentsHitTestDataCondition;
import org.chromium.content_public.browser.test.transit.WebPage;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.url.GURL;

import java.util.concurrent.TimeoutException;
import java.util.function.Supplier;

/**
 * Tests the Preview Tab, also known as the Ephemeral Tab. Based on the
 * FocusedEditableTextFieldZoomTest and TabsTest.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
public class PreviewTabTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    /** Needed to ensure the First Run Flow is disabled automatically during setUp, etc. */
    @Rule public DisableFirstRun mDisableFirstRunFlowRule = new DisableFirstRun();

    private static final String BASE_PAGE = "/chrome/test/data/android/previewtab/base_page.html";
    private static final String PREVIEW_TAB =
            "/chrome/test/data/android/previewtab/preview_tab.html";
    private static final String PREVIEW_TAB_DOM_ID = "previewTab";
    private static final String NEAR_BOTTOM_DOM_ID = "nearBottom";

    private static class PreviewTabPage extends WebPage {
        public final HtmlElement anotherPageLink = declareHtmlElement("#anotherPage");

        PreviewTabPage(Supplier<@Nullable WebContents> webContentsSupplier) {
            super(webContentsSupplier);
            // Unlike a WebPage hosted in WebPageStation, a standalone WebPage has no host Station
            // waiting for frame info or hit-test data before clickTo() dispatches input.
            declareEnterCondition(new FrameInfoUpdatedCondition(this::getWebContents));
            declareEnterCondition(new WebContentsHitTestDataCondition(this::getWebContents));
        }
    }

    private static class AnotherPreviewTabPage extends WebPage {
        public final HtmlElement lipsum = declareHtmlElement("#lipsum");

        AnotherPreviewTabPage(Supplier<@Nullable WebContents> webContentsSupplier) {
            super(webContentsSupplier);
        }
    }

    private EphemeralTabCoordinator mEphemeralTabCoordinator;
    private TestEphemeralTabObserver mEphemeralTabObserver;
    private WebPageStation mPage;

    private static class TestEphemeralTabObserver implements EphemeralTabObserver {
        public final CallbackHelper onToolbarCreatedCallback = new CallbackHelper();
        public final CallbackHelper onNavigationStartedCallback = new CallbackHelper();
        public final CallbackHelper onTitleSetCallback = new CallbackHelper();

        @Override
        public void onToolbarCreated(ViewGroup toolbarView) {
            onToolbarCreatedCallback.notifyCalled();
        }

        @Override
        public void onNavigationStarted(NavigationHandle navigation) {
            onNavigationStartedCallback.notifyCalled();
        }

        @Override
        public void onTitleSet(EphemeralTabSheetContent sheetContent, String title) {
            onTitleSetCallback.notifyCalled();
        }
    }

    @Before
    public void setUp() {
        mPage = mActivityTestRule.startOnTestServerUrl(BASE_PAGE);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TabbedRootUiCoordinator tabbedRootUiCoordinator =
                            ((TabbedRootUiCoordinator)
                                    mActivityTestRule
                                            .getActivity()
                                            .getRootUiCoordinatorForTesting());
                    mEphemeralTabCoordinator =
                            tabbedRootUiCoordinator.getEphemeralTabCoordinatorSupplier().get();
                });
        mEphemeralTabObserver = new TestEphemeralTabObserver();
    }

    private void requestOpenPreviewTab() {
        mEphemeralTabCoordinator.requestOpenSheet(
                new GURL(mActivityTestRule.getTestServer().getURL(PREVIEW_TAB)),
                null,
                "PreviewTab",
                mPage.getOriginalProfile(),
                /* canPromoteToNewTab= */ true,
                /* shouldHaveContextMenu= */ true,
                /* initiatorOrigin= */ null,
                /* additionalNavigationParams= */ null,
                () -> {});
    }

    private BottomSheetFacility<WebPageStation> openPreviewTabFromContextMenu(Tab tab)
            throws TimeoutException {
        ContextMenuCoordinator menu = ContextMenuUtils.openContextMenu(tab, PREVIEW_TAB_DOM_ID);
        Assert.assertNotNull("Failed to open context menu", menu);
        return mPage.runOnUiThreadTo(
                        () -> menu.clickListItemForTesting(R.id.contextmenu_open_in_ephemeral_tab))
                .enterFacility(new BottomSheetFacility<>(SheetState.FULL));
    }

    private void closePreviewTab(BottomSheetFacility<?> bottomSheet) {
        bottomSheet.runOnUiThreadTo(mEphemeralTabCoordinator::close).exitFacility();
        Assert.assertFalse(
                "The Preview Tab should have closed but did not indicate closed",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));
    }

    private BottomSheetFacility<WebPageStation> openUrlInPreviewTab(String url) {
        boolean[] navigationFinished = new boolean[1];
        return mPage.runOnUiThreadTo(
                        () -> {
                            ChromeTabbedActivity cta = mActivityTestRule.getActivity();
                            var rootUiCoordinator = cta.getRootUiCoordinatorForTesting();
                            var tab = cta.getActivityTab();
                            var tabModelSelector = cta.getTabModelSelectorSupplier().get();
                            var ephemeralTabCoordinatorSupplier =
                                    rootUiCoordinator.getEphemeralTabCoordinatorSupplier();
                            Supplier<SnackbarManager> snackbarManagerSupplier =
                                    () -> cta.getSnackbarManager();
                            Supplier<BottomSheetController> bottomSheetControllerSupplier =
                                    () -> rootUiCoordinator.getBottomSheetController();
                            var contextMenu =
                                    new TabContextMenuItemDelegate(
                                            cta,
                                            ActivityType.TABBED,
                                            tab,
                                            tabModelSelector,
                                            ephemeralTabCoordinatorSupplier,
                                            () -> {},
                                            snackbarManagerSupplier,
                                            bottomSheetControllerSupplier,
                                            /* printingDelegate= */ null);
                            ephemeralTabCoordinatorSupplier
                                    .get()
                                    .addObserver(
                                            new EphemeralTabObserver() {
                                                @Override
                                                public void onNavigationFinished(GURL clickedUrl) {
                                                    navigationFinished[0] = true;
                                                }
                                            });
                            contextMenu.onOpenInEphemeralTab(
                                    new GURL(url),
                                    "Echo Cookie",
                                    /* additionalNavigationParams= */ null);
                        })
                .waitForAnd(
                        SimpleConditions.uiThreadCondition(
                                "Ephemeral tab navigation finished",
                                () -> Condition.whether(navigationFinished[0])))
                .enterFacility(new BottomSheetFacility<>(SheetState.FULL));
    }

    /**
     * Test bringing up the PT, scrolling the base page but never expanding the PT, then closing it.
     */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    @DisabledTest(message = "b/337124281")
    public void testOpenAndClose() throws Throwable {
        Assert.assertFalse(
                "Test should have started without any Preview Tab",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));

        ChromeActivity activity = mActivityTestRule.getActivity();
        Tab tab = activity.getActivityTab();
        BottomSheetFacility<WebPageStation> bottomSheet = openPreviewTabFromContextMenu(tab);
        Assert.assertTrue(
                "The Preview Tab did not open",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));

        // Scroll the base page and wait for the scroll frame to reach the browser before checking
        // that the sheet remains settled in FULL and open.
        DOMUtils.scrollNodeIntoView(tab.getWebContents(), NEAR_BOTTOM_DOM_ID);
        boolean[] scrollCommitted = new boolean[1];
        Triggers.runOnUiThreadTo(
                        () ->
                                tab.getWebContents()
                                        .getMainFrame()
                                        .insertVisualStateCallback(
                                                result -> scrollCommitted[0] = true))
                .waitFor(
                        SimpleConditions.uiThreadCondition(
                                "Base page scroll frame committed",
                                () -> Condition.whether(scrollCommitted[0])),
                        BottomSheetStateCondition.forStates(() -> activity, SheetState.FULL));
        Assert.assertTrue(
                "The Preview Tab did not stay open after a scroll action",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));

        closePreviewTab(bottomSheet);
    }

    /**
     * Test that closing all incognito tabs successfully handles the base tab and its preview tab
     * opened in incognito mode. This makes sure an incognito profile shared by the tabs is
     * destroyed safely.
     */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    @DisabledTest(message = "b/337124281")
    public void testCloseAllIncognitoTabsClosesPreviewTab() throws Throwable {
        Assert.assertFalse(
                "Test should have started without any Preview Tab",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));

        mActivityTestRule.loadUrlInNewTab(
                mActivityTestRule.getTestServer().getURL(BASE_PAGE), /* incognito= */ true);
        mActivityTestRule.getActivity().getTabModelSelector().selectModel(true);
        ChromeActivity activity = mActivityTestRule.getActivity();
        Tab tab = activity.getActivityTab();
        Assert.assertTrue(tab.isIncognito());

        BottomSheetFacility<WebPageStation> bottomSheet = openPreviewTabFromContextMenu(tab);
        BottomSheetController bottomSheetController =
                bottomSheet.bottomSheetControllerElement.value();
        bottomSheet
                .runOnUiThreadTo(
                        () -> {
                            bottomSheetController.expandSheet();
                            IncognitoTabHostUtils.closeAllIncognitoTabs();
                        })
                .exitFacility();
    }

    /** Test preview tab suppresses contextual search. */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    public void testSuppressContextualSearch() throws Throwable {
        ChromeActivity activity = mActivityTestRule.getActivity();
        ContextualSearchManager csManager = activity.getContextualSearchManagerForTesting();
        Assert.assertFalse("Contextual Search should be active", csManager.isSuppressed());

        BottomSheetFacility<WebPageStation> bottomSheet =
                mPage.runOnUiThreadTo(this::requestOpenPreviewTab)
                        .enterFacility(new BottomSheetFacility<>(SheetState.FULL));
        Assert.assertTrue(
                "The Preview Tab did not open",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));
        Assert.assertTrue("Contextual Search should be suppressed", csManager.isSuppressed());

        closePreviewTab(bottomSheet);
        Assert.assertFalse("Contextual Search should be active", csManager.isSuppressed());
    }

    private @Nullable WebContents getCommittedPreviewTabWebContents() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    WebContents wc = mEphemeralTabCoordinator.getWebContentsForTesting();
                    // Wait for the initial navigation to commit so DisplayedCondition does not
                    // initialize a renderer or run JS on the initial empty document.
                    if (wc == null || wc.isDestroyed() || wc.getLastCommittedUrl().isEmpty()) {
                        return null;
                    }
                    return wc;
                });
    }

    /** Test that the observer methods are being notified on events. */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    public void testObserverMethods() throws TimeoutException {
        ThreadUtils.runOnUiThreadBlocking(
                () -> mEphemeralTabCoordinator.addObserver(mEphemeralTabObserver));

        // Open Preview Tab.
        BottomSheetFacility<WebPageStation> bottomSheet =
                new BottomSheetFacility<>(SheetState.FULL);
        PreviewTabPage previewPage = new PreviewTabPage(this::getCommittedPreviewTabWebContents);
        previewPage.setParent(bottomSheet);
        mPage.runOnUiThreadTo(this::requestOpenPreviewTab)
                .enterFacilityAnd(bottomSheet)
                .enterState(previewPage);

        mEphemeralTabObserver.onToolbarCreatedCallback.waitForCallback(0, 1);
        mEphemeralTabObserver.onNavigationStartedCallback.waitForCallback(0, 1);
        mEphemeralTabObserver.onTitleSetCallback.waitForCallback(0, 1);

        // Navigate to another page in preview tab.
        AnotherPreviewTabPage anotherPage =
                new AnotherPreviewTabPage(this::getCommittedPreviewTabWebContents);
        anotherPage.setParent(bottomSheet);
        previewPage.anotherPageLink.clickTo().exitStateAnd().enterState(anotherPage);

        mEphemeralTabObserver.onNavigationStartedCallback.waitForCallback(1, 1);
        mEphemeralTabObserver.onTitleSetCallback.waitForCallback(1, 1);
        Assert.assertEquals(1, mEphemeralTabObserver.onToolbarCreatedCallback.getCallCount());

        closePreviewTab(bottomSheet);
    }

    /**
     * Test that SameSite=Strict cookies are not sent in the preview tab when it's considered a
     * cross-site navigation from the main tab.
     */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    @CommandLineFlags.Add(ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1")
    public void testSameSiteStrictCookie() throws Throwable {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();
        String cookie = "secret_token=12345";
        String setCookieUrl =
                testServer.getURLWithHostName(
                        "a.com", "/set-cookie?" + cookie + ";SameSite=Strict;Path=/");
        mActivityTestRule.loadUrlInNewTab(setCookieUrl);
        mActivityTestRule.loadUrl(testServer.getURLWithHostName("b.com", BASE_PAGE));

        // Cross-site navigation (b.com -> a.com) to preview tab
        String echoCookieUrl = testServer.getURLWithHostName("a.com", "/echoheader?Cookie");
        BottomSheetFacility<WebPageStation> bottomSheet = openUrlInPreviewTab(echoCookieUrl);

        WebContents webContents = mEphemeralTabCoordinator.getWebContentsForTesting();
        String content =
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        webContents, "document.body.textContent");
        Assert.assertFalse("SameSite=Strict cookie should not be sent", content.contains(cookie));
        closePreviewTab(bottomSheet);
    }

    /**
     * Test that the built-in drag handlebar is visible, focusable, clickable, offsets the sheet
     * containers, clamps constrained content height without clipping ThinWebView, and handles
     * clicks.
     */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    public void testDragHandlebarFocusAndClick() throws Throwable {
        // Open Preview Tab. Ephemeral Tab opens directly in FULL state as it does not support
        // PEEK/HALF.
        BottomSheetFacility<WebPageStation> bottomSheetFacility =
                mPage.runOnUiThreadTo(this::requestOpenPreviewTab)
                        .waitForAnd(
                                SimpleConditions.uiThreadCondition(
                                        "Preview Tab has toolbar padding applied",
                                        () -> {
                                            BottomSheetController controller =
                                                    mPage.getActivity()
                                                            .getRootUiCoordinatorForTesting()
                                                            .getBottomSheetController();
                                            BottomSheetContent content =
                                                    controller != null
                                                            ? controller.getCurrentSheetContent()
                                                            : null;
                                            return Condition.whether(
                                                    content != null
                                                            && content.getContentView()
                                                                            .getPaddingTop()
                                                                    > 0);
                                        }))
                        .enterFacility(new BottomSheetFacility<>(SheetState.FULL));
        BottomSheetController controller = bottomSheetFacility.bottomSheetControllerElement.value();

        View handlebar =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BottomSheetContent content = controller.getCurrentSheetContent();
                            Assert.assertNotNull("Sheet content should not be null", content);
                            Assert.assertTrue(
                                    "Sheet content should enable built-in handlebar",
                                    content.showHandlebar());

                            View bottomSheet =
                                    bottomSheetFacility
                                            .bottomSheetElement
                                            .value()
                                            .findViewById(R.id.bottom_sheet);
                            View builtInHandlebar = bottomSheet.findViewById(R.id.handlebar);
                            Assert.assertNotNull(
                                    "Built-in handlebar should not be null", builtInHandlebar);
                            Assert.assertEquals(
                                    "Built-in handlebar should be visible",
                                    View.VISIBLE,
                                    builtInHandlebar.getVisibility());
                            int handlebarHeight = builtInHandlebar.getMeasuredHeight();
                            Assert.assertTrue(
                                    "Built-in handlebar height should be positive",
                                    handlebarHeight > 0);

                            View contentContainer =
                                    bottomSheet.findViewById(R.id.bottom_sheet_content);
                            MarginLayoutParams contentParams =
                                    (MarginLayoutParams) contentContainer.getLayoutParams();
                            Assert.assertEquals(
                                    "Content container top margin should match handlebar height",
                                    handlebarHeight,
                                    contentParams.topMargin);

                            View toolbarContainer =
                                    bottomSheet.findViewById(R.id.bottom_sheet_toolbar_container);
                            MarginLayoutParams toolbarParams =
                                    (MarginLayoutParams) toolbarContainer.getLayoutParams();
                            Assert.assertEquals(
                                    "Toolbar container top margin should match handlebar height",
                                    handlebarHeight,
                                    toolbarParams.topMargin);

                            // Verify focusability and clickability for keyboard users.
                            Assert.assertTrue(
                                    "Built-in handlebar should be focusable",
                                    builtInHandlebar.isFocusable());
                            Assert.assertTrue(
                                    "Built-in handlebar should be clickable",
                                    builtInHandlebar.isClickable());

                            // Verify constrained AT_MOST measurement shrinks ThinWebView to fit
                            // instead of clipping its bottom.
                            ViewGroup contentView = (ViewGroup) content.getContentView();
                            int widthSpec =
                                    View.MeasureSpec.makeMeasureSpec(
                                            contentView.getWidth(), View.MeasureSpec.EXACTLY);
                            int originalHeight = contentView.getMeasuredHeight();
                            int toolbarPadding = contentView.getPaddingTop();
                            int constrainedHeight = originalHeight - 50;
                            Assert.assertTrue(
                                    "Constrained height should exceed toolbar padding",
                                    constrainedHeight > toolbarPadding);
                            contentView.measure(
                                    widthSpec,
                                    View.MeasureSpec.makeMeasureSpec(
                                            constrainedHeight, View.MeasureSpec.AT_MOST));
                            Assert.assertEquals(
                                    "Content view should clamp to AT_MOST bound",
                                    constrainedHeight,
                                    contentView.getMeasuredHeight());
                            Assert.assertEquals(
                                    "ThinWebView should shrink to fit within clamped content view",
                                    constrainedHeight - toolbarPadding,
                                    contentView.getChildAt(0).getMeasuredHeight());
                            contentView.measure(
                                    widthSpec,
                                    View.MeasureSpec.makeMeasureSpec(
                                            originalHeight, View.MeasureSpec.EXACTLY));
                            return builtInHandlebar;
                        });

        // Perform click on the built-in handlebar on the UI thread.
        // It should be actionable (no crash) and remain in FULL state since collapse is not
        // supported.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    handlebar.performClick();
                    Assert.assertEquals(
                            "Preview Tab did not remain in FULL state after handlebar click",
                            SheetState.FULL,
                            controller.getSheetState());
                    Assert.assertEquals(
                            "Preview Tab should not animate after handlebar click",
                            SheetState.NONE,
                            controller.getTargetSheetState());
                });

        closePreviewTab(bottomSheetFacility);
    }
}
