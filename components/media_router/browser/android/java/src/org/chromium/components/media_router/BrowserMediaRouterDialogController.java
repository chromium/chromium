// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.media_router;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.pm.PackageManager;

import androidx.mediarouter.app.MediaRouteChooserDialogFragment;
import androidx.mediarouter.app.MediaRouteControllerDialogFragment;
import androidx.mediarouter.media.MediaRouteSelector;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.media_router.caf.CastMediaSource;
import org.chromium.components.media_router.caf.remoting.RemotingMediaSource;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.permissions.PermissionCallback;

/**
 * Implements the JNI interface called from the C++ Media Router dialog controller implementation on
 * Android.
 */
@JNINamespace("media_router")
@NullMarked
public class BrowserMediaRouterDialogController implements MediaRouteDialogDelegate {
    @JniType("::media_router::MediaRouterDialogControllerAndroid")
    interface NativeMediaRouterDialogControllerAndroid extends JniTypeToken {}

    private @Nullable JniRawPtr<NativeMediaRouterDialogControllerAndroid> mNativeDialogController;
    private @Nullable BaseMediaRouteDialogManager mDialogManager;
    private final WebContents mWebContents;
    private @Nullable PermissionCallback mPendingPermissionCallback;

    /**
     * Returns a new initialized {@link BrowserMediaRouterDialogController}.
     *
     * @param nativeDialogController the handle of the native object.
     * @param webContents the initiator of the dialog.
     * @return a new dialog controller to use from the native side.
     */
    @CalledByNative
    public static BrowserMediaRouterDialogController create(
            JniRawPtr<NativeMediaRouterDialogControllerAndroid> nativeDialogController,
            @JniType("content::WebContents*") WebContents webContents) {
        return new BrowserMediaRouterDialogController(nativeDialogController, webContents);
    }

    /**
     * Shows the {@link MediaRouteChooserDialogFragment} if it's not shown yet.
     *
     * @param sourceUrns the URNs identifying the media sources to filter the devices with.
     */
    @CalledByNative
    public void openRouteChooserDialog(@JniType("std::vector<std::string>") String[] sourceUrns) {
        if (isShowingDialog()) return;

        MediaSource source = null;
        for (String sourceUrn : sourceUrns) {
            source = CastMediaSource.from(sourceUrn);
            if (source == null) source = RemotingMediaSource.from(sourceUrn);

            if (source != null) break;
        }

        MediaRouteSelector routeSelector = source == null ? null : source.buildRouteSelector();

        if (routeSelector == null) {
            if (mNativeDialogController != null) {
                BrowserMediaRouterDialogControllerJni.get()
                        .onMediaSourceNotSupported(mNativeDialogController);
            }
            return;
        }

        assumeNonNull(source);
        if (BrowserMediaRouter.needsLocalNetworkPermission()) {
            WindowAndroid window = mWebContents.getTopLevelNativeWindow();
            if (window != null
                    && window.canRequestPermission(
                            BrowserMediaRouter.ANDROID_PERMISSION_ACCESS_LOCAL_NETWORK)) {
                final MediaSource finalSource = source;
                PermissionCallback callback =
                        new PermissionCallback() {
                            @Override
                            public void onRequestPermissionsResult(
                                    String[] permissions, int[] grantResults) {
                                if (mPendingPermissionCallback != this) {
                                    return;
                                }
                                mPendingPermissionCallback = null;
                                boolean granted =
                                        grantResults.length > 0
                                                && grantResults[0]
                                                        == PackageManager.PERMISSION_GRANTED;
                                BrowserMediaRouter.onLocalNetworkPermissionResult(granted);
                                if (granted) {
                                    showRouteChooserDialog(finalSource, routeSelector);
                                } else {
                                    if (mNativeDialogController != null) {
                                        BrowserMediaRouterDialogControllerJni.get()
                                                .onDialogCancelled(mNativeDialogController);
                                    }
                                }
                            }
                        };
                mPendingPermissionCallback = callback;
                window.requestPermissions(
                        new String[] {BrowserMediaRouter.ANDROID_PERMISSION_ACCESS_LOCAL_NETWORK},
                        callback);
            } else {
                BrowserMediaRouter.onLocalNetworkPermissionResult(false);
                if (mNativeDialogController != null) {
                    BrowserMediaRouterDialogControllerJni.get()
                            .onDialogCancelled(mNativeDialogController);
                }
            }
            return;
        }

        showRouteChooserDialog(source, routeSelector);
    }

