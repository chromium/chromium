// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.TrustedWebUtils;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.ContextUtils;
import org.chromium.base.IntentUtils;
import org.chromium.base.UserDataHost;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.customtabs.HiddenTabHolder.HiddenTab;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.url.JUnitTestGURLs;
import org.chromium.url.Origin;

/** Unit tests for {@link HiddenTabHolder} Tabbed CCT scope and switcher launch guards. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures(ChromeFeatureList.CCT_REPORT_PRERENDER_EVENTS)
public class HiddenTabHolderUnitTest {
    private static final String CLIENT_PACKAGE = "com.google.android.googlequicksearchbox";
    private static final String OTHER_PACKAGE = "com.example.other";
    private static final String URL = JUnitTestGURLs.EXAMPLE_URL.getSpec();

    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Mock private WarmupManager mWarmupManager;
    @Mock private Profile mProfile;
    @Mock private ClientManager mClientManager;
    @Mock private Tab mTab;

    private final UserDataHost mUserDataHost = new UserDataHost();
    private SessionHolder mSession;
    private HiddenTabHolder mHolder;

    @Before
    public void setUp() {
        Origin.setOpaqueOriginFactoryForTesting(() -> mock(Origin.class));
        WarmupManager.setInstanceForTesting(mWarmupManager);
        when(mWarmupManager.hasSpareTab(any(), anyBoolean())).thenReturn(true);
        when(mWarmupManager.takeSpareTab(any(), anyBoolean(), anyInt())).thenReturn(mTab);
        when(mTab.getUserDataHost()).thenReturn(mUserDataHost);

        CustomTabsSessionToken token = CustomTabsSessionToken.createMockSessionTokenForTesting();
        mSession = SessionHolder.of(token);
        when(mClientManager.getClientPackageNameForSession(mSession)).thenReturn(CLIENT_PACKAGE);

        mHolder = new HiddenTabHolder();
    }

    private void speculateWithExtras(Bundle extras) {
        mHolder.launchUrlInHiddenTab(
                tab -> {},
                mSession,
                mProfile,
                mClientManager,
                URL,
                extras,
                /* webContents= */ null);
    }

    private BrowserServicesIntentDataProvider mockLaunchProvider(
            String packageName, String accountId, boolean openTabSwitcher) {
        BrowserServicesIntentDataProvider provider = mock(BrowserServicesIntentDataProvider.class);
        Intent launchIntent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        when(provider.getIntent()).thenReturn(launchIntent);
        when(provider.getClientPackageName()).thenReturn(packageName);
        when(provider.getTabbedCctAccountId()).thenReturn(accountId);
        when(provider.shouldOpenTabSwitcherOnLaunch()).thenReturn(openTabSwitcher);
        return provider;
    }

    @Test
    public void takeHiddenTab_matchingAccountScope_returnsTab() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_A", /* openTabSwitcher= */ false));

        assertNotNull(taken);
        assertEquals(mTab, taken.tab);
        verify(mTab, never()).destroy();
    }

    @Test
    public void takeHiddenTab_mismatchedAccountScope_destroysTabAndReturnsNull() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_B", /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void takeHiddenTab_signedInToSignedOutSwitch_destroysTabAndReturnsNull() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, null, /* openTabSwitcher= */ false));

        assertNull(taken);
        verify(mTab).destroy();
    }

    @Test
    public void takeHiddenTab_signedOutToSignedInSwitch_destroysTabAndReturnsNull() {
        speculateWithExtras(new Bundle());

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_A", /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void takeHiddenTab_legacyUntaggedSpeculation_allowsUntaggedLaunch() {
        speculateWithExtras(new Bundle());

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, null, /* openTabSwitcher= */ false));

        assertNotNull(taken);
        assertEquals(mTab, taken.tab);
        verify(mTab, never()).destroy();
    }

    @Test
    public void takeHiddenTab_emptyAndNullAccountId_treatedEquivalently() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, null, /* openTabSwitcher= */ false));

        assertNotNull(taken);
        assertEquals(mTab, taken.tab);
        verify(mTab, never()).destroy();
    }

    @Test
    public void takeHiddenTab_mismatchedClientPackage_destroysTabAndReturnsNull() {
        speculateWithExtras(new Bundle());

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(OTHER_PACKAGE, null, /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void takeHiddenTab_emptyLaunchPackage_failsClosedWhenSpeculationHasPackage() {
        speculateWithExtras(new Bundle());

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(null, null, /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void takeHiddenTab_openTabSwitcherLaunch_matchingAccount_preservesSpeculation() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_A", /* openTabSwitcher= */ true));

        assertNull(taken);
        assertTrue(mHolder.hasHiddenTab());
        verify(mTab, never()).destroy();
    }

    @Test
    public void takeHiddenTab_openTabSwitcherLaunch_mismatchedAccount_destroysSpeculation() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_B", /* openTabSwitcher= */ true));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void takeHiddenTab_openTabSwitcherLaunch_otherClient_preservesSpeculation() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(OTHER_PACKAGE, "acct_B", /* openTabSwitcher= */ true));

        assertNull(taken);
        assertTrue(mHolder.hasHiddenTab());
        verify(mTab, never()).destroy();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void startEarlyNavigation_openTabSwitcherIntent_whenEligible_returnsFalse() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, CLIENT_PACKAGE);

        assertFalse(mHolder.startEarlynavigation(mProfile, intent));
        assertFalse(mHolder.hasHiddenTab());
        verify(mWarmupManager, never()).takeSpareTab(any(), anyBoolean(), anyInt());
    }

    @Test
    @DisableFeatures({
        ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER,
        ChromeFeatureList.TABBED_CCT_IF_ALLOWED_BY_EMBEDDER
    })
    public void startEarlyNavigation_openTabSwitcherIntent_whenFeatureDisabled_startsNavigation() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, CLIENT_PACKAGE);

        assertTrue(mHolder.startEarlynavigation(mProfile, intent));
        assertTrue(mHolder.hasHiddenTab());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void startEarlyNavigation_openTabSwitcherIntent_whenMissingPackage_startsNavigation() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);

        assertTrue(mHolder.startEarlynavigation(mProfile, intent));
        assertTrue(mHolder.hasHiddenTab());
    }

    @Test
    @EnableFeatures(ChromeFeatureList.TABBED_CCT_IF_ENABLED_BY_EMBEDDER)
    public void startEarlyNavigation_openTabSwitcherIntent_whenOptedOut_startsNavigation() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ENABLED_BY_EMBEDDER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_OPEN_TAB_SWITCHER, true);
        intent.putExtra(CustomTabIntentDataProvider.EXTRA_DISABLE_APP_TAB_RETENTION, true);
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, CLIENT_PACKAGE);

        assertTrue(mHolder.startEarlynavigation(mProfile, intent));
        assertTrue(mHolder.hasHiddenTab());
    }

    @Test
    public void takeHiddenTab_nonStringAccountIdExtra_cannotMatchSignedInLaunch() {
        Bundle extras = new Bundle();
        extras.putInt(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, 42);
        speculateWithExtras(extras);

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        mSession,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_A", /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void startEarlyNavigation_signedOutLaunch_cannotBeConsumedBySignedInLaunch() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, CLIENT_PACKAGE);
        assertTrue(mHolder.startEarlynavigation(mProfile, intent));

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        /* session= */ null,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(CLIENT_PACKAGE, "acct_A", /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void startEarlyNavigation_sessionlessPackageScope_failsClosedOnMissingLaunchPackage() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.putExtra(IntentHandler.EXTRA_CALLING_ACTIVITY_PACKAGE, CLIENT_PACKAGE);
        assertTrue(mHolder.startEarlynavigation(mProfile, intent));

        HiddenTab taken =
                mHolder.takeHiddenTab(
                        /* session= */ null,
                        /* ignoreFragments= */ false,
                        URL,
                        mockLaunchProvider(null, null, /* openTabSwitcher= */ false));

        assertNull(taken);
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void destroyHiddenTabIfAccountMismatch_evictsOnlyMismatchedAccountForMatchingClient() {
        Bundle extras = new Bundle();
        extras.putString(CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID, "acct_A");
        speculateWithExtras(extras);

        mHolder.destroyHiddenTabIfAccountMismatch("", "acct_B");
        assertTrue(mHolder.hasHiddenTab());

        mHolder.destroyHiddenTabIfAccountMismatch(OTHER_PACKAGE, "acct_B");
        assertTrue(mHolder.hasHiddenTab());

        mHolder.destroyHiddenTabIfAccountMismatch(CLIENT_PACKAGE, "acct_A");
        assertTrue(mHolder.hasHiddenTab());

        mHolder.destroyHiddenTabIfAccountMismatch(CLIENT_PACKAGE, "acct_B");
        assertFalse(mHolder.hasHiddenTab());
        verify(mTab).destroy();
    }

    @Test
    public void launchUrlInHiddenTab_attachesCctNavigationInitiator() {
        speculateWithExtras(new Bundle());

        assertCctNavigationInitiatorAttached(captureLoadedUrlParams());
    }

    @Test
    public void startEarlyNavigation_attachesCctNavigationInitiator() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        assertTrue(mHolder.startEarlynavigation(mProfile, intent));

        assertCctNavigationInitiatorAttached(captureLoadedUrlParams());
    }

    @Test
    public void startEarlyNavigation_trustedWebActivity_doesNotAttachCctNavigationInitiator() {
        CustomTabsConnection mockConnection = mock(CustomTabsConnection.class);
        when(mockConnection.getClientPackageNameForSession(any())).thenReturn(CLIENT_PACKAGE);
        CustomTabsConnection.setInstanceForTesting(mockConnection);
        try {
            Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
            intent.putExtra(TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, true);
            assertTrue(mHolder.startEarlynavigation(mProfile, intent));

            assertNull(captureLoadedUrlParams().getNavigationUIDataSupplier());
        } finally {
            CustomTabsConnection.setInstanceForTesting(null);
        }
    }

    @Test
    public void startEarlyNavigation_openedByChrome_doesNotAttachCctNavigationInitiator() {
        Intent intent = new Intent(Intent.ACTION_VIEW, Uri.parse(URL));
        intent.setPackage(ContextUtils.getApplicationContext().getPackageName());
        IntentUtils.addTrustedIntentExtras(intent);
        assertTrue(mHolder.startEarlynavigation(mProfile, intent));

        assertNull(captureLoadedUrlParams().getNavigationUIDataSupplier());
    }

    private LoadUrlParams captureLoadedUrlParams() {
        ArgumentCaptor<LoadUrlParams> paramsCaptor = ArgumentCaptor.forClass(LoadUrlParams.class);
        verify(mTab).loadUrl(paramsCaptor.capture());
        return paramsCaptor.getValue();
    }

    private static void assertCctNavigationInitiatorAttached(LoadUrlParams params) {
        assertTrue(params.getNavigationUIDataSupplier() instanceof ChromeNavigationUiData);
        ChromeNavigationUiData uiData =
                (ChromeNavigationUiData) params.getNavigationUIDataSupplier();
        assertEquals(
                Integer.valueOf(ChromeNavigationInitiator.CHROME_CUSTOM_TABS),
                uiData.getNavigationInitiatorForTesting());
    }
}
