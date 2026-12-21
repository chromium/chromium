// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.containsString;
import static org.hamcrest.CoreMatchers.not;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.verify;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.annotation.SuppressLint;
import android.view.View;
import android.widget.ImageView;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.ephemeraltab.EphemeralTabCoordinator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabbed_mode.TabbedRootUiCoordinator;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.page_info.PageInfoController;
import org.chromium.components.page_info.proto.AboutThisSiteMetadataProto.Hyperlink;
import org.chromium.components.page_info.proto.AboutThisSiteMetadataProto.MoreAbout;
import org.chromium.components.page_info.proto.AboutThisSiteMetadataProto.SiteDescription;
import org.chromium.components.page_info.proto.AboutThisSiteMetadataProto.SiteInfo;
import org.chromium.content_public.browser.BrowserContextHandle;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.net.test.EmbeddedTestServerRule;
import org.chromium.url.GURL;

import java.io.IOException;
import java.util.concurrent.TimeoutException;

/** Tests for PageInfoAboutThisSite. */
@RunWith(ChromeJUnit4ClassRunner.class)
@EnableFeatures({ChromeFeatureList.PAGE_INFO_ABOUT_THIS_SITE_MORE_LANGS})
@CommandLineFlags.Add({
    ChromeSwitches.DISABLE_STARTUP_PROMOS,
    ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1",
    "ignore-certificate-errors"
})
@Batch(Batch.PER_CLASS)
@SuppressLint("VisibleForTests")
public class PageInfoAboutThisSiteTest {
    private static final String sSimpleHtml = "/chrome/test/data/android/simple.html";
    private static final String sAboutHtml = "/chrome/test/data/android/about.html";

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.fastAutoResetCtaActivityRule();

    @Rule public EmbeddedTestServerRule mTestServerRule = new EmbeddedTestServerRule();

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setRevision(1)
                    .setBugComponent(ChromeRenderTestRule.Component.UI_BROWSER_BUBBLES_PAGE_INFO)
                    .build();

    private WebPageStation mStartingPage;
    private EphemeralTabCoordinator mEphemeralTabCoordinator;

    @Mock private PageInfoAboutThisSiteController.Natives mMockAboutThisSiteJni;

    @Before
    public void setUp() {
        doReturn(true).when(mMockAboutThisSiteJni).isFeatureEnabled();
        doReturn(R.drawable.ic_info_24dp).when(mMockAboutThisSiteJni).getJavaDrawableIconId();
        PageInfoAboutThisSiteControllerJni.setInstanceForTesting(mMockAboutThisSiteJni);
        mTestServerRule.setServerUsesHttps(true);
        mStartingPage =
                mActivityTestRule
                        .startOnBlankPage()
                        .loadWebPageProgrammatically(
                                mTestServerRule.getServer().getURL(sSimpleHtml));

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
    }

