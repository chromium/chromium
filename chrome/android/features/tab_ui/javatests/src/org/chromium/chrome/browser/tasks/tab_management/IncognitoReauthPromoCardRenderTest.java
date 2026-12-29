// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;

import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.content.res.Configuration;
import android.view.View;

import androidx.test.espresso.contrib.RecyclerViewActions;
import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.util.DoNotBatch;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Restriction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.incognito.reauth.IncognitoReauthManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.hub.IncognitoTabSwitcherStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.ActivityTestUtils;
import org.chromium.chrome.test.util.ChromeRenderTestRule;
import org.chromium.ui.base.DeviceFormFactor;

import java.io.IOException;

/** Render tests for incognito re-auth promo message card. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Restriction(DeviceFormFactor.PHONE)
@DoNotBatch(reason = "Batching can cause message state to leak between tests.")
public class IncognitoReauthPromoCardRenderTest {
    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule
    public ChromeRenderTestRule mRenderTestRule =
            ChromeRenderTestRule.Builder.withPublicCorpus()
                    .setBugComponent(ChromeRenderTestRule.Component.PRIVACY_INCOGNITO)
                    .build();

    private WebPageStation mInitialPage;

    @Before
    public void setUp() {
        IncognitoReauthManager.setIsIncognitoReauthFeatureAvailableForTesting(true);
        IncognitoReauthPromoMessageService.setIsPromoEnabledForTesting(true);
        IncognitoReauthPromoMessageService.setTriggerReviewActionWithoutReauthForTesting(true);
        mInitialPage = mActivityTestRule.startOnBlankPage();
    }

    @After
    public void tearDown() {
        ActivityTestUtils.clearActivityOrientation(mActivityTestRule.getActivity());
        ThreadUtils.runOnUiThreadBlocking(
                TabSwitcherMessageManager::resetHasAppendedMessagesForTesting);
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRenderReauthPromoMessageCard_Portrait() throws IOException {
        IncognitoTabSwitcherStation tabSwitcher = enterIncognitoTabSwitcher();
        View cardView = scrollToPromoCard(tabSwitcher);
        ChromeRenderTestRule.sanitize(cardView);
        mRenderTestRule.render(cardView, "incognito_reauth_promo_portrait");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRenderReauthPromoMessageCard_Landscape() throws IOException {
        IncognitoTabSwitcherStation tabSwitcher = enterIncognitoTabSwitcher();
        tabSwitcher.rotateTo(Configuration.ORIENTATION_LANDSCAPE);
        View cardView = scrollToPromoCard(tabSwitcher);
        ChromeRenderTestRule.sanitize(cardView);
        mRenderTestRule.render(cardView, "incognito_reauth_promo_landscape");
    }

    @Test
    @MediumTest
    @Feature({"RenderTest"})
    public void testRenderReauthPromoMessageCard_Snackbar() throws IOException {
        IncognitoTabSwitcherStation tabSwitcher = enterIncognitoTabSwitcher();
        scrollToPromoCard(tabSwitcher);
        ThreadUtils.runOnUiThreadBlocking(() -> SnackbarManager.setDurationForTesting(10000));
        waitForView(tabSwitcher.getActivity(), withText(R.string.incognito_reauth_lock_action_text))
                .click();
        View snackbar =
                waitForView(
                                tabSwitcher.getActivity(),
                                allOf(
                                        withId(R.id.snackbar),
                                        hasDescendant(
                                                withText(R.string.incognito_reauth_snackbar_text))))
                        .getView();
        ChromeRenderTestRule.sanitize(snackbar);
        mRenderTestRule.render(snackbar, "incognito_reauth_promo_snackbar");
    }

    private IncognitoTabSwitcherStation enterIncognitoTabSwitcher() {
        return mInitialPage.openNewIncognitoTabFast().openIncognitoTabSwitcher();
    }

    private View scrollToPromoCard(IncognitoTabSwitcherStation tabSwitcher) {
        tabSwitcher
                .noopTo()
                .waitFor(
                        SimpleConditions.uiThreadCondition(
                                "Tab switcher messages appended",
                                () ->
                                        Condition.whether(
                                                TabSwitcherMessageManager
                                                        .hasAppendedMessagesForTesting())));
        tabSwitcher.recyclerViewElement.performViewAction(
                RecyclerViewActions.scrollTo(withId(R.id.large_message_card_item)));
        return waitForView(tabSwitcher.getActivity(), withId(R.id.large_message_card_item))
                .getView();
    }
}
