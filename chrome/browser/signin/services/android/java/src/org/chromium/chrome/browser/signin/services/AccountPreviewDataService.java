// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.signin.services;

import androidx.annotation.MainThread;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Temporary compatibility wrapper around {@link AccountPreviewService} while internal callers are
 * migrated.
 *
 * @deprecated Use {@link AccountPreviewService} instead.
 *     <p>TODO(crbug.com/601711350): Remove once internal callers are migrated.
 */
@Deprecated
@NullMarked
public class AccountPreviewDataService {
    private final AccountPreviewService mDelegate;

    AccountPreviewDataService(AccountPreviewService delegate) {
        mDelegate = delegate;
    }

    /** Updates the account currently used by the external app. */
    @MainThread
    public void updateExternalAppAccount(@Nullable String email) {
        mDelegate.updateExternalAppAccount(email);
    }
}
