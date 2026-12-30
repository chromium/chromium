// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static com.google.common.truth.Truth.assertThat;

import static org.hamcrest.Matchers.allOf;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.Triggers.pressBackTo;

import android.view.MotionEvent;
import android.view.View;

import androidx.test.core.app.ApplicationProvider;
import androidx.test.filters.SmallTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.junit.Assert;
import org.junit.Assume;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.FeatureOverrides;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.transit.ConditionStatus;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewFinder;
import org.chromium.base.test.transit.ViewPresence;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.compositor.overlay_panel.OverlayPanel.StateChangeReason;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.payments.handler.PaymentHandlerContentFrameLayout;
import org.chromium.chrome.browser.payments.handler.PaymentHandlerCoordinator;
import org.chromium.chrome.browser.payments.handler.PaymentHandlerCoordinator.PaymentHandlerUiObserver;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetTestSupport;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.page_info.PageInfoController;
import org.chromium.components.payments.PaymentFeatureList;
import org.chromium.components.payments.ui.InputProtector;
import org.chromium.components.payments.ui.test_support.FakeClock;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.content_public.browser.test.util.DOMUtils;
import org.chromium.content_public.browser.test.util.TestTouchUtils;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.net.test.ServerCertificate;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.display.DisplayUtil;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.util.Arrays;
import java.util.List;

