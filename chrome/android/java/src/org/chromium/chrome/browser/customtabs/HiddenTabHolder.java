// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.customtabs;

import static androidx.browser.customtabs.CustomTabsIntent.EXTRA_NETWORK;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Intent;
import android.os.Bundle;
import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;
import androidx.browser.customtabs.CustomTabsSessionToken;
import androidx.browser.customtabs.TrustedWebUtils;
import androidx.browser.trusted.TrustedWebActivityIntentBuilder;

import org.chromium.base.Callback;
import org.chromium.base.IntentUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.TraceEvent;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.IntentHandler;
import org.chromium.chrome.browser.WarmupManager;
import org.chromium.chrome.browser.browserservices.intents.BrowserServicesIntentDataProvider;
import org.chromium.chrome.browser.browserservices.intents.SessionHolder;
import org.chromium.chrome.browser.customtabs.apptabs.TabbedCctAccountUtils;
import org.chromium.chrome.browser.customtabs.content.CustomTabActivityTabController;
import org.chromium.chrome.browser.customtabs.content.TabObserverRegistrar;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.page_load_metrics.ChromeNavigationInitiator;
import org.chromium.chrome.browser.preloading.PreloadingDataBridge;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.renderer_host.ChromeNavigationUiData;
import org.chromium.chrome.browser.tab.RedirectHandlerTabHelper;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabLaunchType;
import org.chromium.chrome.browser.tab.TabObserver;
import org.chromium.chrome.browser.tab.TabSelectionType;
import org.chromium.components.embedder_support.util.UrlUtilities;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.Referrer;
import org.chromium.network.mojom.ReferrerPolicy;
import org.chromium.ui.base.PageTransition;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.Origin;

import java.util.Objects;

/**
 * Holds a hidden tab which may be used to preload pages before a CustomTabActivity is launched.
 *
 * <p>Lifecycle: 1:1 relationship between this and {@link CustomTabsConnection}. <br>
 * Thread safety: Only access on UI Thread. <br>
 * Native: This class needs native to be loaded (since it creates Tabs).
 */
@NullMarked
public class HiddenTabHolder {
    /** Holds the parameters for the current hidden tab speculation. */
    @VisibleForTesting
    static final class SpeculationParams {
        public final @Nullable SessionHolder session;
        public final HiddenTab hiddenTab;
        public final String referrer;
        public final boolean isEarlyNav;
        public final @Nullable String clientPackageName;
        public final @Nullable String accountId;

        private SpeculationParams(
                @Nullable SessionHolder session,
                @Nullable String url,
                Tab tab,
                String referrer,
                TabObserverRegistrar tabObserverRegistrar,
                CustomTabObserver customTabObserver,
                CustomTabNavigationEventObserver customTabNavigationEventObserver,
                boolean isEarlyNav,
                @Nullable String clientPackageName,
                @Nullable String accountId) {
            this.session = session;
            this.hiddenTab =
                    new HiddenTab(
                            tab,
                            tabObserverRegistrar,
                            customTabObserver,
                            customTabNavigationEventObserver,
                            url);
            this.referrer = referrer;
            this.isEarlyNav = isEarlyNav;
            this.clientPackageName = clientPackageName;
            this.accountId = accountId;
        }
    }

    public static class HiddenTab {
        public final Tab tab;
        public final TabObserverRegistrar tabObserverRegistrar;
        public final CustomTabObserver customTabObserver;
        public final CustomTabNavigationEventObserver customTabNavigationEventObserver;
        public final @Nullable String url;

        public HiddenTab(
                Tab tab,
                TabObserverRegistrar tabObserverRegistrar,
                CustomTabObserver customTabObserver,
                CustomTabNavigationEventObserver customTabNavigationEventObserver,
                @Nullable String url) {
            this.tab = tab;
            this.tabObserverRegistrar = tabObserverRegistrar;
            this.customTabObserver = customTabObserver;
            this.customTabNavigationEventObserver = customTabNavigationEventObserver;
            this.url = url;
        }
    }

