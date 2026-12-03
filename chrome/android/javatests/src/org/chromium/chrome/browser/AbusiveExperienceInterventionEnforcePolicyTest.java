// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser;

import static org.junit.Assert.assertEquals;

import static org.chromium.base.test.transit.TransitAsserts.assertFinalDestination;

import androidx.test.filters.MediumTest;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ApplicationStatus;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.Triggers;
import org.chromium.base.test.util.Batch;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.app.tab_activity_glue.PopupCreatorImpl;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.PopupBlockedMessageFacility;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.testhtmls.PopupOnClickPageStation;
import org.chromium.components.policy.test.annotations.Policies;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.safe_browsing.SafeBrowsingApiBridge;
import org.chromium.components.user_prefs.UserPrefs;

import java.util.List;

/** Tests the AbusiveExperienceInterventionEnforce enterprise policy on Android. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@NullMarked
public class AbusiveExperienceInterventionEnforcePolicyTest {
    private static final String POLICY_NAME = "AbusiveExperienceInterventionEnforce";

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private final MockSafeBrowsingApiHandler mSafeBrowsingApiHandler =
            new MockSafeBrowsingApiHandler();

    @Before
    public void setUp() {
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        SafeBrowsingApiBridge.setSafeBrowsingApiHandlerForTesting(
                                mSafeBrowsingApiHandler));
    }

    @Test
    @MediumTest
    public void testPolicyUnsetBlocksAbusivePopup() {
        PopupOnClickPageStation popupPage =
                startOnAbusivePopupPage(/* expectedManaged= */ false, /* expectedEnabled= */ true);
        assertAbusiveNewTabAndPopupBlocked(popupPage);
    }

    @Test
    @MediumTest
    @Policies.Add({@Policies.Item(key = POLICY_NAME, string = "true")})
    public void testPolicyEnabledBlocksAbusivePopup() {
        PopupOnClickPageStation popupPage =
                startOnAbusivePopupPage(/* expectedManaged= */ true, /* expectedEnabled= */ true);
        assertAbusiveNewTabAndPopupBlocked(popupPage);
    }

    @Test
    @MediumTest
    @Policies.Add({@Policies.Item(key = POLICY_NAME, string = "false")})
    public void testPolicyDisabledAllowsAbusivePopup() {
        // Multi-window popup routing runs after the blocker and is covered by
        // PopupMultiwindowPTTest, so force the tab fallback for a deterministic outcome.
        PopupCreatorImpl.setMoveTabToNewPopupResultForTesting(false);
        PopupOnClickPageStation popupPage =
                startOnAbusivePopupPage(/* expectedManaged= */ true, /* expectedEnabled= */ false);

        // Clicking "Click for new tab" (#link, target="_blank") opens a new tab.
        PopupOnClickPageStation newTabPage = popupPage.clickLinkToOpenPopup();
        assertEquals(2, mActivityTestRule.tabsCount(/* incognito= */ false));

        // Clicking "Click for new popup with bounds" (#link_with_bounds, window.open with bounds)
        // is also allowed and opens in a new tab.
        WebPageStation popupTab =
                newTabPage
                        .linkToPopupWithBounds
                        .clickTo()
                        .arriveAt(
                                WebPageStation.newBuilder()
                                        .initFrom(newTabPage)
                                        .initOpeningNewTab()
                                        .withExpectedUrlSubstring("simple.html")
                                        .withExpectedTitle("Simple")
                                        .build());
        assertEquals(3, mActivityTestRule.tabsCount(/* incognito= */ false));
        assertEquals(1, getRunningActivitiesCount());
        assertFinalDestination(popupTab);
    }

    private void assertAbusiveNewTabAndPopupBlocked(PopupOnClickPageStation popupPage) {
        // Clicking "Click for new tab" (#link, target="_blank") is blocked: no new tab opens.
        PopupBlockedMessageFacility<?> firstBlockedMessage =
                popupPage.clickLinkAndExpectPopupBlockedMessage();
        assertEquals(1, mActivityTestRule.tabsCount(/* incognito= */ false));
        assertEquals(1, getRunningActivitiesCount());

        firstBlockedMessage.dismiss();

        // Clicking "Click for new popup with bounds" (#link_with_bounds, window.open with bounds)
        // is also blocked: neither a popup window nor a new tab opens.
        PopupBlockedMessageFacility<?> secondBlockedMessage =
                popupPage
                        .linkToPopupWithBounds
                        .clickTo()
                        .enterFacility(new PopupBlockedMessageFacility<>(/* count= */ 2));
        assertEquals(1, mActivityTestRule.tabsCount(/* incognito= */ false));
        assertEquals(1, getRunningActivitiesCount());
        assertFinalDestination(popupPage, secondBlockedMessage);
    }

    private PopupOnClickPageStation startOnAbusivePopupPage(
            boolean expectedManaged, boolean expectedEnabled) {
        // Wait for any already-loaded profile's prefs to settle before starting the activity so
        // `SafeBrowsingTriggeredPopupBlocker::MaybeCreate()` observes the updated policy on warm
        // batched runs after `Policies.RegistrationHook` triggers an async refresh.
        List<Profile> loadedProfiles =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                ProfileManager.isInitialized()
                                        ? ProfileManager.getLoadedProfiles()
                                        : List.of());
        for (Profile profile : loadedProfiles) {
            Triggers.noopTo()
                    .waitFor(policyPrefAppliedCondition(profile, expectedManaged, expectedEnabled));
        }

        // MockSafeBrowsingApiHandler responses must be added before the activity starts.
        String url = mActivityTestRule.getTestServer().getURL(PopupOnClickPageStation.PATH);
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        mSafeBrowsingApiHandler.addMockResponse(
                                url, MockSafeBrowsingApiHandler.ABUSIVE_EXPERIENCE_VIOLATION_CODE));

        WebPageStation blankPage = mActivityTestRule.startOnBlankPage();
        blankPage
                .noopTo()
                .waitFor(
                        policyPrefAppliedCondition(
                                mActivityTestRule.getProfile(/* incognito= */ false),
                                expectedManaged,
                                expectedEnabled));

        return PopupOnClickPageStation.loadInCurrentTab(
                mActivityTestRule.getActivityTestRule(), blankPage);
    }

    private static Condition policyPrefAppliedCondition(
            Profile profile, boolean expectedManaged, boolean expectedEnabled) {
        return SimpleConditions.uiThreadCondition(
                "AbusiveExperienceInterventionEnforce pref applied",
                () -> {
                    PrefService prefs = UserPrefs.get(profile);
                    boolean managed =
                            prefs.isManagedPreference(Pref.ABUSIVE_EXPERIENCE_INTERVENTION_ENFORCE);
                    boolean enabled =
                            prefs.getBoolean(Pref.ABUSIVE_EXPERIENCE_INTERVENTION_ENFORCE);
                    return Condition.whether(
                            managed == expectedManaged && enabled == expectedEnabled,
                            "managed=%b, enabled=%b",
                            managed,
                            enabled);
                });
    }

    private static int getRunningActivitiesCount() {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> ApplicationStatus.getRunningActivities().size());
    }
}
