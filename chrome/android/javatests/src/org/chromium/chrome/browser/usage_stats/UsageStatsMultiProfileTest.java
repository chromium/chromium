// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.usage_stats;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import android.os.Build.VERSION_CODES;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.BeforeClass;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.Promise;
import org.chromium.base.ServiceLoaderUtil;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.TransitAsserts;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.page.CtaPageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.content_public.common.ContentSwitches;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.TimeoutException;
import java.util.function.Supplier;

/**
 * Public Transit multi-profile regression tests for Digital Wellbeing ({@link UsageStatsService}).
 *
 * <p>Covers the multi-profile breakage tracked in crbug.com/596158839: consent, visits, site-timer
 * tokens and paused sites only apply to one profile, and clearing history in, or deleting, one
 * profile wipes every profile's history in Digital Wellbeing.
 *
 * <p>The crash when Digital Wellbeing calls into a deleted profile's service is not covered.
 * Android keeps a deleted profile in memory until the process exits, and the service that latches a
 * profile is downstream.
 */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
// Direct all hostnames to EmbeddedTestServer running on 127.0.0.1.
@CommandLineFlags.Add(ContentSwitches.HOST_RESOLVER_RULES + "=MAP * 127.0.0.1")
public class UsageStatsMultiProfileTest {
    private static final String SITE_A_FQDN = "alpha.example.com";
    private static final String SITE_B_FQDN = "beta.example.com";

    // UsageStatsService reads the client once and lives as long as its profile, so every batched
    // test has to share one client.
    private static final FakeDigitalWellbeingClient sFakeClient = new FakeDigitalWellbeingClient();

    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    private long mStartMs;
    private WebPageStation mFirstPage;
    private WebPageStation mSecondPage;
    private Profile mFirstProfile;
    private Profile mSecondProfile;

    @BeforeClass
    public static void setUpClass() {
        ServiceLoaderUtil.setInstanceForTesting(DigitalWellbeingClient.class, sFakeClient);
    }