    private class HiddenTabObserver implements TabObserver {
        @Override
        public void onCrash(Tab tab) {
            if (mSpeculation == null || mSpeculation.hiddenTab.tab != tab) return;
            destroyHiddenTab(null);
        }

        @Override
        public void onActivityAttachmentChanged(Tab tab, @Nullable WindowAndroid window) {
            tab.removeObserver(this);
        }
    }

    private @Nullable SpeculationParams mSpeculation;

    /**
     * Creates a hidden tab and initiates a navigation.
     *
     * @param tabCreatedCallback Callback run with the tab that is created. This is run before the
     *     url is loaded.
     * @param session The {@link CustomTabsSessionToken} for the Tab to be associated with.
     * @param profile The Profile the tab is associated with.
     * @param clientManager The {@link ClientManager} to get referrer information and link
     *     PostMessage.
     * @param url The URL to load into the Tab.
     * @param extras Extras to be passed that may contain referrer information.
     * @param webContents The {@link WebContents} to use in the hidden tab. If null the default is
     *     used.
     */
    void launchUrlInHiddenTab(
            Callback<Tab> tabCreatedCallback,
            SessionHolder session,
            Profile profile,
            ClientManager clientManager,
            String url,
            @Nullable Bundle extras,
            @Nullable WebContents webContents) {
        // If a new speculation arrives with an early-nav in progress, don't clobber the early nav.
        if (mSpeculation != null && mSpeculation.isEarlyNav) return;
        assert mSpeculation == null;
        Intent extrasIntent = new Intent();
        if (extras != null) {
            try {
                extrasIntent.putExtras(extras);
            } catch (Throwable t) {
                // Catches un-parceling exceptions from the untrusted client Bundle.
                return;
            }
        }

        // Ensures no Browser.EXTRA_HEADERS were in the Intent.
        if (IntentHandler.getExtraHeadersFromIntent(extrasIntent) != null) return;

        WarmupManager warmupManager = WarmupManager.getInstance();
        // launchUrlInHiddenTab is called only during speculative loads/as a side effect of
        // mayLaunchUrl being called. Hence, it's safe to always pass targetsNetwork = false because
        // multi-network CCT does not support that. Or, more correctly, currently multi-network CCT
        // ignores these performance improvements, as it's not considered performance critical and
        // supporting this would increase its complexity by a lot.
        if (warmupManager.hasSpareTab(profile, /* targetsNetwork= */ false)
                && webContents != null) {
            warmupManager.destroySpareTab();
        }
        warmupManager.createRegularSpareTab(profile, webContents);
        // In case creating the tab fails for some reason.
        // See above as to why we can always pass targetsNetwork = false.
        if (!warmupManager.hasSpareTab(profile, /* targetsNetwork= */ false)) return;
        Tab tab =
                warmupManager.takeSpareTab(
                        profile, true, TabLaunchType.FROM_SPECULATIVE_BACKGROUND_CREATION);

        tabCreatedCallback.onResult(tab);

        tab.addObserver(new HiddenTabObserver());

        // Updating post message as soon as we have a valid WebContents.
        clientManager.resetPostMessageHandlerForSession(session, tab.getWebContents());

        LoadUrlParams loadParams = new LoadUrlParams(url);
        String referrer = IntentHandler.getReferrerUrlIncludingExtraHeaders(extrasIntent);
        if (referrer == null && clientManager.getDefaultReferrerForSession(session) != null) {
            var sessionReferrer = clientManager.getDefaultReferrerForSession(session);
            referrer = assumeNonNull(sessionReferrer).getUrl();
        }
        if (referrer == null) referrer = "";
        if (!referrer.isEmpty()) {
            loadParams.setReferrer(new Referrer(referrer, ReferrerPolicy.DEFAULT));
        }
        // The sender of an intent can't be trusted, so we navigate from an opaque Origin to
        // avoid sending same-site cookies.
        loadParams.setInitiatorOrigin(Origin.createOpaqueOrigin());

        loadParams.setTransitionType(PageTransition.LINK | PageTransition.FROM_API);
        RedirectHandlerTabHelper.getOrCreateHandlerFor(tab).setIsPrefetchLoadForIntent(true);

        TabObserverRegistrar registrar = new TabObserverRegistrar();
        CustomTabObserver customTabObserver =
                new CustomTabObserver(/* openedByChrome= */ false, session);
        CustomTabNavigationEventObserver customTabNavigationEventObserver =
                new CustomTabNavigationEventObserver(session, /* forPrerender= */ true);
        CustomTabActivityTabController.addTabNavigationObservers(
                registrar, customTabObserver, customTabNavigationEventObserver, tab, session);

        String accountId =
                normalizeEmptyToNull(
                        IntentUtils.safeGetStringExtra(
                                extrasIntent,
                                CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID));
        mSpeculation =
                new SpeculationParams(
                        session,
                        url,
                        tab,
                        referrer,
                        registrar,
                        customTabObserver,
                        customTabNavigationEventObserver,
                        /* isEarlyNav= */ false,
                        clientManager.getClientPackageNameForSession(session),
                        accountId);
        ChromeNavigationUiData.getOrCreate(loadParams)
                .setNavigationInitiator(ChromeNavigationInitiator.CHROME_CUSTOM_TABS);
        tab.loadUrl(loadParams);
    }

