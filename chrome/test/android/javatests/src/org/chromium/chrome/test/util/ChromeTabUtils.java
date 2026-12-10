// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.test.util;

import static org.chromium.base.test.transit.Condition.whether;

import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.SimpleConditions;
import org.chromium.base.test.transit.Triggers;
import org.chromium.chrome.browser.app.ChromeActivity;
import org.chromium.chrome.browser.ntp.IncognitoNewTabPage;
import org.chromium.chrome.browser.ntp.NewTabPage;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tab.TabWebContentsObserver;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.url_constants.UrlOverrideUtils;
import org.chromium.chrome.test.transit.page.NativePageCondition;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.RenderWidgetHostView;
import org.chromium.content_public.browser.WebContents;
import org.chromium.url.GURL;

import java.util.concurrent.Callable;

/** A utility class that contains methods generic to all Tabs tests. */
public class ChromeTabUtils {
    /**
     * The required page load percentage for the page to be considered ready assuming the
     * TextureView is also ready.
     */
    private static final float CONSIDERED_READY_LOAD_PERCENTAGE = 1;

    public static Tab getActivityTab(ChromeActivity activity) {
        return ThreadUtils.runOnUiThreadBlocking(() -> activity.getActivityTab());
    }

    public static int getIndexOnUiThread(TabModel tabModel) {
        return ThreadUtils.runOnUiThreadBlocking(() -> tabModel.index());
    }

    public static int getTabCountOnUiThread(TabModel tabModel) {
        return ThreadUtils.runOnUiThreadBlocking(() -> tabModel.getCount());
    }

    public static String getTitleOnUiThread(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(() -> tab.getTitle());
    }

    public static String getUrlStringOnUiThread(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(() -> tab.getUrl().getSpec());
    }

    public static GURL getUrlOnUiThread(Tab tab) {
        return ThreadUtils.runOnUiThreadBlocking(() -> tab.getUrl());
    }

    /**
     * Starts loading {@code url} in {@code tab} without waiting for the load.
     *
     * <p>Use this for loads that aren't expected to finish normally, e.g. error or interstitial
     * pages, auth prompts, or slow pages in a background tab. For loads expected to finish, use
     * {@code CtaPageStation#loadWebPageProgrammatically()} from a page Station, or without a
     * Station hop on with {@code Triggers.runTo(trigger).hopOnTo(activity, WebPageStation...)}
     * ({@code CctPageStation} for Custom Tabs), which also wait for the page.
     */
    public static void loadUrlOnUiThread(final Tab tab, final String url) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    tab.loadUrl(new LoadUrlParams(url));
                });
    }

    /** Fetch the number of tabs open in the current model. */
    public static int getNumOpenTabs(final ChromeActivity activity) {
        return ThreadUtils.runOnUiThreadBlocking(
                new Callable<>() {
                    @Override
                    public Integer call() {
                        return activity.getCurrentTabModel().getCount();
                    }
                });
    }

    /**
     * Issues a fake notification about the renderer being killed.
     *
     * @param tab {@link Tab} instance where the target renderer resides.
     */
    public static void simulateRendererKilledForTesting(Tab tab) {
        TabWebContentsObserver observer = TabWebContentsObserver.get(tab);
        if (observer != null) {
            observer.simulateRendererKilledForTesting();
        }
    }

    /**
     * @return Whether or not the loading and rendering of the page is done.
     */
    public static boolean isLoadingAndRenderingDone(Tab tab) {
        return isRendererReady(tab) && tab.getProgress() >= CONSIDERED_READY_LOAD_PERCENTAGE;
    }

    /**
     * @return Whether or not the tab has something valid to render.
     */
    public static boolean isRendererReady(Tab tab) {
        if (tab.getNativePage() != null) return true;
        WebContents webContents = tab.getWebContents();
        if (webContents == null) return false;

        RenderWidgetHostView rwhv = webContents.getRenderWidgetHostView();
        return rwhv != null && rwhv.isReady();
    }

    /**
     * Waits for the NTP owned by the passed in tab to be fully loaded.
     *
     * @param tab The tab to be monitored for NTP loading.
     * @deprecated Use {@code NewTabPageTestUtils#waitForNtpLoaded(Tab)}, which hops on Public
     *     Transit at the NTP Station, or start at the NTP with an entry point such as {@code
     *     startOnNtp()}.
     */
    // TODO(crbug.com/586569481): Remove once legacy tests that start on the NTP or open NTPs via
    // the *FromMenu() helpers use a Public Transit entry point or hop on.
    @Deprecated
    public static void waitForNtpLoaded(final Tab tab) {
        if (tab.isIncognito()) {
            NativePageCondition<IncognitoNewTabPage> nativePage =
                    new NativePageCondition<>(IncognitoNewTabPage.class, () -> tab);
            Triggers.noopTo()
                    .waitFor(
                            nativePage,
                            SimpleConditions.uiThreadCondition(
                                    "Incognito NTP is loaded",
                                    nativePage,
                                    ntp -> whether(ntp.isLoadedForTests())));
        } else if (UrlOverrideUtils.isWebUiNtpOverrideEnabled()) {
            Triggers.noopTo()
                    .waitFor(
                            SimpleConditions.uiThreadCondition(
                                    "WebUI NTP renderer is ready",
                                    () -> whether(isRendererReady(tab), "isRendererReady")));
        } else {
            NativePageCondition<NewTabPage> nativePage =
                    new NativePageCondition<>(NewTabPage.class, () -> tab);
            Triggers.noopTo()
                    .waitFor(
                            nativePage,
                            SimpleConditions.uiThreadCondition(
                                    "Regular NTP is loaded",
                                    nativePage,
                                    ntp -> whether(ntp.isLoadedForTests())));
        }
    }
}