    @After
    public void tearDown() {
        Profile firstProfile = mFirstProfile;
        Profile secondProfile = mSecondProfile;
        mFirstProfile = null;
        mSecondProfile = null;
        if (firstProfile == null) return;

        // Clean up both profiles before either opts out, even if they only share some state.
        clearSuspensionsAndTokens(firstProfile);
        if (secondProfile != null) {
            clearSuspensionsAndTokens(secondProfile);
        }

        // Opt out before MultiProfileCleanupRule deletes the secondary profile so its history
        // deletion doesn't notify Digital Wellbeing during the next test.
        setOptedIn(firstProfile, false);
        if (secondProfile != null) {
            setOptedIn(secondProfile, false);
        }
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(
            message =
                    "crbug.com/596159452: Consent, visits, tokens and paused sites only apply to"
                            + " one profile.")
    public void testConsentVisitsTokensAndPausedSitesApplyAcrossProfiles() {
        openWindowsInTwoProfiles();

        setOptedIn(mFirstProfile, true);
        assertTrue("Opting in must apply to every profile", isOptedIn(mSecondProfile));

        assertTrue(
                "Visits from every profile must be reported",
                queryVisitedSites(mFirstProfile).containsAll(List.of(SITE_A_FQDN, SITE_B_FQDN)));

        String tokenA =
                await(() -> serviceFor(mFirstProfile).startTrackingWebsiteAsync(SITE_A_FQDN));
        String tokenB =
                await(() -> serviceFor(mSecondProfile).startTrackingWebsiteAsync(SITE_B_FQDN));
        assertNotEquals("Tokens must not collide across profiles", tokenA, tokenB);
        assertTrue(
                "Tokens must be shared across profiles",
                await(() -> serviceFor(mFirstProfile).getAllTrackedTokensAsync()).contains(tokenB));

        // The second profile's window is on top. A site paused through one profile must be paused
        // in every profile's window.
        List<String> sites = List.of(SITE_A_FQDN, SITE_B_FQDN);
        await(() -> serviceFor(mFirstProfile).setWebsitesSuspendedAsync(sites, true));
        waitForSuspendedTab(mSecondPage, SITE_B_FQDN);
        mFirstPage.bringWindowToFront();
        waitForSuspendedTab(mFirstPage, SITE_A_FQDN);

        clearSuspensionsAndTokens(mFirstProfile);
        clearSuspensionsAndTokens(mSecondProfile);
        setOptedIn(mSecondProfile, false);
        assertFalse("Opting out must apply to every profile", isOptedIn(mFirstProfile));

        TransitAsserts.assertFinalDestinations(mFirstPage, mSecondPage);
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(
            message =
                    "crbug.com/596159452: Clearing one profile's history wipes every profile's"
                            + " history in Digital Wellbeing.")
    public void testClearingHistoryOnlyDeletesThatProfilesSites() throws TimeoutException {
        openWindowsInTwoProfiles();
        optInAndReportVisits();

        CallbackHelper clearedHelper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        BrowsingDataBridge.getForProfile(mSecondProfile)
                                .clearBrowsingData(
                                        clearedHelper::notifyCalled,
                                        new int[] {BrowsingDataType.HISTORY},
                                        TimePeriod.ALL_TIME));
        clearedHelper.waitForOnly();

        assertOnlySecondProfilesSiteDeleted();
        assertTrue(
                "The other profile's visits must be kept",
                queryVisitedSites(mFirstProfile).contains(SITE_A_FQDN));

        TransitAsserts.assertFinalDestinations(mFirstPage, mSecondPage);
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(
            message =
                    "crbug.com/596159452: Deleting a profile wipes every profile's history in"
                            + " Digital Wellbeing.")
    public void testDeletingProfileOnlyDeletesThatProfilesSites() {
        openWindowsInTwoProfiles();
        optInAndReportVisits();

        // Deleting a profile does not close its windows yet (crbug.com/586893824).
        mSecondPage.finishActivity();
        HistogramWatcher historyCleared =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "UsageStats.Events", UsageStatsMetricsEvent.CLEAR_ALL_HISTORY)
                        .allowExtraRecordsForHistogramsAbove()
                        .build();
        CriteriaHelper.pollUiThread(
                ProfileManager::deleteSecondaryProfilesForTesting,
                "Timed out waiting for the secondary profile to be deleted",
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        mSecondProfile = null;

        // Profile removal can precede the history callback. The callback logs the event before
        // notifying the client, so check the fake on the UI thread after the callback returns.
        historyCleared.pollInstrumentationThreadUntilSatisfied();
        assertOnlySecondProfilesSiteDeleted();

        TransitAsserts.assertFinalDestinations(mFirstPage);
    }

    /** Opens one window per profile, each visiting its own site. */
    private void openWindowsInTwoProfiles() {
        mStartMs = System.currentTimeMillis();
        mFirstPage =
                mCtaTestRule.startOnBlankPage().loadWebPageProgrammatically(urlFor(SITE_A_FQDN));
        mFirstProfile = mFirstPage.getOriginalProfile();
        // Wait before opening the second window, which can hide this one before its visit starts.
        waitForVisit(mFirstProfile, SITE_A_FQDN);

        mSecondPage =
                mFirstPage
                        .openNewWindowInNewProfileFast("Secondary")
                        .loadWebPageProgrammatically(urlFor(SITE_B_FQDN));
        mSecondProfile = mSecondPage.getOriginalProfile();
        waitForVisit(mSecondProfile, SITE_B_FQDN);

        // Forget anything the previous batched test's cleanup reported in the meantime.
        ThreadUtils.runOnUiThreadBlocking(sFakeClient::reset);
    }

    /** Queries each profile's visits with consent, without relying on shared opt-in or history. */
    private void optInAndReportVisits() {
        setOptedIn(mFirstProfile, true);
        setOptedIn(mSecondProfile, true);
        waitForVisit(mFirstProfile, SITE_A_FQDN);
        waitForVisit(mSecondProfile, SITE_B_FQDN);
    }

    private void assertOnlySecondProfilesSiteDeleted() {
        CriteriaHelper.pollUiThread(
                sFakeClient::wasNotified,
                "Digital Wellbeing was not told about the deletion",
                CriteriaHelper.DEFAULT_MAX_TIME_TO_POLL_LONG,
                CriteriaHelper.DEFAULT_POLLING_INTERVAL);
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    assertEquals(
                            "Digital Wellbeing must only be told to delete specific sites",
                            0,
                            sFakeClient.mUnscopedDeletions);
                    assertEquals(
                            "Expected one deletion for only the second profile's site",
                            List.of(Set.of(SITE_B_FQDN)),
                            sFakeClient.mScopedDeletions);
                });
    }

    private String urlFor(String fqdn) {
        return mCtaTestRule.getTestServer().getURLWithHostName(fqdn, "/defaultresponse");
    }

