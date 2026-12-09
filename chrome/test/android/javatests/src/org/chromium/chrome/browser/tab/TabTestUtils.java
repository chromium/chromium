// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import android.content.Context;
import android.util.LongSparseArray;
import android.view.View;

import androidx.annotation.Nullable;

import org.mockito.Mockito;

import org.chromium.base.ObserverList;
import org.chromium.base.ThreadUtils;
import org.chromium.content_public.browser.LoadUrlParams;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.common.ResourceRequestBody;
import org.chromium.url.GURL;

import java.util.concurrent.atomic.AtomicLong;

/** Exposes helper functions to be used in tests to instrument tab interaction. */
public class TabTestUtils {
    private static final AtomicLong sNextNativePtr = new AtomicLong(1L);

    /** Returns the observers registered for the given tab. */
    public static Iterable<TabObserver> getTabObservers(Tab tab) {
        return ((TabImpl) tab).getTabObservers();
    }

    /** Returns the rewindable iterator over observers registered for the given tab. */
    public static ObserverList.RewindableIterator<TabObserver> getRewindableTabObservers(Tab tab) {
        return ((TabImpl) tab).getRewindableTabObservers();
    }

    /**
     * Initializes {@link Tab} with {@code webContents}. If {@code webContents} is {@code null} a
     * new {@link WebContents} will be created for this {@link Tab}.
     *
     * @see TabImpl#initialize()
     */
    public static void initialize(
            Tab tab,
            Tab parent,
            @Nullable @TabCreationState Integer creationState,
            @Nullable LoadUrlParams loadUrlParams,
            @Nullable String titleForLazyLoad,
            WebContents webContents,
            @Nullable TabDelegateFactory delegateFactory,
            boolean initiallyHidden,
            TabState tabState,
            boolean initializeRenderer,
            boolean isPinned) {
        ((TabImpl) tab)
                .initialize(
                        parent,
                        creationState,
                        loadUrlParams,
                        titleForLazyLoad,
                        webContents,
                        delegateFactory,
                        initiallyHidden,
                        tabState,
                        initializeRenderer,
                        isPinned);
    }

    /** Set the last hidden timestamp. */
    public static void setLastNavigationCommittedTimestampMillis(Tab tab, long ts) {
        ((TabImpl) tab).setLastNavigationCommittedTimestampMillis(ts);
    }

    /** Set a new {@link WebContentsState} to a given tab. */
    public static void setWebContentsState(Tab tab, WebContentsState webContentsState) {
        ((TabImpl) tab).setWebContentsState(webContentsState);
    }

    /**
     * Simulates the first visually non empty paint for the given |tab|.
     * @param tab Tab on which the simulated event will be sent.
     */
    public static void simulateFirstVisuallyNonEmptyPaint(Tab tab) {
        for (TabObserver observer : getTabObservers(tab)) {
            observer.didFirstVisuallyNonEmptyPaint(tab);
        }
    }

    /**
     * Simulates page loaded for the given |tab|.
     * @param tab Tab on which the simulated event will be sent.
     */
    public static void simulatePageLoadFinished(Tab tab) {
        for (TabObserver observer : getTabObservers(tab)) {
            observer.onPageLoadFinished(tab, tab.getUrl());
        }
    }

    /**
     * Simulates page load failed for the given |tab|.
     * @param tab Tab on which the simulated event will be sent.
     * @param errorCode Errorcode to send to the page.
     */
    public static void simulatePageLoadFailed(Tab tab, int errorCode) {
        for (TabObserver observer : getTabObservers(tab)) {
            observer.onPageLoadFailed(tab, errorCode);
        }
    }

    /**
     * Simulates a crash of the given |tab|.
     * @param tab Tab on which the simulated event will be sent.
     * @param sadTabShown Whether the sad tab was shown.
     */
    public static void simulateCrash(Tab tab, boolean sadTabShown) {
        setupSadTab(tab, sadTabShown);
        for (TabObserver observer : getTabObservers(tab)) {
            observer.onCrash(tab);
        }
    }

    private static void setupSadTab(Tab tab, boolean show) {
        boolean isShowing = SadTab.isShowing(tab);
        if (!show && isShowing) {
            SadTab.get(tab).removeIfPresent();
        } else if (show && !isShowing) {
            SadTab sadTab =
                    new SadTab(tab) {
                        @Override
                        public View createView(
                                Context context,
                                Runnable suggestionAction,
                                Runnable buttonAction,
                                boolean showSendFeedbackView,
                                boolean isIncognito) {
                            return new View(context);
                        }
                    };
            ThreadUtils.runOnUiThreadBlocking(
                    () -> {
                        SadTab.initForTesting(tab, sadTab);
                        sadTab.show(TabImpl.getThemedApplicationContext(), () -> {}, () -> {});
                    });
        }
    }