    /**
     * Returns the preloaded {@link Tab} if it matches the given |url| and |referrer|. Null if no
     * such {@link Tab}. If a {@link Tab} is preloaded but it does not match, it is discarded.
     *
     * @param session The Binder object identifying a session the hidden tab was created for.
     * @param ignoreFragments Whether to ignore fragments while matching the url.
     * @param url The URL the tab is for.
     * @param intentDataProvider The {@link BrowserServicesIntentDataProvider} created from the
     *     Custom Tabs Intent.
     * @return The hidden tab, or null.
     */
    @Nullable HiddenTab takeHiddenTab(
            @Nullable SessionHolder session,
            boolean ignoreFragments,
            String url,
            BrowserServicesIntentDataProvider intentDataProvider) {
        try (TraceEvent e = TraceEvent.scoped("CustomTabsConnection.takeHiddenTab")) {
            if (mSpeculation == null) return null;
            if (intentDataProvider.shouldOpenTabSwitcherOnLaunch()) {
                String launchPackageName = getLaunchClientPackageName(intentDataProvider);
                if (!TextUtils.isEmpty(launchPackageName)) {
                    destroyHiddenTabIfAccountMismatch(
                            launchPackageName, intentDataProvider.getTabbedCctAccountId());
                }
                return null;
            }
            // ~10% of CCT startups have no session, allow them to use Early Nav.
            if (!Objects.equals(session, mSpeculation.session)) return null;

            HiddenTab hiddenTab = mSpeculation.hiddenTab;
            String speculatedUrl = hiddenTab.url;
            String speculationReferrer = mSpeculation.referrer;
            String speculationPackageName = mSpeculation.clientPackageName;
            String speculationAccountId = mSpeculation.accountId;

            mSpeculation = null;

            boolean urlsMatch =
                    ignoreFragments
                            ? UrlUtilities.urlsMatchIgnoringFragments(speculatedUrl, url)
                            : TextUtils.equals(speculatedUrl, url);

            String referrer =
                    IntentHandler.getReferrerUrlIncludingExtraHeaders(
                            assertNonNull(intentDataProvider.getIntent()));
            if (referrer == null) referrer = "";

            boolean scopeMatches =
                    matchesClientAndAccountScope(
                            speculationPackageName, speculationAccountId, intentDataProvider);

            if (urlsMatch && TextUtils.equals(speculationReferrer, referrer) && scopeMatches) {
                return hiddenTab;
            } else {
                destroyHiddenTabAndObservers(hiddenTab);
                return null;
            }
        }
    }

