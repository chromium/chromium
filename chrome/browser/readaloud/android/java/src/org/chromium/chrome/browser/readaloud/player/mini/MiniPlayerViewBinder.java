// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.readaloud.player.mini;

import android.view.View;

import org.chromium.build.annotations.NullMarked;
import org.chromium.chrome.browser.browser_controls.BrowserControlsUtils;
import org.chromium.chrome.browser.readaloud.ReadAloudMiniPlayerSceneLayer;
import org.chromium.chrome.browser.readaloud.player.PlayerProperties;
import org.chromium.chrome.modules.readaloud.PlaybackArgs.PlaybackMode;
import org.chromium.ui.modelutil.PropertyKey;
import org.chromium.ui.modelutil.PropertyModel;

/**
 * View binder as described in //docs/ui/android/mvc_overview.md. Updates views based on model
 * state.
 */
@NullMarked
public class MiniPlayerViewBinder {
    static class ViewHolder {
        public MiniPlayerLayout view;
        public ReadAloudMiniPlayerSceneLayer sceneLayer;

        ViewHolder(MiniPlayerLayout view, ReadAloudMiniPlayerSceneLayer sceneLayer) {
            this.view = view;
            this.sceneLayer = sceneLayer;
        }
    }

    /**
     * Called by {@link PropertyModelChangeProcessor} on creation and each time the model is
     * updated.
     */
    public static void bindPlayerProperties(
            PropertyModel model, MiniPlayerLayout view, PropertyKey key) {
        if (key == PlayerProperties.TITLE) {
            view.setTitle(model.get(PlayerProperties.TITLE));

        } else if (key == PlayerProperties.PLAYBACK_MODE) {
            view.setPlaybackMode(PlaybackMode.fromValue(model.get(PlayerProperties.PLAYBACK_MODE)));
        } else if (key == PlayerProperties.PLAYBACK_STATE) {
            view.onPlaybackStateChanged(model.get(PlayerProperties.PLAYBACK_STATE));

        } else if (key == PlayerProperties.PROGRESS) {
            view.setProgress(model.get(PlayerProperties.PROGRESS));

        } else if (key == PlayerProperties.INTERACTION_HANDLER) {
            view.setInteractionHandler(model.get(PlayerProperties.INTERACTION_HANDLER));
        } else if (key == PlayerProperties.REQUESTED_PLAYBACK_MODE) {
            view.setRequestedPlaybackMode(
                    PlaybackMode.fromValue(model.get(PlayerProperties.REQUESTED_PLAYBACK_MODE)));
        }
    }

    public static void bindMiniPlayerProperties(
            PropertyModel model, ViewHolder viewHolder, PropertyKey key) {
        if (key == Properties.ANIMATE_VISIBILITY_CHANGES) {
            viewHolder.view.enableAnimations(model.get(Properties.ANIMATE_VISIBILITY_CHANGES));

        } else if (key == Properties.MEDIATOR) {
            viewHolder.view.setMediator(model.get(Properties.MEDIATOR));

        } else if (key == Properties.ANDROID_VIEW_VISIBILITY) {
            int visibility = model.get(Properties.ANDROID_VIEW_VISIBILITY);
            viewHolder.view.setVisibility(visibility);
            // When the browser positions the controls, the Android view's backdrop replaces the
            // composited background, so show it right away so it slides in with the controls.
            if (visibility == View.VISIBLE && BrowserControlsUtils.isBrowserPositioningControls()) {
                viewHolder.view.showBackdropOnly();
            }

        } else if (key == Properties.COMPOSITED_VIEW_VISIBLE) {
            // When the browser positions the controls (Controls-in-Browser), only the Android view
            // is drawn; it draws its own background.
            boolean isAndroidViewOnly = BrowserControlsUtils.isBrowserPositioningControls();
            viewHolder.sceneLayer.setIsVisible(
                    model.get(Properties.COMPOSITED_VIEW_VISIBLE) && !isAndroidViewOnly);
        } else if (key == Properties.CONTENTS_OPAQUE) {
            if (model.get(Properties.CONTENTS_OPAQUE)) {
                viewHolder.view.changeOpacity(/* startValue= */ 0f, /* endValue= */ 1f);
            } else {
                viewHolder.view.changeOpacity(/* startValue= */ 1f, /* endValue= */ 0f);
            }

        } else if (key == Properties.BACKGROUND_COLOR_ARGB) {
            viewHolder.sceneLayer.setColor(model.get(Properties.BACKGROUND_COLOR_ARGB));

        } else if (key == Properties.HEIGHT) {
            viewHolder.sceneLayer.setSize(0, model.get(Properties.HEIGHT));
        } else if (key == Properties.Y_OFFSET) {
            int yOffset = model.get(Properties.Y_OFFSET);
            viewHolder.view.setYOffset(yOffset);
        }
    }
}
