// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.hub;

import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.isAssignableFrom;
import static androidx.test.espresso.matcher.ViewMatchers.isDescendantOfA;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.SimpleConditions.uiThreadCondition;

import android.view.View;

import androidx.annotation.CallSuper;
import androidx.annotation.Nullable;

import org.hamcrest.Matcher;

import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.TripBuilder;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.VeryLongPressAction;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.tasks.tab_management.TabGridView;

/** Base class for Card Facilities in the Tab Switcher. */
public abstract class TabSwitcherCardFacility extends Facility<TabSwitcherStation> {
    private final @Nullable Integer mCardIndex;
    protected final String mTitle;

    public ViewElement<View> titleElement;
    public ViewElement<View> cardViewElement;

    TabSwitcherCardFacility(@Nullable Integer cardIndex, String title) {
        mCardIndex = cardIndex;
        mTitle = title;
    }

    @Override
    @CallSuper
    public void declareExtraElements() {
        Matcher<View> cardTitleMatcher =
                allOf(
                        withText(mTitle),
                        withId(R.id.tab_title),
                        isDescendantOfA(withId(R.id.content_view)));
        titleElement = declareView(cardTitleMatcher);

        // TODO(crbug.com/570644422): Replace isAssignableFrom(TabGridView.class) with
        // TabGridView.class once ViewSpec includes isAssignableFrom() in its generated
        // Matcher<View>.
        cardViewElement =
                declareView(isAssignableFrom(TabGridView.class), hasDescendant(cardTitleMatcher));

        declareEnterCondition(
                uiThreadCondition(
                        "Tab switcher RecyclerView animations and adapter updates finished",
                        mHostStation.recyclerViewElement,
                        recyclerView -> {
                            boolean isAnimating = recyclerView.isAnimating();
                            boolean hasPendingAdapterUpdates =
                                    recyclerView.hasPendingAdapterUpdates();
                            return whether(
                                    !isAnimating && !hasPendingAdapterUpdates,
                                    "isAnimating=%b, hasPendingAdapterUpdates=%b",
                                    isAnimating,
                                    hasPendingAdapterUpdates);
                        }));

        if (mCardIndex != null) {
            declareEnterCondition(
                    new CardAtPositionCondition(
                            mCardIndex, mHostStation.recyclerViewElement, cardViewElement));
        }
    }

    protected ViewElement<View> declareActionButton() {
        return declareView(cardViewElement.descendant(withId(R.id.action_button)));
    }

    protected TripBuilder veryLongPressTo() {
        VeryLongPressAction longPress =
                new VeryLongPressAction(/* longPressMultiple= */ 2.5f, isDisplayed());
        return cardViewElement.performViewActionTo(longPress);
    }
}
