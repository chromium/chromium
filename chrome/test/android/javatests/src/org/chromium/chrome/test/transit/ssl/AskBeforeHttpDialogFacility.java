// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ssl;

import static androidx.test.espresso.matcher.ViewMatchers.withText;

import android.widget.TextView;

import org.hamcrest.Matchers;

import org.chromium.base.test.transit.ViewElement;
import org.chromium.chrome.test.transit.page.BasePageStation;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.TabModalDialogFacility;
import org.chromium.ui.test.util.ViewUtils;

/** The Ask-before-HTTP (HTTPS-First Mode) fallback dialog. */
public class AskBeforeHttpDialogFacility extends TabModalDialogFacility {
    public ViewElement<TextView> descriptionElement;

    public AskBeforeHttpDialogFacility() {
        super();

        // The title of the Ask-before-HTTP dialog.
        declareView(
                dialogElement.descendant(
                        TextView.class, withText("This site doesn’t support a secure connection")));

        // The description text containing the Learn More link.
        descriptionElement =
                declareView(
                        dialogElement.descendant(
                                TextView.class,
                                withText(
                                        Matchers.containsString("Learn more about this warning"))));

        // The "Continue to site" button is the negative button.
        declareNegativeButton("Continue to site");

        // The "Go back" button is the positive button.
        declarePositiveButton("Go back");
    }

    /** Click the "Learn more" link. */
    public WebPageStation clickLearnMore(BasePageStation<?> currentStation) {
        return descriptionElement
                .performViewActionTo(ViewUtils.clickOnClickableSpan(0))
                .reach(WebPageStation.at("p=first_mode").inNewTab());
    }

    /** Click the "Go back" button. */
    public WebPageStation clickGoBack(BasePageStation<?> currentStation, String destinationUrl) {
        return positiveButtonElement
                .clickTo()
                .reach(WebPageStation.at(destinationUrl).inSameTab(currentStation));
    }

    /** Click the "Continue to site" button. */
    public WebPageStation clickContinue(BasePageStation<?> currentStation, String destinationUrl) {
        return negativeButtonElement
                .clickTo()
                .reach(WebPageStation.at(destinationUrl).inSameTab(currentStation));
    }

    /** Press back to dismiss the dialog and go back. */
    public WebPageStation pressBack(BasePageStation<?> currentStation, String destinationUrl) {
        return pressBackTo().reach(WebPageStation.at(destinationUrl).inSameTab(currentStation));
    }
}
