// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.twa.test;

import android.os.Bundle;
import android.os.Process;

import androidx.browser.trusted.Token;
import androidx.browser.trusted.TokenStore;
import androidx.browser.trusted.TrustedWebActivityCallbackRemote;
import androidx.browser.trusted.TrustedWebActivityService;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;

/**
 * Test {@link TrustedWebActivityService} preloaded with an in-memory {@link TokenStore} trusted for
 * {@code org.chromium.chrome.tests} so Chrome binds and runs cross-UID TWA delegation IPC.
 */
@NullMarked
public class TestTwaDelegationService extends TrustedWebActivityService {
    private final Object mLock = new Object();
    private @Nullable Token mToken;

    private final TokenStore mTokenStore =
            new TokenStore() {
                @Override
                public void store(@Nullable Token token) {
                    synchronized (mLock) {
                        mToken = token;
                    }
                }

                @Override
                public @Nullable Token load() {
                    synchronized (mLock) {
                        if (mToken == null) {
                            mToken =
                                    Token.create(
                                            TwaTestContracts.CHROME_TESTS_PACKAGE,
                                            getPackageManager());
                        }
                        return mToken;
                    }
                }
            };

    @Override
    public TokenStore getTokenStore() {
        return mTokenStore;
    }

    @Override
    public @Nullable Bundle onExtraCommand(
            String commandName, Bundle args, @Nullable TrustedWebActivityCallbackRemote callback) {
        TestTwaControlProvider.recordDelegationExtraCommand(commandName);
        if (TwaTestContracts.DELEGATION_COMMAND_ECHO.equals(commandName)) {
            Bundle reply = new Bundle();
            reply.putString(
                    TwaTestContracts.DELEGATION_KEY_REPLY,
                    args.getString(TwaTestContracts.DELEGATION_KEY_MESSAGE, ""));
            reply.putInt(TwaTestContracts.DELEGATION_KEY_UID, Process.myUid());
            reply.putString(TwaTestContracts.DELEGATION_KEY_PACKAGE, getPackageName());
            return reply;
        }
        return super.onExtraCommand(commandName, args, callback);
    }
}
