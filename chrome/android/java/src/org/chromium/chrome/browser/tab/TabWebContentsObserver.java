// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.app.Activity;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.ActivityState;
import org.chromium.base.ApplicationStatus;
import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.ObserverList;
import org.chromium.base.ObserverList.RewindableIterator;
import org.chromium.base.TerminationStatus;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.blink.mojom.ViewportFit;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.SwipeRefreshHandler;
import org.chromium.chrome.browser.app.bluetooth.BluetoothNotificationService;
import org.chromium.chrome.browser.app.serial.SerialNotificationService;
import org.chromium.chrome.browser.app.usb.UsbNotificationService;
import org.chromium.chrome.browser.bluetooth.BluetoothNotificationManager;
import org.chromium.chrome.browser.display_cutout.DisplayCutoutTabHelper;
import org.chromium.chrome.browser.feedback.HelpAndFeedbackLauncherImpl;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.media.MediaCaptureNotificationServiceImpl;
import org.chromium.chrome.browser.pdf.PdfUtils;
import org.chromium.chrome.browser.policy.PolicyAuditor;
import org.chromium.chrome.browser.policy.PolicyAuditor.AuditEvent;
import org.chromium.chrome.browser.serial.SerialNotificationManager;
import org.chromium.chrome.browser.ui.native_page.NativePage;
import org.chromium.chrome.browser.usb.UsbNotificationManager;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.LifecycleState;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.Page;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.net.NetError;
import org.chromium.ui.mojom.VirtualKeyboardMode;
import org.chromium.url.GURL;

/** WebContentsObserver used by Tab. */
@NullMarked
public class TabWebContentsObserver extends TabWebContentsUserData {
    // URL didFailLoad error code. Should match the value in net_error_list.h.
    public static final int BLOCKED_BY_ADMINISTRATOR = -22;

    private static final Class<TabWebContentsObserver> USER_DATA_KEY = TabWebContentsObserver.class;

    /** Used for logging. */
    private static final String TAG = "TabWebContentsObs";

    private final TabImpl mTab;
    private final ObserverList<Callback<WebContents>> mInitObservers = new ObserverList<>();
    private @Nullable Observer mObserver;
    private @Nullable GURL mLastCommittedUrl;

    public static TabWebContentsObserver from(Tab tab) {
        TabWebContentsObserver observer = get(tab);
        if (observer == null) {
            observer = attachToTab(USER_DATA_KEY, new TabWebContentsObserver(tab));
        }
        return observer;
    }

    @VisibleForTesting
    public static @Nullable TabWebContentsObserver get(Tab tab) {
        return tab.getUserDataHost().getUserData(USER_DATA_KEY);
    }

    private TabWebContentsObserver(Tab tab) {
        super(tab);
        mTab = (TabImpl) tab;
    }

    /**
     * Adds an observer triggered when {@code initWebContents} is invoked.
     *
     * <p>A newly created tab adding this observer misses the event because {@code
     * TabObserver.onContentChanged} -&gt; {@code TabWebContentsObserver.initWebContents} occurs
     * before the observer is added. Manually trigger it here.
     *
     * @param observer Observer to add.
     */
    public void addInitWebContentsObserver(Callback<WebContents> observer) {
        if (mInitObservers.addObserver(observer) && mTab.getWebContents() != null) {
            observer.onResult(mTab.getWebContents());
        }
    }

    /** Remove the InitWebContents observer from the list. */
    public void removeInitWebContentsObserver(Callback<WebContents> observer) {
        mInitObservers.removeObserver(observer);
    }

    @Override
    public void destroyInternal() {
        mInitObservers.clear();
    }

    @Override
    public void initWebContents(WebContents webContents) {
        mObserver = new Observer(webContents);

        for (Callback<WebContents> callback : mInitObservers) callback.onResult(webContents);
    }

    @Override
    public void cleanupWebContents(WebContents webContents) {
        // Destroying the tab will destroy the webContents - don't unregister
        // the observer before that happens as we need to continue observing
        // events until the webContents is destroyed (eg page loads failing).
        if (mTab.isDestroyed()) return;
        stopObservingWebContents();
    }

    public void stopObservingWebContents() {
        if (mObserver != null) {
            mObserver.updateNotificationsForTab();
            mObserver.observe(null);
            mObserver = null;
        }
    }

