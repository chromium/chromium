// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.signin.fullscreen_signin;

import org.chromium.build.annotations.NullMarked;
import org.chromium.components.signin.metrics.SigninFunnelEvent;

/**
 * Side effects returned by {@link FullscreenSigninStateMachine} for the mediator to run.
 *
 * <p>Effects without data are singletons ({@code INSTANCE}), so they compare by identity.
 */
@NullMarked
sealed interface FullscreenSigninEffect {
    /** Subscribes to native initialization, the policies and the child account status. */
    final class SubscribeToLoadInputs implements FullscreenSigninEffect {
        static final SubscribeToLoadInputs INSTANCE = new SubscribeToLoadInputs();

        private SubscribeToLoadInputs() {}
    }

    /** Calls {@code ForcedSigninStatusProvider.showForcedSigninScreen()}. */
    final class NotifyForcedSigninScreenShown implements FullscreenSigninEffect {
        static final NotifyForcedSigninScreenShown INSTANCE = new NotifyForcedSigninScreenShown();

        private NotifyForcedSigninScreenShown() {}
    }

    /** Calls {@code SigninMetricsUtils.logSigninFunnelEvent(accessPoint, funnelEvent)}. */
    final class RecordSigninFunnelEvent implements FullscreenSigninEffect {
        public final @SigninFunnelEvent int funnelEvent;

        RecordSigninFunnelEvent(@SigninFunnelEvent int funnelEvent) {
            this.funnelEvent = funnelEvent;
        }
    }

    /** Calls {@code Delegate.onInitialLoadCompleted()}. */
    final class NotifyInitialLoadCompleted implements FullscreenSigninEffect {
        static final NotifyInitialLoadCompleted INSTANCE = new NotifyInitialLoadCompleted();

        private NotifyInitialLoadCompleted() {}
    }

    /** Calls {@code Delegate.recordLoadCompletedHistograms(slowestLoadPoint)}. */
    final class RecordLoadCompleted implements FullscreenSigninEffect {
        public final @FullscreenSigninLoadPoint int slowestLoadPoint;

        RecordLoadCompleted(@FullscreenSigninLoadPoint int slowestLoadPoint) {
            this.slowestLoadPoint = slowestLoadPoint;
        }
    }

    /** Calls {@code Delegate.showInfoPage()} with the Terms of Service URL. */
    final class ShowTermsOfService implements FullscreenSigninEffect {
        static final ShowTermsOfService INSTANCE = new ShowTermsOfService();

        private ShowTermsOfService() {}
    }

    /** Opens {@link UMADialogCoordinator} with the current metrics consent state. */
    final class ShowUmaDialog implements FullscreenSigninEffect {
        public final boolean allowMetricsAndCrashUploading;

        ShowUmaDialog(boolean allowMetricsAndCrashUploading) {
            this.allowMetricsAndCrashUploading = allowMetricsAndCrashUploading;
        }
    }
}