    /**
     * Simulates a change of theme color for the given |tab|.
     * @param tab Tab on which the simulated event will be sent.
     * @param color Color to send to the tab.
     */
    public static void simulateChangeThemeColor(Tab tab, int color) {
        for (TabObserver observer : getTabObservers(tab)) {
            observer.onDidChangeThemeColor(tab, color);
        }
    }

    /**
     * Restore tab's internal states from a given {@link TabState}.
     * @param tab {@link Tab} to restore.
     * @param state {@link TabState} containing the state info to restore the tab with.
     */
    public static void restoreFieldsFromState(Tab tab, TabState state) {
        ((TabImpl) tab).restoreFieldsFromState(state);
    }

    /**
     * @param tab {@link Tab} object.
     * @return {@link TabDelegateFactory} for a given tab.
     */
    public static TabDelegateFactory getDelegateFactory(Tab tab) {
        return ((TabImpl) tab).getDelegateFactory();
    }

    /**
     * @param tab {@link Tab} object.
     * @return {@code true} if the current tab is a custom tab.
     */
    public static boolean isCustomTab(Tab tab) {
        return getTabWebContentsDelegate(tab).isCustomTab();
    }

    /**
     * @param tab {@link Tab} object.
     * @return {@link TabWebContentsDelegateAndroid} object for a given tab.
     */
    public static TabWebContentsDelegateAndroidImpl getTabWebContentsDelegate(Tab tab) {
        return ((TabImpl) tab).getTabWebContentsDelegateAndroid();
    }

    /**
     * Open a new tab.
     * @param tab {@link Tab} object.
     * @param url URL to open.
     * @param extraHeaders   Extra headers to apply when requesting the tab's URL.
     * @param postData       Post-data to include in the tab URL's request body.
     * @param disposition         The new tab disposition, defined in
     *                            //ui/base/mojo/window_open_disposition.mojom.
     * @param isRendererInitiated Whether or not the renderer initiated this action.
     */
    public static void openNewTab(
            Tab tab,
            GURL url,
            String extraHeaders,
            ResourceRequestBody postData,
            int disposition,
            boolean isRendererInitiated) {
        getTabWebContentsDelegate(tab)
                .openNewTab(url, extraHeaders, postData, disposition, isRendererInitiated);
    }

    /**
     * Sets whether the tab is showing an error page. This is reset whenever the tab finishes a
     * navigation.
     *
     * @param tab {@link Tab} object.
     * @param isShowingErrorPage Whether the tab shows an error page.
     */
    public static void setIsShowingErrorPage(Tab tab, boolean isShowingErrorPage) {
        ((TabImpl) tab).setIsShowingErrorPage(isShowingErrorPage);
    }

    /** Mock Tab interface impl JNI for testing. */
    public static void mockTabJni() {
        TabImpl.Natives tabImplJni = Mockito.mock(TabImpl.Natives.class);
        LongSparseArray<TabImpl> tabsByNativePtr = new LongSparseArray<>();
        Mockito.lenient()
                .doAnswer(
                        invocation -> {
                            TabImpl tab = invocation.getArgument(/* index= */ 0);
                            long nativePtr = sNextNativePtr.getAndIncrement();
                            tabsByNativePtr.put(nativePtr, tab);
                            tab.setNativePtrForTesting(nativePtr);
                            return null;
                        })
                .when(tabImplJni)
                .init(Mockito.any(), Mockito.any(), Mockito.anyInt());
        Mockito.lenient()
                .doAnswer(
                        invocation -> {
                            long nativePtr = invocation.getArgument(/* index= */ 0);
                            TabImpl tab = tabsByNativePtr.get(nativePtr);
                            if (tab != null) {
                                tabsByNativePtr.remove(nativePtr);
                                tab.clearNativePtr();
                            }
                            return null;
                        })
                .when(tabImplJni)
                .destroy(Mockito.anyLong());
        TabImplJni.setInstanceForTesting(tabImplJni);
    }

    /** Mock {@link TabBrowserControlsConstraintsHelper} JNI for testing. */
    public static void mockTabBrowserControlsConstraintsHelperJni() {
        TabBrowserControlsConstraintsHelperJni.setInstanceForTesting(
                Mockito.mock(TabBrowserControlsConstraintsHelper.Natives.class));
    }

    /** Sets browser controls offsets on {@link TabBrowserControlsOffsetHelper} for testing. */
    public static void setBrowserControlsOffsets(
            Tab tab, int topControlsOffset, int contentOffset) {
        TabBrowserControlsOffsetHelper.get(tab)
                .setOffsets(
                        topControlsOffset,
                        contentOffset,
                        /* topControlsMinHeightOffset= */ 0,
                        /* bottomControlsOffset= */ 0,
                        /* bottomControlsMinHeightOffset= */ 0);
    }

    /**
     * @param tab {@link Tab} object.
     * @return {@link WebContents} object for a given tab.
     */
    public static @Nullable WebContents getWebContents(Tab tab) {
        return ((TabImpl) tab).getWebContents();
    }
}
