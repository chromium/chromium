// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.webapps;

import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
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
 * a result changes the cached state of the current key, and whenever installed or pending apps
 * change, even if the returned value stays the same (e.g. PENDING_INSTALL while a WebAPK install is
 * pending).
 *
 * <p>Limitation: a cached result is refreshed only when the key changes, the entry is evicted, or
 * the registry notifies its observers. Changes that only PackageManager knows about are not seen
 * until then, e.g. a TWA installed from Play and verified only through Android domain verification,
 * or the uninstall of a TWA that Chrome never verified. TWAs are cached per origin, so for a TWA
 * whose intent filters cover only some paths, the result for the first path queried applies to the
 * whole origin.
 */
@NullMarked
public final class WebappRegistryAppInstalledDelegate
        implements LocationBarDataProvider.AppInstalledDelegate, WebappRegistry.Observer {
    /** The install state of one key. Replaced, never reset, when apps change. */
    private static final class Entry {
        final String mKey;

        /** INSTALLED, NOT_INSTALLED, or UNKNOWN. Kept, possibly outdated, while refreshing. */
        @AppInstallState int mState;

        /** At most one query per entry; a result applies only while the entry is cached. */
        boolean mIsQueryStarted;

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

    /** The entry for the key last read by getAppInstallState(), and the one read before it. */
    private @Nullable Entry mCurrent;

    private @Nullable Entry mPrevious;
    private boolean mIsDestroyed;

    public WebappRegistryAppInstalledDelegate() {
        WebappRegistry.getInstance().registerObserver(this);
    }

    @Override
    public @AppInstallState int getAppInstallState(@Nullable Tab tab) {
        if (tab == null) return AppInstallState.NOT_INSTALLED;

        GURL url = tab.getUrl();
        // URLs with equal keys have equal answers. Null if no app can be installed for the URL.
        String key = WebappRegistry.getInstance().getAppInstallStateKeyForUrl(url);
        if (key == null) return AppInstallState.NOT_INSTALLED;
        Entry entry = makeCurrent(key);
        if (!entry.mIsQueryStarted && !mIsDestroyed) {
            entry.mIsQueryStarted = true;
            WebappRegistry.getInstance()
                    .queryIsAppInstalledForUrl(
                            url, isInstalled -> onQueryResult(entry, isInstalled));
        }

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
        // state is re-evaluated when a key is next queried: on a cache miss, or on the first
        // read after any notification.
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

    /** Unregisters from {@link WebappRegistry} and stops querying and notifying. */
    public void destroy() {
        mIsDestroyed = true;
        mObservers.clear();
        WebappRegistry.getInstance().unregisterObserver(this);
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

    private void onQueryResult(Entry entry, boolean isInstalled) {
        if (mIsDestroyed) return;
        // Drop results for entries that were evicted or replaced by invalidate().
        if (entry != mCurrent && entry != mPrevious) return;
        @AppInstallState int oldState = entry.mState;
        entry.mState = isInstalled ? AppInstallState.INSTALLED : AppInstallState.NOT_INSTALLED;
        // Only the current entry has been returned; notify if its state changed.
        if (entry == mCurrent && entry.mState != oldState) notifyObservers();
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
     * #updatedForPendingInstalls}).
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
}
