// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.android.webid;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNotSame;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.RpContext;
import org.chromium.blink.mojom.RpMode;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider.IncognitoCctCallerId;
import org.chromium.chrome.browser.customtabs.CustomTabActivity;
import org.chromium.chrome.browser.customtabs.IncognitoCustomTabIntentDataProvider;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.intents.BrowserIntentUtils;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.ui.android.webid.AccountSelectionProperties.HeaderProperties.HeaderType;
import org.chromium.chrome.browser.ui.android.webid.data.Account;
import org.chromium.chrome.browser.ui.android.webid.data.ClientIdMetadata;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityCredentialTokenError;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityProviderData;
import org.chromium.chrome.browser.ui.android.webid.data.IdentityProviderMetadata;
import org.chromium.chrome.browser.ui.android.webid.data.RelyingPartyData;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.content.webid.IdentityRequestDialogDismissReason;
import org.chromium.content.webid.IdentityRequestDialogLinkType;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.url.GURL;
import org.chromium.url.JUnitTestGURLs;

import java.lang.ref.WeakReference;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/**
 * Tests that AccountSelectionCoordinator replaces the passive mode sheet with the active mode one
 * when a passive mode request asks for permission through the active mode sheet, and which sheet
 * shows the dialogs that can follow.
 */
@RunWith(BaseRobolectricTestRunner.class)
@EnableFeatures(ChromeFeatureList.FED_CM_IDP_LINKS)
public class AccountSelectionCoordinatorTest {
    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private static final String IDP_FOR_DISPLAY = "idp.example";

    @Mock private Tab mTab;
    @Mock private Profile mProfile;
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private ModalDialogManager mModalDialogManager;
    @Mock private BottomSheetController mBottomSheetController;
    @Mock private AccountSelectionComponent.Delegate mMockDelegate;

    private static class TestCustomTabActivity extends CustomTabActivity {
        private BrowserServicesIntentDataProvider mIntentDataProvider;

        void setIntentDataProviderForTesting(BrowserServicesIntentDataProvider provider) {
            mIntentDataProvider = provider;
        }

        @Override
        public BrowserServicesIntentDataProvider getIntentDataProvider() {
            return mIntentDataProvider;
        }
    }

    private final RelyingPartyData mRpData =
            new RelyingPartyData("rp.example", /* iframeForDisplay= */ "", /* rpIcon= */ null);
    private Activity mActivity;
    private IdentityProviderMetadata mIdpMetadata;
    private IdentityProviderData mIdpData;
    private Account mNewAccount;
    private AccountSelectionCoordinator mCoordinator;

    @Before
    public void setUp() {
        mActivity = Robolectric.buildActivity(TestActivity.class).setup().get();
        when(mTab.getProfile()).thenReturn(mProfile);
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<Context>(mActivity));
        when(mWindowAndroid.getActivity()).thenReturn(new WeakReference<Activity>(mActivity));
        when(mWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);
        when(mBottomSheetController.requestShowContent(any(), anyBoolean())).thenReturn(true);

        mIdpMetadata =
                new IdentityProviderMetadata(
                        Color.BLUE,
                        Color.GREEN,
                        /* brandIconBitmap= */ null,
                        new GURL("https://idp.example/fedcm.json"),
                        new GURL("https://idp.example/login"),
                        new GURL("https://idp.example/account"),
                        new GURL("https://idp.example/privacy"),
                        new GURL("https://idp.example/terms"),
                        /* showUseDifferentAccountButton= */ false);
        mIdpData =
                new IdentityProviderData(
                        IDP_FOR_DISPLAY,
                        mIdpMetadata,
                        new ClientIdMetadata(
                                new GURL("https://rp.example/terms"),
                                new GURL("https://rp.example/privacy"),
                                /* brandIconBitmap= */ null),
                        RpContext.SIGN_IN,
                        AccountSelectionJUnitTestBase.DEFAULT_DISCLOSURE_FIELDS,
                        /* hasLoginStatusMismatch= */ false);
        mNewAccount =
                new Account(
                        "new",
                        "new@idp.example",
                        "New User",
                        "New",
                        /* secondaryDescription= */ null,
                        /* pictureBitmap= */ null,
                        /* circledBadgedPictureBitmap= */ null,
                        /* isIdpClaimedSignIn= */ false,
                        /* isBrowserTrustedSignIn= */ false,
                        /* isFilteredOut= */ false,
                        AccountSelectionJUnitTestBase.DEFAULT_DISCLOSURE_FIELDS,
                        mIdpData);

