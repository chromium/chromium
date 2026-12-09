// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webapps.bottomsheet;

import android.content.Context;
import android.graphics.Bitmap;
import android.util.Pair;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;

import androidx.annotation.VisibleForTesting;
import androidx.recyclerview.widget.RecyclerView;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetContent.ContentPriority;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.SheetState;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetController.StateChangeReason;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetControllerProvider;
import org.chromium.components.browser_ui.bottomsheet.BottomSheetObserver;
import org.chromium.components.webapps.AddToHomescreenProperties;
import org.chromium.components.webapps.InstallTrigger;
import org.chromium.components.webapps.R;
import org.chromium.components.webapps.WebappInstallSource;
import org.chromium.content_public.browser.NavigationHandle;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsObserver;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.edge_to_edge.EdgeToEdgeStateProvider;
import org.chromium.ui.modelutil.PropertyModel;
import org.chromium.ui.modelutil.PropertyModelChangeProcessor;

import java.util.ArrayList;

/** This class controls the Bottom Sheet PWA install functionality. */
@JNINamespace("webapps")
@NullMarked
public class PwaBottomSheetController {
    @JniType("::webapps::PwaBottomSheetController")
    interface NativePwaBottomSheetController extends JniTypeToken {}

    private final Context mContext;

    /** A pointer to the native version of this class. It's lifetime is controlled by this class. */
    private @Nullable JniUniquePtr<NativePwaBottomSheetController> mNativePwaBottomSheetController;

    /** The controller used to show the bottom sheet. */
    private @Nullable BottomSheetController mBottomSheetController;

    /**
     * The reason for the most recent {@link SheetState#HIDDEN} transition of the active sheet
     * content, used when {@link PwaInstallBottomSheetContent#destroy()} confirms dismissal.
     */
    private @StateChangeReason int mLastHiddenReason = StateChangeReason.NONE;

    /**
     * The observer used to set the bottom sheet content priority, communicate sheet state changes
     * to the native version of this class, and record hide reasons until dismissal.
     */
    private final BottomSheetObserver mBottomSheetObserver =
            new BottomSheetObserver() {
                @Override
                public void onSheetStateChanged(
                        @SheetState int state, @StateChangeReason int reason) {
                    BottomSheetController controller = mBottomSheetController;
                    PwaInstallBottomSheetContent content = mPwaBottomSheetContent;
                    if (controller == null
                            || content == null
                            || controller.getCurrentSheetContent() != content) {
                        return;
                    }

                    if (state == SheetState.HIDDEN) {
                        // Do not destroy here: HIDDEN may be temporary (e.g. sheet suppression or
                        // re-queuing behind higher-priority content). Final teardown happens when
                        // BottomSheetContent#destroy() runs on permanent dismissal.
                        mLastHiddenReason = reason;
                        return;
                    }

                    if (state != SheetState.SCROLLING) {
                        mLastHiddenReason = StateChangeReason.NONE;
                    }

                    // When our sheet is not fully expanded, lower its priority to make sure
                    // other (high-priority) sheets in the queue can be shown.
                    if (state == SheetState.FULL) {
                        content.setPriority(ContentPriority.HIGH);
                        if (mNativePwaBottomSheetController != null) {
                            PwaBottomSheetControllerJni.get()
                                    .onSheetExpanded(mNativePwaBottomSheetController);
                        }
                    } else {
                        content.setPriority(ContentPriority.LOW);
                    }
                }
            };

    /** The Bottom Sheet content class for showing our content. */
    private @Nullable PwaInstallBottomSheetContent mPwaBottomSheetContent;

    /** The property model for our bottom sheet. */
    private @Nullable PropertyModel mModel;

    /** The adapter for handling the images inside the RecyclerView. */
    private @Nullable ScreenshotsAdapter mScreenshotAdapter;

    /** The current WebContents the UI is associated with. */
    private @Nullable WebContents mWebContents;

    /**
     * The observer to keep track of navigations (so the bottom sheet can close). May be null during
     * tests.
     */
    private @Nullable WebContentsObserver mWebContentsObserver;

    /** The ViewHolder for the view's Screenshots RecyclerView. */
    static class ScreenshotViewHolder extends RecyclerView.ViewHolder {
        public ScreenshotViewHolder(View itemView) {
            super(itemView);
        }
    }

