// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.tab;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.base.ObserverList;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.tabs.TabStripCollection;

import java.util.List;

/** Java counterpart to keyed service in native that writes tab data to disk. */
@JNINamespace("tabs")
@NullMarked
public class TabStateStorageService {
    /** Observer for database recovery events. */
    public interface Observer {
        /** Called when unrecoverable corruption caused the database to be razed. */
        default void onDatabaseRazed() {}

        /** Called when corruption recovery salvaged intact rows from the database. */
        default void onDatabaseRecovered() {}
    }

    @JniType("::tabs::TabStateStorageServiceAndroid::ScopedBatchAndroid")
    interface NativeScopedBatchAndroid extends JniTypeToken {}

    private static class ScopedStorageBatchImpl implements ScopedStorageBatch {
        private @Nullable JniUniquePtr<NativeScopedBatchAndroid> mNativeScopedBatch;

        private ScopedStorageBatchImpl(JniUniquePtr<NativeScopedBatchAndroid> nativeScopedBatch) {
            mNativeScopedBatch = nativeScopedBatch;
        }

        @Override
        public void close() {
            assert mNativeScopedBatch != null;
            if (mNativeScopedBatch != null) {
                mNativeScopedBatch.destroy();
                mNativeScopedBatch = null;
            }
        }
    }

    private long mNativeTabStateStorageService;
    private final ObserverList<Observer> mObservers = new ObserverList<>();

    private TabStateStorageService(long nativeTabStateStorageService) {
        mNativeTabStateStorageService = nativeTabStateStorageService;
    }

    @CalledByNative
    static TabStateStorageService create(long nativeTabStateStorageService) {
        return new TabStateStorageService(nativeTabStateStorageService);
    }

    @CalledByNative
    void clearNativePtr() {
        mNativeTabStateStorageService = 0;
        mObservers.clear();
    }

    /**
     * Registers an observer for database recovery events.
     *
     * @param observer The observer to register.
     */
    public void addObserver(Observer observer) {
        mObservers.addObserver(observer);
    }

    /**
     * Unregisters an observer previously added via {@link #addObserver}.
     *
     * @param observer The observer to unregister.
     */
    public void removeObserver(Observer observer) {
        mObservers.removeObserver(observer);
    }

    @CalledByNative
    void onDatabaseRazed() {
        for (Observer observer : mObservers) {
            observer.onDatabaseRazed();
        }
    }

    @CalledByNative
    void onDatabaseRecovered() {
        for (Observer observer : mObservers) {
            observer.onDatabaseRecovered();
        }
    }

    /**
     * Boosts the priority of the database operations to USER_BLOCKING until all current pending
     * operations are complete. This should be used when it is critical to save user data.
     */
    public void boostPriority() {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().boostPriority(mNativeTabStateStorageService);
    }

    /**
     * Saves the tab state to persistent storage.
     *
     * @param tab The tab to save to storage.
     */
    public void saveTabData(Tab tab) {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().save(mNativeTabStateStorageService, tab);
    }

    /**
     * Saves a tab explicitly with the provided metadata which avoids resolving data via the tab's
     * parent collection.
     *
     * @param windowTag The window tag to save under.
     * @param isOffTheRecord true if off the record.
     * @param tab The tab to save.
     */
    public void saveTabData(String windowTag, boolean isOffTheRecord, Tab tab) {
        assert !windowTag.isEmpty();
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get()
                .saveWithMetadata(mNativeTabStateStorageService, windowTag, isOffTheRecord, tab);
    }

    /**
     * Loads all data from persistent storage and returns it.
     *
     * <p>TODO(https://crbug.com/427254267): Add tab id/sort order to this.
     *
     * @param windowTag The window tag to load data for.
     * @param isOffTheRecord Whether to load incognito data.
     * @param callback Run with loaded data.
     */
    public void loadAllData(
            String windowTag, boolean isOffTheRecord, Callback<StorageLoadedData> callback) {
        assert !windowTag.isEmpty();
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get()
                .loadAllData(mNativeTabStateStorageService, windowTag, isOffTheRecord, callback);
    }

    /**
     * Counts the number of tabs for a given window.
     *
     * @param windowTag The window tag to count tabs for.
     * @param isOffTheRecord Whether the tabs are off the record.
     * @param callback The callback to be called with the number of tabs.
     */
    public void countTabsForWindow(
            String windowTag, boolean isOffTheRecord, Callback<Integer> callback) {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get()
                .countTabsForWindow(
                        mNativeTabStateStorageService, windowTag, isOffTheRecord, callback);
    }

    /** Clears all the tabs from persistent storage. */
    public void clearState() {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().clearState(mNativeTabStateStorageService);
    }

