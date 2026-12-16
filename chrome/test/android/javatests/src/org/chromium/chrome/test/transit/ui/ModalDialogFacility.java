// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.transit.ui;

import static androidx.test.espresso.matcher.ViewMatchers.hasChildCount;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.chromium.base.test.transit.Condition.error;
import static org.chromium.base.test.transit.Condition.notFulfilled;
import static org.chromium.base.test.transit.Condition.whether;
import static org.chromium.base.test.transit.LogicalElement.uiThreadLogicalElement;
import static org.chromium.build.NullUtil.assertNonNull;

import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.CallSuper;

import org.chromium.base.test.transit.ActivityElement;
import org.chromium.base.test.transit.Facility;
import org.chromium.base.test.transit.Station;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.transit.ViewElementMatchesCondition;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.components.browser_ui.modaldialog.ModalDialogView;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogManager.ModalDialogType;

/**
 * Facility for {@link ModalDialogView} hosted in a {@link ChromeActivity}.
 *
 * <p>Use {@link TabModalDialogFacility} for tab modal dialogs.
 */
public class ModalDialogFacility extends Facility<Station<? extends ChromeActivity>> {
    public ViewElement<ModalDialogView> dialogElement;
    public ViewElement<TextView> titleElement;
    public ViewElement<LinearLayout> messageParagraphsElement;
    public ViewElement<View> customViewElement;
    public ViewElement<Button> positiveButtonElement;
    public ViewElement<Button> negativeButtonElement;
    private boolean mHasExpectedPresenter;
    private boolean mPresenterElementDeclared;
    private @ModalDialogType int mExpectedPresenterType;

    public ModalDialogFacility() {
        dialogElement = declareView(ModalDialogView.class, withId(R.id.modal_dialog_view));
    }

    /** Declares the dialog view with {@code dialogOptions}, e.g. an initial settle time. */
    public ModalDialogFacility(ViewElement.Options dialogOptions) {
        dialogElement =
                declareView(ModalDialogView.class, withId(R.id.modal_dialog_view), dialogOptions);
    }

    /** Declare a ViewElement for the title of the dialog, expecting it to show |text|. */
    public void declareTitle(String text) {
        declareTitle();
        declareEnterCondition(new ViewElementMatchesCondition(titleElement, withText(text)));
    }

    /** Declare a ViewElement for the title of the dialog, expecting no particular title. */
    public void declareTitle() {
        titleElement = declareView(dialogElement.descendant(TextView.class, withId(R.id.title)));
    }

    /**
     * Declare a ViewElement for the message paragraphs container, expecting it to have
     * |expectedCount| paragraphs.
     *
     * <p>|expectedCount| must be greater than 0, since the container is GONE when empty.
     */
    public void declareMessageParagraphCount(int expectedCount) {
        assert expectedCount > 0 : "Message paragraphs container is GONE when empty";
        declareMessageParagraphs();
        declareEnterCondition(
                new ViewElementMatchesCondition(
                        messageParagraphsElement, hasChildCount(expectedCount)));
    }

    /** Declare a ViewElement for the message paragraphs container. */
    public void declareMessageParagraphs() {
        messageParagraphsElement =
                declareView(
                        dialogElement.descendant(
                                LinearLayout.class, withId(R.id.message_paragraphs_container)));
    }

    /** Declare a ViewElement for the custom view outside the scrollable area of the dialog. */
    public void declareCustomView() {
        customViewElement =
                declareView(dialogElement.descendant(withId(R.id.custom_view_not_in_scrollable)));
    }

    /** Declare a ViewElement for the negative button, expecting it to show |text|. */
    public void declareNegativeButton(String text) {
        declareNegativeButton();
        declareEnterCondition(
                new ViewElementMatchesCondition(negativeButtonElement, withText(text)));
    }

    /** Declare a ViewElement for the negative button, expecting no particular text. */
    public void declareNegativeButton() {
        negativeButtonElement =
                declareView(dialogElement.descendant(Button.class, withId(R.id.negative_button)));
    }

    /** Declare a ViewElement for the positive button, expecting it to show |text|. */
    public void declarePositiveButton(String text) {
        declarePositiveButton();
        declareEnterCondition(
                new ViewElementMatchesCondition(positiveButtonElement, withText(text)));
    }

    /** Declare a ViewElement for the positive button, expecting no particular text. */
    public void declarePositiveButton() {
        positiveButtonElement =
                declareView(dialogElement.descendant(Button.class, withId(R.id.positive_button)));
    }

    /**
     * Declare a {@link org.chromium.base.test.transit.LogicalElement} verifying the host {@link
     * ChromeActivity}'s {@link ModalDialogManager} is showing a dialog with the presenter
     * registered for {@code dialogType}, and no longer showing it on exit unless replaced by
     * another {@link ModalDialogFacility} with the same {@code dialogType}.
     *
     * <p>Do not call this in tests that show dialogs via a test-local {@link ModalDialogManager}
     * rather than {@link ChromeActivity#getModalDialogManager()}.
     */
    public void declarePresenter(@ModalDialogType int dialogType) {
        assert !mHasExpectedPresenter : "Presenter already declared";
        mHasExpectedPresenter = true;
        mExpectedPresenterType = dialogType;
        if (mHostStation != null) {
            declarePresenterElement(assertNonNull(mHostStation.getActivityElement()), dialogType);
        }
    }

    @CallSuper
    @Override
    public void declareExtraElements() {
        if (mHasExpectedPresenter && !mPresenterElementDeclared) {
            declarePresenterElement(
                    assertNonNull(mHostStation.getActivityElement()), mExpectedPresenterType);
        }
    }

    private <A extends ChromeActivity> void declarePresenterElement(
            ActivityElement<A> activity, @ModalDialogType int dialogType) {
        mPresenterElementDeclared = true;
        String typeName = dialogTypeName(dialogType);
        declareElement(
                uiThreadLogicalElement(
                        "ModalDialogManager showing " + typeName + " dialog",
                        a -> {
                            ModalDialogManager manager = a.getModalDialogManager();
                            if (manager == null) {
                                return error("ModalDialogManager is null");
                            }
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
                        },
                        activity));
    }

    private static String dialogTypeName(@ModalDialogType int dialogType) {
        return switch (dialogType) {
            case ModalDialogType.APP -> "APP";
            case ModalDialogType.TAB -> "TAB";
            default -> String.valueOf(dialogType);
        };
    }

    /** Click Cancel to close the dialog with no action. */
    public void clickCancel() {
        negativeButtonElement.clickTo().exitFacility();
    }

    /** Press the back button to dismiss the dialog. */
    public void pressBackToDismiss() {
        pressBackTo().exitFacility();
    }
}
