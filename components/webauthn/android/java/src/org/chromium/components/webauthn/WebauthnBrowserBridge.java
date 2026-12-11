// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webauthn;

import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.components.webauthn.WebauthnLogger.log;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.base.Callback;
import org.chromium.blink.mojom.CredentialInfo;
import org.chromium.blink.mojom.CredentialType;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.mojo_base.mojom.String16;
import org.chromium.url.mojom.SchemeHostPort;
import org.chromium.url.mojom.Url;

import java.util.List;

/**
 * Provides a bridge from the the Android Web Authentication request handlers to the embedding
 * browser.
 */
@JNINamespace("webauthn")
@NullMarked
public class WebauthnBrowserBridge {
    private static final String TAG = "WebauthnBrowserBridge";

    @JniType("::webauthn::WebauthnBrowserBridge")
    interface NativeWebauthnBrowserBridge extends JniTypeToken {}

    /** Owner of the bridge should implement this interface and cache the bridge. */
    public interface Provider {
        @Nullable WebauthnBrowserBridge getBridge();
    }

    /**
     * Union class that can hold either a WebAuthn credential ID or a username/password pair
     * (CredentialInfo).
     */
    public static class SelectedCredential {
        private final byte @Nullable [] mWebAuthnCredentialId;
        private final @Nullable CredentialInfo mPasswordCredential;

        public SelectedCredential(byte[] webAuthnCredentialId) {
            mWebAuthnCredentialId = webAuthnCredentialId;
            mPasswordCredential = null;
        }

        public SelectedCredential(CredentialInfo passwordCredential) {
            mWebAuthnCredentialId = null;
            mPasswordCredential = passwordCredential;
        }

        public byte @Nullable [] webAuthnCredential() {
            return mWebAuthnCredentialId;
        }

        public @Nullable CredentialInfo passwordCredential() {
            return mPasswordCredential;
        }
    }

    private @Nullable JniUniquePtr<NativeWebauthnBrowserBridge> mNativeWebauthnBrowserBridge;

    /**
     * Provides a list of discoverable credentials for user selection. If this is a conditional UI
     * request, then these credentials become available as options for autofill UI on sign-in input
     * fields. For non-conditional requests, a selection sheet is shown immediately. The callback is
     * invoked when a user selects one of the credentials from the list.
     *
     * @param frameHost The RenderFrameHost for the frame that generated the request.
     * @param credentialList The list of credentials that can be used as autofill suggestions.
     * @param mediationType Value indicating whether the credentials are for a modal, conditional,
     *     or immediate request.
     * @param credentialCallback The callback to be invoked if a credential is selected. This
     *     contains a credential ID for a WebAuthn credential, or a username/password pair.
     * @param hybridCallback The callback to be invoked if a user initiates a cross-device hybrid
     *     sign-in.
     * @param nonCredentialCallback The callback to be invoked for any other outcome, with a code
     *     indicating what the outcome was.
     */
    public void onCredentialsDetailsListReceived(
            @Nullable RenderFrameHost frameHost,
            List<WebauthnCredentialDetails> credentialList,
            @AssertionMediationType int mediationType,
            Callback<SelectedCredential> credentialCallback,
            @Nullable Runnable hybridCallback,
            Callback<Integer> nonCredentialCallback) {
        assert credentialList != null;
        assert credentialCallback != null;
        log(
                TAG,
                "onCredentialsDetailsListReceived, mediationType: %d, number of credentials:"
                        + " %d",
                mediationType,
                credentialList.size());
        prepareNativeBrowserBridgeIfRequired();

        WebauthnBrowserBridgeJni.get()
                .onCredentialsDetailsListReceived(
                        assumeNonNull(mNativeWebauthnBrowserBridge),
                        credentialList,
                        frameHost,
                        mediationType,
                        credentialCallback,
                        hybridCallback,
                        nonCredentialCallback);
    }

