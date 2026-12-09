// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill.autofill_ai;

import android.content.Context;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.autofill.AutofillAiVerificationDecision;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.List;

/**
 * Coordinator for the Autofill AI attribution verification bottom sheet.
 *
 * <p>Assembles the MVC component by wiring {@link AutofillAiAttributionVerificationSheetMediator}
 * to {@link AutofillAiAttributionVerificationSheetView} through {@link
 * PropertyModelChangeProcessor}, and exposes the entry point to display the sheet over the active
 * attribution source tab.
 */
@NullMarked
public class AutofillAiAttributionVerificationSheetCoordinator {
    /**
     * Delegate notified of user or lifecycle events from the verification bottom sheet. At most one
     * callback is invoked per show session.
     */
    public interface Delegate {
        /**
         * Invoked when the user selects an explicit action button on the sheet, or with {@link
         * AutofillAiVerificationDecision#DISMISS} when the bottom sheet fails to show or is
         * permanently dismissed without an explicit button tap (including when dropped from the
         * bottom sheet queue before becoming active).
         */
        void onDecision(@AutofillAiVerificationDecision int decision);
    }

    private final AutofillAiAttributionVerificationSheetView mView;
    private final AutofillAiAttributionVerificationSheetMediator mMediator;
    private final PropertyModelChangeProcessor<
                    PropertyModel, AutofillAiAttributionVerificationSheetView, PropertyKey>
            mChangeProcessor;

    /**
     * Constructs the coordinator and binds the underlying MVC model and view.
     *
     * @param context The {@link Context} used to inflate the bottom sheet layout and resolve
     *     resources.
     * @param bottomSheetController The {@link BottomSheetController} used to show and hide the
     *     sheet.
     * @param delegate The {@link Delegate} notified of user or lifecycle events from the sheet.
     */
    public AutofillAiAttributionVerificationSheetCoordinator(
            Context context, BottomSheetController bottomSheetController, Delegate delegate) {
        mView = new AutofillAiAttributionVerificationSheetView(context);
        mMediator =
                new AutofillAiAttributionVerificationSheetMediator(
                        bottomSheetController, mView, delegate);
        mChangeProcessor =
                PropertyModelChangeProcessor.create(
                        mMediator.getModel(),
                        mView,
                        AutofillAiAttributionVerificationSheetViewBinder::bind);
    }

    /**
     * Requests showing and expanding the attribution verification bottom sheet with the given
     * {@code title}, {@code subtitle}, and entity {@code attributes}. If {@link
     * BottomSheetController} rejects the request, {@link Delegate#onDecision(int)} is invoked
     * immediately with {@link AutofillAiVerificationDecision#DISMISS}.
     *
     * @param title The localized sheet header title.
     * @param subtitle The localized sheet header subtitle.
     * @param attributes The entity attribute label/value pairs to display in the sheet.
     */
    public void requestShowContent(
            String title, String subtitle, List<EntityAttributeUpdateDetails> attributes) {
        mMediator.requestShowContent(title, subtitle, attributes);
    }

    /**
     * Hides and tears down the attribution verification bottom sheet without invoking any {@link
     * Delegate} callbacks.
     */
    public void destroy() {
        mMediator.destroy();
        mChangeProcessor.destroy();
    }

    PropertyModel getPropertyModelForTesting() {
        return mMediator.getModel();
    }

    AutofillAiAttributionVerificationSheetView getViewForTesting() {
        return mView;
    }
}