        mCoordinator =
                new AccountSelectionCoordinator(
                        mTab,
                        mWindowAndroid,
                        mBottomSheetController,
                        RpMode.PASSIVE,
                        /* canShowUi= */ true,
                        mMockDelegate);
    }

    /**
     * Tests that continuing with a new account in the passive mode sheet hides it right away and
     * shows the active mode sheet on the request permission dialog, without notifying the delegate.
     */
    @Test
    public void testContinueWithNewAccountSwitchesToActiveSheet() {
        AccountSelectionMediator passiveMediator = mCoordinator.getMediator();
        switchToActiveSheet();

        AccountSelectionMediator activeMediator = mCoordinator.getMediator();
        assertNotSame(passiveMediator, activeMediator);
        assertTrue(passiveMediator.wasDismissed());
        assertFalse(activeMediator.wasDismissed());
        assertEquals(HeaderType.REQUEST_PERMISSION_MODAL, activeMediator.getHeaderType());

        List<BottomSheetContent> sheets = captureShownSheets(2);
        assertFalse(sheets.get(0).getSheetType().isModal());
        assertTrue(sheets.get(1).getSheetType().isModal());
        verify(mBottomSheetController).hideContent(sheets.get(0), /* animate= */ false);
        verify(mMockDelegate, never()).onAccountSelected(any());
        verify(mMockDelegate, never()).onDismissed(anyInt());
    }

    /**
     * Tests that the failure dialog, which is only shown in passive mode, replaces the active mode
     * sheet with a new passive mode sheet.
     */
    @Test
    public void testFailureDialogAfterSwitchShowsPassiveSheet() {
        switchToActiveSheet();
        AccountSelectionMediator activeMediator = mCoordinator.getMediator();

        assertTrue(
                mCoordinator.showFailureDialog(
                        mRpData, IDP_FOR_DISPLAY, mIdpMetadata, RpContext.SIGN_IN));

        AccountSelectionMediator passiveMediator = mCoordinator.getMediator();
        assertNotSame(activeMediator, passiveMediator);
        assertTrue(activeMediator.wasDismissed());
        assertEquals(HeaderType.SIGN_IN_TO_IDP_STATIC, passiveMediator.getHeaderType());
        List<BottomSheetContent> sheets = captureShownSheets(3);
        assertFalse(sheets.get(2).getSheetType().isModal());
        verify(mBottomSheetController).hideContent(sheets.get(1), /* animate= */ false);
        verify(mMockDelegate, never()).onDismissed(anyInt());
    }

    /**
     * Tests that a sheet that replaces another stays hidden while FedCM UI can't be shown, and is
     * shown once it can.
     */
    @Test
    public void testReplacingSheetKeepsCanShowUi() {
        switchToActiveSheet();
        mCoordinator.setCanShowUi(false);

        assertTrue(
                mCoordinator.showFailureDialog(
                        mRpData, IDP_FOR_DISPLAY, mIdpMetadata, RpContext.SIGN_IN));
        // While FedCM UI can't be shown, the new passive mode sheet isn't shown.
        captureShownSheets(2);

        mCoordinator.setCanShowUi(true);
        assertFalse(captureShownSheets(3).get(2).getSheetType().isModal());
        verify(mMockDelegate, never()).onDismissed(anyInt());
    }

    /** Tests that the error dialog stays in active mode once the active mode sheet is shown. */
    @Test
    public void testErrorDialogAfterSwitchStaysInActiveMode() {
        switchToActiveSheet();
        AccountSelectionMediator activeMediator = mCoordinator.getMediator();

        assertTrue(
                mCoordinator.showErrorDialog(
                        mRpData,
                        IDP_FOR_DISPLAY,
                        mIdpMetadata,
                        RpContext.SIGN_IN,
                        new IdentityCredentialTokenError(
                                AccountSelectionJUnitTestBase.TEST_ERROR_CODE, GURL.emptyGURL())));

        assertSame(activeMediator, mCoordinator.getMediator());
        assertEquals(HeaderType.SIGN_IN_ERROR, activeMediator.getHeaderType());
        // Active mode shows the error in a modal dialog.
        verify(mModalDialogManager).showDialog(any(), eq(ModalDialogManager.ModalDialogType.APP));
        verify(mMockDelegate, never()).onDismissed(anyInt());
    }

    /** Tests that closing the FedCM UI after the switch hides the active mode sheet. */
    @Test
    public void testCloseAfterSwitchHidesActiveSheet() {
        switchToActiveSheet();
        AccountSelectionMediator activeMediator = mCoordinator.getMediator();
        BottomSheetContent activeSheet = captureShownSheets(2).get(1);

        mCoordinator.close();

        assertTrue(activeMediator.wasDismissed());
        verify(mBottomSheetController).hideContent(activeSheet, /* animate= */ true);
    }

    /**
     * Tests that showing the failure dialog after a switched active-mode sheet was dismissed
     * notifies the delegate and returns false instead of replacing the sheet with a fresh mediator.
     */
    @Test
    public void testFailureDialogAfterSwitchAndDismissalDoesNotReplaceSheet() {
        switchToActiveSheet();
        AccountSelectionMediator activeMediator = mCoordinator.getMediator();
        activeMediator.onDismissed(IdentityRequestDialogDismissReason.OTHER);
        clearInvocations(mBottomSheetController, mMockDelegate);

        assertFalse(
                mCoordinator.showFailureDialog(
                        mRpData, IDP_FOR_DISPLAY, mIdpMetadata, RpContext.SIGN_IN));

        assertSame(activeMediator, mCoordinator.getMediator());
        verify(mMockDelegate).onDismissed(IdentityRequestDialogDismissReason.OTHER);
        verify(mBottomSheetController, never()).requestShowContent(any(), anyBoolean());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE)
    @DisableFeatures(ContentFeatures.FED_CM_NATIVE_ID_PS)
    public void testCctModalDismissalReopensAccountChooser() {
        assertTrue(
                mCoordinator.showAccounts(
                        mRpData,
                        Arrays.asList(mNewAccount),
                        Arrays.asList(mIdpData),
                        /* newAccounts= */ Collections.emptyList()));
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        clearInvocations(mBottomSheetController);

        mCoordinator.onActivityResumed();

        verify(mMockDelegate, never()).onDismissed(anyInt());
        assertEquals(HeaderType.SIGN_IN, mCoordinator.getMediator().getHeaderType());
        verify(mBottomSheetController).requestShowContent(any(), eq(true));
    }

    /**
     * Tests that `showUrl()`, which the RP's and the identity provider's links and DevTools'
     * `FedCm.openUrl` use, doesn't open empty, invalid or non-HTTP(S) URLs nor record their
     * histograms. Content only passes valid HTTP(S) URLs, so this is a preventative check.
     */
    @Test
    public void testShowUrlIgnoresUrlsThatAreNotValidHttpOrHttps() {
        assertTrue(
                mCoordinator.showAccounts(
                        mRpData,
                        Arrays.asList(mNewAccount),
                        Arrays.asList(mIdpData),
                        /* newAccounts= */ Collections.emptyList()));
        HistogramWatcher histogramWatcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords("Blink.FedCm.SignUp.TermsOfServiceClicked")
                        .expectNoRecords("Blink.FedCm.SignUp.PrivacyPolicyClicked")
                        .expectNoRecords("Blink.FedCm.SignUp.IdpAccountManagementClicked")
                        .expectNoRecords("Blink.FedCm.SignUp.IdpPrivacyPolicyClicked")
                        .expectNoRecords("Blink.FedCm.SignUp.IdpTermsOfServiceClicked")
                        .build();

        mCoordinator.showUrl(IdentityRequestDialogLinkType.TERMS_OF_SERVICE, GURL.emptyGURL());
        mCoordinator.showUrl(
                IdentityRequestDialogLinkType.PRIVACY_POLICY, JUnitTestGURLs.INVALID_URL);
        mCoordinator.showUrl(
                IdentityRequestDialogLinkType.IDP_PRIVACY_POLICY, JUnitTestGURLs.CHROME_ABOUT);

        assertNull(shadowOf(mActivity).getNextStartedActivity());
        histogramWatcher.assertExpected();
    }

    /**
     * Tests that `showModalDialog()` doesn't open empty, invalid, or non-HTTP(S) URLs. Content only
     * passes valid HTTP(S) URLs, so this is a preventative check.
     */
    @Test
    @DisableFeatures(ContentFeatures.FED_CM_NATIVE_ID_PS)
    public void testShowModalDialogIgnoresUrlsThatAreNotValidHttpOrHttps() {
        assertNull(
                mCoordinator.showModalDialog(
                        new GURL("filesystem:https://idp.example/temporary/details.html")));
        assertNull(mCoordinator.showModalDialog(new GURL("blob:https://idp.example/1234-5678")));
        assertNull(mCoordinator.showModalDialog(JUnitTestGURLs.CHROME_ABOUT));
        assertNull(mCoordinator.showModalDialog(GURL.emptyGURL()));
        assertNull(mCoordinator.showModalDialog(JUnitTestGURLs.INVALID_URL));

        assertNull(shadowOf(mActivity).getNextStartedActivity());
        verify(mWindowAndroid, never()).addActivityStateObserver(any());
    }

    @Test
    @DisableFeatures({
        ContentFeatures.FED_CM_NATIVE_ID_PS,
        ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE
    })
    public void testPopupCctAssociatesWithOpenerViaIntentDataProviderWithoutIntentExtra() {
        WebContents rpWebContents = mock(WebContents.class);
        when(mMockDelegate.getWebContents()).thenReturn(rpWebContents);

        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        int fedCmId = getNextLaunchedFedCmId();

        WebContents popupWebContents = mock(WebContents.class);
        AccountSelectionCoordinator popupCoordinator =
                createPopupCoordinator(fedCmId, popupWebContents);

        verify(mMockDelegate).setPopupComponent(popupCoordinator);
        verify(mMockDelegate).onModalDialogAssociated(popupWebContents);
        assertSame(rpWebContents, popupCoordinator.getRpWebContents());
    }

    /**
     * Tests that a custom tab opened by an earlier `showModalDialog()` call can't be associated
     * with the opener once a later call has opened another one.
     */
    @Test
    @DisableFeatures({
        ContentFeatures.FED_CM_NATIVE_ID_PS,
        ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE
    })
    public void testOnlyLatestPopupCctAssociatesWithOpener() {
        WebContents rpWebContents = mock(WebContents.class);
        when(mMockDelegate.getWebContents()).thenReturn(rpWebContents);
        assertTrue(
                mCoordinator.showAccounts(
                        mRpData,
                        Arrays.asList(mNewAccount),
                        Arrays.asList(mIdpData),
                        /* newAccounts= */ Collections.emptyList()));

        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        int earlierFedCmId = getNextLaunchedFedCmId();
        // The user returns to the account chooser before another custom tab opens.
        mCoordinator.onActivityResumed();
        mCoordinator.showModalDialog(new GURL("https://idp.example/continue"));
        int latestFedCmId = getNextLaunchedFedCmId();

        AccountSelectionCoordinator earlierPopupCoordinator =
                createPopupCoordinator(earlierFedCmId, mock(WebContents.class));
        verify(mMockDelegate, never()).setPopupComponent(any());
        verify(mMockDelegate, never()).onModalDialogAssociated(any());
        assertNull(earlierPopupCoordinator.getRpWebContents());

        WebContents latestPopupWebContents = mock(WebContents.class);
        AccountSelectionCoordinator latestPopupCoordinator =
                createPopupCoordinator(latestFedCmId, latestPopupWebContents);
        verify(mMockDelegate).setPopupComponent(latestPopupCoordinator);
        verify(mMockDelegate).onModalDialogAssociated(latestPopupWebContents);
        assertSame(rpWebContents, latestPopupCoordinator.getRpWebContents());
    }

    /**
     * Tests that a `showModalDialog()` call that doesn't open a custom tab, e.g. because it opens a
     * native app instead, still stops the custom tab opened by an earlier call from being
     * associated with the opener.
     */
    @Test
    @DisableFeatures({
        ContentFeatures.FED_CM_NATIVE_ID_PS,
        ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE
    })
    public void testEarlierPopupCctDoesNotAssociateAfterShowModalDialogWithoutCustomTab() {
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        int earlierFedCmId = getNextLaunchedFedCmId();
        // Without a context, `showModalDialog()` can't open a custom tab.
        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<Context>(null));
        mCoordinator.showModalDialog(new GURL("https://idp.example/continue"));
        assertNull(shadowOf(mActivity).getNextStartedActivity());

        createPopupCoordinator(earlierFedCmId, mock(WebContents.class));
        verify(mMockDelegate, never()).setPopupComponent(any());
        verify(mMockDelegate, never()).onModalDialogAssociated(any());
    }

    /**
     * Tests that closing the opener, which happens when its request ends, stops the custom tab that
     * it opened from being associated with it, and stops observing the activity state.
     */
    @Test
    @DisableFeatures({
        ContentFeatures.FED_CM_NATIVE_ID_PS,
        ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE
    })
    public void testClosingOpenerStopsPopupCctFromAssociating() {
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        int fedCmId = getNextLaunchedFedCmId();

        mCoordinator.close();

        verify(mWindowAndroid).removeActivityStateObserver(mCoordinator);
        createPopupCoordinator(fedCmId, mock(WebContents.class));
        verify(mMockDelegate, never()).setPopupComponent(any());
        verify(mMockDelegate, never()).onModalDialogAssociated(any());
    }

    /**
     * Tests that closing the opener after the custom tab was closed doesn't stop observing the
     * activity state a second time, which `WindowAndroid` doesn't allow.
     */
    @Test
    @DisableFeatures({
        ContentFeatures.FED_CM_NATIVE_ID_PS,
        ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE
    })
    public void testClosingOpenerAfterPopupCctClosedStopsObservingOnce() {
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        mCoordinator.onModalDialogClosed();

        mCoordinator.close();

        verify(mWindowAndroid).removeActivityStateObserver(mCoordinator);
    }

    /**
     * Tests that opening a second custom tab before the opener learns that the first one closed
     * doesn't start observing the activity state a second time, which `WindowAndroid` doesn't
     * allow.
     */
    @Test
    @DisableFeatures({
        ContentFeatures.FED_CM_NATIVE_ID_PS,
        ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE
    })
    public void testSecondPopupCctStartsObservingOnce() {
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));
        mCoordinator.showModalDialog(new GURL("https://idp.example/continue"));

        verify(mWindowAndroid).addActivityStateObserver(mCoordinator);
    }

    /**
     * Consumes the next activity that was started, which must be a custom tab opened by
     * `showModalDialog()`, and returns its FedCM ID.
     */
    private int getNextLaunchedFedCmId() {
        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        int fedCmId = launchedIntent.getIntExtra(IntentHandler.EXTRA_FEDCM_ID, -1);
        assertTrue(fedCmId != -1);
        return fedCmId;
    }

    /**
     * Creates the coordinator of the custom tab with {@code fedCmId}, as its page's first FedCM
     * call does, for a tab whose WebContents is {@code popupWebContents}.
     */
    private AccountSelectionCoordinator createPopupCoordinator(
            int fedCmId, WebContents popupWebContents) {
        TestCustomTabActivity popupCctActivity =
                Robolectric.buildActivity(TestCustomTabActivity.class, new Intent()).get();
        BrowserServicesIntentDataProvider intentDataProvider =
                mock(BrowserServicesIntentDataProvider.class);
        when(intentDataProvider.getFedCmId()).thenReturn(fedCmId);
        popupCctActivity.setIntentDataProviderForTesting(intentDataProvider);

        WindowAndroid popupWindowAndroid = mock(WindowAndroid.class);
        when(popupWindowAndroid.getContext()).thenReturn(new WeakReference<Context>(mActivity));
        when(popupWindowAndroid.getActivity())
                .thenReturn(new WeakReference<Activity>(popupCctActivity));
        when(popupWindowAndroid.getModalDialogManager()).thenReturn(mModalDialogManager);

        Tab popupTab = mock(Tab.class);
        when(popupTab.getWebContents()).thenReturn(popupWebContents);
        return new AccountSelectionCoordinator(
                popupTab,
                popupWindowAndroid,
                mBottomSheetController,
                RpMode.ACTIVE,
                /* canShowUi= */ true,
                mock(AccountSelectionComponent.Delegate.class));
    }

    @Test
    @DisableFeatures(ContentFeatures.FED_CM_NATIVE_ID_PS)
    public void testShowModalDialogRegularTabDoesNotSetIncognitoExtras() {
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertFalse(
                launchedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertFalse(launchedIntent.hasExtra(IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID));
        assertFalse(
                IncognitoCustomTabIntentDataProvider.isValidIncognitoIntent(
                        launchedIntent, /* recordMetrics= */ false));
    }

    @Test
    @DisableFeatures(ContentFeatures.FED_CM_NATIVE_ID_PS)
    public void testShowModalDialogPrimaryOtrTabLaunchesIncognitoCct() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        when(mProfile.isPrimaryOtrProfile()).thenReturn(true);

        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        assertNotNull(launchedIntent);
        assertTrue(
                launchedIntent.getBooleanExtra(
                        BrowserIntentUtils.EXTRA_OPEN_NEW_INCOGNITO_TAB, false));
        assertEquals(
                IncognitoCctCallerId.FEDCM,
                launchedIntent.getIntExtra(IntentHandler.EXTRA_INCOGNITO_CCT_CALLER_ID, -1));
        assertTrue(launchedIntent.getIntExtra(IntentHandler.EXTRA_FEDCM_ID, -1) != -1);
        assertTrue(
                IncognitoCustomTabIntentDataProvider.isValidIncognitoIntent(
                        launchedIntent, /* recordMetrics= */ false));
    }

    @Test
    @DisableFeatures(ContentFeatures.FED_CM_NATIVE_ID_PS)
    public void testShowModalDialogNonPrimaryOtrTabDismissesWithoutLaunchingCct() {
        when(mProfile.isOffTheRecord()).thenReturn(true);
        when(mProfile.isPrimaryOtrProfile()).thenReturn(false);
        assertTrue(
                mCoordinator.showFailureDialog(
                        mRpData, IDP_FOR_DISPLAY, mIdpMetadata, RpContext.SIGN_IN));

        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));

        assertNull(shadowOf(mActivity).getNextStartedActivity());
        verify(mWindowAndroid, never()).addActivityStateObserver(any());
        assertTrue(mCoordinator.getMediator().wasDismissed());
        verify(mMockDelegate).onDismissed(IdentityRequestDialogDismissReason.OTHER);
    }

    /**
     * Tests that the pop-up's Custom Tab loads the identity provider's URL as a normal link, not as
     * a load that another app asked for. Regression test for crbug.com/586376751.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE)
    @DisableFeatures(ContentFeatures.FED_CM_NATIVE_ID_PS)
    public void testPopupCctLoadsUrlAsLink() {
        mCoordinator.showModalDialog(new GURL("https://idp.example/login"));

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        // This is how `CustomTabActivityNavigationController` picks the first load's transition.
        assertEquals(
                PageTransition.LINK,
                IntentHandler.getTransitionTypeFromIntent(
                        launchedIntent, PageTransition.LINK | PageTransition.FROM_API));
    }

    /**
     * Tests that `showUrl()` loads the URL as a normal link, not as a load that another app asked
     * for. Regression test for crbug.com/586376751.
     */
    @Test
    @EnableFeatures(ChromeFeatureList.CCT_DONT_OVERRIDE_INTENT_MIME_TYPE)
    public void testShowUrlLoadsUrlAsLink() {
        mCoordinator.showUrl(
                IdentityRequestDialogLinkType.TERMS_OF_SERVICE,
                new GURL("https://rp.example/terms"));

        Intent launchedIntent = shadowOf(mActivity).getNextStartedActivity();
        // This is how `CustomTabActivityNavigationController` picks the first load's transition.
        assertEquals(
                PageTransition.LINK,
                IntentHandler.getTransitionTypeFromIntent(
                        launchedIntent, PageTransition.LINK | PageTransition.FROM_API));
    }

    /** Shows the passive mode sheet for a new account and continues with it. */
    private void switchToActiveSheet() {
        assertTrue(
                mCoordinator.showAccounts(
                        mRpData,
                        Arrays.asList(mNewAccount),
                        Arrays.asList(mIdpData),
                        /* newAccounts= */ Collections.emptyList()));
        // Do not let test inputs be ignored.
        mCoordinator.getMediator().setComponentShowTime(-1000);
        captureShownSheets(1)
                .get(0)
                .getContentView()
                .findViewById(R.id.account_selection_continue_btn)
                .performClick();
    }

    /**
     * Returns the sheets that the coordinator asked the bottom sheet to show, in order. Only the
     * active mode sheet is modal.
     */
    private List<BottomSheetContent> captureShownSheets(int count) {
        ArgumentCaptor<BottomSheetContent> sheets =
                ArgumentCaptor.forClass(BottomSheetContent.class);
        verify(mBottomSheetController, times(count))
                .requestShowContent(sheets.capture(), anyBoolean());
        return sheets.getAllValues();
    }
}