    /** The Adapter for the view's Screenshots RecyclerView. */
    static class ScreenshotsAdapter extends RecyclerView.Adapter<ScreenshotViewHolder> {
        private final Context mContext;
        private final ArrayList<Bitmap> mScreenshots;
        private final boolean mShouldPadForDialogContent;

        public ScreenshotsAdapter(Context context, boolean shouldPadForDialogContent) {
            mContext = context;
            mScreenshots = new ArrayList<Bitmap>();
            mShouldPadForDialogContent = shouldPadForDialogContent;
        }

        @SuppressWarnings("NotifyDataSetChanged")
        public void addScreenshot(Bitmap screenshot) {
            mScreenshots.add(screenshot);
            notifyDataSetChanged();
        }

        @Override
        public ScreenshotViewHolder onCreateViewHolder(ViewGroup parent, int viewType) {
            return new ScreenshotViewHolder(new ImageView(mContext));
        }

        @Override
        public void onBindViewHolder(ScreenshotViewHolder holder, int position) {
            Bitmap bitmap = mScreenshots.get(position);
            ImageView view = (ImageView) holder.itemView;
            view.setLayoutParams(
                    new ViewGroup.LayoutParams(
                            ViewGroup.LayoutParams.WRAP_CONTENT,
                            ViewGroup.LayoutParams.MATCH_PARENT));
            view.setAdjustViewBounds(true);
            view.setImageBitmap(bitmap);
            view.setContentDescription(
                    mContext.getString(R.string.pwa_install_bottom_sheet_screenshot));
            view.setOnClickListener(
                    v -> {
                        final ImageZoomView dialog =
                                new ImageZoomView(mContext, bitmap, mShouldPadForDialogContent);
                        dialog.show();
                    });
        }

        @Override
        public int getItemCount() {
            return mScreenshots != null ? mScreenshots.size() : 0;
        }
    }

    /**
     * Constructs a PwaBottomSheetController.
     *
     * @param context The current context.
     */
    public PwaBottomSheetController(Context context) {
        mContext = context;
    }

    private void createWebContentsObserver(WebContents webContents, WindowAndroid windowAndroid) {
        assert mWebContentsObserver == null;
        mWebContentsObserver =
                new WebContentsObserver(webContents) {
                    @Override
                    public void didFinishNavigationInPrimaryMainFrame(NavigationHandle navigation) {
                        if (navigation.hasCommitted()) {
                            hideAndDestroy(/* animate= */ false);
                        }
                    }

                    @Override
                    public void webContentsDestroyed() {
                        hideAndDestroy(/* animate= */ false);
                    }

                    @Override
                    public void onTopLevelNativeWindowChanged(@Nullable WindowAndroid newWindow) {
                        if (newWindow != windowAndroid) {
                            hideAndDestroy(/* animate= */ false);
                        }
                    }
                };
    }

