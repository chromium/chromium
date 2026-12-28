// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.touch_to_fill.payments;

import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.BACK_PRESS_HANDLER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.CURRENT_SCREEN;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.DISMISS_HANDLER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.FOCUSED_VIEW_ID_FOR_ACCESSIBILITY;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.ALL_LOYALTY_CARDS;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.BNPL;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.BNPL_ISSUER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.BNPL_SELECTION_PROGRESS_HEADER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.BNPL_SELECTION_PROGRESS_TERMS;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.BNPL_TOS_TEXT;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.CREDIT_CARD;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.ERROR_DESCRIPTION;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.FILL_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.FOOTER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.HEADER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.IBAN;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.LOYALTY_CARD;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.PROGRESS_ICON;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.TERMS_LABEL;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.TEXT_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.TOS_FOOTER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.TOS_HEADER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ItemType.WALLET_SETTINGS_BUTTON;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.SHEET_ITEMS;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.ScreenId.HOME_SCREEN;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.TAB_SELECTION_HANDLER;
import static org.chromium.chrome.browser.touch_to_fill.payments.TouchToFillPaymentMethodProperties.VISIBLE;

import android.content.Context;

import androidx.annotation.VisibleForTesting;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.autofill.AutofillImageFetcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.touch_to_fill.R;
import org.chromium.chrome.browser.touch_to_fill.common.BottomSheetFocusHelper;
import org.chromium.chrome.browser.touch_to_fill.common.TouchToFillCommonViewBinder;
import org.chromium.chrome.browser.touch_to_fill.common.TouchToFillCommonViewBinder.TouchFilteredViewBuilder;
import org.chromium.components.autofill.AutofillSuggestion;
import org.chromium.components.autofill.LoyaltyCard;
import org.chromium.components.autofill.payments.BnplIssuerContext;
import org.chromium.components.autofill.payments.BnplIssuerTosDetail;
import org.chromium.components.autofill.payments.Iban;
import org.chromium.components.autofill.payments.TouchToFillDisplayOptions;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.ui.modelutil.LayoutViewBuilder;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;
import org.chromium.ui.modelutil.SimpleRecyclerViewAdapter;

import java.util.List;

/**
 * Implements the TouchToFillPaymentMethodComponent. It uses a bottom sheet to let the user select a
 * credit card to be filled into the focused form.
 */
@NullMarked
public class TouchToFillPaymentMethodCoordinator implements TouchToFillPaymentMethodComponent {
    private final TouchToFillPaymentMethodMediator mMediator;
    private final PropertyModel mTouchToFillPaymentMethodModel;
    private final TouchToFillPaymentMethodView mView;

    /**
     * Constructs a new {@link TouchToFillPaymentMethodCoordinator}.
     *
     * @param context The {@link Context} for accessing string resources and creating the view.
     * @param profile The user's browser profile.
     * @param imageFetcher The image fetcher used to display the icons in the bottom sheet.
     * @param sheetController The {@link BottomSheetController} used to display and manage the
     *     bottom sheet.
     * @param delegate The {@link Delegate} handling the interaction callbacks from the view.
     * @param bottomSheetFocusHelper The {@link BottomSheetFocusHelper} used to manage and restore
     *     accessibility focus for the bottom sheet.
     */
    public TouchToFillPaymentMethodCoordinator(
            Context context,
            Profile profile,
            AutofillImageFetcher imageFetcher,
            BottomSheetController sheetController,
            Delegate delegate,
            BottomSheetFocusHelper bottomSheetFocusHelper) {
        mTouchToFillPaymentMethodModel = createModel();
        mMediator =
                new TouchToFillPaymentMethodMediator(
                        context,
                        profile,
                        imageFetcher,
                        delegate,
                        mTouchToFillPaymentMethodModel,
                        bottomSheetFocusHelper);
        mView = new TouchToFillPaymentMethodView(context, sheetController);
        setUpModelChangeProcessors(mTouchToFillPaymentMethodModel, mView);
    }

    @Override
    public void showPaymentMethods(
            List<AutofillSuggestion> suggestions,
            TouchToFillDisplayOptions touchToFillDisplayOptions) {
        mMediator.showPaymentMethods(suggestions, touchToFillDisplayOptions);
    }

    @Override
    public void showIbans(List<Iban> ibans) {
        mMediator.showIbans(ibans);
    }

    @Override
    public void showAffiliatedLoyaltyCards(
            List<LoyaltyCard> affiliatedLoyaltyCards,
            List<LoyaltyCard> allLoyaltyCards,
            boolean firstTimeUsage) {
        mMediator.showAffiliatedLoyaltyCards(
                affiliatedLoyaltyCards, allLoyaltyCards, firstTimeUsage);
    }

    @Override
    public void showAllLoyaltyCards(List<LoyaltyCard> allLoyaltyCards) {
        mMediator.showAllLoyaltyCards(allLoyaltyCards);
    }

    @Override
    public void onPurchaseAmountExtracted(
            List<BnplIssuerContext> bnplIssuerContexts,
            @Nullable Long extractedAmount,
            boolean isAmountSupportedByAnyIssuer) {
        mMediator.onPurchaseAmountExtracted(
                bnplIssuerContexts, extractedAmount, isAmountSupportedByAnyIssuer);
    }

    @Override
    public void showProgressScreen() {
        mMediator.showProgressScreen();
    }

