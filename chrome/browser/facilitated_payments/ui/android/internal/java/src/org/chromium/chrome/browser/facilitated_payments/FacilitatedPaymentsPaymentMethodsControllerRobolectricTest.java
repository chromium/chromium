// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.facilitated_payments;

import static androidx.test.espresso.matcher.ViewMatchers.assertThat;

import static org.hamcrest.Matchers.contains;
import static org.hamcrest.Matchers.containsInAnyOrder;
import static org.hamcrest.Matchers.hasSize;
import static org.hamcrest.Matchers.is;
import static org.hamcrest.Matchers.not;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.inOrder;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.AdditionalInfoProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.BankAccountProperties.BANK_NAME;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.BankAccountProperties.ON_BANK_ACCOUNT_CLICK_ACTION;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ErrorScreenProperties.PRIMARY_BUTTON_CALLBACK;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.EwalletProperties.EWALLET_NAME;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.EwalletProperties.ON_EWALLET_CLICK_ACTION;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.FopSelectorProperties.SCREEN_ITEMS;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.HeaderProperties.DESCRIPTION_ID;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.HeaderProperties.PRODUCT_ICON_DRAWABLE_ID;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.HeaderProperties.SECURITY_CHECK_DRAWABLE_ID;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.HeaderProperties.TITLE;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.HeaderProperties.USE_GPAY_HEADER;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.ADDITIONAL_INFO;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.BANK_ACCOUNT;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.CONTINUE_BUTTON;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.EWALLET;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.FOOTER;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.HEADER;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ItemType.PAYMENT_APP;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PaymentAppProperties.ON_PAYMENT_APP_CLICK_ACTION;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PaymentAppProperties.PAYMENT_APP_NAME;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PixAccountLinkingPromptProperties.ACCEPT_BUTTON_CALLBACK;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PixAccountLinkingPromptProperties.ACCOUNT_EMAIL;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PixAccountLinkingPromptProperties.DECLINE_BUTTON_CALLBACK;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PixAccountLinkingPromptProperties.DECLINE_BUTTON_TEXT_ID;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PixAccountLinkingPromptProperties.SETTINGS_LINK_CALLBACK;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.PixAccountLinkingPromptProperties.VIDEO_LINK_CALLBACK;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ProgressScreenProperties.MESSAGE_TEXT;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.ProgressScreenProperties.SHOW_GPAY_ICON;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SCREEN;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SCREEN_VIEW_MODEL;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SURVIVES_NAVIGATION;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.ACCOUNT_LINKING_SUCCESS_SCREEN;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.ERROR_SCREEN;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.EWALLET_ACCOUNT_LINKING_PROMPT;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.FOP_SELECTOR;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.PIX_ACCOUNT_LINKING_PROMPT;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.PROGRESS_SCREEN;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.SequenceScreen.UNINITIALIZED;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.UI_EVENT_LISTENER;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.VISIBLE_STATE;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.VisibleState.HIDDEN;
import static org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.VisibleState.SHOWN;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.view.ContextThemeWrapper;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.test.core.app.ApplicationProvider;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.InOrder;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.Shadows;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillImageFetcher;
import org.chromium.chrome.browser.autofill.AutofillImageFetcherFactory;
import org.chromium.chrome.browser.autofill.payments.GPayBottomSheetHeaderView;
import org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.AccountLinkingSuccessScreenProperties;
import org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.EwalletAccountLinkingPromptProperties;
import org.chromium.chrome.browser.facilitated_payments.FacilitatedPaymentsPaymentMethodsProperties.FooterProperties;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.settings.SettingsNavigationFactory;
import org.chromium.chrome.browser.signin.services.IdentityServicesProvider;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.components.autofill.AutofillFeatures;
import org.chromium.components.autofill.payments.AccountType;
import org.chromium.components.autofill.payments.BankAccount;
import org.chromium.components.autofill.payments.Ewallet;
import org.chromium.components.autofill.payments.PaymentInstrument;
import org.chromium.components.autofill.payments.PaymentRail;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.browser_ui.settings.SettingsNavigation;
import org.chromium.components.facilitated_payments.core.metrics.AccountLinkingPromptUserAction;
import org.chromium.components.facilitated_payments.core.metrics.FacilitatedPaymentsType;
import org.chromium.components.facilitated_payments.core.ui_utils.FopSelectorAction;
import org.chromium.components.facilitated_payments.core.ui_utils.PaymentLinkFopSelectorAction;
import org.chromium.components.facilitated_payments.core.ui_utils.UiEvent;
import org.chromium.components.payments.ui.InputProtector;
import org.chromium.components.payments.ui.test_support.FakeClock;
import org.chromium.components.signin.identitymanager.IdentityManager;
import org.chromium.components.signin.test.util.TestAccounts;
import org.chromium.ui.modelutil.MVCListAdapter.ModelList;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.Arrays;
import java.util.List;
import java.util.stream.Collectors;
import java.util.stream.StreamSupport;

/**
 * Tests for {@link FacilitatedPaymentsPaymentMethodsCoordinator} and {@link
 * FacilitatedPaymentsPaymentMethodsMediator}
 */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS)