    public void simulateRendererKilledForTesting() {
        if (mObserver != null) {
            mObserver.primaryMainFrameRenderProcessGone(TerminationStatus.PROCESS_WAS_KILLED);
        }
    }

    public @Nullable WebContentsObserver getWebContentsObserverForTesting() {
        return mObserver;
    }

    private void showSadTab(SadTab sadTab) {
        sadTab.show(
                TabImpl.getThemedApplicationContext(),
                /* suggestionAction= */ () -> {
                    Activity activity = mTab.getWindowAndroidChecked().getActivity().get();
                    assert activity != null;
                    HelpAndFeedbackLauncherImpl.getForProfile(mTab.getProfile())
                            .show(
                                    activity,
                                    activity.getString(R.string.help_context_sad_tab),
                                    null);
                },

                /* buttonAction= */ () -> {
                    if (sadTab.showSendFeedbackView()) {
                        Activity activity = TabUtils.getActivity(mTab);
                        if (activity != null) {
                            HelpAndFeedbackLauncherImpl.getForProfile(mTab.getProfile())
                                    .showHelpAndFeedbackForUrl(
                                            activity,
                                            mTab.getUrl().getSpec(),
                                            "MobileSadTabFeedback");
                        }
                    } else {
                        mTab.reload();
                    }
                });
    }

    private class Observer extends WebContentsObserver {
        public Observer(WebContents webContents) {
            super(webContents);
        }

        @Override
        public void primaryMainFrameRenderProcessGone(@TerminationStatus int terminationStatus) {
            // If the renderer process was destroyed due to the tab being destroyed, don't try to
            // handle this or treat it as a tab crash.
            if (mTab.isDestroyed()) return;

            Log.i(
                    TAG,
                    "primaryMainFrameRenderProcessGone() for tab id: "
                            + mTab.getId()
                            + ", already needs reload: "
                            + Boolean.toString(mTab.needsReload())
                            + ", termination status: "
                            + Integer.toString(terminationStatus));
            // Do nothing for subsequent calls that happen while the tab remains crashed. This
            // can occur when the tab is in the background and it shares the renderer with other
            // tabs. After the renderer crashes, the WebContents of its tabs are still around
            // and they still share the RenderProcessHost. When one of the tabs reloads spawning
            // a new renderer for the shared RenderProcessHost and the new renderer crashes
            // again, all tabs sharing this renderer will be notified about the crash (including
            // potential background tabs that did not reload yet).
            if (mTab.needsReload() || SadTab.isShowing(mTab)) return;

            // If the renderer crashes for a native page, it can be ignored as we never show that
            // content. The URL check is done in addition to the isNativePage to ensure a navigation
            // off the native page did not result in the crash.
            if (mTab.isNativePage()
                    && (assumeNonNull(mTab.getNativePage()).getUrl().equals(mTab.getUrl().getSpec())
                            || NativePage.isNativePageUrl(
                                    mTab.getUrl(),
                                    mTab.isIncognito(),
                                    PdfUtils.shouldOpenPdfInline(mTab.isIncognito())
                                            && PdfUtils.isDownloadedPdf(
                                                    mTab.getUrl().getSpec())))) {
                return;
            }

            int activityState =
                    ApplicationStatus.getStateForActivity(
                            mTab.getWindowAndroidChecked().getActivity().get());
            if (mTab.isHidden()
                    || activityState == ActivityState.PAUSED
                    || activityState == ActivityState.STOPPED
                    || activityState == ActivityState.DESTROYED) {
                // The tab crashed in background or was killed by the OS out-of-memory killer.
                mTab.setNeedsReload();
            } else {
                // TODO(crbug.com/40127852): Remove the PostTask and call SadTab directly when
                // WebContentsObserverProxy observers' iterator concurrency issue is fixed.
                // Showing the SadTab will cause the content view hosting WebContents to lose focus.
                // Post the show in order to avoid immediately triggering
                // {@link WebContentsObserver#onWebContentsLostFocus}. This will ensure all
                // observers in {@link WebContentsObserverProxy} receive callbacks for
                // {@link WebContentsObserver#primaryMainFrameRenderProcessGone} first.
                SadTab sadTab = SadTab.from(mTab);
                PostTask.postTask(TaskTraits.UI_DEFAULT, () -> showSadTab(sadTab));
                // This is necessary to correlate histogram data with stability counts.
                RecordHistogram.recordBooleanHistogram("Stability.Android.RendererCrash", true);
            }

            mTab.handleTabCrash();
        }

