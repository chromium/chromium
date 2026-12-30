// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tasks.tab_management;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;

import static org.chromium.build.NullUtil.assertNonNull;

import android.os.Build.VERSION_CODES;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.test.filters.LargeTest;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.MinAndroidSdkLevel;
import org.chromium.base.test.util.Restriction;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.app.tabmodel.ArchivedTabModelOrchestrator;
import org.chromium.chrome.browser.app.tabmodel.TabbedModeTabModelOrchestrator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteCoordinator;
import org.chromium.chrome.browser.omnibox.suggestions.OmniboxSuggestionsDropdown;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.TabArchiveSettings;
import org.chromium.chrome.browser.tabmodel.TabClosureParams;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.MultiProfileCleanupRule;
import org.chromium.chrome.test.transit.hub.TabSwitcherSearchStation;
import org.chromium.chrome.test.transit.hub.TabSwitcherSearchStation.SuggestionFacility;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.widget.RecyclerViewTestUtils;
import org.chromium.components.omnibox.AutocompleteMatch;
import org.chromium.ui.test.util.DeviceRestriction;

import java.util.ArrayList;
import java.util.List;

/** Multi-profile Public Transit tests for Hub search ({@code SearchActivity}). */
@NullMarked
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add({ChromeSwitches.DISABLE_FIRST_RUN_EXPERIENCE})
@MinAndroidSdkLevel(
        value = VERSION_CODES.S,
        reason = "Multi-instance singleInstancePerTask requires API 31+")
@Restriction(DeviceRestriction.RESTRICTION_TYPE_NON_AUTO)
@EnableFeatures(ChromeFeatureList.ANDROID_MULTIPROFILE)
public class TabSwitcherSearchMultiProfileTest {
    private static final String URL_ONE = "/chrome/test/data/android/navigate/one.html";
    private static final String URL_TWO = "/chrome/test/data/android/navigate/two.html";
    private static final String URL_THREE = "/chrome/test/data/android/navigate/three.html";

    @Rule(order = 0)
    public FreshCtaTransitTestRule mCtaTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    @Rule(order = 1)
    public MultiProfileCleanupRule mMultiProfileCleanupRule = new MultiProfileCleanupRule();

    private @Nullable Profile mDefaultProfileForArchiveCleanup;

