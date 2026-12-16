// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.lifecycle.TopResumedActivityChangedWithNativeObserver;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider;
import org.chromium.chrome.browser.omnibox.LocationBarDataProvider.AppInstallState;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.url.GURL;

/**
 * Resolves the {@link AppInstallState} of a tab for the omnibox install button.
 *
 * <p>Whether a WebAPK or TWA is installed for a URL takes PackageManager IPCs, which must not run
 * on the UI thread (crbug.com/574104616). So {@link #getAppInstallState} only reads the results for
 * the last two keys it was asked about (see {@link WebappRegistry#getAppInstallStateKeyForUrl}).
 * Until a key's result is known it returns {@link AppInstallState#UNKNOWN}, which hides the install
 * button, and starts {@link WebappRegistry#queryIsAppInstalledForUrl}. Observers are notified when
 * a result changes the cached state of the current key, whenever pending apps change, when
 * installed apps change while a key is cached, and when Chrome becomes the top-resumed activity
 * while a cached entry has a query or a result, even if the returned value stays the same (e.g.
 * PENDING_INSTALL while a WebAPK install is pending).
 *
 * <p>Until {@link WebappRegistry#areStoragesLoaded}, it returns {@link AppInstallState#UNKNOWN} and
 * starts no query, because the key and the query can miss registered WebAPKs. If it returned
 * UNKNOWN for this reason, the end of that load notifies the observers, so the omnibox reads the
 * state again. Limitation: the load usually runs in deferred startup. It starts after the first
 * page load of the process stops, the earlier deferred startup tasks run on idle, and the startup
 * disk task processes crash reports, refreshes widgets, and deletes old files. Until then, the
 * install button stays hidden, even on a promotable page. TODO(crbug.com/574104616): Start the load
 * on demand, off the UI thread.
 *
 * <p>URLs with equal keys share one entry, but their answers can differ, e.g. for a TWA whose
 * intent filters cover only some paths of its origin. So when the URL changes within a key, the
 * entry is queried again, and its state is returned until the new result arrives. A result for a
 * URL that the tab no longer shows is dropped, and the shown URL is queried. The install button can
 * then be wrong for one round-trip on each new URL, but it doesn't blink.
 *
 * <p>Apps can be installed or removed while Chrome is not the top-resumed activity, e.g. a TWA
 * installed from Play and verified only through Android domain verification, or the uninstall of a
 * TWA that Chrome never verified. Neither changes the key nor makes the registry notify its
 * observers. So when Chrome becomes the top-resumed activity again, the entries are queried again,
 * and their states are kept until the results arrive. Limitation: such changes while Chrome stays
 * on top, e.g. a Play install that ends after the user returned, are not seen until Chrome becomes
 * the top-resumed activity again, or until the URL or the key changes.
 */