        @Override
        public void didFinishLoadInPrimaryMainFrame(
                Page page,
                GlobalRenderFrameHostId frameId,
                GURL url,
                boolean isKnownValid,
                @LifecycleState int frameLifecycleState) {
            assert isKnownValid;
            if (frameLifecycleState == LifecycleState.ACTIVE) {
                if (mTab.getNativePage() != null) {
                    mTab.pushNativePageStateToNavigationEntry();
                }
                mTab.didFinishPageLoad(url);
            }
        }

        @Override
        public void documentLoadedInPrimaryMainFrame(
                Page page, GlobalRenderFrameHostId rfhId, @LifecycleState int rfhLifecycleState) {
            if (rfhLifecycleState == LifecycleState.ACTIVE) {
                for (TabObserver observer : mTab.getTabObservers()) {
                    observer.onDocumentLoadedInPrimaryMainFrame(mTab);
                }
            }
        }

        @Override
        public void didFailLoad(
                boolean isInPrimaryMainFrame,
                int errorCode,
                GURL failingGurl,
                @LifecycleState int frameLifecycleState) {
            if (isInPrimaryMainFrame) {
                mTab.didFailPageLoad(errorCode);
            }

            recordErrorInPolicyAuditor(failingGurl.getSpec(), "net error: " + errorCode, errorCode);
        }

        private void recordErrorInPolicyAuditor(
                String failingUrl, String description, int errorCode) {
            assert description != null;

            PolicyAuditor auditor = PolicyAuditor.maybeGetInstance();
            if (auditor != null) {
                auditor.notifyAuditEvent(
                        ContextUtils.getApplicationContext(),
                        AuditEvent.OPEN_URL_FAILURE,
                        failingUrl,
                        description);
                if (errorCode == BLOCKED_BY_ADMINISTRATOR) {
                    auditor.notifyAuditEvent(
                            ContextUtils.getApplicationContext(),
                            AuditEvent.OPEN_URL_BLOCKED,
                            failingUrl,
                            "");
                }
            }
        }

        @Override
        public void titleWasSet(String title) {
            mTab.updateTitle(title);
        }

        @Override
        public void didStartNavigationInPrimaryMainFrame(NavigationHandle navigation) {
            if (!navigation.isSameDocument()) {
                mTab.didStartPageLoad(navigation.getUrl());
                mTab.setNavigationStartMs(navigation.getNavigationStartMs());
            }

            for (TabObserver observer : mTab.getTabObservers()) {
                observer.onDidStartNavigationInPrimaryMainFrame(mTab, navigation);
            }
        }

        @Override
        public void didRedirectNavigation(NavigationHandle navigation) {
            for (TabObserver observer : mTab.getTabObservers()) {
                observer.onDidRedirectNavigation(mTab, navigation);
            }
        }

        @Override
        public void didFinishNavigationInPrimaryMainFrame(NavigationHandle navigation) {
            RewindableIterator<TabObserver> observers = mTab.getRewindableTabObservers();
            while (observers.hasNext()) {
                observers.next().onDidFinishNavigationInPrimaryMainFrame(mTab, navigation);
            }

            if (navigation.errorCode() != NetError.OK) {
                mTab.didFailPageLoad(navigation.errorCode());
            }
            if (navigation.hasCommitted()) {
                // Only committed documents can hold device access, so only they may be named in
                // the device-usage notifications sent from updateNotificationsForTab().
                mLastCommittedUrl = navigation.getUrl();
            } else {
                // A navigation that started but never committed (e.g. a same-document
                // traversal cancelled from the Navigation API's 'navigate' event) must
                // still tell observers the navigation is over. Otherwise
                // LocationBarModel's same-document debounce stays latched and silently
                // drops later URL and security state updates.
                observers.rewind();
                while (observers.hasNext()) {
                    observers.next().onDidFinishNavigationEnd();
                }
                return;
            }

            mTab.updateTitle();
            mTab.handleDidFinishNavigation(
                    navigation.getUrl(),
                    navigation.pageTransition(),
                    navigation.isPdf(),
                    navigation.isRendererInitiated(),
                    navigation.getInitiatorOrigin());
            boolean isErrorPage = navigation.isErrorPage();
            if (mTab.isShowingErrorPage() != isErrorPage) {
                boolean wasThemingAllowed = mTab.isThemingAllowed();
                mTab.setIsShowingErrorPage(isErrorPage);
                // Re-notify observers if the error-page transition changed whether theming is
                // allowed, since security-state updates for the commit arrive before this flag.
                if (wasThemingAllowed != mTab.isThemingAllowed()) {
                    observers.rewind();
                    while (observers.hasNext()) {
                        observers.next().onSSLStateUpdated(mTab);
                    }
                }
            }

            // TODO(crbug.com/40264745) remove this call. onUrlUpdated should have been called
            // by NotifyNavigationStateChanged, which is always called before didFinishNavigation
            if (!ChromeFeatureList.sSkipDuplicateOnUrlUpdated.isEnabled()) {
                observers.rewind();
                while (observers.hasNext()) {
                    observers.next().onUrlUpdated(mTab);
                }
            }

            // Stop swipe-to-refresh animation.
            SwipeRefreshHandler handler = SwipeRefreshHandler.get(mTab);
            if (handler != null) handler.didStopRefreshing();

            // TODO(crbug.com/40264745) add this here to clear LocationBarModel's cache for
            // being in a same site navigation. Remove this call when the onUrlUpdated call
            // above is removed.
            observers.rewind();
            while (observers.hasNext()) {
                observers.next().onDidFinishNavigationEnd();
            }
        }