    /**
     * Makes a request to show the PWA Bottom Sheet Installer UI.
     *
     * @param nativePwaBottomSheetController The native controller to send requests to.
     * @param windowAndroid The window the UI is associated with.
     * @param webContents The WebContents the UI is associated with.
     * @param icon The icon of the app represented by the UI.
     * @param isAdaptiveIcon Whether the app icon is adaptive or not.
     * @param title The title of the app represented by the UI.
     * @param origin The origin of the PWA app.
     * @param description The app description.
     */
    public void requestBottomSheetInstaller(
            JniUniquePtr<NativePwaBottomSheetController> nativePwaBottomSheetController,
            WindowAndroid windowAndroid,
            WebContents webContents,
            Bitmap icon,
            boolean isAdaptiveIcon,
            String title,
            String origin,
            String description) {
        BottomSheetController bottomSheetController =
                BottomSheetControllerProvider.from(windowAndroid);
        if (bottomSheetController == null || !canShowFor(webContents)) {
            // TODO(finnur): Investigate whether retrying is feasible (and how).
            nativePwaBottomSheetController.destroy();
            return;
        }

        if (mPwaBottomSheetContent != null || mNativePwaBottomSheetController != null) {
            hideAndDestroy(/* animate= */ false);
        }
        mNativePwaBottomSheetController = nativePwaBottomSheetController;
        mWebContents = webContents;
        mBottomSheetController = bottomSheetController;

        boolean shouldPadForDialogContent =
                EdgeToEdgeStateProvider.isEdgeToEdgeEnabledForWindow(windowAndroid);
        mScreenshotAdapter = new ScreenshotsAdapter(mContext, shouldPadForDialogContent);
        PwaInstallBottomSheetView view =
                new PwaInstallBottomSheetView(mContext, mScreenshotAdapter);
        PwaInstallBottomSheetContent content =
                new PwaInstallBottomSheetContent(view, this::onContentDestroyed);
        mPwaBottomSheetContent = content;
        mModel =
                new PropertyModel.Builder(AddToHomescreenProperties.ALL_KEYS)
                        .with(AddToHomescreenProperties.ICON, new Pair<>(icon, isAdaptiveIcon))
                        .with(AddToHomescreenProperties.TITLE, title)
                        .with(AddToHomescreenProperties.URL, origin)
                        .with(AddToHomescreenProperties.DESCRIPTION, description)
                        .with(AddToHomescreenProperties.CAN_SUBMIT, true)
                        .with(
                                AddToHomescreenProperties.CLICK_LISTENER,
                                v -> onInstallButtonClicked(content))
                        .build();
        PropertyModelChangeProcessor.create(
                mModel, view, AddToHomescreenBottomSheetViewBinder::bind);

        bottomSheetController.addObserver(mBottomSheetObserver);
        if (!bottomSheetController.requestShowContent(content, true)) {
            // TODO(finnur): Investigate whether retrying is feasible (and how).
            if (mPwaBottomSheetContent == content) {
                hideAndDestroy(/* animate= */ false);
            } else {
                bottomSheetController.hideContent(content, false);
            }
            return;
        }

        if (mPwaBottomSheetContent != content) return;
        createWebContentsObserver(webContents, windowAndroid);
    }

    /**
     * @return Whether the Bottom Sheet Installer UI can be shown.
     * @param webContents The WebContents the UI should show for.
     */
    public boolean canShowFor(WebContents webContents) {
        return webContents.getVisibility() == Visibility.VISIBLE;
    }

    /**
     * @return Whether this controller owns the current Bottom Sheet Installer UI sheet (showing or
     *     temporarily suppressed) for {@code webContents}, and it is not hiding.
     */
    boolean hasCurrentBottomSheetFor(WebContents webContents) {
        return mBottomSheetController != null
                && mPwaBottomSheetContent != null
                && mWebContents == webContents
                && mBottomSheetController.getCurrentSheetContent() == mPwaBottomSheetContent
                && !mBottomSheetController.isSheetHiding();
    }

    /**
     * Returns the {@link BottomSheetController} if {@code content} is the active, currently shown,
     * and non-hiding bottom sheet owned by this controller; otherwise returns {@code null}.
     */
    private @Nullable BottomSheetController getInteractiveBottomSheetController(
            @Nullable PwaInstallBottomSheetContent content) {
        BottomSheetController controller = mBottomSheetController;
        if (controller == null
                || content == null
                || mPwaBottomSheetContent != content
                || controller.getCurrentSheetContent() != content
                || controller.getSheetState() == SheetState.HIDDEN
                || controller.isSheetHiding()) {
            return null;
        }
        return controller;
    }

    private void onInstallButtonClicked(PwaInstallBottomSheetContent content) {
        BottomSheetController controller = getInteractiveBottomSheetController(content);
        if (controller == null || mNativePwaBottomSheetController == null) {
            return;
        }
        onAddToHomescreen();
        destroy();
        controller.hideContent(content, false);
    }

    private void onContentDestroyed(PwaInstallBottomSheetContent content) {
        if (mPwaBottomSheetContent != content) return;
        if (mLastHiddenReason == StateChangeReason.SWIPE
                && mNativePwaBottomSheetController != null) {
            PwaBottomSheetControllerJni.get()
                    .onSheetClosedWithSwipe(mNativePwaBottomSheetController);
        }
        destroy();
    }

    /** Called when this controller is detached from its {@link WindowAndroid}. */
    void onDetached() {
        hideAndDestroy(/* animate= */ false);
    }

    private void hideAndDestroy(boolean animate) {
        BottomSheetController controller = mBottomSheetController;
        PwaInstallBottomSheetContent content = mPwaBottomSheetContent;
        // Destroy before hiding to disarm callbacks and avoid re-entrancy while the sheet animates
        // out or is retracted from the queue or suppression state.
        destroy();
        if (controller != null && content != null) {
            controller.hideContent(content, animate);
        }
    }

