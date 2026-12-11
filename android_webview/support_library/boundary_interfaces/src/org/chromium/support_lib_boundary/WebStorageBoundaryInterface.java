// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.support_lib_boundary;

import androidx.annotation.IntDef;

import org.jspecify.annotations.NullMarked;

import java.lang.annotation.ElementType;
import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.lang.annotation.Target;
import java.util.List;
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
        BrowsingDataSiteField.SITE,
        BrowsingDataSiteField.STORAGE_SIZE_BYTES,
    })
    @Retention(RetentionPolicy.SOURCE)
    @interface BrowsingDataSiteField {
        int SITE = 0; /* String */
        int STORAGE_SIZE_BYTES = 1; /* Long */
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
            Consumer<List<Consumer<BiConsumer<@BrowsingDataSiteField Integer, Object>>>> callback) {
        throw new UnsupportedOperationException("This method is not implemented.");
    }
}
