// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.bookmarks;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.action.ViewActions.replaceText;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.CoreMatchers.containsString;

import static org.chromium.base.ThreadUtils.runOnUiThreadBlocking;
import static org.chromium.base.test.transit.ViewFinder.waitForView;
import static org.chromium.chrome.browser.tasks.tab_management.TabUiTestHelper.enterTabSwitcher;

import android.view.View;

import androidx.test.filters.MediumTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matcher;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.BookmarkTestUtil;
import org.chromium.chrome.test.util.MenuUtils;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.test.util.DeviceRestriction;

/** Public transit tests for the Hub's history pane. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@EnableFeatures(ChromeFeatureList.BOOKMARK_PANE_ANDROID)
// The desktop bookmark popup is a focusable window that takes focus away from the activity
// window, which blocks the Hub navigation these tests exercise.
@DisableFeatures(ChromeFeatureList.ANDROID_DESKTOP_BOOKMARK_POPUP)
public class BookmarkPaneTest {
    @Rule
    public AutoResetCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    private WebPageStation mStartingPage;

    @Before
    public void setUp() {
        mStartingPage = mCtaTestRule.startOnBlankPage();
    }

    @After
    public void tearDown() {
        ChromeTabbedActivity cta = mCtaTestRule.getActivity();
        runOnUiThreadBlocking(
                () -> clearBookmarks(cta.getProfileProviderSupplier().get().getOriginalProfile()));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testBookmarkIsDisplayed() {
        ChromeTabbedActivity cta = mCtaTestRule.getActivity();
        String urlOne =
                mCtaTestRule.getTestServer().getURL("/chrome/test/data/android/navigate/one.html");
        mStartingPage.loadWebPageProgrammatically(urlOne);
        BookmarkTestUtil.waitForBookmarkModelLoaded();
        MenuUtils.invokeCustomMenuActionSync(
                InstrumentationRegistry.getInstrumentation(),
                mCtaTestRule.getActivity(),
                R.id.bookmark_this_page_id);

        enterTabSwitcher(cta);
        enterBookmarkPane();

        waitForView(withText("Mobile bookmarks")).click();
        waitForView(withText("One"));
    }

    @Test
    @MediumTest
    @Restriction({DeviceRestriction.RESTRICTION_TYPE_NON_AUTO})
    public void testBookmarkSearchMatch() {
        ChromeTabbedActivity cta = mCtaTestRule.getActivity();
        String urlOne =
                mCtaTestRule.getTestServer().getURL("/chrome/test/data/android/navigate/one.html");
        mStartingPage.loadWebPageProgrammatically(urlOne);
        BookmarkTestUtil.waitForBookmarkModelLoaded();
        MenuUtils.invokeCustomMenuActionSync(
                InstrumentationRegistry.getInstrumentation(),
                mCtaTestRule.getActivity(),
                R.id.bookmark_this_page_id);

        enterTabSwitcher(cta);
        enterBookmarkPane();

        // Search for "One" in the bookmark search box.
        waitForView(searchBoxMatcher()).click();
        waitForView(searchBoxMatcher()).performViewAction(replaceText("One"));

        // Verify that "One" is displayed as a match.
        waitForView(withText("One"), withId(R.id.title));
    }

    @Test
    @MediumTest
    @Restriction(DeviceFormFactor.PHONE)
    public void testBookmarkClickOpens() {
        ChromeTabbedActivity cta = mCtaTestRule.getActivity();
        String urlOne =
                mCtaTestRule.getTestServer().getURL("/chrome/test/data/android/navigate/one.html");
        WebPageStation pageOne = mStartingPage.loadWebPageProgrammatically(urlOne);
        BookmarkTestUtil.waitForBookmarkModelLoaded();
        MenuUtils.invokeCustomMenuActionSync(
                InstrumentationRegistry.getInstrumentation(),
                mCtaTestRule.getActivity(),
                R.id.bookmark_this_page_id);

        String urlTwo =
                mCtaTestRule.getTestServer().getURL("/chrome/test/data/android/navigate/two.html");
        pageOne.loadWebPageProgrammatically(urlTwo);

        enterTabSwitcher(cta);
        enterBookmarkPane();

        waitForView(withText("Mobile bookmarks")).click();
        waitForView(withText("One")).click();

        CriteriaHelper.pollUiThread(
                () -> urlOne.equals(cta.getTabModelSelector().getCurrentTab().getUrl().getSpec()));
    }

    private void enterBookmarkPane() {
        onView(
                        allOf(
                                isDescendantOfA(withId(R.id.pane_switcher)),
                                withContentDescription(containsString("Bookmarks"))))
                .perform(click());
        BookmarkTestUtil.waitForBookmarkModelLoaded();
    }

    // The search box is in the bookmark toolbar on phones and tablets and in a separate row with
    // the desktop bookmarks layout, so match on the pane host instead of the toolbar. Narrow
    // desktop windows hide that row and show an inline search box, so only match displayed views.
    private static Matcher<View> searchBoxMatcher() {
        return allOf(
                withId(R.id.search_text),
                isDescendantOfA(withId(R.id.search_box)),
                isDescendantOfA(withId(R.id.hub_pane_host)),
                isDisplayed());
    }

    private void clearBookmarks(Profile profile) {
        BookmarkModel model = BookmarkModel.getForProfile(profile);
        model.finishLoadingBookmarkModel(() -> model.removeAllUserBookmarks());
    }
}