        @Override
        public void loadProgressChanged(float progress) {
            if (!mTab.isLoading()) return;
            mTab.notifyLoadProgress(progress);
        }

        @Override
        public void didFirstVisuallyNonEmptyPaint() {
            mTab.notifyDidFirstVisuallyNonEmptyPaint();
            for (TabObserver observer : mTab.getTabObservers()) {
                observer.didFirstVisuallyNonEmptyPaint(mTab);
            }
        }

        @Override
        public void didChangeThemeColor() {
            mTab.updateThemeColor(assumeNonNull(mTab.getWebContents()).getThemeColor());
        }

        @Override
        public void didChangeVisibleSecurityState() {
            if (!mTab.isThemingAllowed()) {
                mTab.updateThemeColor(assumeNonNull(mTab.getWebContents()).getThemeColor());
            }
        }

        @Override
        public void onBackgroundColorChanged() {
            mTab.changeWebContentBackgroundColor(
                    assumeNonNull(mTab.getWebContents()).getBackgroundColor());
        }

        @Override
        public void navigationEntriesDeleted() {
            mTab.notifyNavigationEntriesDeleted();
        }

        @Override
        public void viewportFitChanged(@WebContentsObserver.ViewportFitType int value) {
            if (mTab.isDestroyed()) return;
            DisplayCutoutTabHelper.from(mTab).setViewportFit(value);
            DisplayCutoutTabHelper.from(mTab).setSafeAreaConstraint(value == ViewportFit.CONTAIN);
        }

        @Override
        public void safeAreaConstraintChanged(boolean hasConstraint) {
            DisplayCutoutTabHelper.from(mTab).setSafeAreaConstraint(hasConstraint);
        }

        @Override
        public void virtualKeyboardModeChanged(@VirtualKeyboardMode.EnumType int mode) {
            for (TabObserver observer : mTab.getTabObservers()) {
                observer.onVirtualKeyboardModeChanged(mTab, mode);
            }
        }

        @Override
        public void webContentsDestroyed() {
            updateNotificationsForTab();
        }

        void updateNotificationsForTab() {
            assumeNonNull(mLastCommittedUrl);
            MediaCaptureNotificationServiceImpl.updateMediaNotificationForTab(
                    ContextUtils.getApplicationContext(), mTab.getId(), null, mLastCommittedUrl);
            BluetoothNotificationManager.updateBluetoothNotificationForTab(
                    ContextUtils.getApplicationContext(),
                    BluetoothNotificationService.class,
                    mTab.getId(),
                    null,
                    mLastCommittedUrl,
                    mTab.isIncognito());
            UsbNotificationManager.updateUsbNotificationForTab(
                    ContextUtils.getApplicationContext(),
                    UsbNotificationService.class,
                    mTab.getId(),
                    null,
                    mLastCommittedUrl,
                    mTab.isIncognito());
            SerialNotificationManager.updateSerialNotificationForTab(
                    ContextUtils.getApplicationContext(),
                    SerialNotificationService.class,
                    mTab.getId(),
                    null,
                    mLastCommittedUrl,
                    mTab.isIncognito());
        }
    }
}