    private void showRouteChooserDialog(MediaSource source, MediaRouteSelector routeSelector) {
        if (isShowingDialog()) return;
        mDialogManager =
                new MediaRouteChooserDialogManager(source.getSourceId(), routeSelector, this);
        mDialogManager.openDialog(mWebContents);
    }

    /**
     * Shows the {@link MediaRouteControllerDialogFragment} if it's not shown yet.
     *
     * @param sourceUrn the URN identifying the media source of the current media route.
     * @param mediaRouteId the identifier of the route to be controlled.
     */
    @CalledByNative
    public void openRouteControllerDialog(
            @JniType("std::string") String sourceUrn, @JniType("std::string") String mediaRouteId) {
        if (isShowingDialog()) return;

        MediaSource source = CastMediaSource.from(sourceUrn);
        if (source == null) source = RemotingMediaSource.from(sourceUrn);

        MediaRouteSelector routeSelector = source == null ? null : source.buildRouteSelector();

        if (routeSelector == null) {
            if (mNativeDialogController != null) {
                BrowserMediaRouterDialogControllerJni.get()
                        .onMediaSourceNotSupported(mNativeDialogController);
            }
            return;
        }

        assumeNonNull(source);
        mDialogManager =
                new MediaRouteControllerDialogManager(
                        source.getSourceId(), routeSelector, mediaRouteId, this);
        mDialogManager.openDialog(mWebContents);
    }

    /** Closes the currently open dialog if it's open. */
    @CalledByNative
    public void closeDialog() {
        mPendingPermissionCallback = null;
        if (mDialogManager == null) return;

        mDialogManager.closeDialog();
        mDialogManager = null;
    }

    @CalledByNative
    void onNativeDestroyed() {
        if (mNativeDialogController != null) {
            mNativeDialogController.release();
            mNativeDialogController = null;
        }
        closeDialog();
    }

    /** Returns true if any media route dialog is currently open, false otherwise. */
    @CalledByNative
    public boolean isShowingDialog() {
        return mPendingPermissionCallback != null
                || (mDialogManager != null && mDialogManager.isShowingDialog());
    }

    @Override
    public void onSinkSelected(String sourceUrn, MediaSink sink) {
        if (mDialogManager == null) return;

        mDialogManager = null;
        if (mNativeDialogController != null) {
            BrowserMediaRouterDialogControllerJni.get()
                    .onSinkSelected(mNativeDialogController, sourceUrn, sink.getId());
        }
    }

    @Override
    public void onRouteClosed(String mediaRouteId) {
        if (mDialogManager == null) return;

        mDialogManager = null;
        if (mNativeDialogController != null) {
            BrowserMediaRouterDialogControllerJni.get()
                    .onRouteClosed(mNativeDialogController, mediaRouteId);
        }
    }

    @Override
    public void onDialogCancelled() {
        // For MediaRouteControllerDialog this method will be called in case the route is closed
        // since it only call onDismiss() and there's no way to distinguish between the two.
        // Here we can figure it out: if mDialogManager is null, onRouteClosed() was called and
        // there's no need to tell the native controller the dialog has been cancelled.
        if (mDialogManager == null) return;

        mDialogManager = null;
        if (mNativeDialogController != null) {
            BrowserMediaRouterDialogControllerJni.get().onDialogCancelled(mNativeDialogController);
        }
    }

    private BrowserMediaRouterDialogController(
            @Nullable JniRawPtr<NativeMediaRouterDialogControllerAndroid> nativeDialogController,
            WebContents webContents) {
        mNativeDialogController = nativeDialogController;
        mWebContents = webContents;
    }

    @NativeMethods
    interface Natives {
        void onDialogCancelled(JniPtr<NativeMediaRouterDialogControllerAndroid> self);

        void onSinkSelected(
                JniPtr<NativeMediaRouterDialogControllerAndroid> self,
                @JniType("std::string") String sourceUrn,
                @JniType("std::string") String sinkId);

        void onRouteClosed(
                JniPtr<NativeMediaRouterDialogControllerAndroid> self,
                @JniType("std::string") String routeId);

        void onMediaSourceNotSupported(JniPtr<NativeMediaRouterDialogControllerAndroid> self);
    }
}
