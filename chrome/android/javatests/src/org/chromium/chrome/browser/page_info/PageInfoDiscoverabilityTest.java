// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.page_info;

import static org.chromium.components.permissions.PermissionDialogDelegate.getRequestTypeEnumSize;
import static org.chromium.components.permissions.PermissionUtil.getGeolocationType;

import android.Manifest;
import android.content.Context;

import androidx.test.filters.MediumTest;

import org.junit.After;
import org.junit.Assert;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.RuleChain;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.CallbackUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.OneshotSupplierImpl;
import org.chromium.base.test.params.ParameterAnnotations;
import org.chromium.base.test.params.ParameterProvider;
import org.chromium.base.test.params.ParameterSet;
import org.chromium.base.test.params.ParameterizedRunner;
import org.chromium.base.test.util.CallbackHelper;
import org.chromium.base.test.util.DisabledTest;
import org.chromium.base.test.util.Feature;
import org.chromium.chrome.browser.browsing_data.BrowsingDataBridge;
import org.chromium.chrome.browser.browsing_data.BrowsingDataType;
import org.chromium.chrome.browser.browsing_data.TimePeriod;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxLayoutMode;
import org.chromium.chrome.browser.omnibox.fusebox.Fusebox.FuseboxState;
import org.chromium.chrome.browser.omnibox.status.PageInfoIphController;
import org.chromium.chrome.browser.omnibox.status.PermissionStatusHandler;
import org.chromium.chrome.browser.omnibox.status.StatusMediator;
import org.chromium.chrome.browser.omnibox.status.StatusProperties;
import org.chromium.chrome.browser.omnibox.styles.OmniboxResourceProvider;
import org.chromium.chrome.browser.permissions.PermissionTestRule;
import org.chromium.chrome.browser.permissions.RuntimePermissionTestUtils;
import org.chromium.chrome.browser.search_engines.TemplateUrlServiceFactory;
import org.chromium.chrome.browser.ui.theme.BrandedColorScheme;
import org.chromium.chrome.test.ChromeJUnit4RunnerDelegate;
import org.chromium.chrome.test.transit.AutoResetCtaTransitTestRule;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.content_settings.ContentSetting;
import org.chromium.components.content_settings.ContentSettingsType;
import org.chromium.components.location.LocationUtils;
import org.chromium.components.permissions.PermissionDialogController;
import org.chromium.components.search_engines.TemplateUrlService;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.device.geolocation.LocationProviderOverrider;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;
import java.util.List;

/** Testing the interactions with permissions on a site and how it affects page info. */
@RunWith(ParameterizedRunner.class)
@ParameterAnnotations.UseRunnerDelegate(ChromeJUnit4RunnerDelegate.class)
// TODO(crbug.com/344672094): Failing when batched, batch this again.
public class PageInfoDiscoverabilityTest {
    public final AutoResetCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.autoResetCtaActivityRule();

    public final PermissionTestRule mPermissionTestRule = new PermissionTestRule(mActivityTestRule);

    @Rule
    public final RuleChain mRuleChain =
            RuleChain.outerRule(mActivityTestRule).around(mPermissionTestRule);

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final String GEOLOCATION_TEST = "/chrome/test/data/geolocation/geolocation.html";

    /**
     * Parameter provider for testing the different |RequestType|s that affect discoverability. The
     * RequestType enum values are defined in components/permissions/request_type.h.
     */
    public static class RequestTypeTestParams implements ParameterProvider {
        @Override
        public List<ParameterSet> getParameters() {
            List<ParameterSet> list = new ArrayList<>();
            list.addAll(getPermissionRequestParameters());
            list.addAll(getChooserParameters());
            return list;
        }

