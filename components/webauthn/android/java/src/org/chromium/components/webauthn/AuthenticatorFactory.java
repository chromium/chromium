// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webauthn;

import static org.chromium.components.webauthn.WebauthnModeProvider.isChrome;

import android.content.Context;

import org.chromium.base.ContextUtils;
import org.chromium.blink.mojom.Authenticator;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsStatics;
import org.chromium.services.service_manager.InterfaceFactory;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.Origin;

/** Factory class registered to create Authenticators upon request. */
@NullMarked
public class AuthenticatorFactory implements InterfaceFactory<@Nullable Authenticator> {
    private final RenderFrameHost mRenderFrameHost;
    private final CreateConfirmationUiDelegate.Factory mConfirmationFactory;

    public AuthenticatorFactory(
            RenderFrameHost renderFrameHost,
            CreateConfirmationUiDelegate.Factory confirmationFactory) {
        mRenderFrameHost = renderFrameHost;
        mConfirmationFactory = confirmationFactory;
    }

    @Override
    public @Nullable Authenticator createImpl() {
        if (mRenderFrameHost == null) {
            return null;
        }
        WebContents webContents = WebContentsStatics.fromRenderFrameHost(mRenderFrameHost);
        if (webContents == null
                || webContents.isDestroyed()
                || WebauthnModeProvider.getInstance().getWebauthnMode(webContents)
                        == WebauthnMode.NONE) {
            return null;
        }

        Context context = null;
        FidoIntentSender intentSender;
        if (isChrome(webContents)) {
            WindowAndroid window = webContents.getTopLevelNativeWindow();
            // In practice, `window` is sometimes null for unclear reasons (crbug.com/1459476).
            if (window != null) {
                context = window.getActivity().get();
            }
            if (context == null) {
                context = ContextUtils.getApplicationContext();
            }
            intentSender = new AuthenticatorImpl.WindowIntentSender(window);
        } else {
            intentSender = new AuthenticatorImpl.WebViewIntentSender(webContents);
        }

        CreateConfirmationUiDelegate createConfirmationUiDelegate =
                mConfirmationFactory == null ? null : mConfirmationFactory.create(webContents);
        Origin topOrigin = webContents.getMainFrame().getLastCommittedOrigin();
        return new AuthenticatorImpl(
                context,
                webContents,
                intentSender,
                createConfirmationUiDelegate,
                mRenderFrameHost,
                topOrigin);
    }
}