    /**
     * Provides the C++ side {@code hasResults} and {@code fullAssertion} to be consumed during user
     * interaction (i.e. focusing login forms).
     *
     * @param frameHost The RenderFrameHost for the frame that generated the request.
     * @param hasResults The response from credMan whether there are credentials for the
     *     GetAssertion request.
     * @param fullAssertion The CredMan request to trigger UI for credential selection for the
     *     completed conditional request.
     */
    public void onCredManConditionalRequestPending(
            @Nullable RenderFrameHost frameHost,
            boolean hasResults,
            Callback<Boolean> fullAssertion) {
        log(TAG, "onCredManConditionalRequestPending with hasResults: %b", hasResults);
        prepareNativeBrowserBridgeIfRequired();

        WebauthnBrowserBridgeJni.get()
                .onCredManConditionalRequestPending(
                        assumeNonNull(mNativeWebauthnBrowserBridge),
                        frameHost,
                        hasResults,
                        fullAssertion);
    }

    /**
     * Notifies the C++ side that the credMan UI is closed.
     *
     * @param frameHost The RenderFrameHost related to this CredMan call
     * @param success true iff user is authenticated
     */
    public void onCredManUiClosed(@Nullable RenderFrameHost frameHost, boolean success) {
        log(TAG, "onCredManUiClosed with success: %b", success);
        prepareNativeBrowserBridgeIfRequired();

        WebauthnBrowserBridgeJni.get()
                .onCredManUiClosed(assumeNonNull(mNativeWebauthnBrowserBridge), frameHost, success);
    }

    public void onPasswordCredentialReceived(
            @Nullable RenderFrameHost frameHost,
            @Nullable String username,
            @Nullable String password) {
        log(TAG, "onPasswordCredentialReceived");
        prepareNativeBrowserBridgeIfRequired();

        WebauthnBrowserBridgeJni.get()
                .onPasswordCredentialReceived(
                        assumeNonNull(mNativeWebauthnBrowserBridge), frameHost, username, password);
    }

    /**
     * Notifies the native code that an outstanding Conditional UI request initiated through
     * onCredentialsDetailsListReceived has been completed or canceled.
     *
     * @param frameHost The RenderFrameHost for the frame that generated the cancellation.
     */
    public void cleanupRequest(@Nullable RenderFrameHost frameHost) {
        log(TAG, "cleanupRequest");

        assert mNativeWebauthnBrowserBridge != null;

        WebauthnBrowserBridgeJni.get()
                .cleanupRequest(assumeNonNull(mNativeWebauthnBrowserBridge), frameHost);
    }

    /**
     * Notifies the native code that an outstanding Android Credential Management
     * prepareGetCredential request has been canceled.
     *
     * @param frameHost The RenderFrameHost for the frame that generated the cancellation.
     */
    public void cleanupCredManRequest(@Nullable RenderFrameHost frameHost) {
        log(TAG, "cleanupCredManRequest");

        assert mNativeWebauthnBrowserBridge != null;

        WebauthnBrowserBridgeJni.get()
                .cleanupCredManRequest(assumeNonNull(mNativeWebauthnBrowserBridge), frameHost);
    }

    public boolean isInitialized() {
        return mNativeWebauthnBrowserBridge != null;
    }

    public void destroy() {
        log(TAG, "destroy");
        if (mNativeWebauthnBrowserBridge == null) return;
        mNativeWebauthnBrowserBridge.destroy();
        mNativeWebauthnBrowserBridge = null;
    }

    public static @Nullable String16 stringToMojoString16(@Nullable String javaString) {
        if (javaString == null) {
            return null;
        }
        short[] data = new short[javaString.length()];
        for (int i = 0; i < data.length; i++) {
            data[i] = (short) javaString.charAt(i);
        }
        String16 mojoString = new String16();
        mojoString.data = data;
        return mojoString;
    }

    public static CredentialInfo buildPasswordCredentialInfo(
            @Nullable String16 name, @Nullable String16 password) {
        CredentialInfo passwordCredential = new CredentialInfo();
        passwordCredential.type = CredentialType.PASSWORD;
        passwordCredential.name = name;
        passwordCredential.id = name;
        passwordCredential.password = password;
        // Icon and Federation are unused but required for the mojom
        // serialization.
        passwordCredential.icon = new Url();
        passwordCredential.icon.url = "";
        passwordCredential.federation = new SchemeHostPort();
        passwordCredential.federation.scheme = "";
        passwordCredential.federation.host = "";
        return passwordCredential;
    }

