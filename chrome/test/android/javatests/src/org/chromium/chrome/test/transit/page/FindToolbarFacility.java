// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.page;

import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.SimpleConditions.uiThreadCondition;

import android.view.View;
import android.widget.EditText;

import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.findinpage.FindToolbar;

/** The find in page toolbar shown over a page. */
public class FindToolbarFacility extends Facility<CtaPageStation> {
    public final ViewElement<FindToolbar> findToolbarElement;
    public final ViewElement<EditText> queryElement;
    public final ViewElement<View> closeButtonElement;

    public FindToolbarFacility() {
        findToolbarElement = declareView(FindToolbar.class, withId(R.id.find_toolbar));
        queryElement = declareView(EditText.class, withId(R.id.find_query));
        closeButtonElement = declareView(withId(R.id.close_find_button));
    }

    @Override
    public void declareExtraElements() {
        // The toolbar animates in and out on tablets.
        declareEnterCondition(
                uiThreadCondition(
                        "Find toolbar is not animating",
                        findToolbarElement,
                        findToolbar -> whether(!findToolbar.isAnimating())));
        declareExitCondition(
                uiThreadCondition(
                        "Find toolbar is hidden and not animating",
                        () -> {
                            FindToolbar findToolbar =
                                    mHostStation.getActivity().findViewById(R.id.find_toolbar);
                            return whether(
                                    findToolbar == null
                                            || (!findToolbar.isShown()
                                                    && !findToolbar.isAnimating()));
                        }));
    }

    /** Click the close button and wait for the find toolbar to hide. */
    public void close() {
        closeButtonElement.clickTo().exitFacility();
    }
}