    @Override
    public void showBnplIssuers(List<BnplIssuerContext> bnplIssuerContexts) {
        mMediator.showBnplIssuers(bnplIssuerContexts);
    }

    @Override
    public void showErrorScreen(String title, String description) {
        mMediator.showErrorScreen(title, description);
    }

    @Override
    public void showBnplIssuerTos(BnplIssuerTosDetail bnplIssuerTosDetail) {
        mMediator.showBnplIssuerTos(bnplIssuerTosDetail);
    }

    @Override
    public void hideSheet() {
        mMediator.hideSheet();
    }

    @Override
    public void setVisible(boolean visible) {
        mMediator.setVisible(visible);
    }

    /**
     * Connects the given model with the given view using Model Change Processors.
     *
     * @param model A {@link PropertyModel} built with {@link TouchToFillPaymentMethodProperties}.
     * @param view A {@link TouchToFillPaymentMethodView}.
     */
    @VisibleForTesting
    static void setUpModelChangeProcessors(PropertyModel model, TouchToFillPaymentMethodView view) {
        PropertyModelChangeProcessor.create(
                model, view, TouchToFillPaymentMethodViewBinder::bindTouchToFillPaymentMethodView);
    }

    static void setUpSheetItems(PropertyModel model, TouchToFillPaymentMethodView view) {
        SimpleRecyclerViewAdapter adapter = new SimpleRecyclerViewAdapter(model.get(SHEET_ITEMS));
        adapter.registerType(
                CREDIT_CARD,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_credit_card_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindCardItemView);
        adapter.registerType(
                IBAN,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_iban_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindIbanItemView);
        adapter.registerType(
                LOYALTY_CARD,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_loyalty_card_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindLoyaltyCardItemView);
        adapter.registerType(
                ALL_LOYALTY_CARDS,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_all_loyalty_cards_item),
                TouchToFillPaymentMethodViewBinder::bindAllLoyaltyCardsItemView);
        adapter.registerType(
                HEADER,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_header_item),
                TouchToFillCommonViewBinder::bindHeaderView);
        adapter.registerType(
                FILL_BUTTON,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_fill_button),
                TouchToFillCommonViewBinder::bindButtonView);
        adapter.registerType(
                WALLET_SETTINGS_BUTTON,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_wallet_settings_button),
                TouchToFillCommonViewBinder::bindButtonView);
        adapter.registerType(
                FOOTER,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_payment_method_footer_item),
                TouchToFillPaymentMethodViewBinder::bindFooterView);
        adapter.registerType(
                TERMS_LABEL,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_terms_label_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindTermsLabelView);
        adapter.registerType(
                BNPL,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_bnpl_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindBnplItemView);
        adapter.registerType(
                PROGRESS_ICON,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_progress_icon_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindProgressIconView);
        adapter.registerType(
                BNPL_SELECTION_PROGRESS_HEADER,
                new LayoutViewBuilder<>(
                        R.layout.touch_to_fill_bnpl_selection_and_progress_screen_header_item),
                TouchToFillPaymentMethodViewBinder::bindBnplSelectionProgressHeaderView);
        adapter.registerType(
                BNPL_ISSUER,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_bnpl_issuer_selection_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindBnplIssuerItemView);
        adapter.registerType(
                ERROR_DESCRIPTION,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_error_description_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindErrorDescriptionView);
        adapter.registerType(
                BNPL_TOS_TEXT,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_bnpl_tos_sheet_item),
                TouchToFillPaymentMethodViewBinder::bindBnplIssuerTosItemView);
        adapter.registerType(
                BNPL_SELECTION_PROGRESS_TERMS,
                new LayoutViewBuilder<>(
                        R.layout.touch_to_fill_bnpl_selection_and_progress_screen_terms_item),
                TouchToFillPaymentMethodViewBinder::bindBnplSelectionProgressTermsView);
        adapter.registerType(
                TOS_FOOTER,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_legal_message_item),
                TouchToFillPaymentMethodViewBinder::bindLegalMessageItemView);
        adapter.registerType(
                TEXT_BUTTON,
                new TouchFilteredViewBuilder<>(R.layout.touch_to_fill_text_button),
                TouchToFillCommonViewBinder::bindButtonView);
        adapter.registerType(
                TOS_HEADER,
                new LayoutViewBuilder<>(R.layout.touch_to_fill_bnpl_tos_header_item),
                TouchToFillPaymentMethodViewBinder::bindBnplTosHeaderView);
        view.setSheetItemListAdapter(adapter);
    }

    PropertyModel createModel() {
        return new PropertyModel.Builder(TouchToFillPaymentMethodProperties.ALL_KEYS)
                .with(VISIBLE, false)
                .with(CURRENT_SCREEN, HOME_SCREEN)
                .with(FOCUSED_VIEW_ID_FOR_ACCESSIBILITY, 0)
                .with(SHEET_ITEMS, new ModelList())
                .with(BACK_PRESS_HANDLER, () -> mMediator.onBackButtonPressed())
                .with(DISMISS_HANDLER, (reason) -> mMediator.onDismissed(reason))
                .with(TAB_SELECTION_HANDLER, (tab) -> mMediator.onTabSelected(tab))
                .build();
    }

    PropertyModel getModelForTesting() {
        return mTouchToFillPaymentMethodModel;
    }

    TouchToFillPaymentMethodMediator getMediatorForTesting() {
        return mMediator;
    }

    TouchToFillPaymentMethodView getViewForTesting() {
        return mView;
    }
}
