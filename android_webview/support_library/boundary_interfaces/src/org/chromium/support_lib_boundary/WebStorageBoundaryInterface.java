// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary;

import androidx.annotation.IntDef;

import org.jspecify.annotations.NullMarked;
import org.jspecify.annotations.Nullable;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.concurrent.Executor;
import java.util.function.BiConsumer;
import java.util.function.Consumer;

@NullMarked
public interface WebStorageBoundaryInterface {

    /** Use negative numbers for fields that are mandatory and must not be ignored. */
    @Target(ElementType.TYPE_USE)
    @IntDef({
        DeleteBrowsingDataOptionsField.INCLUDED_SITES,
        DeleteBrowsingDataOptionsField.EXCLUDED_SITES,
        DeleteBrowsingDataOptionsField.START_TIME_MILLIS,
        DeleteBrowsingDataOptionsField.END_TIME_MILLIS,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface DeleteBrowsingDataOptionsField {
        int INCLUDED_SITES = 0; /* Set<String> */
        int EXCLUDED_SITES = 1; /* Set<String> */
        int START_TIME_MILLIS = 2; /* Long */
        int END_TIME_MILLIS = 3; /* Long */
    }

    @Target(ElementType.TYPE_USE)
    @IntDef({
        BrowsingDataSiteField.END_OF_OBJECT,
        BrowsingDataSiteField.SITE,
        BrowsingDataSiteField.STORAGE_SIZE_BYTES,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface BrowsingDataSiteField {
        /** Sentinel emitted with a {@code null} value after all fields of a site. */
        int END_OF_OBJECT = 0; /* null */

        int SITE = 1; /* String */
        int STORAGE_SIZE_BYTES = 2; /* Long */
    }

    void deleteBrowsingData(Executor callbackExecutor, Runnable doneCallback);

    String deleteBrowsingDataForSite(
            String domainOrUrl, Executor callbackExecutor, Runnable doneCallback);

    default void deleteBrowsingData(
            Consumer<BiConsumer<@DeleteBrowsingDataOptionsField Integer, Object>> options,
            Executor callbackExecutor,
            Runnable doneCallback) {
        throw new UnsupportedOperationException("This method is not implemented.");
    }

    default void getBrowsingDataSites(
            Executor callbackExecutor,
            Consumer<Consumer<BiConsumer<@BrowsingDataSiteField Integer, @Nullable Object>>>
                    callback) {
        throw new UnsupportedOperationException("This method is not implemented.");
    }
}
