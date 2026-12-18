// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.payments;

import static com.google.common.truth.Truth.assertThat;

import android.app.Activity;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageInfo;
import android.content.pm.ResolveInfo;
import android.content.pm.ServiceInfo;
import android.content.pm.Signature;
import android.os.Bundle;

import androidx.appcompat.app.AlertDialog;
import androidx.test.annotation.UiThreadTest;
import androidx.test.filters.SmallTest;

import org.junit.After;
import org.junit.Before;
import org.junit.BeforeClass;
import org.junit.ClassRule;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentMatcher;
import org.mockito.ArgumentMatchers;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseActivityTestRule;
import org.chromium.base.test.BaseJUnit4ClassRunner;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.Features;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorSupplier;
import org.chromium.components.payments.AndroidPaymentAppFinder;
import org.chromium.components.payments.AppCreationFailureReason;
import org.chromium.components.payments.CSPChecker;
import org.chromium.components.payments.PackageManagerDelegate;
import org.chromium.components.payments.PaymentApp;
import org.chromium.components.payments.PaymentAppFactoryDelegate;
import org.chromium.components.payments.PaymentAppFactoryParams;
import org.chromium.components.payments.PaymentFeatureList;
import org.chromium.components.payments.PaymentManifestDownloader;
import org.chromium.components.payments.PaymentManifestParser;
import org.chromium.components.payments.PaymentManifestParser.PaymentMethodManifest;
import org.chromium.components.payments.WebAppManifestSection;
import org.chromium.components.payments.WebPaymentsWebDataService;
import org.chromium.components.payments.intent.WebPaymentIntentHelper;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.NativeLibraryTestUtils;
import org.chromium.payments.mojom.PaymentMethodData;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.insets.InsetObserver;
import org.chromium.ui.test.util.BlankUiTestActivity;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Tests for the native Android payment app finder. */
@RunWith(BaseJUnit4ClassRunner.class)
@Batch(AndroidPaymentAppFinderUnitTest.PAYMENTS_BROWSER_UNIT_TESTS)
@Features.DisableFeatures({PaymentFeatureList.ANDROID_PAYMENT_INTENTS_OMIT_DEPRECATED_PARAMETERS})
public class AndroidPaymentAppFinderUnitTest {
    // Collection of payments unit tests that require the browser process to be initialized.
    static final String PAYMENTS_BROWSER_UNIT_TESTS = "PaymentsBrowserUnitTests";
    private static final IntentArgumentMatcher sPayIntentArgumentMatcher =
            new IntentArgumentMatcher(new Intent("org.chromium.intent.action.PAY"));

    @ClassRule
    public static BaseActivityTestRule<BlankUiTestActivity> sActivityTestRule =
            new BaseActivityTestRule<>(BlankUiTestActivity.class);

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WebPaymentsWebDataService mWebPaymentsWebDataService;
    @Mock private PaymentManifestDownloader mPaymentManifestDownloader;
    @Mock private PaymentManifestParser mPaymentManifestParser;
    @Mock private PackageManagerDelegate mPackageManagerDelegate;
    @Mock private InsetObserver mInsetObserver;
    @Mock private TabModelSelector mTabModelSelector;
    @Mock private PaymentAppFactoryParams mParams;
    @Mock private WebContents mWebContents;
    @Mock private PaymentAppFactoryDelegate mDelegate;

    private WindowAndroid mWindowAndroid;

    @BeforeClass
    public static void setupSuite() {
        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        sActivityTestRule.launchActivity(null);
    }