/** A test for the Expandable PaymentHandler {@link PaymentHandlerCoordinator}. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
@DisableFeatures(ChromeFeatureList.BOTTOM_SHEET_ON_DESKTOP_WINDOWING)
public class ExpandablePaymentHandlerTest {
    @ParameterAnnotations.ClassParameter
    private static final List<ParameterSet> sClassParameters =
            Arrays.asList(
                    new ParameterSet().value(true).name("AdaptiveUiOn"),
                    new ParameterSet().value(false).name("AdaptiveUiOff"));

    private static final long IGNORED_INPUT_DELAY =
            InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD - 100;
    private static final long SAFE_INPUT_DELAY =
            InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD;

    private final boolean mIsAdaptiveUiEnabled;

    public ExpandablePaymentHandlerTest(boolean isAdaptiveUiEnabled) {
        mIsAdaptiveUiEnabled = isAdaptiveUiEnabled;
    }

    @Rule
    public FreshCtaTransitTestRule mRule = ChromeTransitTestRules.freshChromeTabbedActivityRule();

    // Host the tests on https://127.0.0.1, because file:// URLs cannot have service workers.
    private EmbeddedTestServer mServer;
    private WebPageStation mStartingPage;
    private boolean mUiShownCalled;
    private boolean mUiClosedCalled;
    private ChromeTabbedActivity mDefaultActivity;
    private BottomSheetTestSupport mBottomSheetTestSupport;
    private FakeClock mClock;

    /** A list of bad server-certificates used for parameterized tests. */
    public static class BadCertParams implements ParameterProvider {
        @Override
        public List<ParameterSet> getParameters() {
            return Arrays.asList(
                    new ParameterSet()
                            .value(ServerCertificate.CERT_MISMATCHED_NAME)
                            .name("CERT_MISMATCHED_NAME"),
                    new ParameterSet().value(ServerCertificate.CERT_EXPIRED).name("CERT_EXPIRED"),
                    new ParameterSet()
                            .value(ServerCertificate.CERT_CHAIN_WRONG_ROOT)
                            .name("CERT_CHAIN_WRONG_ROOT"),
                    new ParameterSet()
                            .value(ServerCertificate.CERT_COMMON_NAME_ONLY)
                            .name("CERT_COMMON_NAME_ONLY"),
                    new ParameterSet()
                            .value(ServerCertificate.CERT_SHA1_LEAF)
                            .name("CERT_SHA1_LEAF"),
                    new ParameterSet()
                            .value(ServerCertificate.CERT_TEST_NAMES)
                            .name("CERT_TEST_NAMES"));
        }
    }

    /** A list of good server-certificates used for parameterized tests. */
    public static class GoodCertParams implements ParameterProvider {
        @Override
        public List<ParameterSet> getParameters() {
            return Arrays.asList(
                    new ParameterSet().value(ServerCertificate.CERT_OK).name("CERT_OK"),
                    new ParameterSet()
                            .value(ServerCertificate.CERT_COMMON_NAME_IS_DOMAIN)
                            .name("CERT_COMMON_NAME_IS_DOMAIN"),
                    new ParameterSet()
                            .value(ServerCertificate.CERT_OK_BY_INTERMEDIATE)
                            .name("CERT_OK_BY_INTERMEDIATE"),
                    new ParameterSet().value(ServerCertificate.CERT_AUTO).name("CERT_AUTO"));
        }
    }

    @Before
    public void setUp() throws Throwable {
        // RootUiCoordinator reads sAndroidAdaptiveUiTransitions during activity startup to attach
        // AdaptiveUiController.
        FeatureOverrides.overrideFlag(
                ChromeFeatureList.ANDROID_ADAPTIVE_UI_TRANSITIONS, mIsAdaptiveUiEnabled);
        mStartingPage = mRule.startOnBlankPage();
        mDefaultActivity = mStartingPage.getActivity();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        Assert.assertEquals(
                                "Adaptive UI controller must match the flag parameter",
                                mIsAdaptiveUiEnabled,
                                AdaptiveUiController.from(mDefaultActivity.getWindowAndroid())
                                        != null));
        mBottomSheetTestSupport =
                new BottomSheetTestSupport(
                        mDefaultActivity
                                .getRootUiCoordinatorForTesting()
                                .getBottomSheetController());
        mClock = new FakeClock();
    }

    private PaymentHandlerCoordinator createPaymentHandler() throws Throwable {
        PaymentHandlerCoordinator paymentHandler = new PaymentHandlerCoordinator();
        paymentHandler.setInputProtectorForTest(new InputProtector(mClock));
        return paymentHandler;
    }

    private void showPaymentHandler(
            PaymentHandlerCoordinator paymentHandler, ChromeTabbedActivity cta) {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        paymentHandler.show(
                                cta.getCurrentWebContents(),
                                defaultPaymentAppUrl(),
                                Origin.create(cta.getCurrentWebContents().getLastCommittedUrl()),
                                /* preferredHeightCssPx= */ null,
                                defaultUiObserver()));
    }

    private void showPaymentHandler(PaymentHandlerCoordinator paymentHandler) {
        showPaymentHandler(paymentHandler, mDefaultActivity);
    }

    private String getOrigin(EmbeddedTestServer server) {
        String longOrigin = server.getURL("/");
        String begin = "https://";
        String end = "/";
        assertThat(longOrigin).startsWith(begin);
        assertThat(longOrigin).endsWith(end);
        return longOrigin.substring(begin.length(), longOrigin.length() - end.length());
    }

    private void startServer(@ServerCertificate int serverCertificate) {
        mServer =
                EmbeddedTestServer.createAndStartHTTPSServer(
                        ApplicationProvider.getApplicationContext(), serverCertificate);
    }

    private void startDefaultServer() {
        startServer(ServerCertificate.CERT_OK);
    }

    private GURL defaultPaymentAppUrl() {
        return new GURL(
                mServer.getURL(
                        "/components/test/data/payments/maxpay.test/payment_handler_window.html"));
    }

    private PaymentHandlerUiObserver defaultUiObserver() {
        return new PaymentHandlerUiObserver() {
            @Override
            public void onPaymentHandlerUiClosed() {
                mUiClosedCalled = true;
            }

            @Override
            public void onPaymentHandlerUiShown() {
                mUiShownCalled = true;
            }
        };
    }

    private void waitForUiShown() {
        CriteriaHelper.pollInstrumentationThread(() -> mUiShownCalled);
    }

    /** Shows a payment handler with the default payment app and waits for its page to load. */
    private PaymentHandlerFacility<WebPageStation> createAndShowPaymentHandler() throws Throwable {
        PaymentHandlerCoordinator paymentHandler = createPaymentHandler();
        return mStartingPage
                .runTo(() -> showPaymentHandler(paymentHandler))
                .enterFacility(
                        new PaymentHandlerFacility<>(
                                paymentHandler, "Max Pay", getOrigin(mServer)));
    }

    private void waitForUiClosed() {
        CriteriaHelper.pollInstrumentationThread(() -> mUiClosedCalled);
    }

    private static ConditionStatus isPageInfoDismissed() {
        PageInfoController controller = PageInfoController.getLastPageInfoController();
        return whether(controller == null || !controller.isDialogShowing());
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testOpenClose() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();
        waitForUiShown();

        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @DisabledTest(message = "https://crbug.com/40756976")
    @Feature({"Payments"})
    public void testSwipeDownCloseUi() throws Throwable {
        startDefaultServer();
        createAndShowPaymentHandler();

        View sheetControlContainer =
                mRule.getActivity().findViewById(R.id.bottom_sheet_control_container);
        int touchX = sheetControlContainer.getWidth() / 2;
        int startY = sheetControlContainer.getHeight() / 2;

        // Swipe past the end of the screen.
        int endY = mRule.getActivity().getResources().getDisplayMetrics().heightPixels + 100;

        TestTouchUtils.dragCompleteView(
                InstrumentationRegistry.getInstrumentation(),
                sheetControlContainer,
                touchX,
                touchX,
                startY,
                endY,
                20);

        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testClickCloseButtonCloseUi() throws Throwable {
        startDefaultServer();
        createAndShowPaymentHandler();

        mClock.advanceCurrentTimeMillis(SAFE_INPUT_DELAY);
        onView(withId(R.id.close)).perform(click());
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testCloseButtonInputProtection() throws Throwable {
        startDefaultServer();
        createAndShowPaymentHandler();

        // Clicking close immediately is prevented.
        onView(withId(R.id.close)).perform(click());
        Assert.assertFalse(mUiClosedCalled);

        // Clicking close after an interval less than the threshold is still prevented.
        mClock.advanceCurrentTimeMillis(IGNORED_INPUT_DELAY);
        onView(withId(R.id.close)).perform(click());
        Assert.assertFalse(mUiClosedCalled);

        // Clicking close after the threshold is no longer prevented and closes the dialog.
        mClock.advanceCurrentTimeMillis(SAFE_INPUT_DELAY);
        onView(withId(R.id.close)).perform(click());
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testWebContentsInitializedCallbackInvoked() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();
        waitForUiShown();

        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testWebContentsDestroy() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();

        Assert.assertFalse(sheet.webContentsElement.value().isDestroyed());
        sheet.hide();
        waitForUiClosed();
        Assert.assertTrue(sheet.webContentsElement.getFromPast().isDestroyed());
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testIncognitoTrue() throws Throwable {
        startDefaultServer();
        WebPageStation webPage =
                mStartingPage
                        .openNewIncognitoTabOrWindowFast()
                        .loadWebPageProgrammatically(UrlConstants.ABOUT_URL);
        PaymentHandlerCoordinator paymentHandler = createPaymentHandler();
        showPaymentHandler(paymentHandler, webPage.getActivity());
        waitForUiShown();

        Assert.assertTrue(paymentHandler.getWebContentsForTest().isIncognito());

        ThreadUtils.runOnUiThreadBlocking(() -> paymentHandler.hide());
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testIncognitoFalse() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();

        Assert.assertFalse(sheet.webContentsElement.value().isIncognito());

        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @EnableFeatures({PaymentFeatureList.PAYMENT_HANDLER_DIALOG_USE_INITIATOR_IN_URL_LOAD})
    public void testInitiatorOriginSet() throws Throwable {
        startDefaultServer();
        mStartingPage = mStartingPage.loadWebPageProgrammatically(mServer.getURL("/"));

        CallbackHelper startNavigationCallbackHelper = new CallbackHelper();
        PaymentHandlerCoordinator paymentHandler = createPaymentHandler();

        WebContentsObserver observer =
                new WebContentsObserver() {
                    @Override
                    public void didStartNavigationInPrimaryMainFrame(NavigationHandle navigation) {
                        Origin expectedOrigin =
                                Origin.create(
                                        mDefaultActivity
                                                .getCurrentWebContents()
                                                .getLastCommittedUrl());
                        Assert.assertEquals(expectedOrigin, navigation.getInitiatorOrigin());
                        startNavigationCallbackHelper.notifyCalled();
                    }
                };
        paymentHandler.setWebContentsObserverForTest(observer);

        showPaymentHandler(paymentHandler);
        waitForUiShown();

        // Wait for navigation to complete before ending the test.
        startNavigationCallbackHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(() -> paymentHandler.hide());
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testUiElements() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();

        onView(allOf(withId(R.id.title), isDisplayed()))
                .check(matches(isDisplayed()))
                .check(matches(withText("Max Pay")));
        boolean isModalDialog =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                mDefaultActivity
                                        .getWindowAndroid()
                                        .getModalDialogManager()
                                        .isShowing());
        int containerId = isModalDialog ? R.id.modal_dialog_view : R.id.bottom_sheet;
        onView(withId(containerId)).check(matches(isDisplayed()));
        onView(withId(R.id.close))
                .check(matches(isDisplayed()))
                .check(matches(withContentDescription("Close")));
        onView(withId(R.id.security_icon))
                .check(matches(isDisplayed()))
                .check(matches(withContentDescription("Connection is secure")));
        onView(withId(R.id.origin)).check(matches(isDisplayed()));

        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @DisabledTest(message = "https://crbug.com/40074447")
    public void testWebContentsInputProtection() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();
        WebContents paymentAppWebContents = sheet.webContentsElement.value();

        CallbackHelper callbackHelper = new CallbackHelper();
        WebContentsObserver observer =
                new WebContentsObserver() {
                    @Override
                    public void frameReceivedUserActivation() {
                        callbackHelper.notifyCalled();
                    }
                };
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    observer.observe(paymentAppWebContents);
                });

        DOMUtils.waitForNonZeroNodeBounds(paymentAppWebContents, "confirmButton");
        // Before advancing the clock, input is intercepted from interacting with the page.
        PaymentHandlerContentFrameLayout contentLayout =
                (PaymentHandlerContentFrameLayout)
                        mRule.getActivity().findViewById(R.id.payment_handler_content);
        Assert.assertTrue(
                contentLayout.onInterceptTouchEvent(MotionEvent.obtain(0, 0, 0, 0, 0, 0)));
        Assert.assertTrue(DOMUtils.clickNode(paymentAppWebContents, "confirmButton"));
        Assert.assertEquals(0, callbackHelper.getCallCount());

        mClock.advanceCurrentTimeMillis(SAFE_INPUT_DELAY);
        Assert.assertFalse(
                contentLayout.onInterceptTouchEvent(MotionEvent.obtain(0, 0, 0, 0, 0, 0)));
        Assert.assertTrue(DOMUtils.clickNode(paymentAppWebContents, "confirmButton"));
        callbackHelper.waitForOnly();

        ThreadUtils.runOnUiThreadBlocking(() -> observer.observe(null));
        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @DisableIf.Device(DeviceFormFactor.TABLET_OR_DESKTOP) // https://crbug.com/601750952
    public void testOpenPageInfoDialog() throws Throwable {
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();
        waitForUiShown();

        ViewFinder.waitForView(
                        withId(R.id.security_icon),
                        ViewElement.newOptions().initialSettleTime(250).build())
                .click();

        String paymentAppUrl =
                mServer.getURL(
                        "/components/test/data/payments/maxpay.test/payment_handler_window.html");

        // The UI only shows a hostname by default. Expand to full URL.
        ViewPresence<View> urlWrapper =
                ViewFinder.waitForView(
                        withId(R.id.page_info_url_wrapper),
                        ViewElement.newOptions().initialSettleTime(250).build());
        urlWrapper.click();
        ViewPresence<View> urlView =
                ViewFinder.waitForView(withId(R.id.page_info_url), withText(paymentAppUrl));

        pressBackTo()
                .exitStateAnd(urlWrapper)
                .exitStateAnd(urlView)
                .waitFor(
                        UiThreadCondition.from(
                                "PageInfo dialog dismissed",
                                ExpandablePaymentHandlerTest::isPageInfoDismissed));

        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testNavigateBackWithSystemBackButton() throws Throwable {
        startDefaultServer();
        createAndShowPaymentHandler()
                .loadUrl(
                        mServer.getURL(
                                "/components/test/data/payments/bobpay.test/app1/index.html"),
                        "Bob Pay 1")
                // Press back button would navigate back if it has previous pages.
                .pressBack("Max Pay")
                // Press back button would be no-op if it does not have any previous page.
                .pressBackWithNoHistory()
                .hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @ParameterAnnotations.UseMethodParameter(BadCertParams.class)
    public void testInsecureConnectionNotShowUi(int badCertificate) throws Throwable {
        startServer(badCertificate);
        PaymentHandlerCoordinator paymentHandler = createPaymentHandler();
        showPaymentHandler(paymentHandler);

        CriteriaHelper.pollInstrumentationThread(
                () -> paymentHandler.getWebContentsForTest().isDestroyed());

        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @DisableIf.Device(DeviceFormFactor.ONLY_TABLET) // https://crbug.com/40151924
    @ParameterAnnotations.UseMethodParameter(GoodCertParams.class)
    public void testSecureConnectionShowUi(int goodCertificate) throws Throwable {
        startServer(goodCertificate);
        PaymentHandlerFacility<WebPageStation> sheet = createAndShowPaymentHandler();

        onView(withId(R.id.security_icon))
                .check(matches(isDisplayed()))
                .check(matches(withContentDescription("Connection is secure")));

        sheet.hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @Restriction(DeviceFormFactor.PHONE_OR_TABLET)
    public void testBottomSheetSuppressedFailsShow() {
        startDefaultServer();
        PaymentHandlerCoordinator paymentHandler = new PaymentHandlerCoordinator();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mBottomSheetTestSupport.suppressSheet(StateChangeReason.UNKNOWN);
                });
        // When the return value is null, the caller needs to hide() manually.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertNull(
                            paymentHandler.show(
                                    mDefaultActivity.getCurrentWebContents(),
                                    defaultPaymentAppUrl(),
                                    Origin.create(
                                            mDefaultActivity
                                                    .getCurrentWebContents()
                                                    .getLastCommittedUrl()),
                                    /* preferredHeightCssPx= */ null,
                                    defaultUiObserver()));
                    // When the return value is null, the caller needs to hide() manually.
                    paymentHandler.hide();
                });
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    public void testOriginNotSpoofedByAboutBlankNavigation() throws Throwable {
        startDefaultServer();
        // The Facility checks that the origin shown is the payment app's server origin, before and
        // after the spoofing attempt.
        createAndShowPaymentHandler()
                .executeJavaScript(
                        "document.open();"
                                + "document.write('<title>Spoofed</title>');"
                                + "document.close();"
                                + "location.href = '#' + '%20'.repeat(200) + 'paypal.com';",
                        "Spoofed")
                .hide();
        waitForUiClosed();
    }

    @Test
    @SmallTest
    @Feature({"Payments"})
    @Restriction(DeviceFormFactor.DESKTOP)
    public void testDesktopModalDialogClampedHeight() throws Throwable {
        Assume.assumeTrue(mIsAdaptiveUiEnabled);
        startDefaultServer();
        PaymentHandlerFacility<WebPageStation> dialog = createAndShowPaymentHandler();

        onView(withId(R.id.modal_dialog_view)).check(matches(isDisplayed()));
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    Assert.assertEquals(
                            SheetState.HIDDEN,
                            mDefaultActivity
                                    .getRootUiCoordinatorForTesting()
                                    .getBottomSheetController()
                                    .getSheetState());
                    View contentLayout =
                            mDefaultActivity.findViewById(R.id.payment_handler_content);
                    Assert.assertNotNull(contentLayout);
                    View body = (View) contentLayout.getParent();
                    int maxHeightPx =
                            DisplayUtil.dpToPx(
                                    mDefaultActivity.getWindowAndroid().getDisplay(),
                                    PaymentHandlerCoordinator.DEFAULT_DIALOG_HEIGHT_DP);
                    Assert.assertTrue("Expected positive dialog body height", body.getHeight() > 0);
                    Assert.assertTrue(
                            "Expected dialog body height ("
                                    + body.getHeight()
                                    + ") <= 600dp ("
                                    + maxHeightPx
                                    + "px)",
                            body.getHeight() <= maxHeightPx);
                });

        dialog.hide();
        waitForUiClosed();
    }
}