    private void openPageInfo() {
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        Tab tab = mActivityTestRule.getActivityTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    new ChromePageInfo(
                                    activity.getModalDialogManagerSupplier(),
                                    null,
                                    PageInfoController.OpenedFromSource.TOOLBAR,
                                    null,
                                    () -> mEphemeralTabCoordinator,
                                    null)
                            .show(tab, ChromePageInfoHighlight.noHighlight());
                });
        waitForView(withId(R.id.page_info_url_wrapper));
    }

    private void dismissPageInfo() throws TimeoutException {
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    PageInfoController.getLastPageInfoController()
                            .runAfterDismiss(helper::notifyCalled);
                });
        helper.waitForCallback(0);
    }

    private BottomSheetFacility<WebPageStation> openAboutThisSiteBottomSheet(
            boolean waitForToolbarSettled) {
        BottomSheetFacility<WebPageStation> facility = new BottomSheetFacility<>(SheetState.FULL);
        if (waitForToolbarSettled) {
            facility.declareEnterCondition(
                    SimpleConditions.uiThreadCondition(
                            "EphemeralTab toolbar settled",
                            facility.bottomSheetElement,
                            (view) -> {
                                View progressBar = view.findViewById(R.id.progress_bar);
                                if (progressBar == null
                                        || progressBar.getVisibility() != View.GONE) {
                                    return Condition.notFulfilled("progress_bar is still visible");
                                }
                                ImageView favicon = view.findViewById(R.id.favicon);
                                if (favicon == null || favicon.getDrawable() == null) {
                                    return Condition.notFulfilled("favicon drawable not set");
                                }
                                return Condition.fulfilled();
                            }));
        }
        return waitForView(withId(PageInfoAboutThisSiteController.ROW_ID))
                .clickTo()
                .exitStateAnd()
                .withContext(mStartingPage)
                .enterFacility(facility);
    }

    private void closeBottomSheet(BottomSheetFacility<WebPageStation> bottomSheet) {
        bottomSheet.runOnUiThreadTo(mEphemeralTabCoordinator::close).exitFacility();
        assertFalse(
                "The bottomsheet should have closed but did not indicate closed",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));
    }

    private void mockResponse(SiteInfo.Builder builder) {
        doReturn(builder != null ? builder.build().toByteArray() : null)
                .when(mMockAboutThisSiteJni)
                .getSiteInfo(
                        any(BrowserContextHandle.class), any(GURL.class), any(WebContents.class));
    }

    private SiteInfo.Builder createDescription() {
        String url = mTestServerRule.getServer().getURL(sSimpleHtml);
        String moreAboutUrl = mTestServerRule.getServer().getURL(sAboutHtml);
        SiteDescription.Builder description =
                SiteDescription.newBuilder()
                        .setDescription("Some description about example.com for testing purposes")
                        .setSource(Hyperlink.newBuilder().setUrl(url).setLabel("Example Source"));
        MoreAbout.Builder moreAbout = MoreAbout.newBuilder().setUrl(moreAboutUrl);
        return SiteInfo.newBuilder().setDescription(description).setMoreAbout(moreAbout);
    }

    @Test
    @MediumTest
    public void testAboutThisSiteRowWithData() throws TimeoutException {
        mockResponse(createDescription());
        openPageInfo();
        onView(withId(PageInfoAboutThisSiteController.ROW_ID)).check(matches(isDisplayed()));
        onView(withText(containsString("Some description"))).check(matches(isDisplayed()));
        dismissPageInfo();
    }

    @Test
    @MediumTest
    public void testAboutThisSiteRowWithDataOnInsecureSite() {
        mActivityTestRule.loadUrl(
                mTestServerRule.getServer().getURLWithHostName("invalidcert.com", sSimpleHtml));
        mockResponse(createDescription());
        openPageInfo();
        onView(withId(PageInfoAboutThisSiteController.ROW_ID)).check(matches(not(isDisplayed())));
    }

    @Test
    @MediumTest
    public void testAboutThisSiteRowWithoutData() throws TimeoutException {
        mockResponse(null);
        openPageInfo();
        onView(withId(PageInfoAboutThisSiteController.ROW_ID)).check(matches(not(isDisplayed())));
        dismissPageInfo();
    }

    @Test
    @MediumTest
    public void testAboutThisSiteRowWithoutDescription() throws TimeoutException {
        mockResponse(createDescription().clearDescription());
        openPageInfo();
        onView(withId(PageInfoAboutThisSiteController.ROW_ID)).check(matches(isDisplayed()));
        dismissPageInfo();
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testAboutThisSiteRowRendering() throws IOException {
        mockResponse(createDescription());
        openPageInfo();
        mRenderTestRule.render(
                waitForView(withId(PageInfoAboutThisSiteController.ROW_ID)),
                "page_info_about_this_site_row");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testAboutThisSiteOpensEphemeralTabWithImprovedBottomSheetEnabled()
            throws IOException {
        mockResponse(createDescription());
        openPageInfo();

        BottomSheetFacility<WebPageStation> bottomSheet =
                openAboutThisSiteBottomSheet(/* waitForToolbarSettled= */ true);
        verify(mMockAboutThisSiteJni).onAboutThisSiteRowClicked(true);
        assertTrue(
                "The bottomsheet did not open",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));

        String moreAboutUrl = mTestServerRule.getServer().getURL(sAboutHtml);
        assertEquals(
                new GURL(moreAboutUrl + "?ilrm=minimal%2Cnohead"),
                mEphemeralTabCoordinator.getUrlForTesting());
        assertEquals(new GURL(moreAboutUrl), mEphemeralTabCoordinator.getFullPageUrlForTesting());

        mRenderTestRule.render(
                waitForView(withId(R.id.bottom_sheet), ViewElement.displayingAtLeastOption(0)),
                "page_info_about_this_site_improved_bottomsheet");

        closeBottomSheet(bottomSheet);
    }

    @Test
    @MediumTest
    public void testAboutThisSiteWithoutDescription() {
        mockResponse(createDescription().clearDescription());
        openPageInfo();

        BottomSheetFacility<WebPageStation> bottomSheet =
                openAboutThisSiteBottomSheet(/* waitForToolbarSettled= */ false);
        assertTrue(
                "The bottomsheet did not open",
                ThreadUtils.runOnUiThreadBlocking(mEphemeralTabCoordinator::isOpened));

        verify(mMockAboutThisSiteJni).onAboutThisSiteRowClicked(false);

        closeBottomSheet(bottomSheet);
    }

    @Test
    @MediumTest
    public void testAboutThisSiteRowWithNullTabCreator() throws TimeoutException {
        mockResponse(createDescription());
        ChromeTabbedActivity activity = mActivityTestRule.getActivity();
        Tab tab = mActivityTestRule.getActivityTab();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    new ChromePageInfo(
                                    activity.getModalDialogManagerSupplier(),
                                    null,
                                    PageInfoController.OpenedFromSource.TOOLBAR,
                                    null,
                                    SupplierUtils.ofNull(),
                                    null)
                            .show(tab, ChromePageInfoHighlight.noHighlight());
                });
        waitForView(withId(R.id.page_info_url_wrapper));

        onView(withId(PageInfoAboutThisSiteController.ROW_ID)).perform(click());
        verify(mMockAboutThisSiteJni).onAboutThisSiteRowClicked(true);
        dismissPageInfo();
    }
}
