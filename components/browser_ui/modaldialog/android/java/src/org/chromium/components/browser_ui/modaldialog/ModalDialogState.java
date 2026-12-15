// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.modaldialog;

import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.chromium.base.test.transit.Condition.error;
import static org.chromium.base.test.transit.Condition.notFulfilled;
import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.LogicalElement.uiThreadLogicalElement;

import android.widget.Button;
import android.widget.TextView;

import org.chromium.base.test.transit.RootSpec;
import org.chromium.base.test.transit.State;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewElementMatchesCondition;
import org.chromium.build.annotations.EnsuresNonNull;
import org.chromium.build.annotations.MonotonicNonNull;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;

/**
 * {@link State} for a {@link ModalDialogView} shown outside a {@link
 * org.chromium.base.test.transit.Station}, e.g. in component tests using {@code
 * BlankUiTestActivity}.
 *
 * <p>Tests with a {@code ChromeActivity} {@link org.chromium.base.test.transit.Station} should use
 * {@code ModalDialogFacility} or {@code TabModalDialogFacility} instead, since this state hardcodes
 * {@link RootSpec#focusedRoot()} and ignores any parent Station's {@link
 * org.chromium.base.test.transit.ActivityElement}.
 */
@NullMarked
public class ModalDialogState extends State {
    private static final ViewElement.Options DIALOG_VIEW_OPTIONS =
            ViewElement.rootSpecOption(RootSpec.focusedRoot());

    public final ViewElement<ModalDialogView> dialogElement;
    public @MonotonicNonNull ViewElement<TextView> titleElement;
    public @MonotonicNonNull ViewElement<Button> positiveButtonElement;
    public @MonotonicNonNull ViewElement<Button> negativeButtonElement;

    public ModalDialogState() {
        dialogElement =
                declareView(
                        ModalDialogView.class, withId(R.id.modal_dialog_view), DIALOG_VIEW_OPTIONS);
    }

    /**
     * Declare a {@link org.chromium.base.test.transit.LogicalElement} verifying {@code manager} is
     * showing a dialog with the presenter registered for {@code dialogType}, and no longer showing
     * it on exit unless replaced by another {@link ModalDialogState} with the same {@code
     * dialogType}.
     */
    public void declarePresenter(ModalDialogManager manager, @ModalDialogType int dialogType) {
        String typeName = dialogTypeName(dialogType);
        declareElement(
                uiThreadLogicalElement(
                        "ModalDialogManager showing " + typeName + " dialog",
                        () -> {
                            ModalDialogManager.Presenter expected =
                                    manager.getPresenterForTest(dialogType);
                            if (expected == null) {
                                return error("No presenter registered for type " + typeName);
                            }
                            ModalDialogManager.Presenter current =
                                    manager.getCurrentPresenterForTest();
                            if (current == null) {
                                return notFulfilled("No dialog showing");
                            }
                            return whether(
                                    current == expected,
                                    "currentPresenter=%s, expected=%s",
                                    current,
                                    expected);
                        }));
    }

    /** Declare a ViewElement for the title of the dialog, expecting it to show {@code text}. */
    @EnsuresNonNull("titleElement")
    public void declareTitle(String text) {
        declareTitle();
        declareEnterCondition(new ViewElementMatchesCondition(titleElement, withText(text)));
    }

    /** Declare a ViewElement for the title of the dialog, expecting no particular title. */
    @EnsuresNonNull("titleElement")
    public void declareTitle() {
        titleElement =
                declareView(
                        dialogElement.descendant(TextView.class, withId(R.id.title)),
                        DIALOG_VIEW_OPTIONS);
    }

    /** Declare a ViewElement for the positive button, expecting no particular text. */
    @EnsuresNonNull("positiveButtonElement")
    public void declarePositiveButton() {
        positiveButtonElement =
                declareView(
                        dialogElement.descendant(Button.class, withId(R.id.positive_button)),
                        DIALOG_VIEW_OPTIONS);
    }

    /** Declare a ViewElement for the negative button, expecting no particular text. */
    @EnsuresNonNull("negativeButtonElement")
    public void declareNegativeButton() {
        negativeButtonElement =
                declareView(
                        dialogElement.descendant(Button.class, withId(R.id.negative_button)),
                        DIALOG_VIEW_OPTIONS);
    }

    private static String dialogTypeName(@ModalDialogType int dialogType) {
        return switch (dialogType) {
            case ModalDialogType.APP -> "APP";
            case ModalDialogType.TAB -> "TAB";
            default -> String.valueOf(dialogType);
        };
    }
}
