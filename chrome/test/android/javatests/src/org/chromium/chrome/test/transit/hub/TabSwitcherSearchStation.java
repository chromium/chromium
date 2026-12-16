// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withEffectiveVisibility;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParentIndex;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.hamcrest.Matchers.instanceOf;

import static org.chromium.base.test.transit.ViewElement.unscopedOption;
import static org.chromium.base.test.transit.ViewSpec.viewSpec;

import android.view.KeyEvent;
import android.view.View;

import androidx.core.util.Pair;
import androidx.test.espresso.action.ViewActions;
import androidx.test.espresso.matcher.ViewMatchers;

import org.hamcrest.Matcher;
import org.hamcrest.Matchers;

import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Outcome;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewSpec;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeTabbedActivity;
import org.chromium.chrome.browser.omnibox.LocationBarLayout;
import org.chromium.chrome.browser.omnibox.UrlBar;
import org.chromium.chrome.browser.omnibox.suggestions.base.BaseSuggestionView;
import org.chromium.chrome.browser.searchwidget.SearchActivity;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.util.OmniboxTestUtils.InputMethodManagerIsActiveCondition;
import org.chromium.chrome.test.util.OmniboxTestUtils.SuggestionsNotShownCondition;
import org.chromium.chrome.test.util.OmniboxTestUtils.SuggestionsReceivedForTextCondition;
import org.chromium.chrome.test.util.OmniboxTestUtils.SuggestionsShownCondition;
import org.chromium.chrome.test.util.OmniboxTestUtils.UrlBarHasFocusCondition;
import org.chromium.components.omnibox.OmniboxCapabilities;

import java.util.ArrayList;
import java.util.List;

/** The base station for Hub tab switcher stations. */
public class TabSwitcherSearchStation extends Station<SearchActivity> {
    private static final ViewSpec<View> SUGGESTIONS_LIST =
            viewSpec(
                    allOf(
                            withId(R.id.search_activity_suggestions_container),
                            withEffectiveVisibility(ViewMatchers.Visibility.VISIBLE)));

    private final boolean mIsIncognito;
    public ViewElement<LocationBarLayout> locationBarElement;
    public ViewElement<View> backButtonElement;
    public ViewElement<UrlBar> urlBarElement;

    public TabSwitcherSearchStation(boolean isIncognito) {
        super(SearchActivity.class);
        mIsIncognito = isIncognito;

        getActivityElement().expectActivityDestroyed();

        locationBarElement = declareView(LocationBarLayout.class, withId(R.id.search_location_bar));
        backButtonElement = declareView(withId(R.id.location_bar_status), unscopedOption());
        urlBarElement = declareView(UrlBar.class, withId(R.id.url_bar));
    }

    public boolean isIncognito() {
        return mIsIncognito;
    }

    public RegularTabSwitcherStation pressBackToRegularTabSwitcher(ChromeTabbedActivity activity) {
        assert !mIsIncognito;
        return backButtonElement
                .clickTo()
                .arriveAt(RegularTabSwitcherStation.from(activity.getTabModelSelector()));
    }

    public IncognitoTabSwitcherStation pressBackToIncognitoTabSwitcher(
            ChromeTabbedActivity activity) {
        assert mIsIncognito;
        return backButtonElement
                .clickTo()
                .arriveAt(IncognitoTabSwitcherStation.from(activity.getTabModelSelector()));
    }

    /**
     * Types the given query into the search box and waits for the suggestions for that query to be
     * received and shown. Zero-prefix suggestions that were already showing do not count. Expects
     * the search box to be empty.
     */
    public void typeInOmnibox(String query) {
        noopTo().waitFor(
                        new UrlBarHasFocusCondition(urlBarElement.value()),
                        new InputMethodManagerIsActiveCondition(urlBarElement.value()));
        urlBarElement
                .typeTextTo(query)
                .withPossiblyAlreadyFulfilled()
                .waitFor(
                        new SuggestionsShownCondition(locationBarElement.value()),
                        new SuggestionsReceivedForTextCondition(
                                locationBarElement.value(), urlBarElement.value(), query));
    }

    public void checkSuggestionsShown() {
        noopTo().waitFor(new SuggestionsShownCondition(locationBarElement.value()));
    }

    public void checkSuggestionsNotShown() {
        noopTo().waitFor(new SuggestionsNotShownCondition(locationBarElement.value()));
    }