    private static boolean matchesClientAndAccountScope(
            @Nullable String speculationPackageName,
            @Nullable String speculationAccountId,
            BrowserServicesIntentDataProvider intentDataProvider) {
        String launchPackageName = getLaunchClientPackageName(intentDataProvider);
        if (!Objects.equals(
                normalizeEmptyToNull(speculationPackageName),
                normalizeEmptyToNull(launchPackageName))) {
            return false;
        }
        return TabbedCctAccountUtils.isSameAccount(
                speculationAccountId, intentDataProvider.getTabbedCctAccountId());
    }

    private static @Nullable String getLaunchClientPackageName(
            BrowserServicesIntentDataProvider intentDataProvider) {
        String launchPackageName = intentDataProvider.getClientPackageName();
        if (TextUtils.isEmpty(launchPackageName)) {
            launchPackageName = intentDataProvider.getClientPackageNameIdentitySharing();
        }
        return launchPackageName;
    }

    private static @Nullable String normalizeEmptyToNull(@Nullable String value) {
        return TextUtils.isEmpty(value) ? null : value;
    }

    /**
     * Cancels a preloaded hidden tab owned by {@code clientPackageName} when its account scope does
     * not match {@code activeAccountId}.
     */
    void destroyHiddenTabIfAccountMismatch(
            String clientPackageName, @Nullable String activeAccountId) {
        ThreadUtils.assertOnUiThread();
        if (TextUtils.isEmpty(clientPackageName)) return;
        if (mSpeculation == null || mSpeculation.isEarlyNav) return;
        if (!TextUtils.equals(clientPackageName, mSpeculation.clientPackageName)) return;
        if (TabbedCctAccountUtils.isSameAccount(mSpeculation.accountId, activeAccountId)) return;
        destroyHiddenTabAndObservers(mSpeculation.hiddenTab);
        mSpeculation = null;
    }

    /** Cancels the speculation for a given session, or any session if null. */
    void destroyHiddenTab(@Nullable SessionHolder session) {
        if (mSpeculation == null) return;
        if (session != null && !session.equals(mSpeculation.session)) return;
        if (mSpeculation.isEarlyNav) return;

        destroyHiddenTabAndObservers(mSpeculation.hiddenTab);
        mSpeculation = null;
    }

    private static void destroyHiddenTabAndObservers(HiddenTab hiddenTab) {
        hiddenTab.tabObserverRegistrar.destroy();
        hiddenTab.tab.destroy();
    }

    /** Returns whether there currently is a hidden tab. */
    boolean hasHiddenTab() {
        return mSpeculation != null;
    }