@NullMarked
public final class WebappRegistryAppInstalledDelegate
        implements LocationBarDataProvider.AppInstalledDelegate,
                WebappRegistry.Observer,
                TopResumedActivityChangedWithNativeObserver {
    /** The install state of one key. Replaced, never reset, when apps or the URL change. */
    private static final class Entry {
        final String mKey;

        /** INSTALLED, NOT_INSTALLED, or UNKNOWN. Kept, possibly outdated, while refreshing. */
        @AppInstallState int mState;

        /** At most one query per entry; a result applies only while the entry is cached. */
        boolean mIsQueryStarted;

        /** The URL of this entry's query, once its result is in mState. Null before that. */
        @Nullable GURL mResultUrl;

        /** The URL of the last read. A result for another URL is dropped. */
        @Nullable GURL mLastReadUrl;

        /** The manifest id (or URL) of the tab at the last read that was not INSTALLED. */
        @Nullable String mManifestId;

        /**
         * Whether the install of mManifestId was pending at the last check; once it ends,
         * NOT_INSTALLED may be wrong. Cleared by a read of an app that is not pending, so the end
         * of another app's install doesn't make the install button blink.
         */
        boolean mWasPendingInstall;

        Entry(String key, @AppInstallState int state) {
            mKey = key;
            mState = state;
        }
    }

    private final ObserverList<Runnable> mObservers = new ObserverList<>();
    private final ActivityLifecycleDispatcher mActivityLifecycleDispatcher;

    /** The entry for the key last read by getAppInstallState(), and the one read before it. */
    private @Nullable Entry mCurrent;

    private @Nullable Entry mPrevious;
    private boolean mIsDestroyed;

    /**
     * Whether a read returned UNKNOWN before the storages loaded. Cleared by the next notification
     * after the load.
     */
    private boolean mIsWaitingForStorages;

    /**
     * Registers with {@link WebappRegistry} and with {@code activityLifecycleDispatcher}, until
     * {@link #destroy()}.
     *
     * @param activityLifecycleDispatcher The dispatcher of the activity that shows the omnibox.
     */
    public WebappRegistryAppInstalledDelegate(
            ActivityLifecycleDispatcher activityLifecycleDispatcher) {
        mActivityLifecycleDispatcher = activityLifecycleDispatcher;
        WebappRegistry.getInstance().registerObserver(this);
        mActivityLifecycleDispatcher.register(this);
    }

    @Override
    public @AppInstallState int getAppInstallState(@Nullable Tab tab) {
        if (tab == null) return AppInstallState.NOT_INSTALLED;
        // Hidden on a cold start until the WebAPKs load, so an installed WebAPK's button doesn't
        // show, then hide.
        if (!WebappRegistry.getInstance().areStoragesLoaded()) {
            mIsWaitingForStorages = true;
            return AppInstallState.UNKNOWN;
        }

        GURL url = tab.getUrl();
        // URLs with equal keys share an entry. Null if no app can be installed for the URL.
        String key = WebappRegistry.getInstance().getAppInstallStateKeyForUrl(url);
        if (key == null) return AppInstallState.NOT_INSTALLED;
        Entry entry = makeCurrentForUrl(key, url);
        if (!entry.mIsQueryStarted && !mIsDestroyed) startQuery(entry, url);

        // INSTALLED takes precedence over PENDING_INSTALL.
        if (entry.mState == AppInstallState.INSTALLED) return AppInstallState.INSTALLED;
        String manifestId = WebappRegistry.getManifestIdOrUrl(tab);
        entry.mManifestId = manifestId;
        if (WebappRegistry.getInstance().isWebApkPending(manifestId)) {
            entry.mWasPendingInstall = true;
            return AppInstallState.PENDING_INSTALL;
        }
        // Another app that this tab showed can still be pending (apps of one origin can share a
        // key). The end of its install must not make this app's install button blink.
        entry.mWasPendingInstall = false;
        return entry.mState; // NOT_INSTALLED, or UNKNOWN until the first result.
    }

    @Override
    public void addObserver(Runnable observer) {
        mObservers.addObserver(observer);
    }

    @Override
    public void removeObserver(Runnable observer) {
        mObservers.removeObserver(observer);
    }

    @Override
    public void onOriginsWithInstalledAppChanged() {
        // Note: This observer is notified when WebAPKs are registered or unregistered,
        // as well as when verified TWAs are uninstalled (via InstalledWebappBroadcastReceiver
        // and InstalledWebappPermissionStore). However, external TWA installs (and uninstalls
        // of TWAs not yet verified in Chrome) are not received via broadcast events; their
        // state is re-evaluated when a key is next queried: on a cache miss, on a read of a new
        // URL, on the first read after any notification, or after Chrome becomes the top-resumed
        // activity again.
        // Until the first full load, reads return UNKNOWN again, e.g. after a warm-up for one id.
        if (!WebappRegistry.getInstance().areStoragesLoaded()) return;
        // Nothing to refresh if no key is cached and no read waited for the load, e.g. on phones,
        // or on pages that cannot show the install button. The next read queries anyway.
        if (mCurrent == null && mPrevious == null && !mIsWaitingForStorages) return;
        mIsWaitingForStorages = false;
        invalidate();
    }

    @Override
    public void onTopResumedActivityChangedWithNative(boolean isTopResumedActivity) {
        // Apps can change in PackageManager while Chrome is not on top, e.g. a Play install.
        if (!isTopResumedActivity || mIsDestroyed) return;
        // Nothing to refresh if no entry was queried since the last refresh, e.g. on phones, or
        // after pages that cannot show the install button. The next read queries anyway.
        if (!hasStartedQuery(mCurrent) && !hasStartedQuery(mPrevious)) return;
        invalidate();
    }

    @Override
    public void onPendingAppInstallStatusChanged() {
        // getAppInstallState() reads pending installs itself, and a pending install installs
        // nothing. Only the end of an install for an entry's own manifest can change its result
        // without changing its key, so only then is the entry replaced and queried again.
        mCurrent = updatedForPendingInstalls(mCurrent);
        mPrevious = updatedForPendingInstalls(mPrevious);
        notifyObservers();
    }

    private void notifyObservers() {
        for (Runnable observer : mObservers) {
            observer.run();
        }
    }

    /**
     * Unregisters from {@link WebappRegistry} and the activity lifecycle dispatcher, and stops
     * querying and notifying.
     */
    public void destroy() {
        mIsDestroyed = true;
        mObservers.clear();
        WebappRegistry.getInstance().unregisterObserver(this);
        mActivityLifecycleDispatcher.unregister(this);
    }

    /** Makes the entry for {@code key} current, keeping the previously current entry. */
    private Entry makeCurrent(String key) {
        Entry current = mCurrent;
        if (current != null && current.mKey.equals(key)) return current;
        Entry previous = mPrevious;
        Entry entry =
                previous != null && previous.mKey.equals(key)
                        ? previous
                        : new Entry(key, AppInstallState.UNKNOWN);
        mPrevious = current;
        mCurrent = entry;
        return entry;
    }

    /**
     * Makes the entry for {@code key} current, and returns it for a read of {@code url}. If the
     * entry has a result for another URL, it is replaced by a copy that is queried again (see the
     * class Javadoc). If its query is in progress, the result applies only if the queried URL is
     * still the last URL read when it arrives. Otherwise the last URL read is queried (see
     * onQueryResult()).
     */
    private Entry makeCurrentForUrl(String key, GURL url) {
        Entry entry = makeCurrent(key);
        // The full URL is compared on purpose: Android 15 intent filters can match the query and
        // the fragment (uri-relative-filter-group).
        if (entry.mResultUrl != null && !url.equals(entry.mResultUrl)) {
            entry = copiedForNewQuery(entry);
            mCurrent = entry;
        }
        entry.mLastReadUrl = url;
        return entry;
    }

    private void startQuery(Entry entry, GURL url) {
        entry.mIsQueryStarted = true;
        WebappRegistry.getInstance()
                .queryIsAppInstalledForUrl(
                        url, isInstalled -> onQueryResult(entry, url, isInstalled));
    }

    private void onQueryResult(Entry entry, GURL queriedUrl, boolean isInstalled) {
        if (mIsDestroyed) return;
        // Drop results for entries that were evicted or replaced by invalidate().
        if (entry != mCurrent && entry != mPrevious) return;
        GURL lastReadUrl = entry.mLastReadUrl;
        if (lastReadUrl != null && !queriedUrl.equals(lastReadUrl)) {
            // The tab shows another URL of the key now, which can have another answer. Keep the
            // state, so the install button doesn't blink, and query that URL.
            Entry copy = copiedForNewQuery(entry);
            if (entry == mPrevious) {
                mPrevious = copy; // Queried when it is read again.
                return;
            }
            mCurrent = copy;
            startQuery(copy, lastReadUrl);
            return;
        }
        entry.mResultUrl = queriedUrl;
        @AppInstallState int oldState = entry.mState;
        entry.mState = isInstalled ? AppInstallState.INSTALLED : AppInstallState.NOT_INSTALLED;
        // Only the current entry has been returned; notify if its state changed.
        if (entry == mCurrent && entry.mState != oldState) notifyObservers();
    }

    /**
     * Returns a copy of {@code entry} to query again for another URL. Nothing about the apps
     * changed, so it keeps the state and the pending install marks, unlike {@link #invalidated}.
     */
    private static Entry copiedForNewQuery(Entry entry) {
        Entry copy = new Entry(entry.mKey, entry.mState);
        copy.mManifestId = entry.mManifestId;
        copy.mWasPendingInstall = entry.mWasPendingInstall;
        copy.mLastReadUrl = entry.mLastReadUrl;
        return copy;
    }

    /**
     * Called when the installed apps change, without saying which apps. Replaces the entries, so
     * results of queries that started earlier are dropped and each entry is queried again when next
     * read. Until then its value is still returned, so installs, uninstalls and verifications of
     * other apps don't make the install button blink. That doesn't show the button wrongly: a
     * registry change that can make an app installed for a URL (a WebAPK covering it is registered
     * or loaded, or a TWA is verified for its origin) changes the URL's key, so the old value isn't
     * read. The exception is the end of a WebAPK install for the entry's own manifest, which need
     * not change the key (e.g. a re-install after a missed uninstall broadcast). So NOT_INSTALLED
     * is forgotten while that install is pending, and when it ends (see {@link
     * #updatedForPendingInstalls}). Also called when Chrome becomes the top-resumed activity again,
     * because apps can change while Chrome is not on top.
     */
    private void invalidate() {
        mCurrent = invalidated(mCurrent);
        mPrevious = invalidated(mPrevious);
        notifyObservers();
    }

    /** Marks the entry while its manifest is pending, and replaces it when the install ends. */
    private static @Nullable Entry updatedForPendingInstalls(@Nullable Entry entry) {
        if (entry == null) return null;
        if (WebappRegistry.getInstance().isWebApkPending(entry.mManifestId)) {
            entry.mWasPendingInstall = true;
            return entry;
        }
        // Marked while pending, and not pending now: the install ended.
        return entry.mWasPendingInstall ? invalidated(entry) : entry;
    }

    private static @Nullable Entry invalidated(@Nullable Entry entry) {
        if (entry == null) return null;
        // Checked here too, because the copy is not marked as pending.
        boolean isPending = WebappRegistry.getInstance().isWebApkPending(entry.mManifestId);
        boolean mayBeInstalledNow =
                entry.mState == AppInstallState.NOT_INSTALLED
                        && (isPending || entry.mWasPendingInstall);
        Entry copy =
                new Entry(entry.mKey, mayBeInstalledNow ? AppInstallState.UNKNOWN : entry.mState);
        copy.mManifestId = entry.mManifestId;
        return copy;
    }

    /** Whether {@code entry} has a query in progress or a result. Else its next read queries. */
    private static boolean hasStartedQuery(@Nullable Entry entry) {
        return entry != null && entry.mIsQueryStarted;
    }
}