    @After
    public void tearDown() {
        if (mDefaultProfileForArchiveCleanup != null) {
            Profile profile = mDefaultProfileForArchiveCleanup;
            mDefaultProfileForArchiveCleanup = null;
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        if (profile.shutdownStarted()) return;
                        ArchivedTabModelOrchestrator orchestrator =
                                ArchivedTabModelOrchestrator.getForProfile(profile);
                        var selector = orchestrator.getTabModelSelector();
                        if (selector != null) {
                            selector.getModel(/* incognito= */ false)
                                    .getTabRemover()
                                    .closeTabs(
                                            TabClosureParams.closeAllTabs()
                                                    .allowUndo(false)
                                                    .build(),
                                            /* allowDialog= */ false);
                        }
                        assertNonNull(orchestrator.getTabArchiveSettings())
                                .resetSettingsForTesting();
                    });
        }
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    public void testHubSearch_ShowsOnlyOriginatingProfileSuggestions() {
        WebPageStation defaultWindow = mCtaTestRule.startOnWebPage(url(URL_ONE));
        WebPageStation secondaryWindow = openSecondaryWindow(defaultWindow, URL_TWO);

        // Hub search from Secondary must show Secondary's tab and exclude Default's (ZPS & typed).
        assertHubSearchShowsOnlyOwnProfile(
                secondaryWindow,
                /* ownPath= */ URL_TWO,
                /* foreignPath= */ URL_ONE,
                /* foreignQuery= */ "one.html",
                /* foreignTitle= */ "One");

        // Hub search from Default must show Default's tab and exclude Secondary's (ZPS & typed).
        defaultWindow.bringWindowToFront(/* possiblyAlreadyFulfilled= */ true);
        assertHubSearchShowsOnlyOwnProfile(
                defaultWindow,
                /* ownPath= */ URL_ONE,
                /* foreignPath= */ URL_TWO,
                /* foreignQuery= */ "two.html",
                /* foreignTitle= */ "Two");
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(
            message =
                    "crbug.com/596155176: Hub search outbound intent does not return to the"
                            + " secondary profile's originating window (also waits on"
                            + " crrev.com/c/8990765).")
    public void testHubSearch_OpenResultReturnsToOriginatingWindow() {
        WebPageStation defaultWindow = mCtaTestRule.startOnWebPage(url(URL_ONE));
        WebPageStation secondaryWindow = openSecondaryWindow(defaultWindow, URL_TWO);
        ChromeTabbedActivity secondaryActivity = secondaryWindow.getActivity();
        Profile secondaryProfile = secondaryWindow.getOriginalProfile();

        TabSwitcherSearchStation secondarySearch =
                secondaryWindow.openRegularTabSwitcher().openTabSwitcherSearch();
        secondarySearch.checkSuggestionsShown();
        SuggestionFacility suggestion =
                secondarySearch.findSuggestion(
                        /* index= */ null, /* title= */ null, /* text= */ urlPrefix() + URL_TWO);
        WebPageStation resultPage = suggestion.openPage();

        assertEquals(secondaryActivity, resultPage.getActivity());
        assertEquals(secondaryProfile, resultPage.getOriginalProfile());
    }

    @Test
    @LargeTest
    @Feature("Multi-Profile")
    @DisabledTest(
            message =
                    "crbug.com/596153058: Archived tabs are not isolated per profile in Hub search"
                            + " (also waits on crbug.com/581783608).")
    public void testHubSearch_ArchivedTabsIsolatedAcrossProfiles() {
        WebPageStation defaultWindow = mCtaTestRule.startOnWebPage(url(URL_ONE));
        Profile defaultProfile = defaultWindow.getOriginalProfile();
        mDefaultProfileForArchiveCleanup = defaultProfile;
        defaultWindow = defaultWindow.openFakeLinkToWebPage(url(URL_TWO));

        // Wait for deferred archived tab model initialization before archiving URL_ONE in Default.
        CriteriaHelper.pollUiThread(
                () ->
                        ArchivedTabModelOrchestrator.getForProfile(defaultProfile)
                                .areTabModelsInitialized(),
                "Timed out waiting for ArchivedTabModelOrchestrator initialization");
        ChromeTabbedActivity defaultActivity = defaultWindow.getActivity();
        TabModel archivedModel =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            TabModel defaultRegularModel =
                                    defaultActivity
                                            .getTabModelSelector()
                                            .getModel(/* incognito= */ false);
                            ArchivedTabModelOrchestrator orchestrator =
                                    ArchivedTabModelOrchestrator.getForProfile(defaultProfile);
                            assertNonNull(defaultRegularModel.getTabAt(0)).setTimestampMillis(0L);
                            TabArchiveSettings archiveSettings =
                                    assertNonNull(orchestrator.getTabArchiveSettings());
                            archiveSettings.setArchiveEnabled(true);
                            archiveSettings.setArchiveTimeDeltaHours(1);
                            orchestrator.doDeclutterPass(
                                    (TabbedModeTabModelOrchestrator)
                                            assertNonNull(
                                                    defaultActivity
                                                            .getTabModelOrchestratorSupplier()
                                                            .get()));
                            return assertNonNull(orchestrator.getTabModelSelector())
                                    .getModel(/* incognito= */ false);
                        });
        CriteriaHelper.pollUiThread(() -> archivedModel.getCount() == 1);

        WebPageStation secondaryWindow = openSecondaryWindow(defaultWindow, URL_THREE);

        TabSwitcherSearchStation secondarySearch =
                secondaryWindow.openRegularTabSwitcher().openTabSwitcherSearch();
        secondarySearch.typeInOmnibox("one.html");
        assertSuggestionsExcludeForeignTab(
                secondarySearch,
                "Secondary Hub search should not show Default's archived tab",
                /* foreignTitle= */ "One",
                /* foreignUrl= */ urlPrefix() + URL_ONE);
    }

    private WebPageStation openSecondaryWindow(WebPageStation defaultWindow, String path) {
        WebPageStation secondaryWindow =
                defaultWindow
                        .openNewWindowInNewProfileFast("Secondary")
                        .loadWebPageProgrammatically(url(path));
        assertNotEquals(defaultWindow.getOriginalProfile(), secondaryWindow.getOriginalProfile());
        return secondaryWindow;
    }

    private void assertHubSearchShowsOnlyOwnProfile(
            WebPageStation window,
            String ownPath,
            String foreignPath,
            String foreignQuery,
            String foreignTitle) {
        String ownUrl = urlPrefix() + ownPath;
        String foreignUrl = urlPrefix() + foreignPath;

        TabSwitcherSearchStation searchStation =
                window.openRegularTabSwitcher().openTabSwitcherSearch();
        searchStation.checkSuggestionsShown();
        searchStation.findSuggestion(/* index= */ null, /* title= */ null, /* text= */ ownUrl);
        assertSuggestionsExcludeForeignTab(
                searchStation,
                "Hub search ZPS should not show the other profile's tab",
                foreignTitle,
                foreignUrl);

        searchStation.typeInOmnibox(foreignQuery);
        assertSuggestionsExcludeForeignTab(
                searchStation,
                "Hub search typed query should not show the other profile's tab",
                foreignTitle,
                foreignUrl);
        searchStation.pressBackToRegularTabSwitcher();
    }

    private String url(String path) {
        return mCtaTestRule.getEmbeddedTestServerRule().getServer().getURL(path);
    }

    private String urlPrefix() {
        String rootUrl = mCtaTestRule.getEmbeddedTestServerRule().getServer().getURL("/");
        return rootUrl.replaceFirst("^https?://", "").replaceFirst("/$", "");
    }

    private static void assertSuggestionsExcludeForeignTab(
            TabSwitcherSearchStation searchStation,
            String message,
            String foreignTitle,
            String foreignUrl) {
        AutocompleteCoordinator autocomplete =
                assertNonNull(
                        searchStation.locationBarElement.value().getAutocompleteCoordinator());
        OmniboxSuggestionsDropdown dropdown =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                (OmniboxSuggestionsDropdown)
                                        assertNonNull(autocomplete.getSuggestionsDropdown()));
        RecyclerViewTestUtils.waitForStableMvcRecyclerView(dropdown);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    for (int i = 0; i < autocomplete.getSuggestionCount(); i++) {
                        AutocompleteMatch match = autocomplete.getSuggestionAtForTest(i);
                        if (match == null) continue;
                        String urlSpec = match.getUrl().getSpec();
                        String displayText = match.getDisplayText();
                        String description = match.getDescription();
                        assertFalse(
                                message
                                        + " (match["
                                        + i
                                        + "]: url="
                                        + urlSpec
                                        + ", display="
                                        + displayText
                                        + ", desc="
                                        + description
                                        + ")",
                                urlSpec.contains(foreignUrl)
                                        || displayText.contains(foreignUrl)
                                        || description.equals(foreignTitle));
                    }
                });

        String separator =
                searchStation
                        .getActivity()
                        .getString(R.string.autocomplete_match_description_separator);
        List<String> suggestions = getVisibleSuggestionTexts(searchStation);
        assertFalse(
                message + ": " + suggestions,
                suggestions.stream()
                        .anyMatch(
                                text ->
                                        text.contains(foreignUrl)
                                                || text.equals(foreignTitle)
                                                || text.startsWith(foreignTitle + separator)));
    }

    private static List<String> getVisibleSuggestionTexts(TabSwitcherSearchStation searchStation) {
        return ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View container =
                            searchStation
                                    .getActivity()
                                    .findViewById(R.id.search_activity_suggestions_container);
                    assertNotNull("Expected suggestions container in SearchActivity", container);
                    List<String> texts = new ArrayList<>();
                    collectVisibleText(container, texts);
                    return texts;
                });
    }

    private static void collectVisibleText(View view, List<String> out) {
        if (view.getVisibility() != View.VISIBLE) return;
        if (view instanceof TextView textView) {
            CharSequence text = textView.getText();
            if (text != null && text.length() > 0) {
                out.add(text.toString());
            }
        }
        if (view instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                collectVisibleText(group.getChildAt(i), out);
            }
        }
    }
}
