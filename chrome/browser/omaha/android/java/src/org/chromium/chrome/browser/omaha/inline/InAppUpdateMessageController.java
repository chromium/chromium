// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.omaha.inline;

import android.app.Activity;

import org.chromium.base.Log;
import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.omaha.R;
import org.chromium.components.messages.MessageBannerProperties;
import org.chromium.components.messages.MessageDispatcher;
import org.chromium.components.messages.MessageIdentifier;
import org.chromium.components.messages.PrimaryActionClickBehavior;
import org.chromium.ui.modelutil.PropertyModel;

/**
 * Shows the in-app update discovery message, which notifies the user that a new version of Chrome
 * is available.
 *
 * <p>The discovery prompt is initiated by Chrome rather than by a user action, so it uses the
 * {@code components/messages} framework instead of a snackbar. The message queue holds the message
 * back while a modal dialog, a bottom sheet, the omnibox or a non-browsing layout has the user's
 * attention, so this class does not check for competing UI itself.
 *
 * <p>Once enqueued, the message is left to the user and the message framework. It is not withdrawn
 * if the update starts by another route; the owner reads the current update state when the message
 * is accepted.
 */
@NullMarked
final class InAppUpdateMessageController {
    private static final String TAG = "InAppUpdateFlow";

    private InAppUpdateMessageController() {}

    /**
     * Enqueues the window-scoped discovery message.
     *
     * @param activity The host activity, used for string resources.
     * @param messageDispatcher The dispatcher of the window to enqueue the message on.
     * @param onAccept Callback invoked when the user taps the primary action button ("Update").
     */
    static void show(Activity activity, MessageDispatcher messageDispatcher, Runnable onAccept) {
        ThreadUtils.assertOnUiThread();
        Log.i(TAG, "Enqueuing in-app update discovery message.");
        PropertyModel model =
                new PropertyModel.Builder(MessageBannerProperties.ALL_KEYS)
                        .with(
                                MessageBannerProperties.MESSAGE_IDENTIFIER,
                                MessageIdentifier.IN_APP_UPDATE)
                        .with(
                                MessageBannerProperties.TITLE,
                                activity.getString(R.string.in_app_update_discovery_title))
                        .with(
                                MessageBannerProperties.PRIMARY_BUTTON_TEXT,
                                activity.getString(R.string.in_app_update_discovery_action))
                        .with(MessageBannerProperties.ICON_RESOURCE_ID, R.drawable.ic_chrome)
                        .with(
                                MessageBannerProperties.ON_PRIMARY_ACTION,
                                () -> {
                                    Log.i(TAG, "In-app update discovery message action tapped.");
                                    onAccept.run();
                                    return PrimaryActionClickBehavior.DISMISS_IMMEDIATELY;
                                })
                        .with(
                                MessageBannerProperties.ON_FULLY_VISIBLE,
                                InAppUpdateMessageController::onVisibilityChanged)
                        .build();
        messageDispatcher.enqueueWindowScopedMessage(model, /* highPriority= */ false);
    }

    /**
     * Starts the discovery backoff once the user could see the message, whether or not they act on
     * it. A message that is still waiting in the queue does not use up the backoff period.
     */
    private static void onVisibilityChanged(boolean fullyVisible) {
        if (fullyVisible) {
            InAppUpdatePolicy.recordDiscoveryPromptShown();
        }
    }
}