    @Before
    public void setUp() {
        mWindowAndroid =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            Activity activity = sActivityTestRule.getActivity();
                            return new ActivityWindowAndroid(
                                    activity,
                                    /* listenToActivityState= */ true,
                                    IntentRequestTracker.createFromActivity(activity),
                                    mInsetObserver,
                                    /* occlusionTrackingAllowed= */ true);
                        });

        NativeLibraryTestUtils.loadNativeLibraryAndInitBrowserProcess();
        Mockito.when(mParams.prefsCanMakePayment()).thenReturn(true);
        Mockito.when(mDelegate.getParams()).thenReturn(mParams);
    }

    @After
    public void tearDown() throws Exception {
        AndroidPaymentAppFinder.bypassIsReadyToPayServiceInTest(false);

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mWindowAndroid.destroy();
                });
    }

    /** Argument matcher that matches Intents using |filterEquals| method. */
    private static class IntentArgumentMatcher implements ArgumentMatcher<Intent> {
        private final Intent mIntent;

        public IntentArgumentMatcher(Intent intent) {
            mIntent = intent;
        }

        @Override
        public boolean matches(Intent other) {
            return mIntent.filterEquals(other);
        }

        @Override
        public String toString() {
            return mIntent.toString();
        }
    }

    private PaymentAppFactoryDelegate findApps(
            String[] methodNames,
            PaymentManifestDownloader downloader,
            PaymentManifestParser parser,
            PackageManagerDelegate packageManagerDelegate) {
        return findApps(
                methodNames,
                downloader,
                parser,
                packageManagerDelegate,
                /* bypassIsReadyToPayService= */ true);
    }

    private PaymentAppFactoryDelegate findApps(
            String[] methodNames,
            PaymentManifestDownloader downloader,
            PaymentManifestParser parser,
            PackageManagerDelegate packageManagerDelegate,
            boolean bypassIsReadyToPayService) {
        Map<String, PaymentMethodData> methodData = new HashMap<>();
        for (String methodName : methodNames) {
            PaymentMethodData data = new PaymentMethodData();
            data.supportedMethod = methodName;
            data.stringifiedData = "{\"key\":\"value\"}";
            methodData.put(methodName, data);
        }
        TabModelSelectorSupplier.setInstanceForTesting(mTabModelSelector);
        Mockito.when(mTabModelSelector.isIncognitoSelected()).thenReturn(false);
        Mockito.when(mWebContents.getTopLevelNativeWindow()).thenReturn(mWindowAndroid);
        Mockito.when(mParams.getWebContents()).thenReturn(mWebContents);
        Mockito.when(mParams.getId()).thenReturn("id");
        Mockito.when(mParams.getMethodData()).thenReturn(methodData);
        Mockito.when(mParams.getTopLevelOrigin()).thenReturn("https://chromium.org");
        Mockito.when(mParams.getPaymentRequestOrigin()).thenReturn("https://chromium.org");
        Mockito.when(mParams.getCertificateChain()).thenReturn(null);
        Mockito.when(mParams.getUnmodifiableModifiers()).thenReturn(new HashMap<>());
        Mockito.when(mParams.getMayCrawl()).thenReturn(false);
        Mockito.when(mParams.getDialogController())
                .thenReturn(
                        new DialogControllerImpl(
                                mWebContents,
                                (context, style) -> {
                                    return new AlertDialog.Builder(context, style);
                                }));
        Mockito.when(mDelegate.getParams()).thenReturn(mParams);
        AndroidPaymentAppFinder finder =
                new AndroidPaymentAppFinder(
                        mWebPaymentsWebDataService,
                        downloader,
                        parser,
                        packageManagerDelegate,
                        mDelegate,
                        /* factory= */ null);
        AndroidPaymentAppFinder.bypassIsReadyToPayServiceInTest(bypassIsReadyToPayService);
        finder.findAndroidPaymentApps();
        return mDelegate;
    }

    private void verifyNoAppsFound(PaymentAppFactoryDelegate delegate) {
        Mockito.verify(delegate, Mockito.never())
                .onPaymentAppCreated(Mockito.any(PaymentApp.class));
        Mockito.verify(delegate, Mockito.never())
                .onPaymentAppCreationError(
                        Mockito.any(String.class), Mockito.eq(AppCreationFailureReason.UNKNOWN));
        Mockito.verify(delegate).onCanMakePaymentCalculated(false);
        Mockito.verify(delegate).onDoneCreatingPaymentApps(/* factory= */ null);
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testNoValidPaymentMethodNames() {
        verifyNoAppsFound(
                findApps(
                        new String[] {
                            "unknown-payment-method-name",
                            "http://not.secure.payment.method.name.com",
                            "https://"
                        },
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        mPackageManagerDelegate));
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryWithoutApps() {
        Mockito.when(
                        mPackageManagerDelegate.getActivitiesThatCanRespondToIntentWithMetaData(
                                ArgumentMatchers.argThat(sPayIntentArgumentMatcher)))
                .thenReturn(new ArrayList<>());

        verifyNoAppsFound(
                findApps(
                        new String[] {"basic-card"},
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        mPackageManagerDelegate));

        Mockito.verify(mPackageManagerDelegate, Mockito.never())
                .getStringArrayResourceForApplication(
                        ArgumentMatchers.any(ApplicationInfo.class), ArgumentMatchers.anyInt());
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryWithoutMetaData() {
        List<ResolveInfo> activities = new ArrayList<>();
        ResolveInfo alicePay = new ResolveInfo();
        alicePay.activityInfo = new ActivityInfo();
        alicePay.activityInfo.packageName = "com.alicepay.app";
        alicePay.activityInfo.name = "com.alicepay.app.WebPaymentActivity";
        activities.add(alicePay);

        Mockito.when(mPackageManagerDelegate.getAppLabel(Mockito.any(ResolveInfo.class)))
                .thenReturn("A non-empty label");
        Mockito.when(
                        mPackageManagerDelegate.getActivitiesThatCanRespondToIntentWithMetaData(
                                ArgumentMatchers.argThat(sPayIntentArgumentMatcher)))
                .thenReturn(activities);

        verifyNoAppsFound(
                findApps(
                        new String[] {"basic-card"},
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        mPackageManagerDelegate));

        Mockito.verify(mPackageManagerDelegate, Mockito.never())
                .getStringArrayResourceForApplication(
                        ArgumentMatchers.any(ApplicationInfo.class), ArgumentMatchers.anyInt());
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryWithoutLabel() {
        List<ResolveInfo> activities = new ArrayList<>();
        ResolveInfo alicePay = new ResolveInfo();
        alicePay.activityInfo = new ActivityInfo();
        alicePay.activityInfo.packageName = "com.alicepay.app";
        alicePay.activityInfo.name = "com.alicepay.app.WebPaymentActivity";
        Bundle activityMetaData = new Bundle();
        activityMetaData.putString(
                AndroidPaymentAppFinder.META_DATA_NAME_OF_DEFAULT_PAYMENT_METHOD_NAME,
                "basic-card");
        alicePay.activityInfo.metaData = activityMetaData;
        activities.add(alicePay);

        Mockito.when(
                        mPackageManagerDelegate.getActivitiesThatCanRespondToIntentWithMetaData(
                                ArgumentMatchers.argThat(sPayIntentArgumentMatcher)))
                .thenReturn(activities);

        verifyNoAppsFound(
                findApps(
                        new String[] {"basic-card"},
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        mPackageManagerDelegate));

        Mockito.verify(mPackageManagerDelegate, Mockito.never())
                .getStringArrayResourceForApplication(
                        ArgumentMatchers.any(ApplicationInfo.class), ArgumentMatchers.anyInt());
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryUnsupportedPaymentMethod() {
        PackageManagerDelegate packageManagerDelegate =
                installPaymentApps(
                        new String[] {"com.alicepay.app"},
                        new String[] {"unsupported-payment-method"});

        verifyNoAppsFound(
                findApps(
                        new String[] {"unsupported-payment-method"},
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        packageManagerDelegate));

        Mockito.verify(packageManagerDelegate, Mockito.never())
                .getStringArrayResourceForApplication(
                        ArgumentMatchers.any(ApplicationInfo.class), ArgumentMatchers.anyInt());
    }

    private PackageManagerDelegate installPaymentApps(String[] packageNames, String[] methodNames) {
        assertThat(packageNames.length).isEqualTo(methodNames.length);
        List<ResolveInfo> activities = new ArrayList<>();
        for (int i = 0; i < packageNames.length; i++) {
            ResolveInfo alicePay = new ResolveInfo();
            alicePay.activityInfo = new ActivityInfo();
            alicePay.activityInfo.packageName = packageNames[i];
            alicePay.activityInfo.name = packageNames[i] + ".WebPaymentActivity";
            Bundle activityMetaData = new Bundle();
            activityMetaData.putString(
                    AndroidPaymentAppFinder.META_DATA_NAME_OF_DEFAULT_PAYMENT_METHOD_NAME,
                    methodNames[i]);
            alicePay.activityInfo.metaData = activityMetaData;
            activities.add(alicePay);
        }

        Mockito.when(mPackageManagerDelegate.getAppLabel(Mockito.any(ResolveInfo.class)))
                .thenReturn("A non-empty label");
        Mockito.when(
                        mPackageManagerDelegate.getActivitiesThatCanRespondToIntentWithMetaData(
                                ArgumentMatchers.argThat(sPayIntentArgumentMatcher)))
                .thenReturn(activities);
        return mPackageManagerDelegate;
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryDifferentPaymentMethod() {
        PackageManagerDelegate packageManagerDelegate =
                installPaymentApps(new String[] {"com.alicepay.app"}, new String[] {"basic-card"});

        verifyNoAppsFound(
                findApps(
                        new String[] {"interledger"},
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        packageManagerDelegate));

        Mockito.verify(packageManagerDelegate, Mockito.never())
                .getStringArrayResourceForApplication(
                        ArgumentMatchers.any(ApplicationInfo.class), ArgumentMatchers.anyInt());
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryNoPaymentMethod() {
        PackageManagerDelegate packageManagerDelegate =
                installPaymentApps(new String[] {"com.alicepay.app"}, new String[] {"basic-card"});

        verifyNoAppsFound(
                findApps(
                        new String[0],
                        mPaymentManifestDownloader,
                        mPaymentManifestParser,
                        packageManagerDelegate));

        Mockito.verify(packageManagerDelegate, Mockito.never())
                .getStringArrayResourceForApplication(
                        ArgumentMatchers.any(ApplicationInfo.class), ArgumentMatchers.anyInt());
    }

    @SmallTest
    @Test
    @UiThreadTest
    @Features.DisableFeatures({PaymentFeatureList.SHOW_READY_TO_PAY_DEBUG_INFO})
    public void testQueryBobPayWithOneAppThatHasIsReadyToPayService() {
        runTestForQueryBobPayWithOneAppThatHasIsReadyToPayService();
    }

    @SmallTest
    @Test
    @UiThreadTest
    @Features.EnableFeatures({PaymentFeatureList.SHOW_READY_TO_PAY_DEBUG_INFO})
    public void testQueryBobPayWithOneAppThatHasIsReadyToPayServiceAndShowsDebugInfo() {
        runTestForQueryBobPayWithOneAppThatHasIsReadyToPayService();
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryBobPay_CanMakePaymentPrefIsTrue() {
        Mockito.when(mParams.prefsCanMakePayment()).thenReturn(true);

        runTestForQueryBobPayWithOneAppThatHasIsReadyToPayService();

        // Verify that IS_READY_TO_PAY service was queried.
        Mockito.verify(mPackageManagerDelegate, Mockito.atLeastOnce())
                .getServicesThatCanRespondToIntent(
                        ArgumentMatchers.argThat(
                                new IntentArgumentMatcher(
                                        new Intent(
                                                WebPaymentIntentHelper.ACTION_IS_READY_TO_PAY))));
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryBobPay_CanMakePaymentPrefIsFalse() {
        Mockito.when(mParams.prefsCanMakePayment()).thenReturn(false);

        runTestForQueryBobPayWithOneAppThatHasIsReadyToPayService();

        // Verify that IS_READY_TO_PAY service was not queried.
        Mockito.verify(mPackageManagerDelegate, Mockito.never())
                .getServicesThatCanRespondToIntent(
                        ArgumentMatchers.argThat(
                                new IntentArgumentMatcher(
                                        new Intent(
                                                WebPaymentIntentHelper.ACTION_IS_READY_TO_PAY))));
    }

    @SmallTest
    @Test
    @UiThreadTest
    public void testQueryBobPayWithOneAppThatHasBrokenIsReadyToPayService() {
        runTestForQueryBobPayWithOneApp(/* bypassIsReadyToPayService= */ false);
    }

    public void runTestForQueryBobPayWithOneAppThatHasIsReadyToPayService() {
        runTestForQueryBobPayWithOneApp(/* bypassIsReadyToPayService= */ true);
    }

    public void runTestForQueryBobPayWithOneApp(boolean bypassIsReadyToPayService) {
        installBobPayWithPaymentMethodNames("https://bobpay.test", "basic-card");

        Mockito.when(
                        mPackageManagerDelegate.getServicesThatCanRespondToIntent(
                                ArgumentMatchers.argThat(
                                        new IntentArgumentMatcher(
                                                new Intent(
                                                        WebPaymentIntentHelper
                                                                .ACTION_IS_READY_TO_PAY)))))
                .thenReturn(createService("IsReadyToWebPay"));

        Mockito.when(
                        mPackageManagerDelegate.getServicesThatCanRespondToIntent(
                                ArgumentMatchers.argThat(
                                        new IntentArgumentMatcher(
                                                new Intent(
                                                        WebPaymentIntentHelper
                                                                .ACTION_UPDATE_PAYMENT_DETAILS)))))
                .thenReturn(createService("PaymentDetailsUpdate"));

        PaymentManifestParser parser =
                new PaymentManifestParser() {
                    @Override
                    public PaymentMethodManifest parsePaymentMethodManifest(
                            GURL paymentMethodManifestUrl, String content) {
                        return new PaymentMethodManifest(
                                new GURL[] {new GURL("https://bobpay.test/app.json")}, new GURL[0]);
                    }

                    @Override
                    public WebAppManifestSection[] parseWebAppManifest(String content) {
                        WebAppManifestSection[] manifest = new WebAppManifestSection[1];
                        int minVersion = 10;
                        manifest[0] =
                                new WebAppManifestSection(
                                        "com.bobpay.app",
                                        minVersion,
                                        PaymentManifestVerifierTest.BOB_PAY_SIGNATURE_FINGERPRINTS);
                        return manifest;
                    }

                    @Override
                    public void createNative(WebContents webContents) {}

                    @Override
                    public void destroyNative() {}
                };

        PaymentAppFactoryDelegate delegate =
                findApps(
                        new String[] {"https://bobpay.test"},
                        createDownloader(Set.of()),
                        parser,
                        mPackageManagerDelegate,
                        bypassIsReadyToPayService);

        Mockito.verify(delegate, Mockito.times(1))
                .onPaymentAppCreated(
                        ArgumentMatchers.argThat(Matches.paymentAppIdentifier("com.bobpay.app")));
        Mockito.verify(delegate).onDoneCreatingPaymentApps(/* factory= */ null);
        Mockito.verify(mPackageManagerDelegate, Mockito.atLeastOnce())
                .getServicesThatCanRespondToIntent(
                        ArgumentMatchers.argThat(
                                new IntentArgumentMatcher(
                                        new Intent(
                                                WebPaymentIntentHelper
                                                        .ACTION_UPDATE_PAYMENT_DETAILS))));
    }

    /**
     * Verifies that a download failure of an app's default payment method manifest is not exposed
     * to the merchant when the merchant did not request that payment method. The default method
     * manifest is downloaded only to verify the app's identity.
     */
    @SmallTest
    @Test
    @UiThreadTest
    public void testUnrequestedDefaultMethodManifestDownloadFailure_NotExposedToMerchant() {
        installBobPayWithPaymentMethodNames("https://alicepay.test");

        // The "https://alicepay.test" payment method manifest is downloaded successfully, but the
        // mocked parser fails to parse it, which does not report any error.
        PaymentAppFactoryDelegate delegate =
                findApps(
                        new String[] {"https://alicepay.test"},
                        createDownloader(/* failingHosts= */ Set.of("bobpay.test")),
                        mPaymentManifestParser,
                        mPackageManagerDelegate);

        Mockito.verify(delegate, Mockito.never())
                .onPaymentAppCreationError(Mockito.anyString(), Mockito.anyInt());
        verifyNoAppsFound(delegate);
    }

    /**
     * Verifies that when both the requested and the unrequested payment method manifests fail to
     * download, only the error for the requested payment method is exposed to the merchant.
     */
    @SmallTest
    @Test
    @UiThreadTest
    public void testRequestedAndUnrequestedManifestDownloadFailures_OnlyRequestedErrorExposed() {
        installBobPayWithPaymentMethodNames("https://alicepay.test");

        PaymentAppFactoryDelegate delegate =
                findApps(
                        new String[] {"https://alicepay.test"},
                        createDownloader(
                                /* failingHosts= */ Set.of("bobpay.test", "alicepay.test")),
                        mPaymentManifestParser,
                        mPackageManagerDelegate);

        Mockito.verify(delegate)
                .onPaymentAppCreationError(
                        Mockito.eq(
                                "Unable to download payment manifest \"https://alicepay.test/\"."),
                        Mockito.eq(AppCreationFailureReason.UNKNOWN));
        Mockito.verify(delegate, Mockito.never())
                .onPaymentAppCreationError(
                        ArgumentMatchers.contains("bobpay.test"), Mockito.anyInt());
        Mockito.verify(delegate, Mockito.never())
                .onPaymentAppCreated(Mockito.any(PaymentApp.class));
        Mockito.verify(delegate).onDoneCreatingPaymentApps(/* factory= */ null);
    }

    /**
     * Verifies that a download failure of an app's default payment method manifest is still exposed
     * to the merchant when the merchant requested that payment method.
     */
    @SmallTest
    @Test
    @UiThreadTest
    public void testRequestedDefaultMethodManifestDownloadFailure_ExposedToMerchant() {
        installBobPayWithPaymentMethodNames("https://alicepay.test");

        PaymentAppFactoryDelegate delegate =
                findApps(
                        new String[] {"https://bobpay.test"},
                        createDownloader(Set.of("bobpay.test")),
                        mPaymentManifestParser,
                        mPackageManagerDelegate);

        Mockito.verify(delegate)
                .onPaymentAppCreationError(
                        Mockito.eq("Unable to download payment manifest \"https://bobpay.test/\"."),
                        Mockito.eq(AppCreationFailureReason.UNKNOWN));
        Mockito.verify(delegate, Mockito.never())
                .onPaymentAppCreated(Mockito.any(PaymentApp.class));
        Mockito.verify(delegate).onDoneCreatingPaymentApps(/* factory= */ null);
    }

    private static List<ResolveInfo> createService(String serviceName) {
        ResolveInfo serviceResolveInfo = new ResolveInfo();
        serviceResolveInfo.serviceInfo = new ServiceInfo();
        serviceResolveInfo.serviceInfo.packageName = "com.bobpay.app";
        serviceResolveInfo.serviceInfo.name = "com.bobpay.app." + serviceName;

        List<ResolveInfo> result = new ArrayList<>();
        result.add(serviceResolveInfo);
        return result;
    }

    private static final class Matches implements ArgumentMatcher<PaymentApp> {
        private final String mExpectedAppIdentifier;

        private Matches(String expectedAppIdentifier) {
            mExpectedAppIdentifier = expectedAppIdentifier;
        }

        /**
         * Builds a matcher based on payment app identifier.
         *
         * @param expectedAppIdentifier The expected app identifier to match.
         * @return A matcher to use in a mock expectation.
         */
        public static ArgumentMatcher<PaymentApp> paymentAppIdentifier(
                String expectedAppIdentifier) {
            return new Matches(expectedAppIdentifier);
        }

        @Override
        public boolean matches(PaymentApp app) {
            return app.getIdentifier().equals(mExpectedAppIdentifier);
        }
    }

    /**
     * Installs "com.bobpay.app" whose default payment method is "https://bobpay.test" and whose
     * org.chromium.payment_method_names resource contains `paymentMethodNames`.
     */
    private void installBobPayWithPaymentMethodNames(String... paymentMethodNames) {
        ResolveInfo bobPay = new ResolveInfo();
        bobPay.activityInfo = new ActivityInfo();
        bobPay.activityInfo.packageName = "com.bobpay.app";
        bobPay.activityInfo.name = "com.bobpay.app.WebPaymentActivity";
        bobPay.activityInfo.applicationInfo = new ApplicationInfo();
        Bundle bobPayMetaData = new Bundle();
        bobPayMetaData.putString(
                AndroidPaymentAppFinder.META_DATA_NAME_OF_DEFAULT_PAYMENT_METHOD_NAME,
                "https://bobpay.test");
        bobPayMetaData.putInt(AndroidPaymentAppFinder.META_DATA_NAME_OF_PAYMENT_METHOD_NAMES, 1);
        bobPay.activityInfo.metaData = bobPayMetaData;
        List<ResolveInfo> activities = new ArrayList<>();
        activities.add(bobPay);

        Mockito.when(mPackageManagerDelegate.getAppLabel(Mockito.any(ResolveInfo.class)))
                .thenReturn("A non-empty label");
        Mockito.when(
                        mPackageManagerDelegate.getActivitiesThatCanRespondToIntentWithMetaData(
                                ArgumentMatchers.argThat(sPayIntentArgumentMatcher)))
                .thenReturn(activities);
        Mockito.when(
                        mPackageManagerDelegate.getStringArrayResourceForApplication(
                                ArgumentMatchers.eq(bobPay.activityInfo.applicationInfo),
                                ArgumentMatchers.eq(1)))
                .thenReturn(paymentMethodNames);

        PackageInfo bobPayPackageInfo = new PackageInfo();
        bobPayPackageInfo.versionCode = 10;
        bobPayPackageInfo.signatures =
                new Signature[] {PaymentManifestVerifierTest.BOB_PAY_SIGNATURE};
        Mockito.when(mPackageManagerDelegate.getPackageInfoWithSignatures("com.bobpay.app"))
                .thenReturn(bobPayPackageInfo);
    }

    /**
     * Creates a downloader that fails to download the manifests whose URL host is in
     * `failingHosts`, and successfully downloads all other manifests.
     */
    private static PaymentManifestDownloader createDownloader(Set<String> failingHosts) {
        return new PaymentManifestDownloader() {
            @Override
            public void initialize(
                    WebContents webContents,
                    RenderFrameHost renderFrameHost,
                    CSPChecker cspChecker) {}

            @Override
            public void downloadPaymentMethodManifest(
                    Origin merchantOrigin, GURL url, ManifestDownloadCallback callback) {
                if (failingHosts.contains(url.getHost())) {
                    callback.onManifestDownloadFailure(
                            "Unable to download payment manifest \"" + url.getSpec() + "\".");
                } else {
                    callback.onPaymentMethodManifestDownloadSuccess(
                            url,
                            PaymentManifestDownloader.createOpaqueOriginForTest(),
                            "some content here");
                }
            }

            @Override
            public void downloadWebAppManifest(
                    Origin paymentMethodManifestOrigin,
                    GURL url,
                    ManifestDownloadCallback callback) {
                if (failingHosts.contains(url.getHost())) {
                    callback.onManifestDownloadFailure(
                            "Unable to download payment manifest \"" + url.getSpec() + "\".");
                } else {
                    callback.onWebAppManifestDownloadSuccess("some content here");
                }
            }

            @Override
            public void destroy() {}
        };
    }
}