public class FacilitatedPaymentsPaymentMethodsControllerRobolectricTest {
    private static final BankAccount BANK_ACCOUNT_1 =
            new BankAccount.Builder()
                    .setPaymentInstrument(
                            new PaymentInstrument.Builder()
                                    .setInstrumentId(100)
                                    .setNickname("nickname1")
                                    .setSupportedPaymentRails(new int[] {PaymentRail.PIX})
                                    .build())
                    .setBankName("bankName1")
                    .setAccountNumberSuffix("1111")
                    .setAccountType(AccountType.CHECKING)
                    .build();
    private static final BankAccount BANK_ACCOUNT_2 =
            new BankAccount.Builder()
                    .setPaymentInstrument(
                            new PaymentInstrument.Builder()
                                    .setInstrumentId(200)
                                    .setNickname("nickname2")
                                    .setSupportedPaymentRails(new int[] {PaymentRail.PIX})
                                    .build())
                    .setBankName("bankName2")
                    .setAccountNumberSuffix("2222")
                    .setAccountType(AccountType.SAVINGS)
                    .build();
    private static final Ewallet EWALLET_1 =
            new Ewallet.Builder()
                    .setEwalletName("eWalletName1")
                    .setAccountDisplayName("account display name 1")
                    .setPaymentInstrument(
                            new PaymentInstrument.Builder()
                                    .setInstrumentId(100)
                                    .setNickname("nickname 3")
                                    .setSupportedPaymentRails(new int[] {2})
                                    .setIsFidoEnrolled(true)
                                    .build())
                    .build();
    private static final Ewallet EWALLET_2 =
            new Ewallet.Builder()
                    .setEwalletName("eWalletName2")
                    .setAccountDisplayName("account display name 2")
                    .setPaymentInstrument(
                            new PaymentInstrument.Builder()
                                    .setInstrumentId(101)
                                    .setNickname("nickname 4")
                                    .setSupportedPaymentRails(new int[] {2})
                                    .setIsFidoEnrolled(true)
                                    .build())
                    .build();
    private static final Ewallet EWALLET_3 =
            new Ewallet.Builder()
                    .setEwalletName("eWalletName2")
                    .setAccountDisplayName("account display name 3")
                    .setPaymentInstrument(
                            new PaymentInstrument.Builder()
                                    .setInstrumentId(123)
                                    .setNickname("nickname 5")
                                    .setSupportedPaymentRails(new int[] {2})
                                    .setIsFidoEnrolled(false)
                                    .build())
                    .build();
    private static final Ewallet EWALLET_4 =
            new Ewallet.Builder()
                    .setEwalletName("eWalletName3")
                    .setAccountDisplayName("account display name 4")
                    .setPaymentInstrument(
                            new PaymentInstrument.Builder()
                                    .setInstrumentId(312)
                                    .setNickname("nickname 6")
                                    .setSupportedPaymentRails(new int[] {2})
                                    .setIsFidoEnrolled(false)
                                    .build())
                    .build();
    private static final String PAYMENT_APP_1_PACKAGE_NAME = "com.bank.app";
    private static final String PAYMENT_APP_1_ACTIVITY_NAME = "PaymentActivity";
    private static final ResolveInfo PAYMENT_APP_1 =
            createPaymentApp(PAYMENT_APP_1_PACKAGE_NAME, PAYMENT_APP_1_ACTIVITY_NAME);
    private static final String PAYMENT_APP_2_PACKAGE_NAME = "com.anotherbank.app";
    private static final String PAYMENT_APP_2_ACTIVITY_NAME = "AnotherPaymentActivity";
    private static final ResolveInfo PAYMENT_APP_2 =
            createPaymentApp(PAYMENT_APP_2_PACKAGE_NAME, PAYMENT_APP_2_ACTIVITY_NAME);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.LENIENT);

    @Mock private BottomSheetController mBottomSheetController;
    @Mock private FacilitatedPaymentsPaymentMethodsComponent.Delegate mDelegateMock;
    @Mock private AutofillImageFetcher mAutofillImageFetcher;
    @Mock private Profile mProfile;
    @Mock private SettingsNavigation mSettingsNavigation;
    @Mock private SnackbarManager mSnackbarManager;
    @Mock private IdentityManager mIdentityManagerMock;

    private final Context mContext;
    private final FacilitatedPaymentsPaymentMethodsCoordinator mCoordinator;
    private final FakeClock mClock = new FakeClock();
    private PropertyModel mFacilitatedPaymentsPaymentMethodsModel;

    public FacilitatedPaymentsPaymentMethodsControllerRobolectricTest() {
        mContext = Robolectric.buildActivity(Activity.class).get();
        mCoordinator = new FacilitatedPaymentsPaymentMethodsCoordinator();
    }

    @Before
    public void setUp() {
        Mockito.when(
                        mBottomSheetController.requestShowContentWithResult(
                                any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.SHOWN);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        AutofillImageFetcherFactory.setInstanceForTesting(mAutofillImageFetcher);
        IdentityServicesProvider.setIdentityManagerForTesting(mIdentityManagerMock);
        mCoordinator.initialize(
                mContext,
                mBottomSheetController,
                /* windowAndroid= */ null,
                mDelegateMock,
                mProfile);
        mCoordinator.getMediatorForTesting().setSnackbarManagerForTesting(mSnackbarManager);
        mFacilitatedPaymentsPaymentMethodsModel = mCoordinator.getModelForTesting();
        mCoordinator
                .getMediatorForTesting()
                .setInputProtectorForTesting(new InputProtector(mClock));
        SettingsNavigationFactory.setInstanceForTesting(mSettingsNavigation);
    }

    @Test
    public void testCreatesValidDefaultPropertyModel() {
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(HIDDEN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(UNINITIALIZED));
        assertNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(UI_EVENT_LISTENER));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testCreatesModelForFopSelectorScreen_BankAccountFopSelector() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        // Verify that the bottom sheet model is updated to show the FOP selector.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(FOP_SELECTOR));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify the FOP selector screen model contains the required properties.
        assertTrue(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .containsKey(SCREEN_ITEMS));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testCreatesModelForFopSelectorScreen_EwalletFopSelector() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        // Verify that the bottom sheet model is updated to show the FOP selector.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(FOP_SELECTOR));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify the FOP selector screen model contains the required properties.
        assertTrue(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .containsKey(SCREEN_ITEMS));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testCreatesModelForFopSelectorScreen_PaymentAppFopSelector() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of(PAYMENT_APP_1));

        // Verify that the bottom sheet model is updated to show the FOP selector.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(FOP_SELECTOR));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify the FOP selector screen model contains the required properties.
        assertTrue(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .containsKey(SCREEN_ITEMS));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testBankAccountsShown() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1, BANK_ACCOUNT_2));

        // Verify the screen contents set in the model when 2 bank accounts exist.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertThat(itemList.size(), is(5));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(BANK_ACCOUNT, itemList.get(1).type);
        assertEquals(BANK_ACCOUNT, itemList.get(2).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(3).type);
        assertEquals(FOOTER, itemList.get(4).type);
    }

    @Test
    public void testEwalletsShown() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1, EWALLET_2), List.of());

        // Verify the screen contents set in the model when 2 eWallets exist.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertThat(itemList.size(), is(5));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(EWALLET, itemList.get(1).type);
        assertEquals(EWALLET, itemList.get(2).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(3).type);
        assertEquals(FOOTER, itemList.get(4).type);
    }

    @Test
    public void testEwalletAndPaymentAppsShown() {
        mCoordinator.showSheetForPaymentLink(
                List.of(EWALLET_1), List.of(PAYMENT_APP_1, PAYMENT_APP_2));

        // Verify the screen contents set in the model when 2 payment apps exist.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertThat(itemList.size(), is(6));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(EWALLET, itemList.get(1).type);
        assertEquals(PAYMENT_APP, itemList.get(2).type);
        assertEquals(PAYMENT_APP, itemList.get(3).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(4).type);
        assertEquals(FOOTER, itemList.get(5).type);
    }

    @Test
    public void testSingleBankAccountShown() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        // Verify the screen contents set in the model when only 1 bank account exists.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertThat(itemList.size(), is(5));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(BANK_ACCOUNT, itemList.get(1).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(2).type);
        assertEquals(CONTINUE_BUTTON, itemList.get(3).type);
        assertEquals(FOOTER, itemList.get(4).type);
    }

    @Test
    public void testSingleEwalletShown() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        // Verify the screen contents set in the model when only 1 eWallet account exists.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertThat(itemList.size(), is(5));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(EWALLET, itemList.get(1).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(2).type);
        assertEquals(CONTINUE_BUTTON, itemList.get(3).type);
        assertEquals(FOOTER, itemList.get(4).type);
    }

    @Test
    public void testSinglePaymentAppShown() {
        mCoordinator.showSheetForPaymentLink(List.of(), List.of(PAYMENT_APP_1));

        // Verify the screen contents set in the model when only 1 payment app exists.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertThat(itemList.size(), is(5));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(PAYMENT_APP, itemList.get(1).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(2).type);
        assertEquals(CONTINUE_BUTTON, itemList.get(3).type);
        assertEquals(FOOTER, itemList.get(4).type);
    }

    @Test
    public void testMultiplePaymentAppsShown() {
        mCoordinator.showSheetForPaymentLink(List.of(), List.of(PAYMENT_APP_1, PAYMENT_APP_2));
        // Verify the screen contents set in the model when only 1 payment app account exists.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);

        assertThat(itemList.size(), is(5));
        assertEquals(HEADER, itemList.get(0).type);
        assertEquals(PAYMENT_APP, itemList.get(1).type);
        assertEquals(PAYMENT_APP, itemList.get(2).type);
        assertEquals(ADDITIONAL_INFO, itemList.get(3).type);
        assertEquals(FOOTER, itemList.get(4).type);
    }

    @Test
    public void testSingleFidoUnenrolledEwalletFirstTimeHeaderUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_3), List.of());

        // Verify the header model contains security check UI elements when only 1 eWallet account
        // exists and it is not Fido enrolled.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertTrue(header.get(USE_GPAY_HEADER));
        assertThat(header.get(SECURITY_CHECK_DRAWABLE_ID), is(not(0)));
        assertThat(header.get(DESCRIPTION_ID), is(not(0)));
    }

    @Test
    public void testMultipleEwalletsFirstTimeHeaderNotUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_3, EWALLET_4), List.of());

        // Verify the header model doesn't contain security check UI elements when multiple eWallet
        // accounts exist.
        // Note: It does not matter if the accounts are Fido enrolled.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertThat(header.get(SECURITY_CHECK_DRAWABLE_ID), is(0));
        assertThat(header.get(DESCRIPTION_ID), is(0));
    }

    @Test
    public void testSingleFidoEnrolledEwalletFirstTimeHeaderNotUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        // Verify the header model doesn't contain security check UI elements when only 1 eWallet
        // account exists and it is not Fido enrolled.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertThat(header.get(SECURITY_CHECK_DRAWABLE_ID), is(0));
        assertThat(header.get(DESCRIPTION_ID), is(0));
    }

    @Test
    public void testEwalletGenericHeaderTitleUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1, EWALLET_3), List.of());

        // Verify the header model uses the generic title when multiple providers are displayed.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertThat(header.get(TITLE), is("Pay without switching apps"));
    }

    @Test
    public void testEwalletSpecificHeaderTitleUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_2, EWALLET_3), List.of());

        // Verify the header model uses the provider specific title when all eWallets use the same
        // provider.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertThat(header.get(TITLE), is("Pay with eWalletName2 without switching apps"));
    }

    @Test
    public void testEwalletAndPaymentAppSpecificHeaderTitleUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_2), List.of(PAYMENT_APP_1));

        // Verify the header model uses the provider specific title when all eWallets use the same
        // provider.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertThat(header.get(TITLE), is("Pay instantly without QR upload"));
    }

    @Test
    public void testPaymentAppSpecificHeaderTitleUsed() {
        mCoordinator.showSheetForPaymentLink(List.of(), List.of(PAYMENT_APP_1));

        // Verify the header model uses the provider specific title when all eWallets use the same
        // provider.
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertThat(header.get(TITLE), is("Pay instantly without QR upload"));
    }

    @Test
    @DisableFeatures({AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS})
    public void testShowSheetForPaymentLinkWithGPayLogo() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertTrue(header.get(USE_GPAY_HEADER));
        assertThat(header.get(PRODUCT_ICON_DRAWABLE_ID), is(R.drawable.google_pay));
    }

    @Test
    @EnableFeatures({AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS})
    public void testShowSheetForPaymentLinkWithGradientGPayLogo() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        PropertyModel header = itemList.get(0).model;

        assertTrue(header.get(USE_GPAY_HEADER));
        assertThat(header.get(PRODUCT_ICON_DRAWABLE_ID), is(R.drawable.googlepay_with_gradient));
    }

    @Test
    public void testBottomSheetContentHasHandlebarBottomSpacing() {
        FacilitatedPaymentsPaymentMethodsView view =
                new FacilitatedPaymentsPaymentMethodsView(mContext, mBottomSheetController);

        assertTrue(view.showHandlebar());
        assertEquals(
                mContext.getResources()
                        .getDimensionPixelSize(
                                org.chromium.chrome.browser.facilitated_payments.R.dimen
                                        .ttf_drag_handlebar_margin),
                view.getContentView().getPaddingTop());
    }

    @Test
    @DisableFeatures({AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS})
    public void testHeaderViewBinderBindsGPayHeaderForReturningEwallet() {
        Context themedContext = new ContextThemeWrapper(mContext, R.style.Theme_BrowserUI_DayNight);
        FrameLayout parent = new FrameLayout(themedContext);

        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());
        PropertyModel returningHeaderModel =
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(SCREEN_ITEMS)
                        .get(0)
                        .model;
        View headerView = HeaderViewBinder.createHeaderItemView(parent);
        PropertyModelChangeProcessor.create(
                returningHeaderModel, headerView, HeaderViewBinder::bindHeaderView);

        GPayBottomSheetHeaderView gpayHeader =
                headerView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id.gpay_header);
        ImageView gpayLogo =
                gpayHeader.findViewById(org.chromium.chrome.browser.autofill.R.id.gpay_header_logo);
        TextView gpayTitle =
                gpayHeader.findViewById(
                        org.chromium.chrome.browser.autofill.R.id.gpay_header_title);
        assertEquals(View.VISIBLE, gpayHeader.getVisibility());
        assertEquals(
                R.drawable.google_pay,
                Shadows.shadowOf(gpayLogo.getDrawable()).getCreatedFromResId());
        assertEquals(
                mContext.getString(R.string.facilitated_payments_google_pay),
                gpayLogo.getContentDescription().toString());
        assertEquals(View.VISIBLE, gpayTitle.getVisibility());
        assertEquals(
                View.GONE,
                headerView
                        .findViewById(
                                org.chromium.chrome.browser.facilitated_payments.R.id.sheet_title)
                        .getVisibility());
        assertEquals(
                View.GONE,
                headerView
                        .findViewById(
                                org.chromium.chrome.browser.facilitated_payments.R.id.branding_icon)
                        .getVisibility());
        assertEquals(0, ((ViewGroup.MarginLayoutParams) headerView.getLayoutParams()).bottomMargin);
    }

    @Test
    @DisableFeatures({AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS})
    public void testHeaderViewBinderBindsGPayHeaderForFirstTimeSingleEwallet() {
        Context themedContext = new ContextThemeWrapper(mContext, R.style.Theme_BrowserUI_DayNight);
        FrameLayout parent = new FrameLayout(themedContext);

        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_3), List.of());
        PropertyModel firstTimeHeaderModel =
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(SCREEN_ITEMS)
                        .get(0)
                        .model;
        View firstTimeView = HeaderViewBinder.createHeaderItemView(parent);
        PropertyModelChangeProcessor.create(
                firstTimeHeaderModel, firstTimeView, HeaderViewBinder::bindHeaderView);

        GPayBottomSheetHeaderView firstTimeGPayHeader =
                firstTimeView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id.gpay_header);
        ImageView firstTimeGPayLogo =
                firstTimeGPayHeader.findViewById(
                        org.chromium.chrome.browser.autofill.R.id.gpay_header_logo);
        assertEquals(View.VISIBLE, firstTimeGPayHeader.getVisibility());
        assertEquals(
                R.drawable.google_pay,
                Shadows.shadowOf(firstTimeGPayLogo.getDrawable()).getCreatedFromResId());
        assertEquals(
                mContext.getString(R.string.facilitated_payments_google_pay),
                firstTimeGPayLogo.getContentDescription().toString());
        assertEquals(
                View.GONE,
                firstTimeGPayHeader
                        .findViewById(org.chromium.chrome.browser.autofill.R.id.gpay_header_title)
                        .getVisibility());
        assertEquals(
                View.VISIBLE,
                firstTimeView
                        .findViewById(
                                org.chromium.chrome.browser.facilitated_payments.R.id.sheet_title)
                        .getVisibility());
        assertEquals(
                themedContext
                        .getResources()
                        .getDimensionPixelSize(
                                org.chromium.chrome.browser.facilitated_payments.R.dimen
                                        .facilitated_payments_header_bottom_margin),
                ((ViewGroup.MarginLayoutParams) firstTimeView.getLayoutParams()).bottomMargin);
    }

    @Test
    @DisableFeatures({AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS})
    public void testProgressScreenBindsGPayHeaderOnlyWhenShown() {
        Context themedContext = new ContextThemeWrapper(mContext, R.style.Theme_BrowserUI_DayNight);
        FrameLayout container = new FrameLayout(themedContext);
        FacilitatedPaymentsProgressScreen progressScreen = new FacilitatedPaymentsProgressScreen();
        progressScreen.setupView(container);
        PropertyModel model = progressScreen.getModel();

        GPayBottomSheetHeaderView gpayIcon =
                progressScreen
                        .getView()
                        .findViewById(
                                org.chromium.chrome.browser.facilitated_payments.R.id.gpay_icon);
        ImageView gpayLogo =
                gpayIcon.findViewById(org.chromium.chrome.browser.autofill.R.id.gpay_header_logo);

        model.set(SHOW_GPAY_ICON, false);
        assertEquals(View.GONE, gpayIcon.getVisibility());
        assertNull(gpayLogo.getDrawable());

        model.set(SHOW_GPAY_ICON, true);
        assertEquals(View.VISIBLE, gpayIcon.getVisibility());
        assertEquals(
                R.drawable.google_pay,
                Shadows.shadowOf(gpayLogo.getDrawable()).getCreatedFromResId());
        assertEquals(
                mContext.getString(R.string.facilitated_payments_google_pay),
                gpayLogo.getContentDescription().toString());
    }

    @Test
    public void testUiEventsAreForwardedToDelegate() {
        for (int uiEvent :
                Arrays.asList(
                        UiEvent.NEW_SCREEN_SHOWN,
                        UiEvent.SCREEN_COULD_NOT_BE_SHOWN,
                        UiEvent.SCREEN_CLOSED_NOT_BY_USER,
                        UiEvent.SCREEN_CLOSED_BY_USER)) {
            mFacilitatedPaymentsPaymentMethodsModel.get(UI_EVENT_LISTENER).onResult(uiEvent);

            verify(mDelegateMock).onUiEvent(uiEvent);
        }
    }

    @Test
    public void testShowFopSelector_SuccessfullyShown_UiEventRelayed() {
        clearInvocations(mBottomSheetController);

        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        verify(mBottomSheetController).addObserver(any(BottomSheetObserver.class));
        verify(mBottomSheetController)
                .requestShowContentWithResult(any(BottomSheetContent.class), eq(true));
        verify(mBottomSheetController, never()).removeObserver(any());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegateMock).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
        verify(mDelegateMock, never()).onUiEvent(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
    }

    @Test
    public void testShowFopSelector_QueuedToShow_RetractsContentAndRelaysUiEvent() {
        clearInvocations(mBottomSheetController);
        Mockito.when(
                        mBottomSheetController.requestShowContentWithResult(
                                any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.QUEUED);

        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        ArgumentCaptor<BottomSheetContent> contentCaptor =
                ArgumentCaptor.forClass(BottomSheetContent.class);
        InOrder inOrder = inOrder(mBottomSheetController, mDelegateMock);
        inOrder.verify(mBottomSheetController).addObserver(observerCaptor.capture());
        inOrder.verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), eq(true));
        inOrder.verify(mBottomSheetController).removeObserver(observerCaptor.getValue());
        inOrder.verify(mBottomSheetController)
                .hideContent(contentCaptor.getValue(), /* animate= */ false);
        inOrder.verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
        verify(mDelegateMock, never()).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testShowFopSelector_FailedToShow_UiEventRelayed() {
        clearInvocations(mBottomSheetController);
        Mockito.when(
                        mBottomSheetController.requestShowContentWithResult(
                                any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        ArgumentCaptor<BottomSheetObserver> observerCaptor =
                ArgumentCaptor.forClass(BottomSheetObserver.class);
        InOrder inOrder = inOrder(mBottomSheetController, mDelegateMock);
        inOrder.verify(mBottomSheetController).addObserver(observerCaptor.capture());
        inOrder.verify(mBottomSheetController)
                .requestShowContentWithResult(any(BottomSheetContent.class), eq(true));
        inOrder.verify(mBottomSheetController).removeObserver(observerCaptor.getValue());
        inOrder.verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean());
        verify(mBottomSheetController, never()).hideContent(any(), anyBoolean(), anyInt());
        verify(mDelegateMock, never()).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testShowErrorScreen_SuccessfullyShown_UiEventRelayed() {
        mCoordinator.showErrorScreen();

        verify(mDelegateMock).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testShowErrorScreen_FailedToShow_UiEventRelayed() {
        Mockito.when(
                        mBottomSheetController.requestShowContentWithResult(
                                any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        mCoordinator.showErrorScreen();

        verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
    }

    @Test
    public void testPixShowFinancialAccountsManagementSettings() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1, BANK_ACCOUNT_2));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                        .PIX_FOP_SELECTOR_USER_ACTION_HISTOGRAM,
                                FopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the second to last item of the screen items list right now.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 2;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.FINANCIAL_ACCOUNTS);
    }

    @Test
    public void testEwalletAndA2AShowsFinancialAccountsManagementSettings() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of(PAYMENT_APP_1));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "FacilitatedPayments.EwalletAndA2A.FopSelector.UserAction",
                                PaymentLinkFopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the second to last item of the screen items list.
        int additionalInfoPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 2;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(additionalInfoPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(
                        mContext, SettingsNavigation.SettingsFragment.NON_CARD_PAYMENT_METHODS);
    }

    @Test
    public void testA2AOnlyShowsFinancialAccountsManagementSettings() {
        mCoordinator.showSheetForPaymentLink(List.of(), List.of(PAYMENT_APP_1));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "FacilitatedPayments.A2AOnly.FopSelector.UserAction",
                                PaymentLinkFopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the third to last item of the screen items list.
        int additionalInfoPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 3;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(additionalInfoPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(
                        mContext, SettingsNavigation.SettingsFragment.NON_CARD_PAYMENT_METHODS);
    }

    @Test
    public void testEwalletOnlyShowsFinancialAccountsManagementSettings() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "FacilitatedPayments.EwalletOnly.FopSelector.UserAction",
                                PaymentLinkFopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the third to last item of the screen items list.
        int additionalInfoPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 3;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(additionalInfoPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(
                        mContext, SettingsNavigation.SettingsFragment.NON_CARD_PAYMENT_METHODS);
    }

    @Test
    public void testSingleFidoUnenrolledEwalletShowNonCardPaymentMethodsSettings() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_3), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                                .EWALLET_FOP_SELECTOR_USER_ACTION_HISTOGRAM
                                        + "SingleUnboundEwallet",
                                FopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the third to last item of the screen items list right now.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 3;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(
                        mContext, SettingsNavigation.SettingsFragment.NON_CARD_PAYMENT_METHODS);
    }

    @Test
    public void testSingleFidoEnrolledEwalletShowNonCardPaymentMethodsSettings() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_2), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                                .EWALLET_FOP_SELECTOR_USER_ACTION_HISTOGRAM
                                        + "SingleBoundEwallet",
                                FopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the third to last item of the screen items list right now.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 3;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(
                        mContext, SettingsNavigation.SettingsFragment.NON_CARD_PAYMENT_METHODS);
    }

    @Test
    public void testMultipleEwalletsShowNonCardPaymentMethodsSettings() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_3, EWALLET_4), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                                .EWALLET_FOP_SELECTOR_USER_ACTION_HISTOGRAM
                                        + "MultipleEwallets",
                                FopSelectorAction.TURN_OFF_PAYMENT_PROMPT_LINK_CLICKED)
                        .build();

        // The additional info is the second to last item of the screen items list right now.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 2;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(
                        mContext, SettingsNavigation.SettingsFragment.NON_CARD_PAYMENT_METHODS);
    }

    @Test
    public void testShowsContinueButtonWhenOneBankAccount() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertEquals(1, getModelsOfType(itemList, CONTINUE_BUTTON).size());
    }

    @Test
    public void testShowsContinueButtonWhenOneEwallet() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertEquals(1, getModelsOfType(itemList, CONTINUE_BUTTON).size());
    }

    @Test
    public void testNoContinueButtonWhenManyBankAccounts() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1, BANK_ACCOUNT_2));

        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertEquals(0, getModelsOfType(itemList, CONTINUE_BUTTON).size());
    }

    @Test
    public void testNoContinueButtonWhenManyEwallets() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1, EWALLET_2), List.of());

        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);
        assertEquals(0, getModelsOfType(itemList, CONTINUE_BUTTON).size());
    }

    @Test
    public void testContinueButtonClickForBankAccount() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);

        mClock.advanceCurrentTimeMillis(InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD);
        getModelsOfType(itemList, CONTINUE_BUTTON).get(0).get(ON_BANK_ACCOUNT_CLICK_ACTION).run();

        verify(mDelegateMock).onBankAccountSelected(BANK_ACCOUNT_1.getInstrumentId());
    }

    @Test
    public void testContinueButtonClickForEwallet() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());
        ModelList itemList =
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SCREEN_ITEMS);

        mClock.advanceCurrentTimeMillis(InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD);
        getModelsOfType(itemList, CONTINUE_BUTTON).get(0).get(ON_EWALLET_CLICK_ACTION).run();

        verify(mDelegateMock).onEwalletSelected(EWALLET_1.getInstrumentId());
    }

    @Test
    public void testPixShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                        .PIX_FOP_SELECTOR_USER_ACTION_HISTOGRAM,
                                FopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testSingleFidoUnenrolledEwalletShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_4), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                                .EWALLET_FOP_SELECTOR_USER_ACTION_HISTOGRAM
                                        + "SingleUnboundEwallet",
                                FopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testSingleFidoEnrolledEwalletShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                                .EWALLET_FOP_SELECTOR_USER_ACTION_HISTOGRAM
                                        + "SingleBoundEwallet",
                                FopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testMultipleEwalletsShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_3, EWALLET_2), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                FacilitatedPaymentsPaymentMethodsMediator
                                                .EWALLET_FOP_SELECTOR_USER_ACTION_HISTOGRAM
                                        + "MultipleEwallets",
                                FopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testEwalletAndA2AShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of(PAYMENT_APP_1));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "FacilitatedPayments.EwalletAndA2A.FopSelector.UserAction",
                                PaymentLinkFopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        // The footer is the last item of the screen items list.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testA2AOnlyShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPaymentLink(List.of(), List.of(PAYMENT_APP_1));

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "FacilitatedPayments.A2AOnly.FopSelector.UserAction",
                                PaymentLinkFopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        // The footer is the last item of the screen items list.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testEwalletOnlyShowManagePaymentMethodsSettingsOnFooter() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());

        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "FacilitatedPayments.EwalletOnly.FopSelector.UserAction",
                                PaymentLinkFopSelectorAction.MANAGE_PAYMENT_METHODS_OPTION_SELECTED)
                        .build();

        // The footer is the last item of the screen items list.
        int lastItemPos =
                mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS)
                                .size()
                        - 1;
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SCREEN_ITEMS)
                .get(lastItemPos)
                .model
                .get(FooterProperties.SHOW_PAYMENT_METHOD_SETTINGS_CALLBACK)
                .run();

        histogramWatcher.assertExpected();
        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.PAYMENT_METHODS);
    }

    @Test
    public void testCallbackIsCalledWhenBankAccountIsSelected() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));

        PropertyModel bankAccountModel =
                getBankAccountModelByBankName(
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS),
                        BANK_ACCOUNT_1);
        assertNotNull(bankAccountModel.get(ON_BANK_ACCOUNT_CLICK_ACTION));

        mClock.advanceCurrentTimeMillis(InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD);
        bankAccountModel.get(ON_BANK_ACCOUNT_CLICK_ACTION).run();
        verify(mDelegateMock).onBankAccountSelected(BANK_ACCOUNT_1.getInstrumentId());
    }

    @Test
    public void testCallbackIsCalledWhenEwalletIsSelected() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));

        PropertyModel eWalletModel =
                getEwalletModelByEwalletName(
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS),
                        EWALLET_1);
        assertNotNull(eWalletModel.get(ON_EWALLET_CLICK_ACTION));

        mClock.advanceCurrentTimeMillis(InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD);
        eWalletModel.get(ON_EWALLET_CLICK_ACTION).run();
        verify(mDelegateMock).onEwalletSelected(EWALLET_1.getInstrumentId());
    }

    @Test
    public void testCallbackIsCalledWhenPaymentAppIsSelected() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of(PAYMENT_APP_1));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));

        PropertyModel paymentAppModel =
                getPaymentAppModelByPaymentAppLabel(
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS),
                        PAYMENT_APP_1);
        assertNotNull(paymentAppModel.get(ON_PAYMENT_APP_CLICK_ACTION));

        mClock.advanceCurrentTimeMillis(InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD);
        paymentAppModel.get(ON_PAYMENT_APP_CLICK_ACTION).run();
        verify(mDelegateMock)
                .onPaymentAppSelected(PAYMENT_APP_1_PACKAGE_NAME, PAYMENT_APP_1_ACTIVITY_NAME);
    }

    @Test
    public void testNoCallbackForSelectedBankAccountBeforeInputTime() {
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));

        PropertyModel bankAccountModel =
                getBankAccountModelByBankName(
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS),
                        BANK_ACCOUNT_1);
        assertNotNull(bankAccountModel.get(ON_BANK_ACCOUNT_CLICK_ACTION));

        // Clicking after an interval less than the threshold should be a no-op.
        mClock.advanceCurrentTimeMillis(
                InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD - 100);
        bankAccountModel.get(ON_BANK_ACCOUNT_CLICK_ACTION).run();
        verify(mDelegateMock, times(0)).onBankAccountSelected(BANK_ACCOUNT_1.getInstrumentId());

        // Clicking after the threshold should work.
        mClock.advanceCurrentTimeMillis(200);
        bankAccountModel.get(ON_BANK_ACCOUNT_CLICK_ACTION).run();
        verify(mDelegateMock, times(1)).onBankAccountSelected(BANK_ACCOUNT_1.getInstrumentId());
    }

    @Test
    public void testNoCallbackForSelectedEwalletBeforeInputTime() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of());
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));

        PropertyModel eWalletModel =
                getEwalletModelByEwalletName(
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS),
                        EWALLET_1);
        assertNotNull(eWalletModel.get(ON_EWALLET_CLICK_ACTION));

        // Clicking after an interval less than the threshold should be a no-op.
        mClock.advanceCurrentTimeMillis(
                InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD - 100);
        eWalletModel.get(ON_EWALLET_CLICK_ACTION).run();
        verify(mDelegateMock, times(0)).onEwalletSelected(EWALLET_1.getInstrumentId());

        // Clicking after the threshold should work.
        mClock.advanceCurrentTimeMillis(200);
        eWalletModel.get(ON_EWALLET_CLICK_ACTION).run();
        verify(mDelegateMock, times(1)).onEwalletSelected(EWALLET_1.getInstrumentId());
    }

    @Test
    public void testNoCallbackForSelectedPaymentAppBeforeInputTime() {
        mCoordinator.showSheetForPaymentLink(List.of(EWALLET_1), List.of(PAYMENT_APP_1));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));

        PropertyModel paymentAppModel =
                getPaymentAppModelByPaymentAppLabel(
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .get(SCREEN_ITEMS),
                        PAYMENT_APP_1);
        assertNotNull(paymentAppModel.get(ON_PAYMENT_APP_CLICK_ACTION));

        // Clicking after an interval less than the threshold should be a no-op.
        mClock.advanceCurrentTimeMillis(
                InputProtector.POTENTIALLY_UNINTENDED_INPUT_THRESHOLD - 100);
        paymentAppModel.get(ON_PAYMENT_APP_CLICK_ACTION).run();
        verify(mDelegateMock, times(0))
                .onPaymentAppSelected(PAYMENT_APP_1_PACKAGE_NAME, PAYMENT_APP_1_ACTIVITY_NAME);

        // Clicking after the threshold should work.
        mClock.advanceCurrentTimeMillis(200);
        paymentAppModel.get(ON_PAYMENT_APP_CLICK_ACTION).run();
        verify(mDelegateMock, times(1))
                .onPaymentAppSelected(PAYMENT_APP_1_PACKAGE_NAME, PAYMENT_APP_1_ACTIVITY_NAME);
    }

    @Test
    public void testCreatesModelForProgressScreen_Payment() {
        mCoordinator.showProgressScreen(ProgressScreenType.PAYMENT);

        // Verify that the bottom sheet model is updated to show the progress screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(PROGRESS_SCREEN));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        assertEquals(
                2,
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .getAllProperties()
                        .size());
        assertEquals(
                mContext.getString(R.string.pix_payment_progress_screen_message),
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(MESSAGE_TEXT));
        assertTrue(
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SHOW_GPAY_ICON));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testCreatesModelForProgressScreen_AccountLinking() {
        mCoordinator.showProgressScreen(ProgressScreenType.ACCOUNT_LINKING);

        // Verify that the bottom sheet model is updated to show the progress screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(PROGRESS_SCREEN));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        assertEquals(
                2,
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .getAllProperties()
                        .size());
        assertEquals(
                "",
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(MESSAGE_TEXT));
        assertFalse(
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(SHOW_GPAY_ICON));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testCreatesModelForErrorScreen() {
        mCoordinator.showErrorScreen();

        // Verify that the bottom sheet model is updated to show the error screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(ERROR_SCREEN));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify error screen view properties.
        List<PropertyKey> propertyKeys =
                (List<PropertyKey>)
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .getAllProperties();
        assertThat(propertyKeys, hasSize(1));
        assertThat(propertyKeys, contains(PRIMARY_BUTTON_CALLBACK));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(false));
    }

    @Test
    public void testClickingErrorScreenPrimaryButtonDismissesView() {
        mCoordinator.showErrorScreen();

        // Simulate clicking the primary button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(PRIMARY_BUTTON_CALLBACK)
                .onClick(null);

        // Verify that the bottom sheet model reflects dismissed state.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(UNINITIALIZED));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(HIDDEN));
    }

    @Test
    public void testCreatesModelForPixAccountLinkingPrompt() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Verify that the bottom sheet model is updated to show the PIX account linking screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN),
                is(PIX_ACCOUNT_LINKING_PROMPT));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify screen view properties.
        List<PropertyKey> propertyKeys =
                (List<PropertyKey>)
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .getAllProperties();
        assertThat(propertyKeys, hasSize(6));
        assertThat(
                propertyKeys,
                containsInAnyOrder(
                        ACCEPT_BUTTON_CALLBACK,
                        DECLINE_BUTTON_CALLBACK,
                        SETTINGS_LINK_CALLBACK,
                        VIDEO_LINK_CALLBACK,
                        DECLINE_BUTTON_TEXT_ID,
                        ACCOUNT_EMAIL));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(true));
    }

    @Test
    public void testShowPixAccountLinkingPrompt_PopulatesAccountEmail() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL).get(ACCOUNT_EMAIL),
                is(TestAccounts.ACCOUNT1.getEmail()));
    }

    @Test
    public void testPixAccountLinkingPrompt_DeclineButtonText() {
        // Strike count 0 -> "Not now"
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(DECLINE_BUTTON_TEXT_ID),
                is(R.string.pix_account_linking_prompt_decline_first_two_times));

        // Strike count 1 -> "Not now"
        mCoordinator.dismiss();
        mCoordinator.showPixAccountLinkingPrompt(1, TestAccounts.ACCOUNT1.getEmail());
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(DECLINE_BUTTON_TEXT_ID),
                is(R.string.pix_account_linking_prompt_decline_first_two_times));

        // Strike count 2 -> "No thanks"
        mCoordinator.dismiss();
        mCoordinator.showPixAccountLinkingPrompt(2, TestAccounts.ACCOUNT1.getEmail());
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(DECLINE_BUTTON_TEXT_ID),
                is(R.string.pix_account_linking_prompt_decline));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ENABLE_PIX_ACCOUNT_LINKING_NATIVE})
    public void testPixAccountLinkingPrompt_DefaultPromptShowsVariantBWithVideoLink() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        org.mockito.ArgumentCaptor<BottomSheetContent> contentCaptor =
                org.mockito.ArgumentCaptor.forClass(BottomSheetContent.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), anyBoolean());
        android.view.View contentView = contentCaptor.getValue().getContentView();

        org.chromium.ui.widget.TextViewWithClickableSpans promptBValueProp1 =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .prompt_b_value_prop_message_1);
        assertNotNull(promptBValueProp1);
        assertThat(
                promptBValueProp1.getText().toString(),
                is("Pay without copying and pasting Pix code. See how it works"));
        assertThat(promptBValueProp1.getClickableSpans().length, is(1));
        assertThat(
                promptBValueProp1.getClickableSpans()[0].getClass(),
                is((Object) org.chromium.ui.text.ChromeClickableSpan.class));
        assertNull(
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .value_prop_message_1));

        org.chromium.ui.widget.TextViewWithClickableSpans settingsLink =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .pix_code_detection_settings_link);
        assertNotNull(settingsLink);
        assertThat(settingsLink.getClickableSpans().length, is(1));
        assertThat(
                settingsLink.getClickableSpans()[0].getClass(),
                is((Object) org.chromium.ui.text.ChromeClickableSpan.class));
    }

    @Test
    @EnableFeatures({"EnablePixAccountLinkingNative:prompt_variant/VariationA"})
    public void testPixAccountLinkingPrompt_VariantADoesNotShowVideoLink() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        org.mockito.ArgumentCaptor<BottomSheetContent> contentCaptor =
                org.mockito.ArgumentCaptor.forClass(BottomSheetContent.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), anyBoolean());
        android.view.View contentView = contentCaptor.getValue().getContentView();

        android.widget.TextView valueProp1 =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id.value_prop_message_1);
        assertNotNull(valueProp1);
        assertThat(
                valueProp1.getText().toString(),
                is(mContext.getString(R.string.pix_account_linking_prompt_value_prop_message_1)));
        assertNull(
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .prompt_b_value_prop_message_1));

        org.chromium.ui.widget.TextViewWithClickableSpans settingsLink =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .pix_code_detection_settings_link);
        assertNotNull(settingsLink);
        assertThat(settingsLink.getClickableSpans().length, is(1));
        assertThat(
                settingsLink.getClickableSpans()[0].getClass(),
                is((Object) org.chromium.ui.text.ChromeClickableSpan.class));
    }

    @Test
    @EnableFeatures({"EnablePixAccountLinkingNative:prompt_variant/VariationB"})
    public void testPixAccountLinkingPrompt_VariantBShowsVideoLink() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        org.mockito.ArgumentCaptor<BottomSheetContent> contentCaptor =
                org.mockito.ArgumentCaptor.forClass(BottomSheetContent.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), anyBoolean());
        android.view.View contentView = contentCaptor.getValue().getContentView();

        org.chromium.ui.widget.TextViewWithClickableSpans promptBValueProp1 =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .prompt_b_value_prop_message_1);
        assertNotNull(promptBValueProp1);
        assertThat(
                promptBValueProp1.getText().toString(),
                is("Pay without copying and pasting Pix code. See how it works"));
        assertThat(promptBValueProp1.getClickableSpans().length, is(1));
        assertThat(
                promptBValueProp1.getClickableSpans()[0].getClass(),
                is((Object) org.chromium.ui.text.ChromeClickableSpan.class));
        assertNull(
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .value_prop_message_1));

        org.chromium.ui.widget.TextViewWithClickableSpans settingsLink =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .pix_code_detection_settings_link);
        assertNotNull(settingsLink);
        assertThat(settingsLink.getClickableSpans().length, is(1));
        assertThat(
                settingsLink.getClickableSpans()[0].getClass(),
                is((Object) org.chromium.ui.text.ChromeClickableSpan.class));
    }

    @Test
    @EnableFeatures({"EnablePixAccountLinkingNative:prompt_variant/VariationC"})
    public void testPixAccountLinkingPrompt_VariantCShowsSettingsLink() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        org.mockito.ArgumentCaptor<BottomSheetContent> contentCaptor =
                org.mockito.ArgumentCaptor.forClass(BottomSheetContent.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), anyBoolean());
        android.view.View contentView = contentCaptor.getValue().getContentView();

        org.chromium.ui.widget.TextViewWithClickableSpans settingsLink =
                contentView.findViewById(
                        org.chromium.chrome.browser.facilitated_payments.R.id
                                .pix_code_detection_settings_link);
        assertNotNull(settingsLink);
        assertThat(settingsLink.getClickableSpans().length, is(1));
        assertThat(
                settingsLink.getClickableSpans()[0].getClass(),
                is((Object) org.chromium.ui.text.ChromeClickableSpan.class));
    }

    @Test
    @EnableFeatures({ChromeFeatureList.ENABLE_PIX_ACCOUNT_LINKING_NATIVE})
    public void testPixAccountLinkingPrompt_VideoLinkCallbackOpensDefaultUrlWhenParamUnset() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FacilitatedPaymentsPaymentMethodsMediator
                                .PIX_ACCOUNT_LINKING_VIDEO_LINK_CLICKED_HISTOGRAM,
                        true);
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(VIDEO_LINK_CALLBACK)
                .onClick(null);

        histogramWatcher.assertExpected();
        Intent startedIntent = Shadows.shadowOf((Activity) mContext).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertThat(startedIntent.getAction(), is(Intent.ACTION_VIEW));
        assertThat(
                startedIntent.getDataString(),
                is(
                        FacilitatedPaymentsPaymentMethodsMediator
                                .DEFAULT_PIX_ACCOUNT_LINKING_VIDEO_URL));
    }

    @Test
    @EnableFeatures({
        "EnablePixAccountLinkingNative:video_url_on_prompt/https%3A%2F%2Fexample.com%2Fpix"
    })
    public void testPixAccountLinkingPrompt_VideoLinkCallbackOpensCustomUrlWhenParamSet() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FacilitatedPaymentsPaymentMethodsMediator
                                .PIX_ACCOUNT_LINKING_VIDEO_LINK_CLICKED_HISTOGRAM,
                        true);
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(VIDEO_LINK_CALLBACK)
                .onClick(null);

        histogramWatcher.assertExpected();
        Intent startedIntent = Shadows.shadowOf((Activity) mContext).getNextStartedActivity();
        assertNotNull(startedIntent);
        assertThat(startedIntent.getAction(), is(Intent.ACTION_VIEW));
        assertThat(startedIntent.getDataString(), is("https://example.com/pix"));
    }

    @Test
    public void testAcceptingPixAccountLinkingPromptInformsDelegate() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the accept button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(ACCEPT_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock)
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.ACCEPTED);
    }

    @Test
    public void testDecliningPixAccountLinkingPromptInformsDelegate() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the decline button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(DECLINE_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock)
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.DECLINED);
    }

    @Test
    public void testShowingPixAccountLinkingPromptInformsDelegate() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        verify(mDelegateMock).onAccountLinkingPromptShown(FacilitatedPaymentsType.PIX);
        verify(mDelegateMock).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testDismissingPixAccountLinkingPromptInformsDelegate() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        mFacilitatedPaymentsPaymentMethodsModel
                .get(UI_EVENT_LISTENER)
                .onResult(UiEvent.SCREEN_CLOSED_BY_USER);

        verify(mDelegateMock)
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.DISMISSED);
        verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_CLOSED_BY_USER);
    }

    @Test
    public void testShowPixAccountLinkingPrompt_FailedToShow_UiEventRelayed() {
        Mockito.when(
                        mBottomSheetController.requestShowContentWithResult(
                                any(BottomSheetContent.class), anyBoolean()))
                .thenReturn(ShowContentResult.FAILED);

        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_COULD_NOT_BE_SHOWN);
    }

    @Test
    public void testAcceptingPixAccountLinkingPromptMultipleTimesInformsDelegateOnce() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the accept button multiple times.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(ACCEPT_BUTTON_CALLBACK)
                .onClick(null);
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(ACCEPT_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.ACCEPTED);
    }

    @Test
    public void testDecliningPixAccountLinkingPromptMultipleTimesInformsDelegateOnce() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the decline button multiple times.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(DECLINE_BUTTON_CALLBACK)
                .onClick(null);
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(DECLINE_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.DECLINED);
    }

    @Test
    public void testAcceptingPixPromptThenClosingDoesNotLogDismissed() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the accept button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(ACCEPT_BUTTON_CALLBACK)
                .onClick(null);

        // Simulate the bottom sheet closing immediately after.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(UI_EVENT_LISTENER)
                .onResult(UiEvent.SCREEN_CLOSED_BY_USER);

        // Verify that ACCEPTED is logged exactly once, and DISMISSED is never logged.
        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.ACCEPTED);
        verify(mDelegateMock, never())
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.DISMISSED);
        verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_CLOSED_BY_USER);
    }

    @Test
    public void testDecliningPixPromptThenClosingDoesNotLogDismissed() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the decline button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(DECLINE_BUTTON_CALLBACK)
                .onClick(null);

        // Simulate the bottom sheet closing immediately after.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(UI_EVENT_LISTENER)
                .onResult(UiEvent.SCREEN_CLOSED_BY_USER);

        // Verify that DECLINED is logged exactly once, and DISMISSED is never logged.
        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.DECLINED);
        verify(mDelegateMock, never())
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.PIX, AccountLinkingPromptUserAction.DISMISSED);
        verify(mDelegateMock).onUiEvent(UiEvent.SCREEN_CLOSED_BY_USER);
    }

    @Test
    public void testClickingSettingsLinkInPixAccountLinkingPromptOpensSettings() {
        mCoordinator.showPixAccountLinkingPrompt(0, TestAccounts.ACCOUNT1.getEmail());

        // Simulate clicking the settings link.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(SETTINGS_LINK_CALLBACK)
                .onClick(null);

        verify(mSettingsNavigation)
                .startSettings(mContext, SettingsNavigation.SettingsFragment.FINANCIAL_ACCOUNTS);
    }

    @Test
    public void testCreatesModelForEwalletAccountLinkingPrompt() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);

        // Verify that the bottom sheet model is updated to show the eWallet account linking screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN),
                is(EWALLET_ACCOUNT_LINKING_PROMPT));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify screen view properties.
        List<PropertyKey> propertyKeys =
                (List<PropertyKey>)
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .getAllProperties();
        assertThat(propertyKeys, hasSize(4));
        assertThat(
                propertyKeys,
                containsInAnyOrder(
                        EwalletAccountLinkingPromptProperties.EWALLET_NAME,
                        EwalletAccountLinkingPromptProperties.ACCEPT_BUTTON_CALLBACK,
                        EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_CALLBACK,
                        EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_TEXT_ID));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SURVIVES_NAVIGATION), is(true));
    }

    @Test
    public void testAcceptingEwalletAccountLinkingPromptInformsDelegate() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);

        // Simulate clicking the accept button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.ACCEPT_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock)
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.ACCEPTED);
    }

    @Test
    public void testDecliningEwalletAccountLinkingPromptInformsDelegate() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);

        // Simulate clicking the decline button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock)
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.DECLINED);
    }

    @Test
    public void testEwalletAccountLinkingPromptShowsNotNowForFirstTwoTimes() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_TEXT_ID),
                is(R.string.ewallet_account_linking_prompt_action_not_now));

        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 1);
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_TEXT_ID),
                is(R.string.ewallet_account_linking_prompt_action_not_now));
    }

    @Test
    public void testEwalletAccountLinkingPromptShowsNoThanksAfterTwoTimes() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 2);
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .get(EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_TEXT_ID),
                is(R.string.ewallet_account_linking_prompt_action_no_thanks));
    }

    @Test
    public void testAcceptingEwalletAccountLinkingPromptMultipleTimesInformsDelegateOnce() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);

        // Simulate clicking the accept button multiple times.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.ACCEPT_BUTTON_CALLBACK)
                .onClick(null);
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.ACCEPT_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.ACCEPTED);
    }

    @Test
    public void testDecliningEwalletAccountLinkingPromptMultipleTimesInformsDelegateOnce() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);

        // Simulate clicking the decline button multiple times.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_CALLBACK)
                .onClick(null);
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.DECLINE_BUTTON_CALLBACK)
                .onClick(null);

        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.DECLINED);
    }

    @Test
    public void testAcceptingEwalletPromptThenClosingDoesNotLogDismissed() {
        mCoordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "eWalletName", 0);

        // Simulate clicking the accept button.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(EwalletAccountLinkingPromptProperties.ACCEPT_BUTTON_CALLBACK)
                .onClick(null);

        // Simulate the bottom sheet closing immediately after.
        mFacilitatedPaymentsPaymentMethodsModel
                .get(UI_EVENT_LISTENER)
                .onResult(UiEvent.SCREEN_CLOSED_BY_USER);

        // Verify that ACCEPTED is logged exactly once, and DISMISSED is never logged.
        verify(mDelegateMock, times(1))
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.ACCEPTED);
        verify(mDelegateMock, never())
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.DISMISSED);
    }

    @Test
    public void testFopSelectorToProgressScreenSwapUpdatesModel() {
        // Show the FOP selector.
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        // Confirm the FOP selector is shown.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(FOP_SELECTOR));

        // The bottom sheet is now open.
        Mockito.when(mBottomSheetController.isSheetOpen()).thenReturn(true);
        // Show the progress screen. The FOP selector is still being shown.
        mCoordinator.showProgressScreen(ProgressScreenType.PAYMENT);

        // Verify that the bottom sheet model is updated to show the progress screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(PROGRESS_SCREEN));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Progress screen has two view properties (MESSAGE_TEXT and SHOW_GPAY_ICON).
        assertEquals(
                2,
                mFacilitatedPaymentsPaymentMethodsModel
                        .get(SCREEN_VIEW_MODEL)
                        .getAllProperties()
                        .size());

        // Verify that the UI event is relayed to the delegate. New screen shown event should be
        // triggered twice, once for each screen.
        verify(mDelegateMock, times(2)).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testProgressScreenToErrorScreenSwapUpdatesModel() {
        // Show the progress screen.
        mCoordinator.showProgressScreen(ProgressScreenType.PAYMENT);

        // Confirm the progress screen is shown.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(PROGRESS_SCREEN));

        // The bottom sheet is now open.
        Mockito.when(mBottomSheetController.isSheetOpen()).thenReturn(true);
        // Show the error screen. The progress screen is still being shown.
        mCoordinator.showErrorScreen();

        // Verify that the bottom sheet model is updated to show the error screen.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(ERROR_SCREEN));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        // Verify error screen view properties.
        List<PropertyKey> propertyKeys =
                (List<PropertyKey>)
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .getAllProperties();
        assertThat(propertyKeys, hasSize(1));
        assertThat(propertyKeys, contains(PRIMARY_BUTTON_CALLBACK));

        // Verify that the UI event is relayed to the delegate. New screen shown event should be
        // triggered twice, once for each screen.
        verify(mDelegateMock, times(2)).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testProgressScreenToSuccessScreenSwapUpdatesModel() {
        mCoordinator.showProgressScreen(ProgressScreenType.PAYMENT);

        Mockito.when(mBottomSheetController.isSheetOpen()).thenReturn(true);
        mCoordinator.showPixAccountLinkingSuccessScreen();

        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(
                mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN),
                is(ACCOUNT_LINKING_SUCCESS_SCREEN));
        assertNotNull(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN_VIEW_MODEL));
        List<PropertyKey> propertyKeys =
                (List<PropertyKey>)
                        mFacilitatedPaymentsPaymentMethodsModel
                                .get(SCREEN_VIEW_MODEL)
                                .getAllProperties();
        assertThat(propertyKeys, hasSize(1));
        assertThat(
                propertyKeys,
                contains(AccountLinkingSuccessScreenProperties.PRIMARY_BUTTON_CALLBACK));

        verify(mDelegateMock, times(2)).onUiEvent(UiEvent.NEW_SCREEN_SHOWN);
    }

    @Test
    public void testClickingPrimaryButtonInSuccessScreenDismissesSheet() {
        mCoordinator.showPixAccountLinkingSuccessScreen();

        mFacilitatedPaymentsPaymentMethodsModel
                .get(SCREEN_VIEW_MODEL)
                .get(AccountLinkingSuccessScreenProperties.PRIMARY_BUTTON_CALLBACK)
                .onClick(null);

        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(HIDDEN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(UNINITIALIZED));
    }

    @Test
    public void testDismiss() {
        // Show the FOP selector.
        mCoordinator.showSheetForPix(List.of(BANK_ACCOUNT_1));

        // Confirm the FOP selector is shown.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(SHOWN));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(FOP_SELECTOR));

        // Close the bottom sheet.
        mCoordinator.dismiss();

        // Verify that the bottom sheet model is updated for dismissal.
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(SCREEN), is(UNINITIALIZED));
        assertThat(mFacilitatedPaymentsPaymentMethodsModel.get(VISIBLE_STATE), is(HIDDEN));

        // Verify that the bottom sheet closing is triggered. The bottom sheet is initialized in the
        // hidden state which triggers hideContent. The second call is from the dismissal.
        verify(mBottomSheetController, times(2)).hideContent(any(), eq(true));
    }

    @Test
    public void testEwalletAccountLinkingPrompt_ClosedByUser_FiresDismissed() {
        mCoordinator.showAccountLinkingPrompt(
                FacilitatedPaymentsType.EWALLET, "ChilliPay", /* strikeCount= */ 0);

        mFacilitatedPaymentsPaymentMethodsModel
                .get(UI_EVENT_LISTENER)
                .onResult(UiEvent.SCREEN_CLOSED_BY_USER);

        verify(mDelegateMock)
                .onAccountLinkingPromptAction(
                        FacilitatedPaymentsType.EWALLET, AccountLinkingPromptUserAction.DISMISSED);
    }

    private static List<PropertyModel> getModelsOfType(ModelList items, int type) {
        return StreamSupport.stream(items.spliterator(), false)
                .filter(item -> item.type == type)
                .map(item -> item.model)
                .collect(Collectors.toList());
    }

    private static @Nullable PropertyModel getBankAccountModelByBankName(
            ModelList items, BankAccount bankAccount) {
        return StreamSupport.stream(items.spliterator(), false)
                .filter(
                        item ->
                                item.type == BANK_ACCOUNT
                                        && item.model
                                                .get(BANK_NAME)
                                                .equals(bankAccount.getBankName()))
                .findFirst()
                .map(item -> item.model)
                .orElse(null);
    }

    private static @Nullable PropertyModel getEwalletModelByEwalletName(
            ModelList items, Ewallet eWallet) {
        return StreamSupport.stream(items.spliterator(), false)
                .filter(
                        item ->
                                item.type == EWALLET
                                        && item.model
                                                .get(EWALLET_NAME)
                                                .equals(eWallet.getEwalletName()))
                .findFirst()
                .map(item -> item.model)
                .orElse(null);
    }

    private static @Nullable PropertyModel getPaymentAppModelByPaymentAppLabel(
            ModelList items, ResolveInfo app) {
        Context context = ApplicationProvider.getApplicationContext();
        PackageManager pm = context.getPackageManager();
        return StreamSupport.stream(items.spliterator(), false)
                .filter(
                        item ->
                                item.type == PAYMENT_APP
                                        && item.model
                                                .get(PAYMENT_APP_NAME)
                                                .equals(app.loadLabel(pm).toString()))
                .findFirst()
                .map(item -> item.model)
                .orElse(null);
    }

    @Test
    public void testShowAccountLinkingPrompt_EwalletCallsMediator() throws Exception {
        FacilitatedPaymentsPaymentMethodsMediator mockMediator =
                mock(FacilitatedPaymentsPaymentMethodsMediator.class);
        FacilitatedPaymentsPaymentMethodsCoordinator coordinator =
                new FacilitatedPaymentsPaymentMethodsCoordinator();

        java.lang.reflect.Field mediatorField =
                FacilitatedPaymentsPaymentMethodsCoordinator.class.getDeclaredField("mMediator");
        mediatorField.setAccessible(true);
        mediatorField.set(coordinator, mockMediator);

        coordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "ChilliPay", 1);

        verify(mockMediator)
                .showAccountLinkingPrompt(FacilitatedPaymentsType.EWALLET, "ChilliPay", 1);
    }

    @Test
    public void testShowAccountLinkingPrompt_PixCallsMediator() throws Exception {
        FacilitatedPaymentsPaymentMethodsMediator mockMediator =
                mock(FacilitatedPaymentsPaymentMethodsMediator.class);
        FacilitatedPaymentsPaymentMethodsCoordinator coordinator =
                new FacilitatedPaymentsPaymentMethodsCoordinator();

        java.lang.reflect.Field mediatorField =
                FacilitatedPaymentsPaymentMethodsCoordinator.class.getDeclaredField("mMediator");
        mediatorField.setAccessible(true);
        mediatorField.set(coordinator, mockMediator);

        coordinator.showAccountLinkingPrompt(FacilitatedPaymentsType.PIX, "PixAccount", 2);

        verify(mockMediator).showAccountLinkingPrompt(FacilitatedPaymentsType.PIX, "PixAccount", 2);
    }

    @Test
    public void testShowProgressScreen_CallsMediator() throws Exception {
        FacilitatedPaymentsPaymentMethodsMediator mockMediator =
                mock(FacilitatedPaymentsPaymentMethodsMediator.class);
        FacilitatedPaymentsPaymentMethodsCoordinator coordinator =
                new FacilitatedPaymentsPaymentMethodsCoordinator();

        java.lang.reflect.Field mediatorField =
                FacilitatedPaymentsPaymentMethodsCoordinator.class.getDeclaredField("mMediator");
        mediatorField.setAccessible(true);
        mediatorField.set(coordinator, mockMediator);

        coordinator.showProgressScreen(ProgressScreenType.PAYMENT);
        verify(mockMediator).showProgressScreen(ProgressScreenType.PAYMENT);
    }

    @Test
    public void testShowErrorScreen_CallsMediator() throws Exception {
        FacilitatedPaymentsPaymentMethodsMediator mockMediator =
                mock(FacilitatedPaymentsPaymentMethodsMediator.class);
        FacilitatedPaymentsPaymentMethodsCoordinator coordinator =
                new FacilitatedPaymentsPaymentMethodsCoordinator();

        java.lang.reflect.Field mediatorField =
                FacilitatedPaymentsPaymentMethodsCoordinator.class.getDeclaredField("mMediator");
        mediatorField.setAccessible(true);
        mediatorField.set(coordinator, mockMediator);

        coordinator.showErrorScreen();
        verify(mockMediator).showErrorScreen();
    }

    @Test
    public void testShowAccountLinkingFailureNotification() {
        mCoordinator.showAccountLinkingFailureNotification(FacilitatedPaymentsType.PIX);

        verify(mSnackbarManager).showSnackbar(any(Snackbar.class));
    }

    private static ResolveInfo createPaymentApp(String packageName, String activityName) {
        ActivityInfo activityInfo = new ActivityInfo();
        activityInfo.packageName = packageName;
        activityInfo.name = activityName;

        ResolveInfo resolveInfo = mock(ResolveInfo.class);
        resolveInfo.activityInfo = activityInfo;
        when(resolveInfo.loadLabel(any(PackageManager.class))).thenReturn("Some Payment App");
        when(resolveInfo.loadIcon(any(PackageManager.class))).thenReturn(mock(Drawable.class));
        return resolveInfo;
    }
}
