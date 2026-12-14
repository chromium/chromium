// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omnibox;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.lenient;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.FeatureOverrides;
import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.omnibox.OmniboxMetrics.FocusResultedInNavigationTypes;
import org.chromium.chrome.browser.omnibox.fusebox.ComposeboxQueryControllerBridge;
import org.chromium.chrome.browser.omnibox.fusebox.DriveAttachmentMetadata;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachment;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxAttachmentModelList;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.FuseboxAttachmentButtonType;
import org.chromium.chrome.browser.omnibox.fusebox.FuseboxMetrics.SetActiveModelSource;
import org.chromium.chrome.browser.omnibox.suggestions.AutocompleteController;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.components.contextual_search.InputState;
import org.chromium.components.contextual_search.InputStateBuilder;
import org.chromium.components.metrics.OmniboxEventProtosIntDef.PageClassification;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.AutocompleteInput;
import org.chromium.components.omnibox.AutocompleteInput.AutocompleteState;
import org.chromium.components.omnibox.AutocompleteRequestType;
import org.chromium.components.omnibox.OmniboxCapabilities;
import org.chromium.components.omnibox.OmniboxFeatureList;
import org.chromium.components.omnibox.OmniboxFocusReason;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

/** Unit tests for {@link FuseboxSessionState}. */
@RunWith(BaseRobolectricTestRunner.class)
public class FuseboxSessionStateUnitTest {
    private static final GURL SAMPLE_PAGE_URL = new GURL("https://www.google.com");

    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private LocationBarDataProvider mLocationBarDataProvider;
    @Mock private Profile mProfile;
    @Mock private ComposeboxQueryControllerBridge mComposeboxQueryControllerBridge;
    @Mock private AutocompleteController mAutocompleteController;
    @Mock private Runnable mRunnable;
    @Mock private Callback<@FulfillmentMode Integer> mFulfillmentModeObserver;

    private SettableMonotonicObservableSupplier<Profile> mProfileSupplier;
    private SettableMonotonicObservableSupplier<InputState> mInputStateSupplier;

    @Before
    public void setUp() {
        mProfileSupplier = ObservableSuppliers.createMonotonic(mProfile);
        mInputStateSupplier = ObservableSuppliers.createMonotonic();
        lenient()
                .doReturn(mInputStateSupplier)
                .when(mComposeboxQueryControllerBridge)
                .getInputStateSupplier();
        lenient()
                .doReturn(new FuseboxSessionState())
                .when(mLocationBarDataProvider)
                .getFuseboxSessionState();
        lenient().doReturn(GURL.emptyGURL()).when(mLocationBarDataProvider).getCurrentGurl();
        lenient().doReturn("").when(mLocationBarDataProvider).getTitle();
        lenient()
                .doReturn(PageClassification.OTHER)
                .when(mLocationBarDataProvider)
                .getPageClassification(anyBoolean());
        ComposeboxQueryControllerBridge.setInstanceForTesting(mComposeboxQueryControllerBridge);
        AutocompleteController.setInstanceForTesting(mAutocompleteController);
    }