        public List<ParameterSet> getPermissionRequestParameters() {
            List<ParameterSet> parameters = new ArrayList<>();
            // ParameterSet.value = {ContentSettingsType, isInSiteSettings}
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kArSession")
                            .value(ContentSettingsType.AR, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kCameraStream")
                            .value(ContentSettingsType.MEDIASTREAM_CAMERA, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kClipboard")
                            .value(ContentSettingsType.CLIPBOARD_READ_WRITE, true));
            // No associated ContentSettingsType
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kDiskQuota")
                            .value(ContentSettingsType.DEFAULT, false));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kFileSystemAccess")
                            .value(ContentSettingsType.FILE_SYSTEM_WRITE_GUARD, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kGeolocation")
                            .value(ContentSettingsType.GEOLOCATION_WITH_OPTIONS, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kHandTracking")
                            .value(ContentSettingsType.HAND_TRACKING, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kIdleDetection")
                            .value(ContentSettingsType.IDLE_DETECTION, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kIdentityProvider")
                            .value(
                                    ContentSettingsType
                                            .FEDERATED_IDENTITY_IDENTITY_PROVIDER_REGISTRATION,
                                    false));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kLocalNetwork")
                            .value(ContentSettingsType.LOCAL_NETWORK, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kLoopbackNetwork")
                            .value(ContentSettingsType.LOOPBACK_NETWORK, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kMicStream")
                            .value(ContentSettingsType.MEDIASTREAM_MIC, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kMidiSysex")
                            .value(ContentSettingsType.MIDI_SYSEX, true));
            // No associated ContentSettingsType
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kMultipleDownloads")
                            .value(ContentSettingsType.DEFAULT, false));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kNfcDevice")
                            .value(ContentSettingsType.NFC, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kNotifications")
                            .value(ContentSettingsType.NOTIFICATIONS, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kProtectedMediaIdentifier")
                            .value(ContentSettingsType.PROTECTED_MEDIA_IDENTIFIER, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kSensors")
                            .value(ContentSettingsType.SENSORS, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kStorageAccess")
                            .value(ContentSettingsType.STORAGE_ACCESS, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kVrSession")
                            .value(ContentSettingsType.VR, true));
            parameters.add(
                    new ParameterSet()
                            .name("RequestType.kWindowManagement")
                            .value(ContentSettingsType.WINDOW_MANAGEMENT, true));

            return parameters;
        }

        public List<ParameterSet> getChooserParameters() {
            List<ParameterSet> parameters = new ArrayList<>();
            // ParameterSet.value = {ContentSettingsType, isInSiteSettings}
            parameters.add(
                    new ParameterSet()
                            .name("Chooser.USB")
                            .value(ContentSettingsType.USB_CHOOSER_DATA, true));
            parameters.add(
                    new ParameterSet()
                            .name("Chooser.Bluetooth")
                            .value(ContentSettingsType.BLUETOOTH_CHOOSER_DATA, true));
            parameters.add(
                    new ParameterSet()
                            .name("Chooser.HID")
                            .value(ContentSettingsType.HID_CHOOSER_DATA, false));
            parameters.add(
                    new ParameterSet()
                            .name("Chooser.Serial")
                            .value(ContentSettingsType.SERIAL_CHOOSER_DATA, true));

            return parameters;
        }
    }

    @Mock LocationBarDataProvider mLocationBarDataProvider;
    @Mock TemplateUrlService mTemplateUrlService;
    @Mock PageInfoIphController mPageInfoIphController;

    Context mContext;
    PropertyModel mModel;
    PermissionDialogController mPermissionDialogController;
    StatusMediator mMediator;
    PermissionStatusHandler mPermissionStatusHandler;
    OneshotSupplierImpl<TemplateUrlService> mTemplateUrlServiceSupplier;
    private WebPageStation mPage;

    @Before
    public void setUp() throws Exception {
        mPage = mActivityTestRule.startOnBlankPage();
        mContext = mActivityTestRule.getActivity();
        mPermissionDialogController = PermissionDialogController.getInstance();

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mModel = new PropertyModel(StatusProperties.ALL_KEYS);
                    mTemplateUrlServiceSupplier = new OneshotSupplierImpl<>();
                    mTemplateUrlServiceSupplier.set(mTemplateUrlService);
                    TemplateUrlServiceFactory.setInstanceForTesting(mTemplateUrlService);
                    mMediator =
                            new StatusMediator(
                                    new OmniboxResourceProvider(
                                            mContext, BrandedColorScheme.APP_DEFAULT),
                                    mModel,
                                    mContext,
                                    mLocationBarDataProvider,
                                    mPermissionDialogController,
                                    mTemplateUrlServiceSupplier,
                                    ObservableSuppliers.createNonNull(
                                            mActivityTestRule.getProfile(/* incognito= */ false)),
                                    mPageInfoIphController,
                                    mActivityTestRule.getActivity().getWindowAndroid(),
                                    /* pageInfoAction= */ null,
                                    ObservableSuppliers.createNonNull(FuseboxState.DISABLED),
                                    ObservableSuppliers.createNonNull(FuseboxLayoutMode.TOOLBAR),
                                    CallbackUtils.emptyRunnable());
                    mPermissionStatusHandler = mMediator.getPermissionStatusHandlerForTesting();
                });
    }

    @After
    public void tearDown() throws Exception {
        LocationUtils.setFactory(null);
        LocationProviderOverrider.setLocationProviderImpl(null);

        // Tear down the StatusMediator created in setUp so it removes its observers and
        // cancels any pending Handler callbacks posted by PermissionStatusHandler (which
        // would otherwise retain the destroyed Activity via mContext).
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    if (mMediator != null) {
                        mMediator.destroy();
                    }
                });

        // Reset content settings.
        CallbackHelper helper = new CallbackHelper();
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    BrowsingDataBridge.getForProfile(
                                    mActivityTestRule.getProfile(/* incognito= */ false))
                            .clearBrowsingData(
                                    helper::notifyCalled,
                                    new int[] {BrowsingDataType.SITE_SETTINGS},
                                    TimePeriod.ALL_TIME);
                });
        helper.waitForCallback(0);
    }

    /** Tests omnibox permission when permission is allowed by the user. */
    @Test
    @MediumTest
    @Feature({"PageInfoDiscoverability"})
    public void testPageInfoDiscoverabilityAllowPrompt() throws Exception {
        Assert.assertEquals(
                ContentSettingsType.DEFAULT, mPermissionStatusHandler.getLastPermissionForTest());
        // Prompt for location and accept it.
        RuntimePermissionTestUtils.setupGeolocationSystemMock();
        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        RuntimePermissionTestUtils.TestAndroidPermissionDelegate testAndroidPermissionDelegate =
                new RuntimePermissionTestUtils.TestAndroidPermissionDelegate(
                        requestablePermission,
                        RuntimePermissionTestUtils.RuntimePromptResponse.GRANT);
        mPage =
                RuntimePermissionTestUtils.runTestForgiving(
                        mPage,
                        mPermissionTestRule,
                        testAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ true,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.ALLOW,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        /* missingPermissionPromptTextId= */ 0);

        Assert.assertEquals(
                getGeolocationType(), mPermissionStatusHandler.getLastPermissionForTest());
    }

    /** Tests omnibox permission when permission is blocked by the user. */
    // Disabled on android.emulator_12l_landscape - crbug.com/442769979.
    @Test
    @MediumTest
    @Feature({"PageInfoDiscoverability"})
    public void testPageInfoDiscoverabilityBlockPrompt() throws Exception {
        Assert.assertEquals(
                ContentSettingsType.DEFAULT, mPermissionStatusHandler.getLastPermissionForTest());

        // Prompt for location and deny it.
        RuntimePermissionTestUtils.setupGeolocationSystemMock();
        String[] requestablePermission =
                new String[] {
                    Manifest.permission.ACCESS_COARSE_LOCATION,
                    Manifest.permission.ACCESS_FINE_LOCATION
                };
        RuntimePermissionTestUtils.TestAndroidPermissionDelegate testAndroidPermissionDelegate =
                new RuntimePermissionTestUtils.TestAndroidPermissionDelegate(
                        requestablePermission,
                        RuntimePermissionTestUtils.RuntimePromptResponse.DENY);
        mPage =
                RuntimePermissionTestUtils.runTestForgiving(
                        mPage,
                        mPermissionTestRule,
                        testAndroidPermissionDelegate,
                        GEOLOCATION_TEST,
                        /* expectPermissionAllowed= */ false,
                        /* promptDecision= */ PermissionTestRule.PromptDecision.DENY,
                        /* waitForMissingPermissionPrompt= */ false,
                        /* waitForUpdater= */ true,
                        "initiate_geolocation()",
                        /* missingPermissionPromptTextId= */ 0);

        Assert.assertEquals(
                getGeolocationType(), mPermissionStatusHandler.getLastPermissionForTest());
    }

    @Test
    @MediumTest
    @Feature({"PageInfoDiscoverability"})
    public void testPermissionRequestTypeEnumSize() {
        Assert.assertEquals(
                new RequestTypeTestParams().getPermissionRequestParameters().size(),
                getRequestTypeEnumSize());
    }

    @Test
    @MediumTest
    @Feature({"PageInfoDiscoverability"})
    @ParameterAnnotations.UseMethodParameter(RequestTypeTestParams.class)
    @DisabledTest(message = "Flaky - crbug.com/422700100")
    public void testPermissionRequestTypes(
            @ContentSettingsType.EnumType int contentSettingsType, boolean isInSiteSettings) {
        if (contentSettingsType == ContentSettingsType.BLUETOOTH_CHOOSER_DATA) {
            isInSiteSettings =
                    ContentFeatureMap.isEnabled(
                            ContentFeatureList.WEB_BLUETOOTH_NEW_PERMISSIONS_BACKEND);
        }
        Assert.assertEquals(
                ContentSettingsType.DEFAULT, mPermissionStatusHandler.getLastPermissionForTest());
        @ContentSettingsType.EnumType int[] permissions = {contentSettingsType};
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    mPermissionStatusHandler.onDialogResult(
                            mActivityTestRule.getActivity().getWindowAndroid(),
                            permissions,
                            ContentSetting.ALLOW);
                });
        Assert.assertEquals(
                isInSiteSettings ? contentSettingsType : ContentSettingsType.DEFAULT,
                mPermissionStatusHandler.getLastPermissionForTest());
    }
}
