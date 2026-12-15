// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.settings;

import static androidx.test.espresso.action.ViewActions.replaceText;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isClickable;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withParent;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.Matchers.allOf;
import static org.junit.Assert.assertTrue;

import static org.chromium.base.test.transit.Condition.awaiting;
import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.ViewElement.unscopedOption;
import static org.chromium.build.NullUtil.assertNonNull;

import android.view.View;
import android.widget.EditText;

import androidx.annotation.StringRes;
import androidx.fragment.app.Fragment;

import org.hamcrest.Matcher;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.Condition;
import org.chromium.base.test.transit.DisplayedCondition;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.NotDisplayedAnymoreCondition;
import org.chromium.base.test.transit.RootSpec;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.UiThreadCondition;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewFinder;
import org.chromium.base.test.transit.ViewPresence;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.ChromeBaseAppCompatActivity;
import org.chromium.chrome.browser.settings.search.EmptyFragment;
import org.chromium.chrome.browser.settings.search.SearchResultsPreferenceFragment;
import org.chromium.chrome.browser.settings.search.SettingsSearchCoordinator;

/** Public Transit Facility representing the active Settings Search UI. */
@NullMarked
public class SettingsSearchFacility
        extends Facility<Station<? extends ChromeBaseAppCompatActivity>> {
    private final SettingsSearchCoordinator mCoordinator;

    public final ViewElement<EditText> queryEditElement;
    public final ViewElement<View> backButtonElement;

    SettingsSearchFacility(SettingsSearchCoordinator coordinator) {
        mCoordinator = coordinator;
        // Unscoped because two-column mode keeps the search query bar visible while viewing an
        // opened search result (FS_RESULTS); exitSearch() explicitly waits for it to hide.
        queryEditElement = declareView(EditText.class, withId(R.id.search_query), unscopedOption());
        backButtonElement = declareView(withId(R.id.back_arrow_icon), unscopedOption());
    }

    @Override
    public void declareExtraElements() {
        declareEnterCondition(
                new SettingsSearchStateCondition(
                        mCoordinator, SettingsSearchCoordinator.FS_SEARCH));
    }

    /** Types {@code query} and waits for a clickable result row with {@code expectedTitle}. */
    public SettingsSearchFacility searchFor(String query, String expectedTitle) {
        assertInPhase(Phase.ACTIVE);
        Fragment previousFragment =
                ThreadUtils.runOnUiThreadBlocking(mCoordinator::getDetailFragmentForTesting);
        queryEditElement
                .performViewActionTo(replaceText(query))
                .waitFor(
                        searchDebounceFinishedCondition(),
                        newDetailFragmentResumedCondition(
                                previousFragment, SearchResultsPreferenceFragment.class),
                        notDisplayedInActivity(withText(R.string.search_in_settings_recent_title)),
                        displayedInActivity(
                                detailResultRowMatcher(expectedTitle),
                                /* minDisplayedPercent= */ 1));
        return this;
    }

    /** Types the string for {@code expectedTitleRes} and waits for a matching result row. */
    public SettingsSearchFacility searchFor(@StringRes int expectedTitleRes) {
        String title = mHostStation.getActivity().getString(expectedTitleRes);
        return searchFor(title, title);
    }

    /** Types {@code query} and waits for the "no matching results" empty state. */
    public SettingsSearchFacility searchForNoResults(String query) {
        assertInPhase(Phase.ACTIVE);
        Fragment previousFragment =
                ThreadUtils.runOnUiThreadBlocking(mCoordinator::getDetailFragmentForTesting);
        queryEditElement
                .performViewActionTo(replaceText(query))
                .waitFor(
                        searchDebounceFinishedCondition(),
                        newDetailFragmentResumedCondition(previousFragment, EmptyFragment.class),
                        // Use 0% minimum displayed because EmptyFragment's top margin can clip the
                        // title in compact or split-screen viewports.
                        displayedInActivity(
                                allOf(
                                        withId(R.id.empty_state_text_title),
                                        withText(R.string.search_in_settings_no_match),
                                        isDescendantOfA(withId(R.id.preferences_detail))),
                                /* minDisplayedPercent= */ 0));
        return this;
    }

    /** Types the string for {@code queryTitleRes} and waits for the "no matching results" state. */
    public SettingsSearchFacility searchForNoResults(@StringRes int queryTitleRes) {
        return searchForNoResults(mHostStation.getActivity().getString(queryTitleRes));
    }

    /** Waits for recent searches to show {@code expectedTitleRes}. */
    public SettingsSearchFacility expectRecentSearch(@StringRes int expectedTitleRes) {
        assertInPhase(Phase.ACTIVE);
        noopTo().waitFor(recentHeaderCondition(), recentRowCondition(expectedTitleRes));
        return this;
    }

    /**
     * Waits for recent searches to show {@code expectedTitleRes} and exclude {@code
     * absentTitleRes}.
     */
    public SettingsSearchFacility expectRecentSearch(
            @StringRes int expectedTitleRes, @StringRes int absentTitleRes) {
        assertInPhase(Phase.ACTIVE);
        String absentTitle = mHostStation.getActivity().getString(absentTitleRes);
        noopTo().waitFor(
                        recentHeaderCondition(),
                        recentRowCondition(expectedTitleRes),
                        notDisplayedInActivity(detailResultRowMatcher(absentTitle)));
        return this;
    }

    /** Clicks the result row with {@code title} and opens {@code targetFragmentClass}. */
    public <FragmentT extends Fragment> SettingsSearchResultFacility<FragmentT> clickResult(
            String title, Class<FragmentT> targetFragmentClass) {
        assertInPhase(Phase.ACTIVE);
        // Unscoped because the destination preference fragment (e.g. PrivacySettings) can itself
        // contain a preference row with the same title inside R.id.preferences_detail.
        ViewPresence<View> row =
                ViewFinder.waitForView(
                        View.class,
                        mHostStation.getActivity(),
                        detailResultRowMatcher(title),
                        ViewElement.newOptions().displayingAtLeast(1).unscoped().build());
        SettingsSearchResultFacility<FragmentT> result =
                new SettingsSearchResultFacility<>(targetFragmentClass, mCoordinator);
        result.setParent(assertNonNull(getParent()));
        return row.clickTo()
                .withContext(this)
                .exitStateAnd(row)
                .exitFacilityAnd(this)
                .enterFacility(result);
    }

    /** Clicks the result row with {@code titleRes} and opens {@code targetFragmentClass}. */
    public <FragmentT extends Fragment> SettingsSearchResultFacility<FragmentT> clickResult(
            @StringRes int titleRes, Class<FragmentT> targetFragmentClass) {
        return clickResult(mHostStation.getActivity().getString(titleRes), targetFragmentClass);
    }

    /** Exits Settings Search and waits for the settings search box to become ready again. */
    public void exitSearch() {
        // Use View#performClick() on backButtonElement rather than backButtonElement.clickTo() or
        // pressBackTo(): R.id.back_arrow_icon has a TooltipCompat long-click listener that swallows
        // synthetic Espresso taps on >400ms main-thread stalls (crbug.com/562493964; see
        // SettingsPageTest#clickSearchBackArrow()), while a global pressBack() can hit another
        // focused window in multi-window runs.
        runOnUiThreadTo(() -> assertTrue(backButtonElement.value().performClick()))
                .exitFacilityAnd()
                .waitFor(
                        new SettingsSearchStateCondition(
                                mCoordinator, SettingsSearchCoordinator.FS_SETTINGS),
                        notDisplayedInActivity(withId(R.id.search_query)),
                        displayedInActivity(
                                allOf(
                                        withId(R.id.search_box),
                                        isDescendantOfA(withId(R.id.settings_activity)))));
    }

    private Condition searchDebounceFinishedCondition() {
        return UiThreadCondition.from(
                "Search debounce finished",
                () -> whether(!mCoordinator.isSearchPendingForTesting()));
    }

    private Condition newDetailFragmentResumedCondition(
            @Nullable Fragment previousFragment, Class<? extends Fragment> expectedClass) {
        return UiThreadCondition.from(
                "New " + expectedClass.getSimpleName() + " resumed",
                () -> {
                    Fragment current = mCoordinator.getDetailFragmentForTesting();
                    if (current == null) {
                        return awaiting("No detail fragment");
                    }
                    if (current.equals(previousFragment)) {
                        return awaiting("Still showing previous detail fragment");
                    }
                    if (!expectedClass.isInstance(current)) {
                        return awaiting(
                                "Detail fragment is "
                                        + current.getClass().getSimpleName()
                                        + ", expected "
                                        + expectedClass.getSimpleName());
                    }
                    return whether(
                            current.isResumed() && current.isVisible(),
                            "%s resumed=%b visible=%b",
                            current.getClass().getSimpleName(),
                            current.isResumed(),
                            current.isVisible());
                });
    }

    private Condition recentHeaderCondition() {
        return displayedInActivity(
                allOf(
                        withText(R.string.search_in_settings_recent_title),
                        isDescendantOfA(withId(R.id.preferences_detail))),
                /* minDisplayedPercent= */ 1);
    }

    private Condition recentRowCondition(@StringRes int titleRes) {
        String title = mHostStation.getActivity().getString(titleRes);
        return displayedInActivity(detailResultRowMatcher(title), /* minDisplayedPercent= */ 1);
    }

    private DisplayedCondition<View> displayedInActivity(Matcher<View> matcher) {
        return displayedInActivity(matcher, ViewElement.MIN_DISPLAYED_PERCENT);
    }

    private DisplayedCondition<View> displayedInActivity(
            Matcher<View> matcher, int minDisplayedPercent) {
        return new DisplayedCondition<>(
                matcher,
                View.class,
                () -> RootSpec.activityRoot(mHostStation.getActivity()),
                DisplayedCondition.newOptions().withDisplayingAtLeast(minDisplayedPercent).build());
    }

    private NotDisplayedAnymoreCondition notDisplayedInActivity(Matcher<View> matcher) {
        return new NotDisplayedAnymoreCondition(
                () -> RootSpec.activityRoot(mHostStation.getActivity()), matcher);
    }

    private static Matcher<View> detailResultRowMatcher(String title) {
        return allOf(
                withParent(
                        allOf(
                                withId(R.id.recycler_view),
                                isDescendantOfA(withId(R.id.preferences_detail)))),
                isClickable(),
                hasDescendant(withText(title)));
    }
}
