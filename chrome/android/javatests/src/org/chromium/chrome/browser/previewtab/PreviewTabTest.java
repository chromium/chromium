// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.previewtab;

import android.view.View;
import android.view.ViewGroup;
import android.view.ViewGroup.MarginLayoutParams;

import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.ChromeActivity;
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
import org.chromium.chrome.test.util.browser.contextmenu.ContextMenuUtils;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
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
    private BottomSheetTestSupport mSheetTestSupport;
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
        mSheetTestSupport =
                new BottomSheetTestSupport(
                        mActivityTestRule
                                .getActivity()
                                .getRootUiCoordinatorForTesting()
                                .getBottomSheetController());
        mEphemeralTabObserver = new TestEphemeralTabObserver();
    }

    /**
     * End all animations that already started before so that the UI will be in a state ready for
     * the next command.
     */
    private void endAnimations() {
        ThreadUtils.runOnUiThreadBlocking(mSheetTestSupport::endAllAnimations);
    }

    private void closePreviewTab() {
        ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::close);
        endAnimations();
        Assert.assertFalse(
                "The Preview Tab should have closed but did not indicate closed",
                mEphemeralTabCoordinator.isOpened());
    }

    private void closePreviewTab(WebPage page) {
        page.runOnUiThreadTo(
                        () -> {
                            mEphemeralTabCoordinator.close();
                            mSheetTestSupport.endAllAnimations();
                        })
                .exitState();
        Assert.assertFalse(
                "The Preview Tab should have closed but did not indicate closed",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));
    }

    private void openUrlInPreviewTab(String url) throws Exception {
        CallbackHelper callbackHelper = new CallbackHelper();
        int callCount = callbackHelper.getCallCount();
        ThreadUtils.runOnUiThreadBlocking(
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
                                            callbackHelper.notifyCalled();
                                        }
                                    });
                    contextMenu.onOpenInEphemeralTab(
                            new GURL(url), "Echo Cookie", /* additionalNavigationParams= */ null);
                });
        callbackHelper.waitForCallback(callCount);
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
                mEphemeralTabCoordinator.isOpened());

        ChromeActivity activity = mActivityTestRule.getActivity();
        Tab tab = activity.getActivityTab();
        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                activity,
                tab,
                PREVIEW_TAB_DOM_ID,
                R.id.contextmenu_open_in_ephemeral_tab);
        endAnimations();
        Assert.assertTrue("The Preview Tab did not open", mEphemeralTabCoordinator.isOpened());

        // Scroll the base page.
        DOMUtils.scrollNodeIntoView(tab.getWebContents(), NEAR_BOTTOM_DOM_ID);
        endAnimations();
        Assert.assertTrue(
                "The Preview Tab did not stay open after a scroll action",
                mEphemeralTabCoordinator.isOpened());

        closePreviewTab();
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
                mEphemeralTabCoordinator.isOpened());

        mActivityTestRule.loadUrlInNewTab(
                mActivityTestRule.getTestServer().getURL(BASE_PAGE), /* incognito= */ true);
        mActivityTestRule.getActivity().getTabModelSelector().selectModel(true);
        ChromeActivity activity = mActivityTestRule.getActivity();
        Tab tab = activity.getActivityTab();
        Assert.assertTrue(tab.isIncognito());

        ContextMenuUtils.selectContextMenuItem(
                InstrumentationRegistry.getInstrumentation(),
                activity,
                tab,
                PREVIEW_TAB_DOM_ID,
                R.id.contextmenu_open_in_ephemeral_tab);
        endAnimations();
        BottomSheetController bottomSheet =
                activity.getRootUiCoordinatorForTesting().getBottomSheetController();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    bottomSheet.expandSheet();
                    endAnimations();
                    IncognitoTabHostUtils.closeAllIncognitoTabs();
                    endAnimations();
                });
        Assert.assertEquals(SheetState.HIDDEN, bottomSheet.getSheetState());
    }

    /** Test preview tab suppresses contextual search. */
    @Test
    @MediumTest
    @Feature({"PreviewTab"})
    public void testSuppressContextualSearch() throws Throwable {
        ChromeActivity activity = mActivityTestRule.getActivity();
        ContextualSearchManager csManager = activity.getContextualSearchManagerForTesting();
        Assert.assertFalse("Contextual Search should be active", csManager.isSuppressed());

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mEphemeralTabCoordinator.requestOpenSheet(
                                new GURL(mActivityTestRule.getTestServer().getURL(PREVIEW_TAB)),
                                null,
                                "PreviewTab",
                                mActivityTestRule.getProfile(false),
                                /* canPromoteToNewTab= */ true,
                                /* shouldHaveContextMenu= */ true,
                                /* initiatorOrigin= */ null,
                                /* additionalNavigationParams= */ null,
                                () -> {}));
        endAnimations();
        Assert.assertTrue("The Preview Tab did not open", mEphemeralTabCoordinator.isOpened());
        Assert.assertTrue("Contextual Search should be suppressed", csManager.isSuppressed());

        closePreviewTab();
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
        PreviewTabPage previewPage =
                Triggers.runOnUiThreadTo(
                                () -> {
                                    mEphemeralTabCoordinator.requestOpenSheet(
                                            new GURL(
                                                    mActivityTestRule
                                                            .getTestServer()
                                                            .getURL(PREVIEW_TAB)),
                                            null,
                                            "PreviewTab",
                                            mActivityTestRule.getProfile(false),
                                            /* canPromoteToNewTab= */ true,
                                            /* shouldHaveContextMenu= */ true,
                                            /* initiatorOrigin= */ null,
                                            /* additionalNavigationParams= */ null,
                                            () -> {});
                                    mSheetTestSupport.endAllAnimations();
                                })
                        .enterState(new PreviewTabPage(this::getCommittedPreviewTabWebContents));

        mEphemeralTabObserver.onToolbarCreatedCallback.waitForCallback(0, 1);
        mEphemeralTabObserver.onNavigationStartedCallback.waitForCallback(0, 1);
        mEphemeralTabObserver.onTitleSetCallback.waitForCallback(0, 1);

        // Navigate to another page in preview tab.
        AnotherPreviewTabPage anotherPage =
                previewPage
                        .anotherPageLink
                        .clickTo()
                        .exitStateAnd()
                        .enterState(
                                new AnotherPreviewTabPage(this::getCommittedPreviewTabWebContents));
        endAnimations();

        mEphemeralTabObserver.onNavigationStartedCallback.waitForCallback(1, 1);
        mEphemeralTabObserver.onTitleSetCallback.waitForCallback(1, 1);
        Assert.assertEquals(1, mEphemeralTabObserver.onToolbarCreatedCallback.getCallCount());

        closePreviewTab(anotherPage);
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
        openUrlInPreviewTab(echoCookieUrl);

        WebContents webContents = mEphemeralTabCoordinator.getWebContentsForTesting();
        String content =
                JavaScriptUtils.executeJavaScriptAndWaitForResult(
                        webContents, "document.body.textContent");
        Assert.assertFalse("SameSite=Strict cookie should not be sent", content.contains(cookie));
        closePreviewTab();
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
        // Open Preview Tab.
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mEphemeralTabCoordinator.requestOpenSheet(
                                new GURL(mActivityTestRule.getTestServer().getURL(PREVIEW_TAB)),
                                null,
                                "PreviewTab",
                                mActivityTestRule.getProfile(false),
                                /* canPromoteToNewTab= */ true,
                                /* shouldHaveContextMenu= */ true,
                                /* initiatorOrigin= */ null,
                                /* additionalNavigationParams= */ null,
                                () -> {}));
        endAnimations();

        BottomSheetController controller =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getBottomSheetController();

        // Ephemeral Tab opens directly in FULL state as it does not support PEEK/HALF.
        CriteriaHelper.pollUiThread(
                () -> {
                    BottomSheetContent content = controller.getCurrentSheetContent();
                    return controller.getSheetState() == SheetState.FULL
                            && content != null
                            && content.getContentView().getPaddingTop() > 0;
                },
                "Preview Tab did not reach FULL state with toolbar padding applied");

        View handlebar =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            BottomSheetContent content = controller.getCurrentSheetContent();
                            Assert.assertNotNull("Sheet content should not be null", content);
                            Assert.assertTrue(
                                    "Sheet content should enable built-in handlebar",
                                    content.showHandlebar());

                            View bottomSheet =
                                    mActivityTestRule.getActivity().findViewById(R.id.bottom_sheet);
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
        ThreadUtils.runOnUiThreadBlocking(() -> handlebar.performClick());
        endAnimations();
        CriteriaHelper.pollUiThread(
                () -> controller.getSheetState() == SheetState.FULL,
                "Preview Tab did not remain in FULL state after handlebar click");

        closePreviewTab();
    }
}