    @Test
    public void testSetActiveTool() {
        FuseboxSessionState session = new FuseboxSessionState();
        Runnable onFullyActivated =
                () -> {
                    AutocompleteInput input = session.getAutocompleteInput();
                    input.setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
                    verify(mComposeboxQueryControllerBridge)
                            .setActiveTool(ToolMode.TOOL_MODE_IMAGE_GEN);

                    clearInvocations(mComposeboxQueryControllerBridge);
                    input.setHasAttachments(true);
                    verify(mComposeboxQueryControllerBridge, never()).setActiveTool(anyInt());
                };

        activate(session, onFullyActivated);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSetActiveTool_imageGenerationSetBeforeActivation() {
        testSetActiveToolBeforeActivationImpl(
                AutocompleteRequestType.IMAGE_GENERATION, ToolMode.TOOL_MODE_IMAGE_GEN);
    }

    @Test
    public void testSetActiveTool_aiModeSetBeforeActivation() {
        testSetActiveToolBeforeActivationImpl(
                AutocompleteRequestType.AI_MODE, ToolMode.TOOL_MODE_UNSPECIFIED);
    }

    private void testSetActiveToolBeforeActivationImpl(
            @AutocompleteRequestType int requestType, @ToolMode int expectedToolMode) {
        doReturn(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        FuseboxSessionState session = new FuseboxSessionState();
        AutocompleteInput input = session.getAutocompleteInput();
        input.setRequestType(requestType);
        verify(mComposeboxQueryControllerBridge, never()).setActiveTool(anyInt());

        activate(session, mRunnable);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mComposeboxQueryControllerBridge).setActiveTool(expectedToolMode);
    }

    @Test
    public void testRequestTypeObserver() {
        FuseboxSessionState session = new FuseboxSessionState();
        assertTrue(session.getAutocompleteInput().getRequestTypeSupplier().hasObservers());
        session.destroy();
        assertFalse(session.getAutocompleteInput().getRequestTypeSupplier().hasObservers());
    }

    @Test
    public void testFrom_doesNotModifyPageMetadata() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertNotNull(session);
        verify(mLocationBarDataProvider, never()).getPageClassification(anyBoolean());
        verify(mLocationBarDataProvider, never()).getCurrentGurl();
        verify(mLocationBarDataProvider, never()).getTitle();
        assertEquals("", session.getAutocompleteInput().getPageTitle());
        assertEquals(GURL.emptyGURL(), session.getAutocompleteInput().getPageUrl());
        assertEquals(
                PageClassification.BLANK, session.getAutocompleteInput().getPageClassification());
    }

    @Test
    public void testActivate_appliesPageMetadata() {
        doReturn("Title").when(mLocationBarDataProvider).getTitle();
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn(PageClassification.OTHER)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertNotNull(session);
        activate(session);
        assertEquals("Title", session.getAutocompleteInput().getPageTitle());
        assertEquals(
                "https://www.google.com/", session.getAutocompleteInput().getPageUrl().getSpec());
        assertEquals(
                PageClassification.OTHER, session.getAutocompleteInput().getPageClassification());
    }

    @Test
    public void testActivate_reactivationRefreshesPageMetadata() {
        doReturn(PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertNotNull(session);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        assertEquals(
                PageClassification.INSTANT_NTP_WITH_OMNIBOX_AS_STARTING_FOCUS,
                session.getAutocompleteInput().getPageClassification());

        // The tab navigated while the session stayed active. Re-activating picks up the new page.
        doReturn("Title").when(mLocationBarDataProvider).getTitle();
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn(PageClassification.OTHER)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);
        activate(session);
        assertEquals(
                PageClassification.OTHER, session.getAutocompleteInput().getPageClassification());
        assertEquals(SAMPLE_PAGE_URL, session.getAutocompleteInput().getPageUrl());
        assertEquals("Title", session.getAutocompleteInput().getPageTitle());
    }

    @Test
    public void testActivate() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertFalse(session.isSessionActive());
        assertNull(session.getProfile());

        activate(session, mRunnable);

        assertTrue(session.isSessionActive());
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(mProfile, session.getProfile());
        assertEquals(mAutocompleteController, session.getAutocompleteController());
        assertEquals(
                mComposeboxQueryControllerBridge, session.getComposeboxQueryControllerBridge());
        assertNotNull(session.getFuseboxAttachmentModelList());
        verify(mRunnable).run();
        verify(mAutocompleteController)
                .setComposeboxQueryControllerBridge(mComposeboxQueryControllerBridge);

