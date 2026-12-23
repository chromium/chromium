// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments.ui;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.spy;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.autofill.AutofillAddress;
import org.chromium.chrome.browser.autofill.PersonalDataManager;
import org.chromium.chrome.browser.autofill.PersonalDataManagerFactory;
import org.chromium.chrome.browser.payments.PaymentPreferencesUtil;
import org.chromium.chrome.browser.payments.SettingsAutofillAndPaymentsObserver;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.TestProfile;
import org.chromium.components.payments.JourneyLogger;
import org.chromium.components.payments.PaymentApp;
import org.chromium.components.payments.PaymentRequestParams;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.WebContents;
import org.chromium.payments.mojom.PaymentComplete;

import java.util.Collections;

/** Unit tests for {@link PaymentUiService}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PaymentUiServiceTest {
    private static final String PAYMENT_APP_ID = "test-payment-app-id";
    private static final long INITIAL_LAST_USE_DATE = 1000L;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private PaymentUiService.Delegate mDelegate;
    @Mock private PaymentRequestParams mParams;
    @Mock private WebContents mWebContents;
    @Mock private JourneyLogger mJourneyLogger;
    @Mock private PersonalDataManager mPersonalDataManager;
    @Mock private PaymentApp mPaymentApp;
    @Mock private Runnable mOnUiCompleted;
    @Mock private AutofillAddress mAddress;

    private final TestProfile mProfile = TestProfile.createRegular("Default");
    private PaymentUiService mPaymentUiService;

    @Before
    public void setUp() {
        Profile.setProfileFromWebContentsForTesting(mProfile);
        UserPrefs.setPrefServiceForTesting(mProfile, PrefService.createForTesting());
        PersonalDataManagerFactory.setInstanceForTesting(mPersonalDataManager);
        when(mWebContents.getTitle()).thenReturn("Merchant");
        when(mPaymentApp.getIdentifier()).thenReturn(PAYMENT_APP_ID);
        when(mPaymentApp.canPreselect()).thenReturn(true);

        PaymentPreferencesUtil.setPaymentAppUseCountForTest(mProfile, PAYMENT_APP_ID, 2);
        PaymentPreferencesUtil.setPaymentAppLastUseDate(
                mProfile, PAYMENT_APP_ID, INITIAL_LAST_USE_DATE);

        mPaymentUiService =
                new PaymentUiService(
                        mDelegate,
                        mParams,
                        mWebContents,
                        /* isOffTheRecord= */ false,
                        mJourneyLogger,
                        "https://example.test");
        mPaymentUiService.setPaymentApps(Collections.singletonList(mPaymentApp));
    }

    @After
    public void tearDown() {
        mPaymentUiService.close();
    }

    @Test
    public void testOnPaymentRequestComplete_SuccessUpdatesPaymentAppUsageStats() {
        long timeBefore = System.currentTimeMillis();

        mPaymentUiService.onPaymentRequestComplete(PaymentComplete.SUCCESS, mOnUiCompleted);

        assertEquals(3, PaymentPreferencesUtil.getPaymentAppUseCount(mProfile, PAYMENT_APP_ID));
        assertTrue(
                PaymentPreferencesUtil.getPaymentAppLastUseDate(mProfile, PAYMENT_APP_ID)
                        >= timeBefore);
        verify(mOnUiCompleted).run();
    }

    @Test
    public void testOnPaymentRequestComplete_UnknownUpdatesPaymentAppUsageStats() {
        long timeBefore = System.currentTimeMillis();

        mPaymentUiService.onPaymentRequestComplete(PaymentComplete.UNKNOWN, mOnUiCompleted);

        assertEquals(3, PaymentPreferencesUtil.getPaymentAppUseCount(mProfile, PAYMENT_APP_ID));
        assertTrue(
                PaymentPreferencesUtil.getPaymentAppLastUseDate(mProfile, PAYMENT_APP_ID)
                        >= timeBefore);
        verify(mOnUiCompleted).run();
    }

    @Test
    public void testOnPaymentRequestComplete_FailDoesNotUpdatePaymentAppUsageStats() {
        mPaymentUiService.onPaymentRequestComplete(PaymentComplete.FAIL, mOnUiCompleted);

        assertEquals(2, PaymentPreferencesUtil.getPaymentAppUseCount(mProfile, PAYMENT_APP_ID));
        assertEquals(
                INITIAL_LAST_USE_DATE,
                PaymentPreferencesUtil.getPaymentAppLastUseDate(mProfile, PAYMENT_APP_ID));
        verify(mOnUiCompleted).run();
    }

    @Test
    public void testClose_ProfileShutdownStarted() {
        TestProfile profile = spy(TestProfile.createRegular("Profile 1"));
        Profile.setProfileFromWebContentsForTesting(profile);
        UserPrefs.setPrefServiceForTesting(profile, PrefService.createForTesting());
        PaymentUiService paymentUiService = createPaymentUiService(/* isOffTheRecord= */ false);
        paymentUiService.setPaymentApps(Collections.singletonList(mPaymentApp));
        // Get the observer before shutdown starts, because getForProfile() asserts after that.
        SettingsAutofillAndPaymentsObserver observer =
                SettingsAutofillAndPaymentsObserver.getForProfile(profile);
        assertEquals(1, observer.getObserverCountForTesting());
        doReturn(true).when(profile).shutdownStarted();

        // Must not access Profile keyed data, which asserts that the Profile is not shutting down.
        // This relies on Java assertions, which are enabled in Robolectric tests.
        paymentUiService.close();

        assertEquals(0, observer.getObserverCountForTesting());
    }

    @Test
    public void testClose_IncognitoUnregistersFromOriginalProfileInstance() {
        TestProfile incognito = mProfile.getOrCreatePrimaryOtrProfile();
        Profile.setProfileFromWebContentsForTesting(incognito);
        UserPrefs.setPrefServiceForTesting(incognito, PrefService.createForTesting());
        PaymentUiService paymentUiService = createPaymentUiService(/* isOffTheRecord= */ true);
        paymentUiService.setPaymentApps(Collections.singletonList(mPaymentApp));
        SettingsAutofillAndPaymentsObserver observer =
                SettingsAutofillAndPaymentsObserver.getForProfile(mProfile);
        // mPaymentUiService from setUp() and the incognito service share the instance.
        assertEquals(2, observer.getObserverCountForTesting());

        // The original Profile's instance outlives the OTR Profile, so close() must unregister.
        paymentUiService.close();

        assertEquals(1, observer.getObserverCountForTesting());
    }

    @Test
    public void testOnAddressUpdated_IgnoredAfterClose() {
        PaymentUiService paymentUiService = createPaymentUiService(/* isOffTheRecord= */ false);
        paymentUiService.setPaymentApps(Collections.singletonList(mPaymentApp));
        // Notifications are posted, so they can be delivered after close().
        SettingsAutofillAndPaymentsObserver.getForProfile(mProfile)
                .notifyOnAddressUpdated(mAddress);
        paymentUiService.close();

        ShadowLooper.idleMainLooper();

        // mPaymentUiService from setUp() is still open and handles the address once.
        verify(mAddress).setShippingAddressLabelWithCountry();
    }

    private PaymentUiService createPaymentUiService(boolean isOffTheRecord) {
        return new PaymentUiService(
                mDelegate,
                mParams,
                mWebContents,
                isOffTheRecord,
                mJourneyLogger,
                "https://example.test");
    }
}