    /**
     * Returns true if the credential request should be disallowed by the embedder. This is used to
     * block requests when an actor is active on the tab.
     */
    public static boolean shouldDisallowCredentialRequest(RenderFrameHost frameHost) {
        if (WebauthnBrowserBridgeJni.get() == null) {
            return false;
        }
        return WebauthnBrowserBridgeJni.get().shouldDisallowCredentialRequest(frameHost);
    }

    /** Returns true if password filling is enabled by the embedder for the given frame. */
    public boolean isPasswordFillingEnabled(@Nullable RenderFrameHost frameHost) {
        return WebauthnBrowserBridgeJni.get().isPasswordFillingEnabled(frameHost);
    }

    @CalledByNative
    private static @JniType("std::string") @Nullable String getWebauthnCredentialDetailsUserName(
            WebauthnCredentialDetails cred) {
        return cred.mUserName;
    }

    @CalledByNative
    private static @JniType("std::string") @Nullable String
            getWebauthnCredentialDetailsUserDisplayName(WebauthnCredentialDetails cred) {
        return cred.mUserDisplayName;
    }

    @CalledByNative
    private static @JniType("std::vector<uint8_t>") byte @Nullable []
            getWebauthnCredentialDetailsUserId(WebauthnCredentialDetails cred) {
        return cred.mUserId;
    }

    @CalledByNative
    private static @JniType("std::vector<uint8_t>") byte @Nullable []
            getWebauthnCredentialDetailsCredentialId(WebauthnCredentialDetails cred) {
        return cred.mCredentialId;
    }

    @CalledByNative
    private static long getWebauthnCredentialDetailsLastUsedTimeMs(WebauthnCredentialDetails cred) {
        return cred.mLastUsedTimeMs;
    }

    @CalledByNative
    private static SelectedCredential createSelectedPasswordCredential(
            @JniType("std::u16string_view") String username,
            @JniType("std::u16string_view") String password) {
        return new SelectedCredential(
                buildPasswordCredentialInfo(
                        stringToMojoString16(username), stringToMojoString16(password)));
    }

    @CalledByNative
    private static SelectedCredential createSelectedPasskeyCredential(
            @JniType("std::vector<uint8_t>") byte[] credentialId) {
        return new SelectedCredential(credentialId);
    }

    private void prepareNativeBrowserBridgeIfRequired() {
        if (mNativeWebauthnBrowserBridge == null) {
            log(TAG, "prepareNativeBrowserBridgeIfRequired");
            mNativeWebauthnBrowserBridge =
                    WebauthnBrowserBridgeJni.get().createNativeWebauthnBrowserBridge(this);
        }
    }

    @NativeMethods
    public interface Natives {
        // Native methods are implemented in webauthn_browser_bridge.cc.
        JniUniquePtr<NativeWebauthnBrowserBridge> createNativeWebauthnBrowserBridge(
                WebauthnBrowserBridge self);

        void onCredentialsDetailsListReceived(
                JniPtr<NativeWebauthnBrowserBridge> self,
                @JniType("std::vector<device::DiscoverableCredentialMetadata>")
                        List<WebauthnCredentialDetails> credentialList,
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost,
                @AssertionMediationType int mediationType,
                Callback<SelectedCredential> credentialCallback,
                @Nullable Runnable hybridCallback,
                Callback<Integer> nonCredentialCallback);

        void onCredManConditionalRequestPending(
                JniPtr<NativeWebauthnBrowserBridge> self,
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost,
                boolean hasResults,
                @JniType("base::RepeatingCallback<void(bool)>") Callback<Boolean> fullAssertion);

        void onCredManUiClosed(
                JniPtr<NativeWebauthnBrowserBridge> self,
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost,
                boolean success);

        void onPasswordCredentialReceived(
                JniPtr<NativeWebauthnBrowserBridge> self,
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost,
                @JniType("std::u16string") @Nullable String username,
                @JniType("std::u16string") @Nullable String password);

        void cleanupRequest(
                JniPtr<NativeWebauthnBrowserBridge> self,
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost);

        void cleanupCredManRequest(
                JniPtr<NativeWebauthnBrowserBridge> self,
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost);

        boolean shouldDisallowCredentialRequest(
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost);

        boolean isPasswordFillingEnabled(
                @JniType("content::RenderFrameHost*") @Nullable RenderFrameHost frameHost);
    }
}