        // Simulate re-activation
        clearInvocations(mAutocompleteController);
        activate(session, mRunnable);
        verify(mAutocompleteController)
                .setComposeboxQueryControllerBridge(mComposeboxQueryControllerBridge);
    }

    @Test
    public void testActivate_nullComposebox() {
        ComposeboxQueryControllerBridge.setInstanceForTesting(null);
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertFalse(session.isSessionActive());
        assertNull(session.getProfile());

        activate(session, mRunnable);

        assertTrue(session.isSessionActive());
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(mProfile, session.getProfile());
        assertEquals(mAutocompleteController, session.getAutocompleteController());
        assertNull(session.getComposeboxQueryControllerBridge());
        assertNull(session.getFuseboxAttachmentModelList());
        verify(mRunnable).run();

        verify(mAutocompleteController).setComposeboxQueryControllerBridge(null);

        // Simulate re-activation
        clearInvocations(mAutocompleteController);
        activate(session, mRunnable);
        verify(mAutocompleteController).setComposeboxQueryControllerBridge(null);
    }

    @Test
    public void testDeactivate() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(session.isSessionActive());

        session.deactivate();
        assertFalse(session.isSessionActive());
        assertNull(session.getProfile());
        assertNull(session.getAutocompleteController());
        assertNull(session.getComposeboxQueryControllerBridge());
        assertNull(session.getFuseboxAttachmentModelList());
        verify(mAutocompleteController).setComposeboxQueryControllerBridge(null);
        verify(mComposeboxQueryControllerBridge).destroy();
    }

    @Test
    public void testDestroy() {
        FuseboxSessionState session = new FuseboxSessionState();
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();

        assertTrue(session.getAutocompleteInput().getRequestTypeSupplier().hasObservers());
        session.destroy();
        assertFalse(session.getAutocompleteInput().getRequestTypeSupplier().hasObservers());
        assertNull(session.getProfile());
        assertNull(session.getAutocompleteController());
        assertNull(session.getComposeboxQueryControllerBridge());
        assertNull(session.getFuseboxAttachmentModelList());
    }

    @Test
    public void testActivate_defaultPageClassification_setsInitialUserText() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn("Title").when(mLocationBarDataProvider).getTitle();
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn(PageClassification.OTHER)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);

        assertEquals("www.google.com", session.getAutocompleteInput().getUserText());
    }

    @Test
    public void testActivate_searchWidgetPageClassification_doesNotSetInitialUserText() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn("Title").when(mLocationBarDataProvider).getTitle();
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn(PageClassification.ANDROID_SEARCH_WIDGET)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);

        assertEquals("", session.getAutocompleteInput().getUserText());
    }

    @Test
    public void testActivate_shortcutsWidgetPageClassification_doesNotSetInitialUserText() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn("Title").when(mLocationBarDataProvider).getTitle();
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn(PageClassification.ANDROID_SHORTCUTS_WIDGET)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);

        assertEquals("", session.getAutocompleteInput().getUserText());
    }

    @Test
    public void testActivate_ifDesktop_hubPageClassification_initialInputIsEmpty() {
        AutocompleteInput input = activateDesktopSession(PageClassification.ANDROID_HUB);

        assertEquals("", input.getInitialUserText());
        assertEquals("", input.getUserText());
        assertNull(input.getPreviewMatchUrl());
    }

    @Test
    public void testActivate_ifDesktop_tabSearchPageClassification_initialInputIsEmpty() {
        AutocompleteInput input =
                activateDesktopSession(PageClassification.ANDROID_TAB_SEARCH_OVERLAY);

        assertEquals("", input.getInitialUserText());
        assertEquals("", input.getUserText());
        assertNull(input.getPreviewMatchUrl());
    }

    @Test
    public void testDeactivate_setsDisabledState() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        assertTrue(session.isSessionActive());

        session.deactivate();
        assertEquals(
                AutocompleteState.DISABLED, session.getAutocompleteInput().getAutocompleteState());
    }

    @Test
    public void testActivate_ifDesktop_previewMatchUrlIsWebpage() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);

        assertEquals(SAMPLE_PAGE_URL, session.getAutocompleteInput().getPreviewMatchUrl());
        assertEquals(SAMPLE_PAGE_URL, session.getAutocompleteInput().getInitialPreviewMatchUrl());
    }

    @Test
    public void testActivate_ifNotDesktop_previewMatchUrlNull() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(false);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);

        GURL previewMatchUrl = session.getAutocompleteInput().getPreviewMatchUrl();
        assertNull(previewMatchUrl);
    }

    @Test
    public void testSetRequestType_Ptm_SetsActiveToolGeminiPro() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.PTM);

        verify(mComposeboxQueryControllerBridge).setActiveTool(ToolMode.TOOL_MODE_GEMINI_PRO);
    }

    @Test
    public void testRecordOmniboxFocusResultedInNavigation_Ptm() {
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecord(
                                "Omnibox.FocusResultedInNavigation",
                                FocusResultedInNavigationTypes.NAV_NO_ATTACHMENT)
                        .expectIntRecord(
                                "Omnibox.FocusResultedInNavigation.PTM",
                                FocusResultedInNavigationTypes.NAV_NO_ATTACHMENT)
                        .build();

        OmniboxMetrics.recordOmniboxFocusResultedInNavigation(
                AutocompleteRequestType.PTM,
                /* focusResultedInNavigation= */ true,
                /* withAttachments= */ false);

        histogramWatcher.assertExpected();
    }

    @Test
    public void testIsInitialInputForOtherPage_uneditedInitialText() {
        activateDesktopSession(PageClassification.OTHER);
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);

        assertFalse(session.isInitialInputForOtherPage(SAMPLE_PAGE_URL));
        assertTrue(session.isInitialInputForOtherPage(JUnitTestGURLs.URL_1));

        session.deactivate();
        assertFalse(session.isInitialInputForOtherPage(JUnitTestGURLs.URL_1));
    }

    @Test
    public void testIsInitialInputForOtherPage_editedText() {
        AutocompleteInput input = activateDesktopSession(PageClassification.OTHER);
        input.setUserText("edited");

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertFalse(session.isInitialInputForOtherPage(JUnitTestGURLs.URL_1));
    }

    @Test
    public void testIsInitialInputForOtherPage_initialTextNotDerivedFromPage() {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(false);
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);

        assertFalse(session.isInitialInputForOtherPage(JUnitTestGURLs.URL_1));
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testFulfillmentMode_dynamicDisabled_followsRequestType() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(false).build());

        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(FulfillmentMode.AIM, (int) session.getFulfillmentModeSupplier().get());

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);
        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());
    }

    @Test
    @EnableFeatures(OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT)
    @DisableFeatures(OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX)
    public void testFulfillmentMode_missingAndroidFlag_followsRequestType() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(false).build());

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(FulfillmentMode.AIM, (int) session.getFulfillmentModeSupplier().get());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testFulfillmentMode_dynamicEnabled_tracksInputStateAndRequestType() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();

        // SEARCH never fulfills in AIM even if InputState defaults to true.
        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(true).build());
        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());

        // SRP-routed tool stays SRP until native flips willFulfillInAim to true.
        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(false).build());
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.IMAGE_GENERATION);
        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());

        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(true).build());
        assertEquals(FulfillmentMode.AIM, (int) session.getFulfillmentModeSupplier().get());

        session.deactivate();
        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());
        assertFalse(mInputStateSupplier.hasObservers());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testFulfillmentMode_dynamicEnabled_nullInputStateIsSrp() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testFulfillmentMode_preNativeAimRefreshesToSrpOnNullBridge() {
        mProfileSupplier = ObservableSuppliers.createMonotonic();
        ComposeboxQueryControllerBridge.setInstanceForTesting(null);
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(FulfillmentMode.AIM, (int) session.getFulfillmentModeSupplier().get());

        activate(session);
        FeatureOverrides.overrideFlag(OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT, true);
        FeatureOverrides.overrideFlag(
                OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX, true);
        mProfileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        assertEquals(FulfillmentMode.SRP, (int) session.getFulfillmentModeSupplier().get());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testDestroy_detachesInputStateObserverWithoutNotifyingFulfillment() {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(true).build());
        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.AI_MODE);
        assertEquals(FulfillmentMode.AIM, (int) session.getFulfillmentModeSupplier().get());

        session.getFulfillmentModeSupplier().addSyncObserver(mFulfillmentModeObserver);
        session.destroy();

        assertFalse(mInputStateSupplier.hasObservers());
        verify(mFulfillmentModeObserver, never()).onResult(anyInt());
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testExitAiMode_dynamicEnabled_clearsToolAndAttachmentsBeforeResettingModel() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.IMAGE_GENERATION);
        mInputStateSupplier.set(
                new InputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withDefaultModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withWillFulfillInAim(true)
                        .build());
        session.getAutocompleteInput().setModelMode(ModelMode.MODEL_MODE_GEMINI_PRO);
        doReturn("tok1")
                .when(mComposeboxQueryControllerBridge)
                .addDriveFile(any(), any(), any(), any());
        FuseboxAttachmentModelList attachments = session.getFuseboxAttachmentModelList();
        assertNotNull(attachments);
        assertTrue(attachments.add(createDriveAttachment()));
        clearInvocations(mComposeboxQueryControllerBridge);
        doAnswer(
                        _ -> {
                            assertTrue(attachments.isEmpty());
                            verify(mComposeboxQueryControllerBridge)
                                    .setActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED);
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .setActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM,
                        SetActiveModelSource.RESET_FROM_ACTIVATE_SEARCH);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);

        assertEquals(
                ModelMode.MODEL_MODE_UNSPECIFIED, session.getAutocompleteInput().getModelMode());
        verify(mComposeboxQueryControllerBridge).setActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testExitAiMode_dynamicEnabled_resetsWhenAimActiveWithUnspecifiedModel() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.AI_MODE);
        mInputStateSupplier.set(
                new InputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED)
                        .withWillFulfillInAim(true)
                        .build());
        clearInvocations(mComposeboxQueryControllerBridge);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM,
                        SetActiveModelSource.RESET_FROM_ACTIVATE_SEARCH);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);

        verify(mComposeboxQueryControllerBridge).setActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testExitAiMode_dynamicEnabled_resetsWhenInputStateNull() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.AI_MODE);
        clearInvocations(mComposeboxQueryControllerBridge);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM,
                        SetActiveModelSource.RESET_FROM_ACTIVATE_SEARCH);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);

        verify(mComposeboxQueryControllerBridge).setActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED);
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testExitAiMode_dynamicEnabled_skipsWhenAlreadySrpAndUnspecified() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.AI_MODE);
        mInputStateSupplier.set(
                new InputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_UNSPECIFIED)
                        .withWillFulfillInAim(false)
                        .build());
        clearInvocations(mComposeboxQueryControllerBridge);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM,
                        SetActiveModelSource.SKIPPED_FROM_ACTIVATE_SEARCH);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);

        verify(mComposeboxQueryControllerBridge, never()).setActiveModel(anyInt());
        watcher.assertExpected();
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testExitAiMode_dynamicDisabled_resetsNonDefaultModelToDefault() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.AI_MODE);
        mInputStateSupplier.set(
                new InputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE)
                        .withDefaultModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .build());
        session.getAutocompleteInput().setModelMode(ModelMode.MODEL_MODE_GEMINI_PRO_AUTOROUTE);
        clearInvocations(mComposeboxQueryControllerBridge);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);

        assertEquals(
                ModelMode.MODEL_MODE_GEMINI_PRO, session.getAutocompleteInput().getModelMode());
        verify(mComposeboxQueryControllerBridge).setActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO);
    }

    @Test
    @DisableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testExitAiMode_dynamicDisabled_deduplicatesDefaultModelReset() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.AI_MODE);
        mInputStateSupplier.set(
                new InputStateBuilder()
                        .withActiveModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .withDefaultModel(ModelMode.MODEL_MODE_GEMINI_PRO)
                        .build());
        clearInvocations(mComposeboxQueryControllerBridge);
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM,
                        SetActiveModelSource.SKIPPED_FROM_ACTIVATE_SEARCH);

        session.getAutocompleteInput().setRequestType(AutocompleteRequestType.SEARCH);

        verify(mComposeboxQueryControllerBridge, never()).setActiveModel(anyInt());
        watcher.assertExpected();
    }

    @Test
    @EnableFeatures({
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT,
        OmniboxFeatureList.DYNAMIC_AIM_FULFILLMENT_ANDROID_OMNIBOX
    })
    public void testDeactivate_fromAiMode_doesNotResetActiveModel() {
        FuseboxSessionState session = activateAimSession(AutocompleteRequestType.AI_MODE);
        mInputStateSupplier.set(new InputStateBuilder().withWillFulfillInAim(true).build());
        clearInvocations(mComposeboxQueryControllerBridge);
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(FuseboxMetrics.SET_ACTIVE_MODEL_SOURCE_HISTOGRAM)
                        .build();

        session.deactivate();

        verify(mComposeboxQueryControllerBridge, never()).setActiveModel(anyInt());
        watcher.assertExpected();
    }

    @Test
    public void testActivate_ntpAiMode_entersExplicitAimModeBeforeSetActiveTool() {
        doAnswer(
                        _ -> {
                            verify(mComposeboxQueryControllerBridge, never())
                                    .setActiveTool(anyInt());
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .enterExplicitAimMode();

        activateSessionWithInput(OmniboxFocusReason.NTP_AI_MODE, AutocompleteRequestType.AI_MODE);

        verify(mComposeboxQueryControllerBridge).enterExplicitAimMode();
        verify(mComposeboxQueryControllerBridge).setActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED);
    }

    @Test
    public void testActivate_ntpAiMode_reactivationDoesNotReenterExplicitAimMode() {
        FuseboxSessionState session =
                activateSessionWithInput(
                        OmniboxFocusReason.NTP_AI_MODE, AutocompleteRequestType.AI_MODE);
        verify(mComposeboxQueryControllerBridge).enterExplicitAimMode();
        clearInvocations(mComposeboxQueryControllerBridge);

        activate(session, mRunnable);

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
    }

    @Test
    public void testActivate_coldStartProfile_ntpAiMode_entersWhenProfileArrives() {
        mProfileSupplier = ObservableSuppliers.createMonotonic();
        FuseboxSessionState session = new FuseboxSessionState();
        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.NTP_AI_MODE)
                        .setRequestType(AutocompleteRequestType.AI_MODE));

        activate(session, mRunnable);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();

        mProfileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();
        verify(mComposeboxQueryControllerBridge).enterExplicitAimMode();
        verify(mRunnable).run();
    }

    @Test
    public void testActivate_coldStartOverwrittenBeforeProfile_doesNotEnterExplicitAimMode() {
        mProfileSupplier = ObservableSuppliers.createMonotonic();
        FuseboxSessionState session = new FuseboxSessionState();
        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.NTP_AI_MODE)
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        activate(session, mRunnable);
        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.OMNIBOX_TAP)
                        .setRequestType(AutocompleteRequestType.SEARCH));

        mProfileSupplier.set(mProfile);
        RobolectricUtil.runAllBackgroundAndUi();

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
    }

    @Test
    public void testActivate_ntpCreateImages_doesNotEnterExplicitAimMode() {
        activateSessionWithInput(
                OmniboxFocusReason.NTP_AI_MODE, AutocompleteRequestType.IMAGE_GENERATION);

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
        verify(mComposeboxQueryControllerBridge).setActiveTool(ToolMode.TOOL_MODE_IMAGE_GEN);
    }

    @Test
    public void testActivate_ntpGalleryChip_doesNotEnterExplicitAimMode() {
        activateSessionWithInput(
                OmniboxFocusReason.NTP_GALLERY_CHIP_CLICKED, AutocompleteRequestType.AI_MODE);

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
        verify(mComposeboxQueryControllerBridge).setActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED);
    }

    @Test
    public void testActivate_omniboxTapAiMode_doesNotEnterExplicitAimMode() {
        activateSessionWithInput(OmniboxFocusReason.OMNIBOX_TAP, AutocompleteRequestType.AI_MODE);

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
        verify(mComposeboxQueryControllerBridge).setActiveTool(ToolMode.TOOL_MODE_UNSPECIFIED);
    }

    @Test
    public void testApplyAutocompleteInput_activeSession_ntpAiMode_entersBeforeCopying() {
        FuseboxSessionState session =
                activateSessionWithInput(
                        OmniboxFocusReason.OMNIBOX_TAP, AutocompleteRequestType.SEARCH);
        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
        doAnswer(
                        _ -> {
                            assertEquals(
                                    AutocompleteRequestType.SEARCH,
                                    session.getAutocompleteInput().getRequestType());
                            return null;
                        })
                .when(mComposeboxQueryControllerBridge)
                .enterExplicitAimMode();

        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.NTP_AI_MODE)
                        .setRequestType(AutocompleteRequestType.AI_MODE));

        verify(mComposeboxQueryControllerBridge).enterExplicitAimMode();
        assertEquals(
                AutocompleteRequestType.AI_MODE, session.getAutocompleteInput().getRequestType());
    }

    @Test
    public void testApplyAutocompleteInput_activeSession_restoration_doesNotEnterExplicitAimMode() {
        FuseboxSessionState session =
                activateSessionWithInput(
                        OmniboxFocusReason.OMNIBOX_TAP, AutocompleteRequestType.SEARCH);

        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.LOCATION_BAR_STATE_RESTORATION)
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.ACTIVITY_RECREATION_RESTORATION)
                        .setRequestType(AutocompleteRequestType.AI_MODE));
        session.applyAutocompleteInput(
                new AutocompleteInput(OmniboxFocusReason.SEARCH_QUERY)
                        .setRequestType(AutocompleteRequestType.AI_MODE));

        verify(mComposeboxQueryControllerBridge, never()).enterExplicitAimMode();
    }

    private FuseboxSessionState activateAimSession(@AutocompleteRequestType int requestType) {
        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        assertNotNull(session);
        activate(session);
        RobolectricUtil.runAllBackgroundAndUi();
        session.getAutocompleteInput().setRequestType(requestType);
        return session;
    }

    private static FuseboxAttachment createDriveAttachment() {
        return FuseboxAttachment.forDrive(
                ContextUtils.getApplicationContext(),
                new DriveAttachmentMetadata(
                        "id", /* resourceKey= */ null, "doc.pdf", "application/pdf"),
                /* startTime= */ 0L,
                FuseboxAttachmentButtonType.FILES);
    }

    private FuseboxSessionState activateSessionWithInput(
            @OmniboxFocusReason int focusReason, @AutocompleteRequestType int requestType) {
        FuseboxSessionState session = new FuseboxSessionState();
        AutocompleteInput input = new AutocompleteInput(focusReason).setRequestType(requestType);
        session.applyAutocompleteInput(input);
        activate(session, mRunnable);
        RobolectricUtil.runAllBackgroundAndUi();
        return session;
    }

    private void activate(FuseboxSessionState session) {
        activate(session, /* onFullyActivated= */ null);
    }

    private void activate(FuseboxSessionState session, @Nullable Runnable onFullyActivated) {
        session.activate(
                ContextUtils.getApplicationContext(),
                /* webContents= */ null,
                mProfileSupplier,
                mLocationBarDataProvider,
                onFullyActivated);
    }

    private AutocompleteInput activateDesktopSession(@PageClassification int pageClassification) {
        OmniboxCapabilities.setHasDesktopExperienceForTesting(true);
        UrlBarData.setShouldShowUrlForTesting(true);
        doReturn(SAMPLE_PAGE_URL).when(mLocationBarDataProvider).getCurrentGurl();
        doReturn(pageClassification)
                .when(mLocationBarDataProvider)
                .getPageClassification(/* prefetch= */ false);

        FuseboxSessionState session = FuseboxSessionState.from(mLocationBarDataProvider);
        activate(session);
        return session.getAutocompleteInput();
    }
}
