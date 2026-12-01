// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.chromium.chrome.browser.url_constants.UrlConstantResolver.getOriginalNativeNtpUrl;

import android.graphics.Color;

import androidx.test.filters.MediumTest;

import org.hamcrest.Matchers;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.Criteria;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.chrome.browser.tab.TabState;
import org.chromium.chrome.browser.tab.TabStateExtractor;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.theme.ThemeColorProvider.ThemeColorObserver;
import org.chromium.chrome.browser.theme.TopUiThemeColorProvider;
import org.chromium.chrome.browser.ui.native_page.FrozenNativePage;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.util.NewTabPageTestUtils;
import org.chromium.components.browser_ui.styles.ChromeColors;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.test.util.JavaScriptUtils;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;

import java.util.concurrent.ExecutionException;
import java.util.concurrent.TimeoutException;

/** Tests related to the Tab's theme color. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
public class TabThemeTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private static final String TEST_PAGE = "/chrome/test/data/android/simple.html";
    private static final String THEMED_TEST_PAGE =
            "/chrome/test/data/android/theme_color_test.html";

    // The theme_color_test.html page uses a pure red theme color.
    private static final int THEME_COLOR = 0xffff0000;

    /** A ThemeColorObserver that records the most recent theme color. */
    private static class ThemeColorWebContentsObserver implements ThemeColorObserver {
        private int mColor;

        @Override
        public void onThemeColorChanged(int color, boolean shouldAnimate) {
            mColor = color;
        }

        public int getColor() {
            return mColor;
        }
    }

    @Before
    public void setUp() throws InterruptedException {
        mActivityTestRule.startOnBlankPage();
    }

    /** AssertEquals two colors as strings so the text output shows their hex value. */
    private void assertColorsEqual(int color1, int color2) {
        Assert.assertEquals(Integer.toHexString(color1), Integer.toHexString(color2));
    }

    private TopUiThemeColorProvider getTopUiThemeColorProvider() {
        return mActivityTestRule
                .getActivity()
                .getRootUiCoordinatorForTesting()
                .getTopUiThemeColorProvider();
    }

    /**
     * Waits for the top UI theme color, and the last color sent to {@code observer}, to settle on
     * {@code expectedColor}. A navigation can pass through intermediate colors on the way.
     */
    private void waitForThemeColor(ThemeColorWebContentsObserver observer, int expectedColor) {
        String expected = Integer.toHexString(expectedColor);
        CriteriaHelper.pollUiThread(
                () -> {
                    Criteria.checkThat(
                            Integer.toHexString(getTopUiThemeColorProvider().getThemeColor()),
                            Matchers.is(expected));
                    Criteria.checkThat(
                            Integer.toHexString(observer.getColor()), Matchers.is(expected));
                });
    }

    private static int getDefaultThemeColor(Tab tab) throws ExecutionException {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    return ChromeColors.getDefaultThemeColor(tab.getContext(), tab.isIncognito());
                });
    }

    private static int getNativePageToolbarColor(Tab tab) throws ExecutionException {
        int defaultColor = getDefaultThemeColor(tab);
        return ThreadUtils.runOnUiThreadBlocking(
                () -> tab.getNativePage().getToolbarSceneLayerBackground(defaultColor));
    }

    /** Test that the toolbar has the correct color set. */
    @Test
    @Feature({"Toolbar-Theme-Color"})
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testThemeColorIsCorrect() throws ExecutionException, TimeoutException {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();

        Tab tab = mActivityTestRule.getActivityTab();
        int defaultColor = getDefaultThemeColor(tab);

        ThemeColorWebContentsObserver colorObserver = new ThemeColorWebContentsObserver();
        ThreadUtils.runOnUiThreadBlocking(
                () -> getTopUiThemeColorProvider().addThemeColorObserver(colorObserver));

        // Navigate to a themed page.
        mActivityTestRule.loadUrl(testServer.getURL(THEMED_TEST_PAGE));
        waitForThemeColor(colorObserver, THEME_COLOR);

        // Navigate to a native page from a themed page. The page theme is dropped, and the native
        // page may draw its own toolbar background.
        mActivityTestRule.loadUrl("chrome://newtab/");
        waitForThemeColor(colorObserver, getNativePageToolbarColor(tab));
        assertColorsEqual(
                TabState.UNSPECIFIED_THEME_COLOR,
                ThreadUtils.runOnUiThreadBlocking(tab::getThemeColor));

        // Navigate to a themed page from a native page.
        mActivityTestRule.loadUrl(testServer.getURL(THEMED_TEST_PAGE));
        waitForThemeColor(colorObserver, THEME_COLOR);

        // Navigate to a non-native non-themed page.
        mActivityTestRule.loadUrl(testServer.getURL(TEST_PAGE));
        waitForThemeColor(colorObserver, defaultColor);

        // Navigate to a themed page from a non-native page.
        mActivityTestRule.loadUrl(testServer.getURL(THEMED_TEST_PAGE));
        waitForThemeColor(colorObserver, THEME_COLOR);

        // A white page theme color is too bright, so the default color is used instead.
        JavaScriptUtils.executeJavaScriptAndWaitForResult(
                tab.getWebContents(),
                "document.querySelector('meta[name=theme-color]').setAttribute('content',"
                        + " 'white');");
        waitForThemeColor(colorObserver, defaultColor);
    }

    @Test
    @Feature({"Toolbar-Theme-Color"})
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testThemeColorSerializationOnWebUI() throws ExecutionException, TimeoutException {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();

        final Tab tab = mActivityTestRule.getActivityTab();

        CallbackHelper initialResetHelper = new CallbackHelper();
        CallbackHelper themeColorHelper = new CallbackHelper();
        TabObserver observer =
                new TabObserver() {
                    @Override
                    public void onDidChangeThemeColor(Tab tab, int color) {
                        if (color == TabState.UNSPECIFIED_THEME_COLOR) {
                            initialResetHelper.notifyCalled();
                        } else if (color == THEME_COLOR) {
                            themeColorHelper.notifyCalled();
                        }
                    }
                };

        ThreadUtils.runOnUiThreadBlocking(() -> tab.addObserver(observer));

        try {
            // 0. Ensure we start from a clean unspecified theme color.
            // If a previous test case left the color as red, wait for the about:blank paint
            // to reset it to UNSPECIFIED_THEME_COLOR (0).
            int curCallCount = initialResetHelper.getCallCount();
            int initialColor = ThreadUtils.runOnUiThreadBlocking(() -> tab.getThemeColor());
            if (initialColor != TabState.UNSPECIFIED_THEME_COLOR) {
                initialResetHelper.waitForCallback(curCallCount, 1);
            }
            int tabColorAfterReset = ThreadUtils.runOnUiThreadBlocking(() -> tab.getThemeColor());
            assertColorsEqual(TabState.UNSPECIFIED_THEME_COLOR, tabColorAfterReset);

            // 1. Navigate to a themed page and wait for the Tab theme color to update to red.
            curCallCount = themeColorHelper.getCallCount();
            mActivityTestRule.loadUrl(testServer.getURL(THEMED_TEST_PAGE));
            themeColorHelper.waitForCallback(curCallCount, 1);

            int tabColor = ThreadUtils.runOnUiThreadBlocking(() -> tab.getThemeColor());
            assertColorsEqual(THEME_COLOR, tabColor);

            // 2. Navigate to a WebUI page (e.g. chrome://version) which is unthemed.
            mActivityTestRule.loadUrl("chrome://version/");

            // 3. Extract TabState immediately. It should extract UNSPECIFIED_THEME_COLOR
            // rather than leaking the themed page's color, even if the paint hasn't completed.
            TabState state = ThreadUtils.runOnUiThreadBlocking(() -> TabStateExtractor.from(tab));
            Assert.assertNotNull(state);
            assertColorsEqual(TabState.UNSPECIFIED_THEME_COLOR, state.themeColor);
        } finally {
            ThreadUtils.runOnUiThreadBlocking(() -> tab.removeObserver(observer));
        }
    }

    @Test
    @Feature({"Toolbar-Theme-Color"})
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testOverlayColorOnNativePages() throws ExecutionException, TimeoutException {
        EmbeddedTestServer testServer = mActivityTestRule.getTestServer();

        final Tab tab = mActivityTestRule.getActivityTab();

        final TopUiThemeColorProvider colorProvider =
                mActivityTestRule
                        .getActivity()
                        .getRootUiCoordinatorForTesting()
                        .getTopUiThemeColorProvider();

        ThemeColorObserver colorObserver =
                (color, animate) -> {
                    Assert.assertNotSame(
                            "Theme color should never be 0 or TRANSPARENT!",
                            Color.TRANSPARENT,
                            colorProvider.getToolbarBackgroundColor(tab));
                };

        ThreadUtils.runOnUiThreadBlocking(() -> colorProvider.addThemeColorObserver(colorObserver));

        try {
            // Load the ntp.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> tab.loadUrl(new LoadUrlParams(getOriginalNativeNtpUrl())));

            NewTabPageTestUtils.waitForNtpLoaded(tab);

            // Load a second tab so we can freeze the first.
            mActivityTestRule.loadUrlInNewTab(testServer.getURL(THEMED_TEST_PAGE));

            // Freeze the ntp on the first tab.
            ThreadUtils.runOnUiThreadBlocking(() -> tab.freezeNativePage());

            CriteriaHelper.pollUiThread(() -> tab.getNativePage() instanceof FrozenNativePage);

            // Switch back to the native tab.
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        TabModel model =
                                mActivityTestRule
                                        .getActivity()
                                        .getTabModelSelectorSupplier()
                                        .get()
                                        .getCurrentModel();
                        model.setIndex(model.indexOf(tab), TabSelectionType.FROM_USER);
                    });

            Assert.assertEquals(
                    "The tab shouldn't be frozen!",
                    mActivityTestRule
                            .getActivity()
                            .getActivityTabProvider()
                            .get()
                            .getNativePage()
                            .getClass(),
                    NewTabPage.class);

            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        Assert.assertNotSame(
                                "Theme color should never be 0 or TRANSPARENT!",
                                Color.TRANSPARENT,
                                colorProvider.getToolbarBackgroundColor(tab));
                    });
        } finally {
            ThreadUtils.runOnUiThreadBlocking(
                    () -> colorProvider.removeThemeColorObserver(colorObserver));
        }
    }
}
