// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs.content;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.argThat;
import static org.mockito.Mockito.clearInvocations;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.chrome.browser.customtabs.content.CustomTabActivityContentTestEnvironment.INITIAL_URL;
import static org.chromium.chrome.browser.customtabs.content.CustomTabActivityContentTestEnvironment.OTHER_URL;
import static org.chromium.chrome.browser.customtabs.content.CustomTabActivityContentTestEnvironment.SPECULATED_URL;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import androidx.browser.customtabs.TrustedWebUtils;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.supplier.SupplierUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.ExternalIntentUrlChecker;
import org.chromium.chrome.browser.ExternalIntentUrlCheckerJni;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.IntentHandlerJni;
import org.chromium.chrome.browser.autofill.AndroidAutofillAvailabilityStatus;
import org.chromium.chrome.browser.autofill.AutofillClientProviderUtils;
import org.chromium.chrome.browser.customtabs.CustomTabIntentDataProvider;
import org.chromium.chrome.browser.customtabs.apptabs.AppTabsPlaceholder;
import org.chromium.chrome.browser.customtabs.features.minimizedcustomtab.CustomTabMinimizationManager;
import org.chromium.chrome.browser.flags.ActivityType;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.components.prefs.PrefService;
import org.chromium.components.user_prefs.UserPrefsJni;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

/**
 * Integration tests involving several classes in Custom Tabs content layer, checking that urls are
 * properly loaded in Custom Tabs in different conditions.
 */