    public boolean startEarlynavigation(Profile profile, Intent intent) {
        // Don't clobber an existing speculation.
        if (mSpeculation != null) return false;

        // CCT Multi-network isn't supported here.
        if (IntentUtils.safeGetParcelableExtra(intent, EXTRA_NETWORK) != null) {
            return false;
        }

        SessionHolder token = SessionHolder.getSessionHolderFromIntent(intent);
        // Tab-switcher-only launches open the tab picker directly without loading a page.
        if (CustomTabIntentDataProvider.shouldOpenTabSwitcherOnLaunch(intent, token)) {
            return false;
        }

        WarmupManager manager = WarmupManager.getInstance();
        if (!manager.hasSpareTab(profile, /* targetsNetwork= */ false)) return false;

        boolean isTrustedWebActivity =
                IntentUtils.safeGetBooleanExtra(
                        intent, TrustedWebUtils.EXTRA_LAUNCH_AS_TRUSTED_WEB_ACTIVITY, false);

        // Start hidden as Tab needs to be shown after observers are attached.
        Tab tab =
                WarmupManager.getInstance()
                        .takeSpareTab(profile, true, TabLaunchType.FROM_EXTERNAL_APP);

        String url = IntentHandler.getUrlFromIntent(intent);
        assert url != null;
        LoadUrlParams params = new LoadUrlParams(url);
        IntentHandler.addReferrerAndHeaders(params, intent);
        int transitionType =
                isTrustedWebActivity
                        ? PageTransition.AUTO_TOPLEVEL | PageTransition.FROM_API
                        : PageTransition.LINK | PageTransition.FROM_API;
        params.setTransitionType(IntentHandler.getTransitionTypeFromIntent(intent, transitionType));
        params.setInitiatorOrigin(Origin.createOpaqueOrigin());
        RedirectHandlerTabHelper.updateIntentInTab(tab, intent, /* isCustomTab= */ true);

        String referrer = IntentHandler.getReferrerUrlIncludingExtraHeaders(intent);
        if (referrer == null) referrer = "";

        TabObserverRegistrar registrar = new TabObserverRegistrar();
        CustomTabObserver customTabObserver =
                new CustomTabObserver(/* openedByChrome= */ false, token);
        CustomTabNavigationEventObserver customTabNavigationEventObserver =
                new CustomTabNavigationEventObserver(token, /* forPrerender= */ false);
        CustomTabActivityTabController.addTabNavigationObservers(
                registrar, customTabObserver, customTabNavigationEventObserver, tab, token);

        tab.show(TabSelectionType.FROM_NEW);

        // Unlike a prerender, this isn't a speculative load, so we can record metrics for it
        // unconditionally.
        customTabObserver.trackNextPageLoadForLaunch(tab, intent);

        if (isTrustedWebActivity) {
            var packageName =
                    CustomTabsConnection.getInstance().getClientPackageNameForSession(token);
            TwaOfflineDataProvider.createFor(
                    tab,
                    url,
                    IntentUtils.safeGetStringArrayListExtra(
                            intent,
                            TrustedWebActivityIntentBuilder.EXTRA_ADDITIONAL_TRUSTED_ORIGINS),
                    assertNonNull(packageName));
        }

        String clientPackageName =
                CustomTabIntentDataProvider.getClientPackageNameFromSessionOrCallingActivity(
                        intent, token);
        if (TextUtils.isEmpty(clientPackageName)) {
            clientPackageName =
                    IntentUtils.safeGetStringExtra(
                            intent, IntentHandler.EXTRA_LAUNCHED_FROM_PACKAGE);
        }
        String accountId =
                normalizeEmptyToNull(
                        IntentUtils.safeGetStringExtra(
                                intent, CustomTabIntentDataProvider.EXTRA_TABBED_CCT_ACCOUNT_ID));
        mSpeculation =
                new SpeculationParams(
                        token,
                        url,
                        tab,
                        referrer,
                        registrar,
                        customTabObserver,
                        customTabNavigationEventObserver,
                        /* isEarlyNav= */ true,
                        clientPackageName,
                        accountId);

        // Notifies PreloadingImpl that a navigation to CCT is happening. This is used to calculate
        // the recall of CCT prefetch's attempt. Please see
        // PreloadingData::setIsNavigationInDomainCallback for more details.
        if (ChromeFeatureList.sCctNavigationalPrefetch.isEnabled()) {
            WebContents webContents = tab.getWebContents();
            if (webContents != null) {
                PreloadingDataBridge.setIsNavigationInDomainCallbackForCct(webContents);
            }
        }

        intent.putExtra(IntentHandler.EXTRA_CCT_EARLY_NAV, true);
        if (!isTrustedWebActivity && !IntentHandler.wasIntentSenderChrome(intent)) {
            ChromeNavigationUiData.getOrCreate(params)
                    .setNavigationInitiator(ChromeNavigationInitiator.CHROME_CUSTOM_TABS);
        }
        tab.loadUrl(params);
        return true;
    }

    public @Nullable Tab getHiddenTabForTesting() {
        return mSpeculation != null ? mSpeculation.hiddenTab.tab : null;
    }

    @Nullable SpeculationParams getSpeculationParamsForTesting() {
        return mSpeculation;
    }
}
