// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import org.chromium.build.annotations.NullMarked;

/** Input events dispatched to {@link FullscreenSigninStateMachine}. */
@NullMarked
sealed interface FullscreenSigninEvent {
    /** Dispatched when the mediator is created. */
    final class MediatorCreated implements FullscreenSigninEvent {}

    /** Native initialization has completed. */
    final class NativeReady implements FullscreenSigninEvent {}

    /** Policy loading has completed. */
    final class PoliciesLoaded implements FullscreenSigninEvent {}

    /** The host's child account status is available. */
    final class ChildAccountStatusLoaded implements FullscreenSigninEvent {}

    /**
     * The accounts finished loading after the cache was created, or the accounts or their info
     * changed.
     */
    final class AccountsUpdated implements FullscreenSigninEvent {}

    /** The user clicked the Terms of Service link in the footer. */
    final class TosLinkClicked implements FullscreenSigninEvent {}

    /** The user clicked the UMA link in the footer. */
    final class UmaLinkClicked implements FullscreenSigninEvent {}

    /** The user toggled metrics and crash reporting in the UMA dialog. */
    final class MetricsConsentChanged implements FullscreenSigninEvent {
        public final boolean allowMetricsAndCrashUploading;

        MetricsConsentChanged(boolean allowMetricsAndCrashUploading) {
            this.allowMetricsAndCrashUploading = allowMetricsAndCrashUploading;
        }
    }
}