    /**
     * Clears all the tabs for a given window from persistent storage.
     *
     * @param windowTag The window tag to clear data for.
     */
    public void clearWindow(String windowTag) {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().clearWindow(mNativeTabStateStorageService, windowTag);
    }

    /**
     * Clears all windows except for those with the provided tags.
     *
     * @param windowTags The window tags to keep.
     */
    public void clearAllWindowsExcept(List<String> windowTags) {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get()
                .clearAllWindowsExcept(mNativeTabStateStorageService, windowTags);
    }

    /**
     * Clears all unused nodes for a given window from persistent storage. Any node that is not a
     * child of the given collection will be deleted.
     *
     * @param windowTag The window tag to clear unused nodes for.
     * @param isOffTheRecord Whether the nodes are off the record.
     * @param tabStripCollection The tab strip collection for a given window.
     */
    public void clearUnusedNodesForWindow(
            String windowTag,
            boolean isOffTheRecord,
            @Nullable JniPtr<TabStripCollection> tabStripCollection) {
        if (mNativeTabStateStorageService == 0) return;
        if (tabStripCollection != null) {
            TabStateStorageServiceJni.get()
                    .clearUnusedNodesForWindow(
                            mNativeTabStateStorageService,
                            windowTag,
                            isOffTheRecord,
                            tabStripCollection);
        } else {
            TabStateStorageServiceJni.get()
                    .clearWindowWithOtrStatus(
                            mNativeTabStateStorageService, windowTag, isOffTheRecord);
        }
    }

    /** Clears all the tabs for a given window from persistent storage. */
    public void printAll() {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().printAll(mNativeTabStateStorageService);
    }

    /** Starts a scoped batch of operations. */
    public ScopedStorageBatch createBatch() {
        if (mNativeTabStateStorageService == 0) return () -> {};
        return new ScopedStorageBatchImpl(
                TabStateStorageServiceJni.get().createBatch(mNativeTabStateStorageService));
    }

    /**
     * Sets the encryption key.
     *
     * @param windowTag The window tag to set the key for.
     * @param key The encryption key.
     */
    public void setKey(String windowTag, byte[] key) {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().setKey(mNativeTabStateStorageService, windowTag, key);
    }

    /**
     * Removes the encryption key.
     *
     * @param windowTag The window tag to remove the key for.
     */
    public void removeKey(String windowTag) {
        if (mNativeTabStateStorageService == 0) return;
        TabStateStorageServiceJni.get().removeKey(mNativeTabStateStorageService, windowTag);
    }

    /**
     * Generates a new key for encryption.
     *
     * @param windowTag The window tag to generate the key for.
     * @return The generated key.
     */
    public byte[] generateKey(String windowTag) {
        assert mNativeTabStateStorageService != 0;
        return TabStateStorageServiceJni.get()
                .generateKey(mNativeTabStateStorageService, windowTag);
    }

    @NativeMethods
    interface Natives {
        void boostPriority(long nativeTabStateStorageServiceAndroid);

        void save(long nativeTabStateStorageServiceAndroid, @JniType("TabAndroid*") Tab tab);

        void saveWithMetadata(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::string") String windowTag,
                boolean isOffTheRecord,
                @JniType("TabAndroid*") Tab tab);

        void loadAllData(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::string") String windowTag,
                boolean isOffTheRecord,
                Callback<StorageLoadedData> loadedDataCallback);

        void countTabsForWindow(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::string") String windowTag,
                boolean isOffTheRecord,
                @JniType("base::OnceCallback<void(int)>") Callback<Integer> countCallback);

        void clearState(long nativeTabStateStorageServiceAndroid);

        void clearWindow(
                long nativeTabStateStorageServiceAndroid, @JniType("std::string") String windowTag);

        void clearAllWindowsExcept(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::vector<std::string>") List<String> windowTags);

        JniUniquePtr<NativeScopedBatchAndroid> createBatch(
                long nativeTabStateStorageServiceAndroid);

        void clearWindowWithOtrStatus(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::string") String windowTag,
                boolean isOffTheRecord);

        void clearUnusedNodesForWindow(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::string") String windowTag,
                boolean isOffTheRecord,
                @JniType("const tabs::TabStripCollection*")
                        JniPtr<TabStripCollection> tabStripCollection);

        void printAll(long nativeTabStateStorageServiceAndroid);

        void setKey(
                long nativeTabStateStorageServiceAndroid,
                @JniType("std::string") String windowTag,
                @JniType("std::vector<uint8_t>") byte[] key);

        void removeKey(
                long nativeTabStateStorageServiceAndroid, @JniType("std::string") String windowTag);

        byte[] generateKey(
                long nativeTabStateStorageServiceAndroid, @JniType("std::string") String windowTag);
    }
}
