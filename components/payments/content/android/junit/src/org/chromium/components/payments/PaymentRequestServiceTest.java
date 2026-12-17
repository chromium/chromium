// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments;

import android.graphics.drawable.Drawable;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Feature;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.components.payments.test_support.DefaultPaymentFeatureConfig;
import org.chromium.components.payments.test_support.PaymentRequestServiceBuilder;
import org.chromium.content.browser.framehost.NavigationControllerImpl;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content.browser.webcontents.WebContentsImplJni;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.mojo.system.MojoException;
import org.chromium.payments.mojom.CanMakePaymentQueryResult;
import org.chromium.payments.mojom.PayerDetail;
import org.chromium.payments.mojom.PaymentAddress;
import org.chromium.payments.mojom.PaymentComplete;
import org.chromium.payments.mojom.PaymentDetails;
import org.chromium.payments.mojom.PaymentErrorReason;
import org.chromium.payments.mojom.PaymentMethodData;
import org.chromium.payments.mojom.PaymentOptions;
import org.chromium.payments.mojom.PaymentRequestClient;
import org.chromium.payments.mojom.PaymentResponse;
import org.chromium.payments.mojom.SecurePaymentConfirmationRequest;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;
import org.chromium.url.mojom.Url;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

/** A test for PaymentRequestService. */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures({PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION})
@DisableFeatures({
    PaymentFeatureList.WEB_PAYMENTS_EXPERIMENTAL_FEATURES,
    PaymentFeatureList.ANDROID_PAYMENT_INTENTS_OMIT_DEPRECATED_PARAMETERS
})
public class PaymentRequestServiceTest implements PaymentRequestClient {
    private static final int NATIVE_WEB_CONTENTS_ANDROID = 1;
    private static final int NO_PAYMENT_ERROR = PaymentErrorReason.MIN_VALUE;
    private BrowserPaymentRequest mBrowserPaymentRequest;
    private List<PaymentApp> mNotifiedPendingApps;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.WARN);

    @Mock private NavigationControllerImpl mNavigationController;
    @Mock private WebContentsImpl.Natives mWebContentsJniMock;
    @Mock private PaymentRequestWebContentsData.Natives mWebContentsDataJniMock;

    private boolean mIsOnCloseListenerInvoked;
    private String mSentMethodName;
    private String mSentStringifiedDetails;
    private PaymentAddress mSentAddress;
    private String mSentShippingOptionId;
    private PayerDetail mSentPayerDetail;
    private PaymentResponse mSentPaymentResponse;
    private int mSentErrorReason;
    private String mSentErrorMessage;
    private boolean mOnCompleteCalled;
    private boolean mIsAbortedSuccessfully;
    private int mSentCanMakePayment;
    private int mSentHasEnrolledInstrument;
    private boolean mWarnNoFaviconCalled;
    private boolean mIsClientClosed;
    private MojoException mConnectionError;
    private boolean mWaitForUpdatedDetailsDefaultValue;
    private boolean mIsUserGestureShow;
    private PaymentAppService mPaymentAppService;
    private PaymentAppServiceDelegate mPaymentAppServiceDelegate;
    private JourneyLogger mJourneyLogger;
    private PaymentRequestWebContentsData mPaymentRequestWebContentsData;
    private WebContentsImpl mWebContentsImpl;

    @Before
    public void setUp() {
        WebContentsImplJni.setInstanceForTesting(mWebContentsJniMock);
        mWebContentsImpl =
                Mockito.spy(
                        WebContentsImpl.create(NATIVE_WEB_CONTENTS_ANDROID, mNavigationController));
        // We don't mock the WebContentsObserverProxy, so mock the observer behaviour.
        Mockito.doNothing().when(mWebContentsImpl).addObserver(Mockito.any());
        mWebContentsImpl.initializeForTesting();
        mPaymentRequestWebContentsData = new PaymentRequestWebContentsData(mWebContentsImpl);
        PaymentRequestWebContentsData.setInstanceForTesting(mPaymentRequestWebContentsData);

        PaymentRequestWebContentsDataJni.setInstanceForTesting(mWebContentsDataJniMock);
        Mockito.doNothing().when(mWebContentsDataJniMock).recordActivationlessShow(Mockito.any());
        Mockito.doReturn(false).when(mWebContentsDataJniMock).hadActivationlessShow(Mockito.any());

        mPaymentAppService = Mockito.mock(PaymentAppService.class);
        Mockito.doAnswer(
                        (args) -> {
                            mPaymentAppServiceDelegate = args.getArgument(0);
                            return null;
                        })
                .when(mPaymentAppService)
                .createPaymentApps(Mockito.any());

        mBrowserPaymentRequest = Mockito.mock(BrowserPaymentRequest.class);
        Mockito.doAnswer(
                        (args) -> {
                            boolean response = args.getArgument(0);
                            Callback<Boolean> callback = args.getArgument(1);
                            callback.onResult(response);
                            return null;
                        })
                .when(mBrowserPaymentRequest)
                .maybeOverrideCanMakePaymentResponse(Mockito.anyBoolean(), Mockito.any());
        Mockito.doAnswer(
                        (args) -> {
                            boolean response = args.getArgument(0);
                            Callback<Boolean> callback = args.getArgument(1);
                            callback.onResult(response);
                            return null;
                        })
                .when(mBrowserPaymentRequest)
                .maybeOverrideHasEnrolledInstrumentResponse(Mockito.anyBoolean(), Mockito.any());
        Mockito.doReturn(true).when(mBrowserPaymentRequest).hasAvailableApps();
        Mockito.doReturn(null)
                .when(mBrowserPaymentRequest)
                .showOrSkipAppSelector(Mockito.anyBoolean(), Mockito.any(), Mockito.anyBoolean());
        Mockito.doAnswer(
                        (args) -> {
                            List<PaymentApp> pendingApps = args.getArgument(0);
                            mNotifiedPendingApps = new ArrayList<>(pendingApps);
                            return null;
                        })
                .when(mBrowserPaymentRequest)
                .notifyPaymentUiOfPendingApps(Mockito.any());

        PaymentApp app =
                new PaymentApp("appId", "appLabel", "appSublabel", Mockito.mock(Drawable.class)) {
                    @Override
                    public Set<String> getInstrumentMethodNames() {
                        Set<String> names = new HashSet<>();
                        names.add("https://www.chromium.org");
                        return names;
                    }

                    @Override
                    public void dismissInstrument() {}
                };
        Mockito.doReturn(app).when(mBrowserPaymentRequest).getSelectedPaymentApp();
        List<PaymentApp> apps = new ArrayList<>();
        apps.add(app);
        Mockito.doReturn(apps).when(mBrowserPaymentRequest).getPaymentApps();

        mJourneyLogger = Mockito.mock(JourneyLogger.class);

        PaymentRequestService.resetShowingPaymentRequestForTest();
        DefaultPaymentFeatureConfig.setDefaultFlagConfigurationForTesting();
    }

    @After
    public void tearDown() {
        mWebContentsImpl.destroy();
        PaymentRequestService.resetShowingPaymentRequestForTest();
    }

    @Override
    public void onPaymentMethodChange(String methodName, String stringifiedDetails) {
        mSentMethodName = methodName;
        mSentStringifiedDetails = stringifiedDetails;
    }

    @Override
    public void onShippingAddressChange(PaymentAddress address) {
        mSentAddress = address;
    }

    @Override
    public void onShippingOptionChange(String shippingOptionId) {
        mSentShippingOptionId = shippingOptionId;
    }

    @Override
    public void onPayerDetailChange(PayerDetail detail) {
        mSentPayerDetail = detail;
    }

    @Override
    public void onPaymentResponse(PaymentResponse response) {
        mSentPaymentResponse = response;
    }

    @Override
    public void onError(int error, String errorMessage) {
        mSentErrorReason = error;
        mSentErrorMessage = errorMessage;
    }

    @Override
    public void onComplete() {
        mOnCompleteCalled = true;
    }

    @Override
    public void onAbort(boolean abortedSuccessfully) {
        mIsAbortedSuccessfully = abortedSuccessfully;
    }

    @Override
    public void onCanMakePayment(int result) {
        mSentCanMakePayment = result;
    }

    @Override
    public void onHasEnrolledInstrument(int result) {
        mSentHasEnrolledInstrument = result;
    }

    @Override
    public void warnNoFavicon() {
        mWarnNoFaviconCalled = true;
    }

    @Override
    public void allowConnectToSource(
            Url url,
            Url urlBeforeRedirects,
            boolean didFollowRedirect,
            AllowConnectToSource_Response callback) {
        callback.call(/* allow= */ true);
    }

    @Override
    public void close() {
        mIsClientClosed = true;
    }

    @Override
    public void onConnectionError(MojoException e) {
        mConnectionError = e;
    }

    private void assertNoError() {
        assertErrorAndReason(null, NO_PAYMENT_ERROR);
    }

    private void assertErrorAndReason(String errorMessage, int errorReason) {
        Assert.assertEquals(errorMessage, mSentErrorMessage);
        Assert.assertEquals(errorReason, mSentErrorReason);
    }

    private void assertClosed(boolean isClosed) {
        Assert.assertEquals(mIsClientClosed, isClosed);
        Assert.assertEquals(mIsOnCloseListenerInvoked, isClosed);
    }

    private void show(PaymentRequestService service) {
        service.show(mWaitForUpdatedDetailsDefaultValue, mIsUserGestureShow);
    }

    private void updateWith(PaymentRequestService service) {
        service.updateWith(getDefaultPaymentDetailsUpdate());
    }

    private PaymentRequestServiceBuilder defaultBuilder() {
        return PaymentRequestServiceBuilder.defaultBuilder(
                () -> mIsOnCloseListenerInvoked = true,
                /* client= */ this,
                mPaymentAppService,
                mBrowserPaymentRequest,
                mJourneyLogger);
    }

    private PaymentApp createDefaultPaymentApp() {
        PaymentApp app = Mockito.mock(PaymentApp.class);
        Mockito.doReturn(true).when(app).hasEnrolledInstrument();
        return app;
    }

    private void queryPaymentApps() {
        mPaymentAppServiceDelegate.onCanMakePaymentCalculated(true);
        mPaymentAppServiceDelegate.onDoneCreatingPaymentApps(List.of(createDefaultPaymentApp()));
    }

    private PaymentDetails getDefaultPaymentDetailsUpdate() {
        return new PaymentDetails();
    }

    private void verifyShowAppSelector(int times) {
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(times))
                .showOrSkipAppSelector(Mockito.anyBoolean(), Mockito.any(), Mockito.anyBoolean());
    }

    private void verifyContinuedShowWithUpdatedDetails(int times) {
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(times))
                .continueShowWithUpdatedDetails(Mockito.any(), Mockito.anyBoolean());
    }

    private void resetErrorMessageAndCloseState() {
        mSentErrorReason = NO_PAYMENT_ERROR;
        mSentErrorMessage = null;
        mIsClientClosed = false;
        mIsOnCloseListenerInvoked = false;
        Mockito.reset(mJourneyLogger);
    }

    @Test
    @Feature({"Payments"})
    public void testNullFrameOriginFailsCreation() {
        Assert.assertNull(defaultBuilder().setRenderFrameHostLastCommittedOrigin(null).build());
        // Not asserting error because no frame to receive the error message and error reason.
    }

    @Test
    @Feature({"Payments"})
    public void testNullFrameUrlFailsCreation() {
        Assert.assertNull(defaultBuilder().setRenderFrameHostLastCommittedURL(null).build());
        // Not asserting error because no frame to receive the error message and error reason.
    }

    @Test
    @Feature({"Payments"})
    public void testNullWebContentsFailsCreation() {
        Assert.assertNull(defaultBuilder().setWebContents(null).build());
        // Not asserting error because no WebContents to receive the error message and error reason.
    }

    @Test
    @Feature({"Payments"})
    public void testDestroyedWebContentsFailsCreation() {
        WebContents webContents = Mockito.mock(WebContents.class);
        Mockito.doReturn(true).when(webContents).isDestroyed();
        Assert.assertNull(defaultBuilder().setWebContents(webContents).build());
        // Not asserting error because no WebContents to receive the error message and error reason.
    }

    @Test
    @Feature({"Payments"})
    public void testNullClientFailsCreation() {
        Assert.assertNull(defaultBuilder().setPaymentRequestClient(null).build());
        // Not asserting error because no client to receive the error message and error reason.
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testInsecureOriginFailsCreation() {
        Assert.assertNull(defaultBuilder().setOriginSecure(false).build());
        assertErrorAndReason(
                ErrorStrings.NOT_IN_A_SECURE_ORIGIN, PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testNullMethodDataFailsCreation() {
        Assert.assertNull(defaultBuilder().setMethodData(null).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testNullDetailsFailsCreation() {
        Assert.assertNull(defaultBuilder().setPaymentDetailsInit(null).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_DETAILS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testDetailsWithoutIdFailsCreation() {
        Assert.assertNull(defaultBuilder().setPaymentDetailsInitId(null).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_DETAILS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testDetailsWithoutTotalFailsCreation() {
        Assert.assertNull(defaultBuilder().setPaymentDetailsInitTotal(null).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_DETAILS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testNullDetailsFailsUpdateWith() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(false, mIsUserGestureShow);
        assertNoError();
        service.updateWith(null);
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_DETAILS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onPaymentDetailsUpdated(Mockito.any(), Mockito.anyBoolean());
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testDetailsWithIdFailsUpdateWith() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(false, mIsUserGestureShow);
        PaymentDetails details = getDefaultPaymentDetailsUpdate();
        details.id = "testId";
        assertNoError();
        service.updateWith(details);
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_DETAILS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onPaymentDetailsUpdated(Mockito.any(), Mockito.anyBoolean());
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testOnPaymentDetailsUpdatedIsInvoked() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(false, mIsUserGestureShow);
        updateWith(service);
        assertNoError();
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1))
                .onPaymentDetailsUpdated(Mockito.any(), Mockito.anyBoolean());
    }

    @Test
    @Feature({"Payments"})
    public void testNullDetailsFailsContinueShow() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        assertNoError();
        service.updateWith(null);
        assertErrorAndReason(ErrorStrings.INVALID_PAYMENT_DETAILS, PaymentErrorReason.USER_CANCEL);
        verifyContinuedShowWithUpdatedDetails(0);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setNotShown(NotShownReason.USER_CANCEL);
    }

    @Test
    @Feature({"Payments"})
    public void testDetailsWithIdFailsContinueShow() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        assertNoError();
        PaymentDetails details = getDefaultPaymentDetailsUpdate();
        details.id = "testId";
        service.updateWith(details);
        assertErrorAndReason(ErrorStrings.INVALID_PAYMENT_DETAILS, PaymentErrorReason.USER_CANCEL);
        verifyContinuedShowWithUpdatedDetails(0);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setNotShown(NotShownReason.USER_CANCEL);
    }

    @Test
    @Feature({"Payments"})
    public void testDetailsWithErrorFailsContinueShow() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        assertNoError();
        PaymentDetails details = getDefaultPaymentDetailsUpdate();
        details.error = "Error message";
        service.updateWith(details);
        assertErrorAndReason(ErrorStrings.INVALID_STATE, PaymentErrorReason.USER_CANCEL);
        verifyContinuedShowWithUpdatedDetails(0);
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setNotShown(NotShownReason.USER_CANCEL);
    }

    @Test
    @Feature({"Payments"})
    public void testContinueShowWithUpdatedDetailsBrowserErrorFailsPayment() {
        Mockito.doReturn(ErrorStrings.CONTEXT_NOT_FOUND)
                .when(mBrowserPaymentRequest)
                .continueShowWithUpdatedDetails(Mockito.any(), Mockito.anyBoolean());
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        assertNoError();
        updateWith(service);
        assertErrorAndReason(ErrorStrings.CONTEXT_NOT_FOUND, PaymentErrorReason.USER_CANCEL);
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setNotShown(NotShownReason.USER_CANCEL);
    }

    @Test
    @Feature({"Payments"})
    public void testOnShowCalledAndAppsQueriedAndDetailsFinalizedBrowserErrorFailsPayment() {
        Mockito.doReturn(ErrorStrings.WINDOW_NOT_FOUND)
                .when(mBrowserPaymentRequest)
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        queryPaymentApps();
        assertNoError();
        updateWith(service);
        assertErrorAndReason(ErrorStrings.WINDOW_NOT_FOUND, PaymentErrorReason.USER_CANCEL);
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setNotShown(NotShownReason.USER_CANCEL);
    }

    @Test
    @Feature({"Payments"})
    @EnableFeatures({PaymentFeatureList.ANDROID_PAYMENT_INTENTS_OMIT_DEPRECATED_PARAMETERS})
    public void testOmitDeprecatedParametersNoError() {
        PaymentRequestService service = defaultBuilder().build();
        assertNoError();

        show(service);
        assertNoError();
    }

    @Test
    @Feature({"Payments"})
    public void testContinueShowIsInvoked() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        updateWith(service);
        assertNoError();
        verifyContinuedShowWithUpdatedDetails(1);
    }

    @Test
    @Feature({"Payments"})
    public void testCallUpdateWithBeforeShowFailsPayment() {
        PaymentRequestService service = defaultBuilder().build();
        assertNoError();

        updateWith(service);
        assertErrorAndReason(
                ErrorStrings.CANNOT_UPDATE_WITHOUT_SHOW, PaymentErrorReason.USER_CANCEL);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testCallUpdateWithWithoutRequestingAnyInfoFailsPayment() {
        PaymentRequestService service = defaultBuilder().setOptions(new PaymentOptions()).build();
        assertNoError();

        show(service);
        assertNoError();

        updateWith(service);
        assertErrorAndReason(ErrorStrings.INVALID_STATE, PaymentErrorReason.USER_CANCEL);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testCallOnPaymentDetailsNotUpdatedBeforeShowFailsPayment() {
        PaymentRequestService service = defaultBuilder().build();
        assertNoError();

        service.onPaymentDetailsNotUpdated();
        assertErrorAndReason(
                ErrorStrings.CANNOT_UPDATE_WITHOUT_SHOW, PaymentErrorReason.USER_CANCEL);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testOnConnectionErrorFailsPayment() {
        PaymentRequestService service = defaultBuilder().build();
        Assert.assertFalse(mIsOnCloseListenerInvoked);

        service.onConnectionError(null);
        Assert.assertTrue(mIsOnCloseListenerInvoked);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.MOJO_CONNECTION_ERROR);
    }

    @Test
    @Feature({"Payments"})
    public void testNullOptionsFailsCreation() {
        Assert.assertNull(defaultBuilder().setOptions(null).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_OPTIONS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSslErrorFailsCreation() {
        Assert.assertNull(
                defaultBuilder().setInvalidSslCertificateErrorMessage("StubbedError").build());
        assertErrorAndReason(
                "StubbedError", PaymentErrorReason.NOT_SUPPORTED_FOR_INVALID_ORIGIN_OR_SSL);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testDisallowedOriginFailsCreation() {
        Assert.assertNull(defaultBuilder().setOriginAllowedToUseWebPaymentApis(false).build());
        assertErrorAndReason(
                ErrorStrings.PROHIBITED_ORIGIN,
                PaymentErrorReason.NOT_SUPPORTED_FOR_INVALID_ORIGIN_OR_SSL);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testMethodDataNullElementFailsCreation() {
        PaymentMethodData[] methodData = new PaymentMethodData[1];
        Assert.assertNull(defaultBuilder().setMethodData(methodData).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testEmptyMethodNameFailsCreation() {
        PaymentMethodData[] methodData = new PaymentMethodData[1];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = "";
        Assert.assertNull(defaultBuilder().setMethodData(methodData).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testNullMethodNameFailsCreation() {
        PaymentMethodData[] methodData = new PaymentMethodData[1];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = null;
        Assert.assertNull(defaultBuilder().setMethodData(methodData).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testInvalidDetailsFailsCreation() {
        Assert.assertNull(defaultBuilder().setIsPaymentDetailsValid(false).build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_DETAILS,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testNullRawTotalFailsCreation() {
        PaymentRequestSpec spec = Mockito.mock(PaymentRequestSpec.class);
        Mockito.doReturn(null).when(spec).getRawTotal();
        Assert.assertNull(defaultBuilder().setPaymentRequestSpec(spec).build());
        assertErrorAndReason(
                ErrorStrings.TOTAL_REQUIRED, PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testTwoShowsFailService() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        assertErrorAndReason(null, NO_PAYMENT_ERROR);
        assertClosed(false);
        show(service);
        assertErrorAndReason(ErrorStrings.CANNOT_SHOW_TWICE, PaymentErrorReason.USER_CANCEL);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testDefaultParamsMakeCreationSuccess() {
        Assert.assertNull(mPaymentAppServiceDelegate);
        PaymentRequestService service = defaultBuilder().build();
        Assert.assertNotNull(service);
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1)).onSpecValidated(Mockito.notNull());
        assertNoError();
        Assert.assertNotNull(mPaymentAppServiceDelegate);
    }

    @Test
    @Feature({"Payments"})
    public void testCanNotMakePaymentFailsPayment() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        mPaymentAppServiceDelegate.onCanMakePaymentCalculated(false);
        mPaymentAppServiceDelegate.onDoneCreatingPaymentApps(List.of(createDefaultPaymentApp()));
        assertErrorAndReason(ErrorStrings.USER_CANCELLED, PaymentErrorReason.USER_CANCEL);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setNotShown(NotShownReason.NO_SUPPORTED_PAYMENT_METHOD);
    }

    @Test
    @Feature({"Payments"})
    public void testNoPaymentAppFailsPayment() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        mPaymentAppServiceDelegate.onDoneCreatingPaymentApps(List.of());
        assertErrorAndReason(ErrorStrings.USER_CANCELLED, PaymentErrorReason.USER_CANCEL);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setNotShown(NotShownReason.NO_SUPPORTED_PAYMENT_METHOD);
    }

    @Test
    @Feature({"Payments"})
    public void testCannotShowInBackgroundTab() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        Mockito.doReturn(ErrorStrings.CANNOT_SHOW_IN_BACKGROUND_TAB)
                .when(mBrowserPaymentRequest)
                .showOrSkipAppSelector(Mockito.anyBoolean(), Mockito.any(), Mockito.anyBoolean());
        mPaymentAppServiceDelegate.onCanMakePaymentCalculated(true);
        mPaymentAppServiceDelegate.onDoneCreatingPaymentApps(List.of(createDefaultPaymentApp()));
        assertErrorAndReason(
                ErrorStrings.CANNOT_SHOW_IN_BACKGROUND_TAB, PaymentErrorReason.USER_CANCEL);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setNotShown(NotShownReason.BACKGROUND_TAB);
    }

    @Test
    @Feature({"Payments"})
    public void testAppSelectorIsTriggeredOnShownAndAppsQueried() {
        PaymentRequestService service = defaultBuilder().build();
        verifyShowAppSelector(0);
        show(service);
        verifyShowAppSelector(0);
        queryPaymentApps();
        verifyShowAppSelector(1);
    }

    @Test
    @Feature({"Payments"})
    public void testUiIsNotifiedOfPendingAppsOnShownAndAppsQueried() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .notifyPaymentUiOfPendingApps(Mockito.any());
        Assert.assertNull(mNotifiedPendingApps);
        queryPaymentApps();
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1))
                .notifyPaymentUiOfPendingApps(Mockito.any());
        Assert.assertEquals(1, mNotifiedPendingApps.size());
    }

    @Test
    @Feature({"Payments"})
    public void testAppSelectorIsNotTriggeredOnAppsQueriedOnly() {
        PaymentRequestService service = defaultBuilder().build();
        queryPaymentApps();
        verifyShowAppSelector(0);
        show(service);
        verifyShowAppSelector(1);
    }

    @Test
    @Feature({"Payments"})
    public void testNoPaymentAppFailsPayment_appsQueriedBeforeShow() {
        PaymentRequestService service = defaultBuilder().build();
        mPaymentAppServiceDelegate.onDoneCreatingPaymentApps(List.of());
        show(service);
        assertErrorAndReason(ErrorStrings.USER_CANCELLED, PaymentErrorReason.USER_CANCEL);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setNotShown(NotShownReason.NO_SUPPORTED_PAYMENT_METHOD);
    }

    @Test
    @Feature({"Payments"})
    public void testInvokeUiSkipMethodOnShownAndAppsQueried() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
        queryPaymentApps();
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1))
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
    }

    @Test
    @Feature({"Payments"})
    public void testWaitingForUpdatedDetailsDeterUiSkipMethod() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
        queryPaymentApps();
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
        updateWith(service);
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1))
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
    }

    @Test
    @Feature({"Payments"})
    public void testQueryFinishCanTriggerUiSkipped() {
        PaymentRequestService service = defaultBuilder().build();
        service.show(true, mIsUserGestureShow);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
        updateWith(service);
        Mockito.verify(mBrowserPaymentRequest, Mockito.never())
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
        queryPaymentApps();
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1))
                .onShowCalledAndAppsQueriedAndDetailsFinalized();
    }

    @Test
    @Feature({"Payments"})
    public void testCloseTeardownResources() {
        PaymentRequestService service = defaultBuilder().build();
        Mockito.verify(mBrowserPaymentRequest, Mockito.never()).close();
        assertClosed(false);
        service.close();
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1)).close();
        assertClosed(true);
    }

    @Test
    @Feature({"Payments"})
    public void testCloseByRenderer() {
        PaymentRequestService service = defaultBuilder().build();
        service.closeByRenderer();
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1)).close();
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.MOJO_RENDERER_CLOSING);
    }

    @Test
    @Feature({"Payments"})
    public void testComplete() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        service.complete(PaymentComplete.SUCCESS);
        Mockito.verify(mBrowserPaymentRequest, Mockito.times(1))
                .complete(Mockito.eq(PaymentComplete.SUCCESS), Mockito.any());
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setCompleted();
    }

    @Test
    @Feature({"Payments"})
    public void testInvalidRetryErrorsFailsPayment() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        service.retry(null);
        assertErrorAndReason(
                ErrorStrings.INVALID_VALIDATION_ERRORS, PaymentErrorReason.USER_CANCEL);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testOnlyOneServiceCanBeShownGlobally() {
        PaymentRequestService service1 = defaultBuilder().build();
        show(service1);
        assertNoError();
        JourneyLogger journeyLogger2 = Mockito.mock(JourneyLogger.class);
        PaymentRequestService service2 = defaultBuilder().setJourneyLogger(journeyLogger2).build();
        show(service2);
        assertErrorAndReason(ErrorStrings.ANOTHER_UI_SHOWING, PaymentErrorReason.ALREADY_SHOWING);
        Mockito.verify(journeyLogger2, Mockito.times(1))
                .setNotShown(NotShownReason.ALREADY_SHOWING);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcCanOnlyBeRequestedAlone_success() {
        Assert.assertNotNull(defaultBuilder().setOnlySpcMethodWithoutPaymentOptions().build());
    }

    @Test
    @Feature({"Payments"})
    public void testSpcCanOnlyBeRequestedAlone_failedForHavingOptions() {
        PaymentOptions options = new PaymentOptions();
        options.requestShipping = true;
        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setOptions(options)
                        .build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcCanOnlyBeRequestedAlone_failedForMultipleMethods() {
        PaymentMethodData[] methodData = new PaymentMethodData[2];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[0].securePaymentConfirmation = new SecurePaymentConfirmationRequest();
        methodData[1] = new PaymentMethodData();
        methodData[1].supportedMethod = "https://www.chromium.org";

        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setMethodData(methodData)
                        .build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcCanOnlyBeRequestedAlone_failedForDuplicateSpcMethods() {
        PaymentMethodData[] methodData = new PaymentMethodData[2];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[0].securePaymentConfirmation = new SecurePaymentConfirmationRequest();
        methodData[1] = new PaymentMethodData();
        methodData[1].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[1].securePaymentConfirmation = new SecurePaymentConfirmationRequest();

        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setMethodData(methodData)
                        .build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcEnabled_failedForNullSpcData() {
        // When SPC is enabled, the renderer must pass a non-null SPC object.
        PaymentMethodData[] methodData = new PaymentMethodData[1];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[0].securePaymentConfirmation = null;

        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setMethodData(methodData)
                        .build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcCanOnlyBeRequestedAlone_allowsNullPayeeOrigin() {
        // If a valid payeeName is passed, then payeeOrigin is not needed.
        Assert.assertNotNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setPayeeName("Merchant Shop")
                        .setPayeeOrigin(null)
                        .build());
    }

    @Test
    @Feature({"Payments"})
    public void testSpcCanOnlyBeRequestedAlone_failedForJniValidationError() {
        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setSecurePaymentConfirmationValidationError(
                                SecurePaymentConfirmationRequestValidationError
                                        .CREDENTIAL_IDS_REQUIRED)
                        .build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcLocaleMismatch_returnsNotSupported() {
        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setSecurePaymentConfirmationValidationError(
                                SecurePaymentConfirmationRequestValidationError
                                        .LOCALE_DOES_NOT_MATCH)
                        .build());
        assertErrorAndReason(
                ErrorStrings.SPC_LOCALE_DOES_NOT_MATCH, PaymentErrorReason.NOT_SUPPORTED);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testSpcWebAuthnExtensionsNotSupported_returnsNotSupported() {
        Assert.assertNull(
                defaultBuilder()
                        .setOnlySpcMethodWithoutPaymentOptions()
                        .setSecurePaymentConfirmationValidationError(
                                SecurePaymentConfirmationRequestValidationError
                                        .WEB_AUTHN_EXTENSIONS_NOT_SUPPORTED)
                        .build());
        assertErrorAndReason(
                ErrorStrings.WEB_AUTHN_EXTENSIONS_NOT_SUPPORTED, PaymentErrorReason.NOT_SUPPORTED);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    @DisableFeatures({PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION})
    public void testSpcConstraintsBypassedWhenDisabled() {
        // When SPC is disabled, it should be successfully initialized even if:
        // 1. It is not the only payment method.
        // 2. Payment options (like shipping) are requested.
        // Note: securePaymentConfirmation must be null when the feature is disabled.
        PaymentOptions options = new PaymentOptions();
        options.requestShipping = true;

        PaymentMethodData[] methodData = new PaymentMethodData[2];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = "https://www.chromium.org";
        methodData[1] = new PaymentMethodData();
        methodData[1].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[1].securePaymentConfirmation = null;

        Assert.assertNotNull(
                defaultBuilder().setMethodData(methodData).setOptions(options).build());
        assertNoError();
    }

    @Test
    @Feature({"Payments"})
    @DisableFeatures({PaymentFeatureList.SECURE_PAYMENT_CONFIRMATION})
    public void testSpcDisabled_failedWhenNonNullSpcOverwrittenByNullSpc() {
        PaymentMethodData[] methodData = new PaymentMethodData[2];
        methodData[0] = new PaymentMethodData();
        methodData[0].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[0].securePaymentConfirmation = new SecurePaymentConfirmationRequest();
        methodData[1] = new PaymentMethodData();
        methodData[1].supportedMethod = MethodStrings.SECURE_PAYMENT_CONFIRMATION;
        methodData[1].securePaymentConfirmation = null;

        Assert.assertNull(
                defaultBuilder()
                        .setMethodData(methodData)
                        .setOptions(new PaymentOptions())
                        .build());
        assertErrorAndReason(
                ErrorStrings.INVALID_PAYMENT_METHODS_OR_DATA,
                PaymentErrorReason.INVALID_DATA_FROM_RENDERER);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INVALID_DATA_FROM_RENDERER);
    }

    @Test
    @Feature({"Payments"})
    public void testActivationlessShow() {
        PaymentRequestWebContentsDataJni.setInstanceForTesting(mWebContentsDataJniMock);
        // The first show() with no user gesture is allowed.
        mIsUserGestureShow = false;
        PaymentRequestService service = defaultBuilder().setOptions(new PaymentOptions()).build();
        show(service);
        assertNoError();
        assertClosed(false);
        service.close();
        assertClosed(true);

        Mockito.verify(mWebContentsDataJniMock, Mockito.times(1))
                .recordActivationlessShow(Mockito.any());
        Mockito.doReturn(true).when(mWebContentsDataJniMock).hadActivationlessShow(Mockito.any());

        // A second show() with no user gesture is not allowed.
        service = defaultBuilder().setOptions(new PaymentOptions()).build();
        show(service);
        assertErrorAndReason(
                ErrorStrings.CANNOT_SHOW_WITHOUT_USER_ACTIVATION,
                PaymentErrorReason.USER_ACTIVATION_REQUIRED);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setNotShown(NotShownReason.USER_ACTIVATION_REQUIRED);
        resetErrorMessageAndCloseState();

        // A following show() with a user gesture is allowed.
        mIsUserGestureShow = true;
        service = defaultBuilder().setOptions(new PaymentOptions()).build();
        show(service);
        assertNoError();
        assertClosed(false);
        service.close();
        assertClosed(true);

        Mockito.verify(mWebContentsDataJniMock, Mockito.times(1))
                .recordActivationlessShow(Mockito.any());
    }

    @Test
    @Feature({"Payments"})
    public void disconnectFromClientWithDebugMessage_userCancelPaymentErrorReason() {
        PaymentRequestService service =
                defaultBuilder().setOnlySpcMethodWithoutPaymentOptions().build();

        service.disconnectFromClientWithDebugMessage(
                ErrorStrings.USER_CANCELLED, PaymentErrorReason.USER_CANCEL);

        assertErrorAndReason(ErrorStrings.USER_CANCELLED, PaymentErrorReason.USER_CANCEL);
    }

    @Test
    @Feature({"Payments"})
    public void testSetPrefsCanMakePayment() {
        PaymentRequestService service = defaultBuilder().setPrefsCanMakePayment(true).build();
        Assert.assertTrue(service.prefsCanMakePayment());

        service = defaultBuilder().setPrefsCanMakePayment(false).build();
        Assert.assertFalse(service.prefsCanMakePayment());
    }

    @Test
    @Feature({"Payments"})
    public void testCanMakePayment_whenPrefIsDisabled() {
        PaymentRequestService service = defaultBuilder().setPrefsCanMakePayment(false).build();
        service.canMakePayment();
        // The pref is disabled, so the response should be true even if the app factory reports
        // false for canMakePayment and returns no apps.
        mPaymentAppServiceDelegate.onCanMakePaymentCalculated(false);
        mPaymentAppServiceDelegate.onDoneCreatingPaymentApps(List.of());
        Assert.assertEquals(
                "PaymentRequest.canMakePayment() should return true when the pref is disabled.",
                CanMakePaymentQueryResult.CAN_MAKE_PAYMENT,
                mSentCanMakePayment);
    }

    @Test
    @Feature({"Payments"})
    public void testOnInstrumentAbortResult_success() {
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        service.onInstrumentAbortResult(true);
        Assert.assertTrue(mIsAbortedSuccessfully);
        assertClosed(true);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.ABORTED_BY_MERCHANT);
    }

    @Test
    @Feature({"Payments"})
    public void testOnInstrumentDetailsError_userCancel() {
        int[] userCancelResponses = {
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_EVENT_REJECT,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_HANDLER_WINDOW_CLOSING
        };
        for (int error : userCancelResponses) {
            PaymentRequestService service = defaultBuilder().build();
            Mockito.doReturn(true).when(mBrowserPaymentRequest).hasSkippedAppSelector();
            service.onInstrumentDetailsError(error, "User cancel");
            assertErrorAndReason("User cancel", PaymentErrorReason.USER_CANCEL);
            Mockito.verify(mJourneyLogger, Mockito.times(1))
                    .setAborted(AbortReason.ABORTED_BY_USER);
            resetErrorMessageAndCloseState();
        }
    }

    @Test
    @Feature({"Payments"})
    public void testOnInstrumentDetailsError_appError() {
        int[] appErrorResponses = {
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_EVENT_INTERNAL_ERROR,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_EVENT_BROWSER_ERROR,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_EVENT_NO_RESPONSE,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_EVENT_SERVICE_WORKER_ERROR,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_EVENT_TIMEOUT,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_HANDLER_ACTIVITY_DIED,
            org.chromium.payments.mojom.PaymentEventResponseType
                    .PAYMENT_HANDLER_FAIL_TO_LOAD_MAIN_FRAME,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_HANDLER_INSTALL_FAILED,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYER_NAME_EMPTY,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYER_EMAIL_EMPTY,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYER_PHONE_EMPTY,
            org.chromium.payments.mojom.PaymentEventResponseType.SHIPPING_ADDRESS_INVALID,
            org.chromium.payments.mojom.PaymentEventResponseType.SHIPPING_OPTION_EMPTY,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_DETAILS_ABSENT,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_DETAILS_NOT_OBJECT,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_DETAILS_STRINGIFY_ERROR,
            org.chromium.payments.mojom.PaymentEventResponseType.PAYMENT_METHOD_NAME_EMPTY
        };
        for (int error : appErrorResponses) {
            PaymentRequestService service = defaultBuilder().build();
            Mockito.doReturn(true).when(mBrowserPaymentRequest).hasSkippedAppSelector();
            service.onInstrumentDetailsError(error, "App error");
            assertErrorAndReason("App error", PaymentErrorReason.PAYMENT_APP_ERROR);
            Mockito.verify(mJourneyLogger, Mockito.times(1))
                    .setAborted(AbortReason.INSTRUMENT_DETAILS_ERROR);
            resetErrorMessageAndCloseState();
        }
    }

    @Test
    @Feature({"Payments"})
    public void testOnInstrumentDetailsError_notAllowed() {
        PaymentRequestService service = defaultBuilder().build();
        Mockito.doReturn(true).when(mBrowserPaymentRequest).hasSkippedAppSelector();

        service.onInstrumentDetailsError(
                org.chromium.payments.mojom.PaymentEventResponseType
                        .PAYMENT_HANDLER_INSECURE_NAVIGATION,
                "Insecure");
        assertErrorAndReason("Insecure", PaymentErrorReason.NOT_ALLOWED_ERROR);
        Mockito.verify(mJourneyLogger, Mockito.times(1))
                .setAborted(AbortReason.INSTRUMENT_DETAILS_ERROR);
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindow_noPaymentFlow() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        Assert.assertNull(PaymentRequestService.openPaymentHandlerWindow(targetUrl));
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindow_noAppInvoked() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        PaymentRequestService service = defaultBuilder().build();
        show(service);
        Assert.assertNull(PaymentRequestService.openPaymentHandlerWindow(targetUrl));
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindow_nativeAppInvoked() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        PaymentRequestService service = defaultBuilder().build();
        show(service);

        AndroidPaymentApp nativeApp = Mockito.mock(AndroidPaymentApp.class);
        Mockito.doReturn(PaymentAppType.NATIVE_MOBILE_APP).when(nativeApp).getPaymentAppType();
        Mockito.doReturn("alice.example.app").when(nativeApp).packageName();
        service.invokePaymentApp(nativeApp, Mockito.mock(PaymentResponseHelperInterface.class));

        // A request to open the payment handler window should be denied because the invoked app
        // is not a service worker app.
        Assert.assertNull(PaymentRequestService.openPaymentHandlerWindow(targetUrl));
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindow_sameOrigin() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        PaymentRequestService service = defaultBuilder().build();
        show(service);

        PaymentApp swAppSameOrigin = Mockito.mock(PaymentApp.class);
        Mockito.doReturn(PaymentAppType.SERVICE_WORKER_APP)
                .when(swAppSameOrigin)
                .getPaymentAppType();
        Mockito.doReturn("https://alice.example/scope").when(swAppSameOrigin).getIdentifier();
        service.invokePaymentApp(
                swAppSameOrigin, Mockito.mock(PaymentResponseHelperInterface.class));

        WebContents mockWebContents = Mockito.mock(WebContents.class);
        Mockito.doReturn(mockWebContents)
                .when(mBrowserPaymentRequest)
                .openPaymentHandlerWindow(
                        Mockito.eq(targetUrl), Mockito.anyLong(), Mockito.isNull());

        Assert.assertEquals(
                mockWebContents, PaymentRequestService.openPaymentHandlerWindow(targetUrl));
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindowWithPreferredHeight() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        PaymentRequestService service = defaultBuilder().build();
        show(service);

        PaymentApp swAppSameOrigin = Mockito.mock(PaymentApp.class);
        Mockito.doReturn(PaymentAppType.SERVICE_WORKER_APP)
                .when(swAppSameOrigin)
                .getPaymentAppType();
        Mockito.doReturn("https://alice.example/scope").when(swAppSameOrigin).getIdentifier();
        service.invokePaymentApp(
                swAppSameOrigin, Mockito.mock(PaymentResponseHelperInterface.class));

        WebContents mockWebContents = Mockito.mock(WebContents.class);
        Mockito.doReturn(mockWebContents)
                .when(mBrowserPaymentRequest)
                .openPaymentHandlerWindow(
                        Mockito.eq(targetUrl), Mockito.anyLong(), Mockito.eq(400));

        Assert.assertEquals(
                mockWebContents,
                PaymentRequestService.openPaymentHandlerWindowWithPreferredHeight(
                        targetUrl, /* preferredHeightCssPx= */ 400));
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindowWithoutPreferredHeight_usesDefault() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        PaymentRequestService service = defaultBuilder().build();
        show(service);

        PaymentApp swAppSameOrigin = Mockito.mock(PaymentApp.class);
        Mockito.doReturn(PaymentAppType.SERVICE_WORKER_APP)
                .when(swAppSameOrigin)
                .getPaymentAppType();
        Mockito.doReturn("https://alice.example/scope").when(swAppSameOrigin).getIdentifier();
        service.invokePaymentApp(
                swAppSameOrigin, Mockito.mock(PaymentResponseHelperInterface.class));

        WebContents mockWebContents = Mockito.mock(WebContents.class);
        Mockito.doReturn(mockWebContents)
                .when(mBrowserPaymentRequest)
                .openPaymentHandlerWindow(
                        Mockito.eq(targetUrl),
                        Mockito.anyLong(),
                        Mockito.eq(
                                PaymentRequestService
                                        .DEFAULT_PAYMENT_HANDLER_CONTENT_HEIGHT_CSS_PX));

        Assert.assertEquals(
                mockWebContents,
                PaymentRequestService.openPaymentHandlerWindowWithPreferredHeight(
                        targetUrl, /* preferredHeightCssPx= */ null));
    }

    @Test
    @Feature({"Payments"})
    public void testOpenPaymentHandlerWindow_crossOrigin() {
        GURL targetUrl = new GURL("https://alice.example/pay");
        PaymentRequestService service = defaultBuilder().build();
        show(service);

        PaymentApp swAppCrossOrigin = Mockito.mock(PaymentApp.class);
        Mockito.doReturn(PaymentAppType.SERVICE_WORKER_APP)
                .when(swAppCrossOrigin)
                .getPaymentAppType();
        Mockito.doReturn("https://bob.example/scope").when(swAppCrossOrigin).getIdentifier();
        service.invokePaymentApp(
                swAppCrossOrigin, Mockito.mock(PaymentResponseHelperInterface.class));

        // A request to open the payment handler window should be denied because the invoked app
        // has a different origin scope than the target URL.
        Assert.assertNull(PaymentRequestService.openPaymentHandlerWindow(targetUrl));
    }

    @Test
    @Feature({"Payments"})
    public void testCanMakePayment_recordsToJourneyLogger() {
        PaymentRequestService service = defaultBuilder().build();
        service.canMakePayment();
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setCanMakePaymentCalled();
    }

    @Test
    @Feature({"Payments"})
    public void testHasEnrolledInstrument_recordsToJourneyLogger() {
        PaymentRequestService service = defaultBuilder().build();
        service.hasEnrolledInstrument();
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setHasEnrolledInstrumentCalled();
    }

    @Test
    @Feature({"Payments"})
    public void testInitiatedInCrossSiteIframe_recordsToJourneyLogger() {
        RenderFrameHost mainFrame = Mockito.mock(RenderFrameHost.class);
        Mockito.doReturn(JUnitTestGURLs.URL_1).when(mainFrame).getLastCommittedURL();
        PaymentRequestServiceBuilder builder = defaultBuilder();
        Mockito.doReturn(false).when(builder.getRenderFrameHost()).isOutermostMainFrame();
        Mockito.doReturn(mainFrame).when(builder.getRenderFrameHost()).getMainFrame();
        builder.setFrameOrigin(JUnitTestGURLs.URL_2);
        builder.build();
        Mockito.verify(mJourneyLogger, Mockito.times(1)).setInitiatedInCrossSiteIframe();
    }

    @Test
    @Feature({"Payments"})
    public void testOpaqueOriginFailsCreation() {
        org.chromium.url.Origin opaqueOrigin = Mockito.mock(org.chromium.url.Origin.class);
        Mockito.doReturn(true).when(opaqueOrigin).isOpaque();

        PaymentRequestService service =
                defaultBuilder().setRenderFrameHostLastCommittedOrigin(opaqueOrigin).build();
        Assert.assertNull(service);
        Assert.assertEquals(
                PaymentErrorReason.NOT_SUPPORTED_FOR_INVALID_ORIGIN_OR_SSL, mSentErrorReason);
        Assert.assertEquals(ErrorStrings.PROHIBITED_SANDBOX_OR_OPAQUE_ORIGIN, mSentErrorMessage);
    }

    @Test
    @Feature({"Payments"})
    @DisableFeatures({PaymentFeatureList.PAYMENT_REQUEST_REJECT_OPAQUE_ORIGINS})
    public void testOpaqueOriginAllowedWhenRejectOpaqueOriginsDisabled() {
        org.chromium.url.Origin opaqueOrigin = Mockito.mock(org.chromium.url.Origin.class);
        Mockito.doReturn(true).when(opaqueOrigin).isOpaque();

        PaymentRequestService service =
                defaultBuilder().setRenderFrameHostLastCommittedOrigin(opaqueOrigin).build();
        Assert.assertNotNull(service);
    }
}
