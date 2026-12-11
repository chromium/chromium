// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ui;

import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import android.widget.Button;
import android.widget.CheckBox;
import android.widget.TextView;

import androidx.annotation.StringRes;

import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewElementMatchesCondition;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.components.browser_ui.widget.ActionConfirmationDialog;

/**
 * Facility for {@link ActionConfirmationDialog}.
 *
 * <p>{@link ActionConfirmationDialog} uses a custom button bar ({@code R.id.button_primary} and an
 * optional {@code R.id.button_secondary}) instead of standard modal dialog buttons, and inflates a
 * custom view containing a description text view and an optional "don't ask again" checkbox.
 */
@NullMarked
public class ActionConfirmationDialogFacility extends ModalDialogFacility {
    public final ViewElement<TextView> descriptionElement;
    public @Nullable ViewElement<CheckBox> stopShowingCheckBoxElement;

    public ActionConfirmationDialogFacility() {
        descriptionElement =
                declareView(
                        dialogElement.descendant(
                                TextView.class, withId(R.id.description_text_view)));
        positiveButtonElement =
                declareView(dialogElement.descendant(Button.class, withId(R.id.button_primary)));
    }

    /** Declare a ViewElement for the "don't ask again" checkbox. */
    public void declareStopShowingCheckBox() {
        if (stopShowingCheckBoxElement == null) {
            stopShowingCheckBoxElement =
                    declareView(
                            dialogElement.descendant(
                                    CheckBox.class, withId(R.id.stop_showing_check_box)));
        }
    }

    /** Declare a text expectation for the positive button ({@code R.id.button_primary}). */
    public void declarePositiveButton(@StringRes int textRes) {
        declareEnterCondition(
                new ViewElementMatchesCondition(positiveButtonElement, withText(textRes)));
    }

    @Override
    public void declarePositiveButton() {
        // Already declared in the constructor because R.id.button_primary is always present.
    }

    /** Declare a ViewElement for the negative button, expecting it to show {@code textRes}. */
    public void declareNegativeButton(@StringRes int textRes) {
        declareNegativeButton();
        declareEnterCondition(
                new ViewElementMatchesCondition(negativeButtonElement, withText(textRes)));
    }

    @Override
    public void declareNegativeButton() {
        if (negativeButtonElement == null) {
            negativeButtonElement =
                    declareView(
                            dialogElement.descendant(Button.class, withId(R.id.button_secondary)));
        }
    }

    /** Click the positive button to confirm the action and dismiss the dialog. */
    public void clickConfirm() {
        positiveButtonElement.clickTo().exitFacility();
    }
}
