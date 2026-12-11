// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.facilitated_payments;

import static org.hamcrest.MatcherAssert.assertThat;
import static org.hamcrest.Matchers.equalTo;
import static org.hamcrest.Matchers.notNullValue;
import static org.junit.Assert.assertNull;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.eq;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Context;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillImageFetcher;
import org.chromium.chrome.browser.autofill.AutofillImageFetcherFactory;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.ui.messages.snackbar.Snackbar;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManager;
import org.chromium.chrome.browser.ui.messages.snackbar.SnackbarManagerProvider;
import org.chromium.components.autofill.AutofillFeatures;
import org.chromium.components.autofill.payments.AccountType;
import org.chromium.components.autofill.payments.BankAccount;
import org.chromium.components.autofill.payments.Ewallet;
import org.chromium.components.autofill.payments.PaymentInstrument;
import org.chromium.components.autofill.payments.PaymentRail;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.ShowContentResult;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerFactory;
import org.chromium.components.browser_ui.bottomsheet.ManagedBottomSheetController;
import org.chromium.ui.base.WindowAndroid;

import java.util.List;

/** Unit tests for {@link FacilitatedPaymentsPaymentMethodsViewBridge}. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(AutofillFeatures.AUTOFILL_ENABLE_GRADIENT_GOOGLE_LOGOS)
public class FacilitatedPaymentsPaymentMethodsViewBridgeTest {
    private static final List<BankAccount> BANK_ACCOUNTS =
            List.of(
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
                            .build(),
                    new BankAccount.Builder()
                            .setPaymentInstrument(
                                    new PaymentInstrument.Builder()
                                            .setInstrumentId(200)
                                            .setNickname("nickname2")
                                            .setSupportedPaymentRails(new int[] {PaymentRail.PIX})
                                            .build())
                            .setBankName("bankName2")
                            .setAccountNumberSuffix("2222")
                            .setAccountType(AccountType.CHECKING)
                            .build());

    private static final List<Ewallet> EWALLETS =
            List.of(
                    new Ewallet.Builder()
                            .setPaymentInstrument(
                                    new PaymentInstrument.Builder()
                                            .setInstrumentId(100)
                                            .setNickname("nickname")
                                            .setSupportedPaymentRails(new int[] {2})
                                            .setIsFidoEnrolled(true)
                                            .build())
                            .setEwalletName("eWallet name 1")
                            .setAccountDisplayName("account display name 1")
                            .build(),
                    new Ewallet.Builder()
                            .setPaymentInstrument(
                                    new PaymentInstrument.Builder()
                                            .setInstrumentId(200)
                                            .setNickname("nickname2")
                                            .setSupportedPaymentRails(new int[] {2})
                                            .setIsFidoEnrolled(false)
                                            .build())
                            .setEwalletName("eWallet name 2")
                            .setAccountDisplayName("account display name 2")
                            .build());

    private static final ResolveInfo[] APPS = {
        createPaymentApp("Payment App 1"), createPaymentApp("Payment App 2")
    };

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private FacilitatedPaymentsPaymentMethodsComponent.Delegate mDelegateMock;
    @Mock private ManagedBottomSheetController mBottomSheetController;
    @Mock private AutofillImageFetcher mAutofillImageFetcher;
    @Mock private Profile mProfile;
    @Mock private SnackbarManager mSnackbarManager;

    private Context mApplicationContext;
    private FacilitatedPaymentsPaymentMethodsViewBridge mViewBridge;
    private WindowAndroid mWindow;

    @Before
    public void setUp() {
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        AutofillImageFetcherFactory.setInstanceForTesting(mAutofillImageFetcher);
        mApplicationContext = ApplicationProvider.getApplicationContext();
        mApplicationContext.setTheme(R.style.Theme_BrowserUI_DayNight);
        mWindow = new WindowAndroid(mApplicationContext, /* occlusionTrackingAllowed= */ false);
        BottomSheetControllerFactory.attach(mWindow, mBottomSheetController);
        SnackbarManagerProvider.attach(mWindow, mSnackbarManager);
        mViewBridge =
                FacilitatedPaymentsPaymentMethodsViewBridge.create(
                        mDelegateMock, mWindow, mProfile);
        lenient()
                .when(
                        mBottomSheetController.requestShowContentWithResult(
                                any(FacilitatedPaymentsPaymentMethodsView.class), eq(true)))
                .thenReturn(ShowContentResult.SHOWN);
    }

    @After
    public void tearDown() {
        SnackbarManagerProvider.detach(mSnackbarManager);
        BottomSheetControllerFactory.detach(mBottomSheetController);
        mWindow.destroy();
    }

    @Test
    public void create_nullProfile() {
        mViewBridge =
                FacilitatedPaymentsPaymentMethodsViewBridge.create(
                        mDelegateMock, mWindow, /* profile= */ null);

        assertNull(mViewBridge);
    }

    @Test
    public void create_nullWindowAndroid() {
        mViewBridge =
                FacilitatedPaymentsPaymentMethodsViewBridge.create(
                        mDelegateMock, /* windowAndroid= */ null, mProfile);

        assertNull(mViewBridge);
    }

    @Test
    public void create_nullBottomSheetController() {
        BottomSheetControllerFactory.detach(mBottomSheetController);

        mViewBridge =
                FacilitatedPaymentsPaymentMethodsViewBridge.create(
                        mDelegateMock, mWindow, mProfile);

        assertNull(mViewBridge);
    }

    @Test
    public void requestShowContent_callsControllerRequestShowContent() {
        mViewBridge.requestShowContent(BANK_ACCOUNTS);

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void requestShowContent_bottomSheetContentImplIsStubbed() {
        mViewBridge.requestShowContent(BANK_ACCOUNTS);

        ArgumentCaptor<FacilitatedPaymentsPaymentMethodsView> contentCaptor =
                ArgumentCaptor.forClass(FacilitatedPaymentsPaymentMethodsView.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), /* animate= */ anyBoolean());
        FacilitatedPaymentsPaymentMethodsView content = contentCaptor.getValue();
        assertThat(content.getContentView(), notNullValue());
        assertThat(
                content.getSheetFullHeightAccessibilityStringId(),
                equalTo(R.string.facilitated_payments_payment_methods_bottom_sheet_full_height));
        assertThat(
                content.getSheetClosedAccessibilityStringId(),
                equalTo(R.string.facilitated_payments_payment_methods_bottom_sheet_closed));
    }

    @Test
    public void requestShowContentForPaymentLink_callsControllerRequestShowContent() {
        mViewBridge.requestShowContentForPaymentLink(EWALLETS, APPS);

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void requestShowContentForPaymentLink_callsControllerRequestShowContent_nullAppArray() {
        mViewBridge.requestShowContentForPaymentLink(EWALLETS, null);

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void requestShowContentForPaymentLink_bottomSheetContentImplIsStubbed() {
        mViewBridge.requestShowContentForPaymentLink(EWALLETS, APPS);

        ArgumentCaptor<FacilitatedPaymentsPaymentMethodsView> contentCaptor =
                ArgumentCaptor.forClass(FacilitatedPaymentsPaymentMethodsView.class);
        verify(mBottomSheetController)
                .requestShowContentWithResult(contentCaptor.capture(), /* animate= */ anyBoolean());
        FacilitatedPaymentsPaymentMethodsView content = contentCaptor.getValue();

        assertThat(content.getContentView(), notNullValue());
        assertThat(
                content.getSheetFullHeightAccessibilityStringId(),
                equalTo(R.string.facilitated_payments_payment_methods_bottom_sheet_full_height));
        assertThat(
                content.getSheetClosedAccessibilityStringId(),
                equalTo(R.string.facilitated_payments_payment_methods_bottom_sheet_closed));
    }

    @Test
    public void showPixAccountLinkingPrompt_callsControllerRequestShowContent() {
        mViewBridge.showPixAccountLinkingPrompt(/* strikeCount= */ 0, "test@gmail.com");

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void showPixAccountLinkingSuccessScreen_callsControllerRequestShowContent() {
        mViewBridge.showPixAccountLinkingSuccessScreen();

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void showProgressScreen_callsControllerRequestShowContent() {
        mViewBridge.showProgressScreen(ProgressScreenType.PAYMENT);

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void showErrorScreen_callsControllerRequestShowContent() {
        mViewBridge.showErrorScreen();

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void dismiss_callsControllerHideContent() {
        mViewBridge.dismiss();

        verify(mBottomSheetController)
                .hideContent(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void showAccountLinkingPrompt_callsControllerRequestShowContent() {
        mViewBridge.showAccountLinkingPrompt(
                org.chromium.components.facilitated_payments.core.metrics.FacilitatedPaymentsType
                        .EWALLET,
                "Pix",
                0);

        verify(mBottomSheetController)
                .requestShowContentWithResult(
                        any(FacilitatedPaymentsPaymentMethodsView.class), /* animate= */ eq(true));
    }

    @Test
    public void showAccountLinkingFailureNotification_showsSnackbar() {
        mViewBridge.showAccountLinkingFailureNotification(
                org.chromium.components.facilitated_payments.core.metrics.FacilitatedPaymentsType
                        .PIX);

        verify(mSnackbarManager).showSnackbar(any(Snackbar.class));
    }

    private static ResolveInfo createPaymentApp(String appLabel) {
        ActivityInfo activityInfo = new ActivityInfo();
        activityInfo.packageName = "some.payment.app";
        activityInfo.name = "RandomActivity";

        ResolveInfo resolveInfo = mock(ResolveInfo.class);
        resolveInfo.activityInfo = activityInfo;
        when(resolveInfo.loadLabel(any(PackageManager.class))).thenReturn(appLabel);
        when(resolveInfo.loadIcon(any(PackageManager.class))).thenReturn(mock(Drawable.class));
        return resolveInfo;
    }
}