@RunWith(BaseRobolectricTestRunner.class)
public class CustomTabActivityUrlLoadingTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Rule
    public final CustomTabActivityContentTestEnvironment env =
            new CustomTabActivityContentTestEnvironment();

    private CustomTabActivityTabController mTabController;
    private CustomTabActivityNavigationController mNavigationController;
    private CustomTabIntentHandler mIntentHandler;

    @Mock private UserPrefsJni mMockUserPrefsJni;
    @Mock IntentHandler.Natives mIntentHandlerNativeMock;
    @Mock ExternalIntentUrlChecker.Natives mExternalIntentUrlCheckerNativeMock;

    @Before
    public void setUp() {
        Origin.setOpaqueOriginFactoryForTesting(SupplierUtils.ofNull());
        UserPrefsJni.setInstanceForTesting(mMockUserPrefsJni);
        doReturn(mock(PrefService.class)).when(mMockUserPrefsJni).get(any());

        ExternalIntentUrlCheckerJni.setInstanceForTesting(mExternalIntentUrlCheckerNativeMock);
        doReturn(true).when(mExternalIntentUrlCheckerNativeMock).validateUrl(any());
        IntentHandlerJni.setInstanceForTesting(mIntentHandlerNativeMock);

        // Ensure the test can read the Autofill pref. Assume it's turned off by default.
        AutofillClientProviderUtils.setAutofillAvailabilityToUseForTesting(
                AndroidAutofillAvailabilityStatus.SETTING_TURNED_OFF);

        mTabController = env.createTabController();
        mNavigationController = env.createNavigationController(mTabController);
        mIntentHandler = env.createIntentHandler(mNavigationController);
    }

    @Test
    public void startsLoadingPage_InEarlyCreatedTab() {
        env.warmUp();
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(env.tabFromFactory).loadUrl(argThat(params -> INITIAL_URL.equals(params.getUrl())));
    }

    @Test
    public void doesntLoadInitialUrlAgain_IfTabChanges() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        clearInvocations(env.tabFromFactory);

        Tab newTab = mock(Tab.class);
        env.changeTab(newTab);

        verify(newTab, never()).loadUrl(any());
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void loadsUrlInNewTab_IfTabChanges() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        Tab newTab = mock(Tab.class);
        env.changeTab(newTab);

        clearInvocations(env.tabFromFactory);
        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());
        verify(newTab).loadUrl(any());
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void doesntLoadInitialUrl_InRestoredTab() {
        Tab savedTab = env.prepareTab();
        env.saveTab(savedTab);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        verify(savedTab, never()).loadUrl(any());
    }

    @Test
    public void doesntLoadInitialUrl_InSwitcherOnlyLaunchPlaceholderTab_Early() {
        env.warmUp();
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertTrue(AppTabsPlaceholder.is(env.tabFromFactory));
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void doesntLoadInitialUrl_InSwitcherOnlyLaunchPlaceholderTab_Default() {
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertTrue(AppTabsPlaceholder.is(env.tabFromFactory));
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void doesntLoadInitialUrl_InSwitcherOnlyLaunchPlaceholderTab_Recreated() {
        // The activity is recreated while it still shows only its placeholder tab.
        Bundle savedInstanceState = new Bundle();
        savedInstanceState.putBoolean(
                CustomTabActivityTabController.KEY_IS_SWITCHER_ONLY_PLACEHOLDER, true);
        env.setSavedInstanceState(savedInstanceState);
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertTrue(AppTabsPlaceholder.is(env.tabFromFactory));
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void onNewIntent_withOpenTabSwitcherExtra_opensSwitcherWithoutLoadingUrl() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(env.intentDataProvider.getTabbedCctAccountId()).thenReturn("acct_a");
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        clearInvocations(env.tabFromFactory);

        // The client app reuses this Custom Tab's session to ask for the switcher.
        CustomTabIntentDataProvider newProvider = createDataProviderForNewIntent();
        when(newProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(newProvider.getTabbedCctAccountId()).thenReturn("acct_a");

        assertTrue(mIntentHandler.onNewIntent(newProvider));
        verify(env.openTabSwitcherForEmbedderRunnable).run();
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void onNewIntent_withOpenTabSwitcherExtraAndMismatchedAccount_skipsSwitcherAndLoad() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        when(env.intentDataProvider.getTabbedCctAccountId()).thenReturn("acct_a");
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        clearInvocations(env.tabFromFactory);

        CustomTabIntentDataProvider newProvider = createDataProviderForNewIntent();
        when(newProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        when(newProvider.getTabbedCctAccountId()).thenReturn("acct_b");

        assertFalse(mIntentHandler.onNewIntent(newProvider));
        verify(env.openTabSwitcherForEmbedderRunnable, never()).run();
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void onNewIntent_withOpenTabSwitcherExtraWhileMinimized_dismissesInsteadOfSwitcher() {
        when(env.intentDataProvider.isTabbedCctEnabled()).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        clearInvocations(env.tabFromFactory);
        CustomTabMinimizationManager minimizationManager = mock(CustomTabMinimizationManager.class);
        when(minimizationManager.isMinimized()).thenReturn(true);
        when(env.mMinimizationManagerHolder.getMinimizationManager())
                .thenReturn(minimizationManager);

        CustomTabIntentDataProvider newProvider = createDataProviderForNewIntent();
        when(newProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);

        // Like any other new intent, a switcher request closes a minimized Custom Tab so that the
        // client app's launch reopens it full size.
        assertFalse(mIntentHandler.onNewIntent(newProvider));
        verify(minimizationManager).dismiss();
        verify(env.openTabSwitcherForEmbedderRunnable, never()).run();
        verify(env.tabFromFactory, never()).loadUrl(any());
    }

    @Test
    public void onNewIntent_normalUrlOnPlaceholder_clearsPlaceholderAndLoadsUrl() {
        when(env.intentDataProvider.shouldOpenTabSwitcherOnLaunch()).thenReturn(true);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        assertTrue(AppTabsPlaceholder.is(env.tabFromFactory));

        assertTrue(mIntentHandler.onNewIntent(createDataProviderForNewIntent()));

        assertFalse(AppTabsPlaceholder.is(env.tabFromFactory));
        verify(env.tabFromFactory).loadUrl(argThat(params -> OTHER_URL.equals(params.getUrl())));
    }

    @Test
    public void doesntLoadUrl_IfEqualsSpeculatedUrl_AndIsFirstLoad() {
        Tab hiddenTab = env.prepareHiddenTab();
        when(env.intentDataProvider.getUrlToLoad()).thenReturn(SPECULATED_URL);
        when(env.webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        mTabController.setUpInitialTab(hiddenTab);
        mTabController.finishNativeInitialization();
        verify(hiddenTab, never()).loadUrl(any());
    }

    @Test
    public void loadUrl_IfEqualsSpeculatedUrl_ButIsntFirstLoad() {
        Tab hiddenTab = env.prepareHiddenTab();
        when(env.intentDataProvider.getUrlToLoad()).thenReturn(OTHER_URL);
        when(env.webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        mTabController.setUpInitialTab(hiddenTab);
        mTabController.finishNativeInitialization();

        clearInvocations(env.tabFromFactory);
        LoadUrlParams params = new LoadUrlParams(SPECULATED_URL);
        mNavigationController.navigate(params, new Intent());
        verify(hiddenTab).loadUrl(params);
    }

    @Test
    public void loadsUrlInHiddenTab_IfExists() {
        Tab hiddenTab = env.prepareHiddenTab();
        when(env.webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        mTabController.setUpInitialTab(hiddenTab);
        mTabController.finishNativeInitialization();
        verify(hiddenTab).loadUrl(any());
    }

    @Test
    public void loadsUrlFromNewIntent() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        clearInvocations(env.tabFromFactory);

        mIntentHandler.onNewIntent(createDataProviderForNewIntent());
        verify(env.tabFromFactory).loadUrl(argThat(params -> OTHER_URL.equals(params.getUrl())));
    }

    @Test
    public void loadsUrlFromTheLastIntent_IfTwoIntentsArriveBeforeNativeInit() {
        mIntentHandler.onNewIntent(createDataProviderForNewIntent());
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        verify(env.tabFromFactory, times(1)).loadUrl(any()); // Check that only one call was made.
        verify(env.tabFromFactory).loadUrl(argThat(params -> OTHER_URL.equals(params.getUrl())));
    }

    /**
     * The sender of an intent can't be trusted, so an unattributed navigation must be made from an
     * opaque origin rather than inheriting same-site cookies.
     */
    @Test
    public void navigatesFromOpaqueOrigin_IfNoInitiatorOriginSpecified() {
        Origin opaqueOrigin = mock(Origin.class);
        Origin.setOpaqueOriginFactoryForTesting(() -> opaqueOrigin);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());

        assertEquals(opaqueOrigin, params.getInitiatorOrigin());
    }

    /**
     * Regression test for crbug.com/40061291: callers that have verified the real initiator (e.g.
     * TWA share targets, whose action is verified to be in the app's scope) set it themselves, and
     * it must survive so that SameSite cookies are evaluated against it.
     */
    @Test
    public void keepsInitiatorOrigin_IfSpecifiedByCaller() {
        Origin.setOpaqueOriginFactoryForTesting(() -> mock(Origin.class));
        Origin appOrigin = mock(Origin.class);
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        params.setInitiatorOrigin(appOrigin);
        mNavigationController.navigate(params, new Intent());

        assertEquals(appOrigin, params.getInitiatorOrigin());
    }

    @Test
    public void skipsInitialLoad_WhenReparentingWithSkipLoadExtra() {
        Tab transferredTab = env.prepareTransferredTab();
        env.mIntent.putExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, true);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertTrue(
                IntentUtils.safeGetBooleanExtra(
                        env.mIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        verify(transferredTab, never()).loadUrl(any());
    }

    @Test
    public void loadsInitialUrl_WhenSkipLoadOnReparentingHasNoReparentingParams() {
        env.mIntent.putExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, true);

        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        env.mIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        verify(env.tabFromFactory).loadUrl(argThat(params -> INITIAL_URL.equals(params.getUrl())));
    }

    @Test
    public void loadsUrlInHiddenTab_WithStaleSkipLoadOnReparentingExtra() {
        Tab hiddenTab = env.prepareHiddenTab();
        when(env.webContents.getLastCommittedUrl()).thenReturn(GURL.emptyGURL());
        env.mIntent.putExtra(IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, true);

        mTabController.setUpInitialTab(hiddenTab);
        mTabController.finishNativeInitialization();

        assertFalse(
                IntentUtils.safeGetBooleanExtra(
                        env.mIntent, IntentHandler.EXTRA_SKIP_LOAD_ON_REPARENTING, false));
        verify(hiddenTab).loadUrl(any());
    }

    @Test
    public void attachesCctNavigationInitiator_ForRegularCustomTab() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());

        assertCctNavigationInitiatorAttached(params);
    }

    @Test
    public void attachesCctNavigationInitiator_ForAuthTab() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.AUTH_TAB);

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());

        assertCctNavigationInitiatorAttached(params);
    }

    @Test
    public void doesNotAttachCctNavigationInitiator_ForTrustedWebActivity() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        when(env.intentDataProvider.getActivityType())
                .thenReturn(ActivityType.TRUSTED_WEB_ACTIVITY);

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());

        assertNull(params.getNavigationUIDataSupplier());
    }

    @Test
    public void doesNotAttachCctNavigationInitiator_ForWebappOrWebApk() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEBAPP);
        LoadUrlParams webappParams = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(webappParams, new Intent());
        assertNull(webappParams.getNavigationUIDataSupplier());

        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.WEB_APK);
        LoadUrlParams webApkParams = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(webApkParams, new Intent());
        assertNull(webApkParams.getNavigationUIDataSupplier());
    }

    @Test
    public void doesNotAttachCctNavigationInitiator_ForDevToolsActivity() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        when(env.intentDataProvider.getActivityType()).thenReturn(ActivityType.DEV_TOOLS);

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());

        assertNull(params.getNavigationUIDataSupplier());
    }

    @Test
    public void doesNotAttachCctNavigationInitiator_ForOpenedByChrome() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();
        when(env.intentDataProvider.isOpenedByChrome()).thenReturn(true);

        LoadUrlParams params = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(params, new Intent());

        assertNull(params.getNavigationUIDataSupplier());
    }

    @Test
    public void doesNotAttachCctNavigationInitiator_ForTwaOrChromeNewIntentOnCct() {
        mTabController.setUpInitialTab(null);
        mTabController.finishNativeInitialization();

        Intent twaIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(OTHER_URL));
        twaIntent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);
        LoadUrlParams twaParams = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(twaParams, twaIntent);
        assertNull(twaParams.getNavigationUIDataSupplier());

        Intent chromeIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(OTHER_URL));
        chromeIntent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(chromeIntent);
        LoadUrlParams chromeParams = new LoadUrlParams(OTHER_URL);
        mNavigationController.navigate(chromeParams, chromeIntent);
        assertNull(chromeParams.getNavigationUIDataSupplier());
    }

    private static void assertCctNavigationInitiatorAttached(LoadUrlParams params) {
        assertTrue(params.getNavigationUIDataSupplier() instanceof ChromeNavigationUiData);
        ChromeNavigationUiData uiData =
                (ChromeNavigationUiData) params.getNavigationUIDataSupplier();
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.CHROME_CUSTOM_TABS),
                uiData.getNavigationInitiatorForTesting());
    }

    private CustomTabIntentDataProvider createDataProviderForNewIntent() {
        CustomTabIntentDataProvider dataProvider = mock(CustomTabIntentDataProvider.class);
        when(dataProvider.getUrlToLoad()).thenReturn(OTHER_URL);
        when(dataProvider.getSession()).thenReturn(env.session);
        Intent intent = new Intent(Intent.ACTION_VIEW);
        intent.setData(Uri.parse(OTHER_URL));

        when(dataProvider.getIntent()).thenReturn(intent);
        return dataProvider;
    }
}