    /**
     * Adds a screenshot to the currently showing UI.
     *
     * @param screenshot The screenshot to add to the list of screenshots.
     * @param webContents The WebContents the UI is associated with.
     */
    @CalledByNative
    private static void addWebAppScreenshot(Bitmap screenshot, WebContents webContents) {
        WindowAndroid window = webContents.getTopLevelNativeWindow();
        if (window == null) return;
        PwaBottomSheetController controller = PwaBottomSheetControllerProvider.from(window);
        if (controller == null || controller.mWebContents != webContents) return;
        controller.addWebAppScreenshot(screenshot);
    }

    @VisibleForTesting
    void addWebAppScreenshot(Bitmap screenshot) {
        if (mScreenshotAdapter == null) return;
        mScreenshotAdapter.addScreenshot(screenshot);
    }

    // JNI wrapper methods:

    /**
     * Makes a request to show the Bottom Sheet Installer UI in expanded state. If the UI is not
     * visible, it will be shown.
     *
     * @param webContents The WebContents the UI is associated with.
     * @param trigger The install trigger for the WebContents.
     * @return True if the bottom sheet is visible now, false otherwise.
     */
    public boolean requestOrExpandBottomSheetInstaller(
            WebContents webContents, @InstallTrigger int trigger) {
        return PwaBottomSheetControllerJni.get()
                .requestOrExpandBottomSheetInstaller(webContents, trigger);
    }

    /**
     * Makes a request to expand the Bottom Sheet Installer UI if visible already and notifies c++
     * side to track UI events.
     */
    public void expandBottomSheetInstaller() {
        BottomSheetController controller =
                getInteractiveBottomSheetController(mPwaBottomSheetContent);
        if (controller == null) {
            return;
        }
        controller.expandSheet();
        if (mNativePwaBottomSheetController != null) {
            PwaBottomSheetControllerJni.get().onSheetExpanded(mNativePwaBottomSheetController);
        }
    }

    /**
     * Called when the source for webapp installation changes after controller was created.
     *
     * @param installSource The source for triggering webapp installation.
     */
    public void updateInstallSource(@WebappInstallSource int installSource) {
        if (mNativePwaBottomSheetController != null) {
            PwaBottomSheetControllerJni.get()
                    .updateInstallSource(mNativePwaBottomSheetController, installSource);
        }
    }

    /** Called when the user wants to install. */
    public void onAddToHomescreen() {
        if (mNativePwaBottomSheetController != null) {
            PwaBottomSheetControllerJni.get()
                    .onAddToHomescreen(mNativePwaBottomSheetController, mWebContents);
        }
    }

    /** Returns the active {@link WebContents} for verifying cleanup in tests. */
    @Nullable WebContents getWebContentsForTesting() {
        return mWebContents;
    }

    /** Called when the install UI is dismissed to clean up Java and C++ state. */
    private void destroy() {
        BottomSheetController controller = mBottomSheetController;
        WebContentsObserver webContentsObserver = mWebContentsObserver;
        JniUniquePtr<NativePwaBottomSheetController> nativeController =
                mNativePwaBottomSheetController;

        mBottomSheetController = null;
        mWebContentsObserver = null;
        mPwaBottomSheetContent = null;
        mModel = null;
        mScreenshotAdapter = null;
        mWebContents = null;
        mLastHiddenReason = StateChangeReason.NONE;
        mNativePwaBottomSheetController = null;

        if (controller != null) {
            controller.removeObserver(mBottomSheetObserver);
        }
        if (webContentsObserver != null) {
            webContentsObserver.observe(null);
        }
        if (nativeController != null) {
            nativeController.destroy();
        }
    }

    @NativeMethods
    public interface Natives {
        boolean requestOrExpandBottomSheetInstaller(
                WebContents webContents, @InstallTrigger int trigger);

        void onSheetClosedWithSwipe(JniPtr<NativePwaBottomSheetController> self);

        void onSheetExpanded(JniPtr<NativePwaBottomSheetController> self);

        void updateInstallSource(
                JniPtr<NativePwaBottomSheetController> self,
                @WebappInstallSource int installSource);

        void onAddToHomescreen(
                JniPtr<NativePwaBottomSheetController> self, @Nullable WebContents webContents);
    }
}