    private void waitForVisit(Profile profile, String fqdn) {
        CriteriaHelper.pollInstrumentationThread(
                () -> queryVisitedSites(profile).contains(fqdn), "No visit recorded for " + fqdn);
    }

    /** Returns the sites visited since the test started, as reported through {@code profile}. */
    private Set<String> queryVisitedSites(Profile profile) {
        List<WebsiteEvent> events =
                await(
                        () ->
                                serviceFor(profile)
                                        .queryWebsiteEventsAsync(
                                                mStartMs, System.currentTimeMillis() + 1));
        Set<String> sites = new HashSet<>();
        for (WebsiteEvent event : events) {
            sites.add(event.getFqdn());
        }
        return sites;
    }

    /** Waits until {@code page} shows the paused-site page for {@code fqdn}. */
    private static void waitForSuspendedTab(CtaPageStation page, String fqdn) {
        page.noopTo()
                .waitFor(
                        SimpleConditions.uiThreadCondition(
                                "SuspendedTab is showing for " + fqdn,
                                () -> {
                                    SuspendedTab suspendedTab = SuspendedTab.from(page.getTab());
                                    return Condition.whether(
                                            fqdn.equals(suspendedTab.getFqdn())
                                                    && suspendedTab.isViewAttached(),
                                            "fqdn=%s attached=%b",
                                            suspendedTab.getFqdn(),
                                            suspendedTab.isViewAttached());
                                }));
    }

    // Opting out starts asynchronous cleanup without waiting for each token write to finish.
    private static void clearSuspensionsAndTokens(Profile profile) {
        // Copy the list, since SuspensionTracker hands out the list it is about to modify.
        List<String> suspendedSites =
                new ArrayList<>(await(() -> serviceFor(profile).getAllSuspendedWebsitesAsync()));
        if (!suspendedSites.isEmpty()) {
            await(() -> serviceFor(profile).setWebsitesSuspendedAsync(suspendedSites, false));
        }
        for (String token : await(() -> serviceFor(profile).getAllTrackedTokensAsync())) {
            await(() -> serviceFor(profile).stopTrackingTokenAsync(token));
        }
    }

    private static void setOptedIn(Profile profile, boolean optedIn) {
        ThreadUtils.runOnUiThreadBlocking(() -> serviceFor(profile).setOptInState(optedIn));
    }

    private static boolean isOptedIn(Profile profile) {
        return ThreadUtils.runOnUiThreadBlocking(() -> serviceFor(profile).getOptInState());
    }

    /** Must be called on the UI thread. */
    private static UsageStatsService serviceFor(Profile profile) {
        return UsageStatsService.getForProfile(profile);
    }

    /** Creates a Promise on the UI thread, waits for it to be fulfilled and returns its result. */
    private static <T> T await(Supplier<Promise<T>> promiseSupplier) {
        Promise<T> promise = ThreadUtils.runOnUiThreadBlocking(() -> promiseSupplier.get());
        CriteriaHelper.pollUiThread(promise::isFulfilled, "UsageStats Promise was not fulfilled");
        return ThreadUtils.runOnUiThreadBlocking(() -> promise.getResult());
    }

    /** Records history deletions reported to Digital Wellbeing. Access only on the UI thread. */
    private static class FakeDigitalWellbeingClient extends DigitalWellbeingClient {
        final List<Set<String>> mScopedDeletions = new ArrayList<>();

        /** Deletions of all history or of a time range, which also hit other profiles' sites. */
        int mUnscopedDeletions;

        void reset() {
            mScopedDeletions.clear();
            mUnscopedDeletions = 0;
        }

        boolean wasNotified() {
            return !mScopedDeletions.isEmpty() || mUnscopedDeletions > 0;
        }

        @Override
        public Promise<@Nullable Void> notifyHistoryDeletion(long startTimeMs, long endTimeMs) {
            mUnscopedDeletions++;
            return super.notifyHistoryDeletion(startTimeMs, endTimeMs);
        }

        @Override
        public Promise<@Nullable Void> notifyHistoryDeletion(List<String> fqdns) {
            mScopedDeletions.add(Set.copyOf(fqdns));
            return super.notifyHistoryDeletion(fqdns);
        }

        @Override
        public Promise<@Nullable Void> notifyAllHistoryCleared() {
            mUnscopedDeletions++;
            return super.notifyAllHistoryCleared();
        }
    }
}