    /** Expect a suggestion with the given |index|, |title| and |text| combination. */
    public SuggestionFacility findSuggestion(
            @Nullable Integer index, @Nullable String title, @Nullable String text) {
        SUGGESTIONS_LIST.printFromRoot();
        return noopTo().enterFacility(new SuggestionFacility(index, title, text));
    }

    /** Expect suggestions with all the given |texts|. */
    public void findSuggestionsByText(List<String> texts, String prefix) {
        SUGGESTIONS_LIST.printFromRoot();
        List<Facility<?>> allSuggestionFacilities = new ArrayList<>();
        for (String text : texts) {
            allSuggestionFacilities.add(
                    new SuggestionFacility(/* index= */ null, /* title= */ null, prefix + text));
        }
        noopTo().enterFacilities(allSuggestionFacilities.toArray(new Facility[0]));
    }

    /** A suggestion in the search results. */
    public class SuggestionFacility extends Facility<TabSwitcherSearchStation> {
        private final @Nullable String mText;
        public ViewElement<BaseSuggestionView> suggestionElement;

        public SuggestionFacility(
                @Nullable Integer index, @Nullable String title, @Nullable String text) {
            assert index != null || title != null || text != null;
            mText = text;

            List<Matcher<View>> matchers = new ArrayList<>();
            if (index != null) {
                matchers.add(withParentIndex(index));
            }
            if (title != null) {
                var titleMatcher =
                        OmniboxCapabilities.isDesktopPlatform()
                                ? Matchers.startsWith(title)
                                : Matchers.equalTo(title);

                matchers.add(
                        hasDescendant(
                                allOf(
                                        withId(R.id.line_1),
                                        withText(titleMatcher),
                                        withEffectiveVisibility(ViewMatchers.Visibility.VISIBLE))));
            }
            if (text != null) {
                Matcher<View> line2Matcher =
                        hasDescendant(
                                allOf(
                                        withId(R.id.line_2),
                                        withText(text),
                                        withEffectiveVisibility(ViewMatchers.Visibility.VISIBLE)));
                if (OmniboxCapabilities.isDesktopPlatform()) {
                    Matcher<View> desktopSingleLineMatcher =
                            hasDescendant(
                                    allOf(
                                            withId(R.id.line_1),
                                            withText(Matchers.endsWith(text)),
                                            withEffectiveVisibility(
                                                    ViewMatchers.Visibility.VISIBLE)));
                    matchers.add(Matchers.anyOf(line2Matcher, desktopSingleLineMatcher));
                } else {
                    matchers.add(line2Matcher);
                }
            }
            matchers.add(instanceOf(BaseSuggestionView.class));
            matchers.add(
                    isDescendantOfA(
                            allOf(
                                    withId(R.id.search_activity_suggestions_container),
                                    withEffectiveVisibility(ViewMatchers.Visibility.VISIBLE))));

            // Generic array creation is not permitted in Java; suppress the unchecked warning.
            @SuppressWarnings("unchecked")
            Matcher<View>[] matchersArray = new Matcher[matchers.size()];
            matchers.toArray(matchersArray);

            suggestionElement =
                    declareView(
                            viewSpec(BaseSuggestionView.class, matchersArray),
                            ViewElement.initialSettleTimeOption(250));
        }

        public WebPageStation openPage() {
            return suggestionElement.clickTo().reach(destinationPage());
        }

        public Pair<RegularTabSwitcherStation, TabGroupDialogFacility> openTabGroup(
                ChromeTabbedActivity activity, List<Integer> tabIdsInGroup, String title) {
            RegularTabSwitcherStation tabSwitcher =
                    RegularTabSwitcherStation.from(activity.getTabModelSelector());
            TabGroupDialogFacility dialog =
                    new TabGroupDialogFacility<>(tabIdsInGroup, title, null);
            suggestionElement.clickTo().arriveAtAnd(tabSwitcher).enterFacility(dialog);
            return new Pair<>(tabSwitcher, dialog);
        }

        public WebPageStation openPagePressingEnter() {
            UrlBar urlBar = urlBarElement.value();
            noopTo().waitFor(
                            new UrlBarHasFocusCondition(urlBar),
                            new InputMethodManagerIsActiveCondition(urlBar));
            return urlBarElement
                    .performViewActionTo(ViewActions.pressKey(KeyEvent.KEYCODE_ENTER))
                    .reach(destinationPage());
        }

        private Outcome<WebPageStation> destinationPage() {
            return WebPageStation.at(mText).withIncognito(mIsIncognito).asEntryPoint();
        }
    }
}
