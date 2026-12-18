// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
package org.chromium.chrome.browser.supervised_user;

import static androidx.test.espresso.matcher.ViewMatchers.withId;

import static org.chromium.build.NullUtil.assertNonNull;

import android.text.TextUtils;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;

import androidx.annotation.IdRes;

import org.hamcrest.Description;
import org.hamcrest.Matcher;
import org.hamcrest.Matchers;
import org.hamcrest.TypeSafeMatcher;

import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.Criteria;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.chrome.test.transit.ui.BottomSheetFacility;
import org.chromium.chrome.test.transit.ui.TabModalDialogFacility;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiContainer;
import org.chromium.components.browser_ui.adaptive_ui.AdaptiveUiControllerImpl;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.DOMUtils;

import java.util.Set;
import java.util.concurrent.TimeoutException;

@NullMarked
class WebsiteParentApprovalTestUtils {
    private static final String LOCAL_APPROVALS_BUTTON_NODE_ID = "local-approvals-button";
    private static final String REMOTE_APPROVALS_BUTTON_NODE_ID = "remote-approvals-button";

    /** Active local parent approval UI (bottom sheet or desktop Adaptive UI tab-modal dialog). */
    interface ParentApprovalUi {
        void clickApprove();

        void clickDoNotApprove();
    }

    private static class ParentApprovalSheetFacility extends BottomSheetFacility<WebPageStation>
            implements ParentApprovalUi {
        private final ViewElement<View> mApproveButton;
        private final ViewElement<View> mDenyButton;

        ParentApprovalSheetFacility() {
            declareView(
                    bottomSheetElement.descendant(withId(R.id.local_parent_approval_layout)),
                    ViewElement.displayingAtLeastOption(1));
            mApproveButton =
                    declareView(
                            bottomSheetElement.descendant(
                                    isApprovalActionButton(R.id.approve_button)),
                            ViewElement.displayingAtLeastOption(100));
            mDenyButton =
                    declareView(
                            bottomSheetElement.descendant(isApprovalActionButton(R.id.deny_button)),
                            ViewElement.displayingAtLeastOption(100));
        }

        @Override
        public void clickApprove() {
            mApproveButton.clickTo().exitFacility();
        }

        @Override
        public void clickDoNotApprove() {
            mDenyButton.clickTo().exitFacility();
        }
    }

    private static class ParentApprovalDialogFacility extends TabModalDialogFacility
            implements ParentApprovalUi {
        ParentApprovalDialogFacility() {
            declareView(
                    dialogElement.descendant(withId(R.id.local_parent_approval_layout)),
                    ViewElement.displayingAtLeastOption(1));
            declarePositiveButton();
            declareNegativeButton();
        }

        @Override
        public void clickApprove() {
            assertNonNull(positiveButtonElement).clickTo().exitFacility();
        }

        @Override
        public void clickDoNotApprove() {
            assertNonNull(negativeButtonElement).clickTo().exitFacility();
        }
    }

    static void checkLocalApprovalsButtonIsVisible(WebContents webContents) {
        try {
            Criteria.checkThat(
                    DOMUtils.getNodeContents(webContents, LOCAL_APPROVALS_BUTTON_NODE_ID).trim(),
                    Matchers.not(Matchers.isEmptyString()));
        } catch (TimeoutException e) {
            throw new RuntimeException("Local approval button not found");
        }
    }

    static void checkRemoteApprovalsButtonIsVisible(WebContents webContents) {
        try {
            Criteria.checkThat(
                    DOMUtils.getNodeContents(webContents, REMOTE_APPROVALS_BUTTON_NODE_ID).trim(),
                    Matchers.not(Matchers.isEmptyString()));
        } catch (TimeoutException e) {
            throw new RuntimeException("Remote approval button not found");
        }
    }

    static void clickAskInPerson(WebContents webContents) {
        checkLocalApprovalsButtonIsVisible(webContents);
        DOMUtils.clickNodeWithJavaScript(webContents, LOCAL_APPROVALS_BUTTON_NODE_ID);
    }

    static ParentApprovalUi openApprovalUi(
            WebPageStation page, WebContents webContents, boolean isAdaptiveUiEnabled) {
        checkLocalApprovalsButtonIsVisible(webContents);
        var trigger =
                page.runTo(
                        () ->
                                DOMUtils.clickNodeWithJavaScript(
                                        webContents, LOCAL_APPROVALS_BUTTON_NODE_ID));
        if (isAdaptiveUiEnabled
                && AdaptiveUiControllerImpl.selectContainer(
                                Set.of(
                                        AdaptiveUiContainer.BOTTOM_SHEET,
                                        AdaptiveUiContainer.MODAL_DIALOG))
                        == AdaptiveUiContainer.MODAL_DIALOG) {
            return trigger.enterFacility(new ParentApprovalDialogFacility());
        }
        return trigger.enterFacility(new ParentApprovalSheetFacility());
    }

    /**
     * Matches the active Approve/Deny button across both legacy flag-off presentation (the visible
     * in-layout {@code R.id.approve_button}/{@code R.id.deny_button}) and flag-on Adaptive UI
     * bottom-sheet presentation (where the in-layout buttons are {@link View#GONE} and the Adaptive
     * UI primary/secondary {@link Button} carries the same localized label inside the same window
     * root as {@code R.id.local_parent_approval_layout}).
     */
    private static Matcher<View> isApprovalActionButton(@IdRes int inLayoutButtonId) {
        return new TypeSafeMatcher<View>() {
            @Override
            public void describeTo(Description description) {
                description.appendText(
                        "displayed approval action button for resource id " + inLayoutButtonId);
            }

            @Override
            protected boolean matchesSafely(View view) {
                if (!(view instanceof Button) || !view.isShown()) {
                    return false;
                }
                if (view.getId() == inLayoutButtonId) {
                    return true;
                }
                View root = view.getRootView();
                if (root == null) {
                    return false;
                }
                @Nullable View approvalLayout =
                        root.findViewById(R.id.local_parent_approval_layout);
                if (approvalLayout == null) {
                    return false;
                }
                @Nullable TextView inLayoutButton = approvalLayout.findViewById(inLayoutButtonId);
                if (inLayoutButton == null || inLayoutButton.getVisibility() == View.VISIBLE) {
                    return false;
                }
                return TextUtils.equals(((Button) view).getText(), inLayoutButton.getText());
            }
        };
    }
}
