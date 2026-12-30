// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.input;


import android.content.Context;
import android.view.View;
import android.view.ViewGroup;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.UserData;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.PopupController;
import org.chromium.content.browser.PopupController.HideablePopup;
import org.chromium.content.browser.WindowEventObserver;
import org.chromium.content.browser.WindowEventObserverManager;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContents.UserDataFactory;
import org.chromium.ui.accessibility.AccessibilityState;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.WindowAndroid;

import java.util.ArrayList;
import java.util.List;

/** Handles the popup UI for the lt&;select&gt; HTML tag support. */
@JNINamespace("content")
@NullMarked
public class SelectPopup
        implements HideablePopup,
                ViewAndroidDelegate.ContainerViewObserver,
                WindowEventObserver,
                UserData {
    /** UI for Select popup. */
    public interface Ui {
        /** Shows the popup. */
        void show();

        /**
         * Hides the popup.
         *
         * @param sendsCancelMessage Sends cancel message before hiding if true.
         */
        void hide(boolean sendsCancelMessage);
    }

    private final WebContentsImpl mWebContents;
    private @Nullable View mContainerView;
    private @Nullable Ui mPopupView;
    private long mNativeSelectPopup;
    private long mNativeSelectPopupSourceFrame;

    private static final class UserDataFactoryLazyHolder {
        private static final UserDataFactory<SelectPopup> INSTANCE = SelectPopup::new;
    }

    /**
     * Get {@link SelectPopup} object used for the give WebContents.
     *
     * @param webContents {@link WebContents} object.
     * @return {@link SelectPopup} object.
     */
    public static SelectPopup fromWebContents(WebContents webContents) {
        SelectPopup ret =
                webContents.getOrSetUserData(SelectPopup.class, UserDataFactoryLazyHolder.INSTANCE);
        assert ret != null;
        return ret;
    }

    @CalledByNative
    private static SelectPopup create(WebContents webContents, long nativePtr) {
        SelectPopup selectPopup = fromWebContents(webContents);
        selectPopup.mNativeSelectPopup = nativePtr;
        return selectPopup;
    }

    /**
     * Create {@link SelectPopup} instance.
     * @param webContents WebContents instance.
     */
    public SelectPopup(WebContents webContents) {
        mWebContents = (WebContentsImpl) webContents;
        ViewAndroidDelegate viewDelegate = mWebContents.getViewAndroidDelegate();
        assert viewDelegate != null;
        mContainerView = viewDelegate.getContainerView();
        viewDelegate.addObserver(this);
        PopupController.register(mWebContents, this);
        WindowEventObserverManager.from(mWebContents).addObserver(this);
    }

    // HideablePopup

    @Override
    public void hide() {
        // Cancels the selection by calling SelectPopupJni.get().selectMenuItems() with null
        // indices.
        if (mPopupView != null) mPopupView.hide(true);
    }

    // ViewAndroidDelegate.ContainerViewObserver

    @Override
    public void onUpdateContainerView(@Nullable ViewGroup view) {
        mContainerView = view;
        hide();
    }

    // WindowEventObserver

    @Override
    public void onWindowAndroidChanged(@Nullable WindowAndroid windowAndroid) {
        if (mPopupView == null) return;
        mPopupView.hide(true);
        mPopupView = null;
        assert mNativeSelectPopupSourceFrame == 0;
    }

    /**
     * Called (from native) when the &lt;select&gt; popup needs to be shown.
     *
     * @param anchorView View anchored for popup.
     * @param nativeSelectPopupSourceFrame The native RenderFrameHost that owns the popup.
     * @param items Items to show.
     * @param enabled POPUP_ITEM_TYPEs for items.
     * @param multiple Whether the popup menu should support multi-select.
     * @param selectedIndices Indices of selected items.
     * @param rightAligned Whether the popup menu should be right aligned.
     * @param itemHeight The height of each item in the dropdown in pixels.
     * @param fontSize The font size of the label text in pixels.
     */
    @SuppressWarnings("unused")
    @CalledByNative
    private void show(
            View anchorView,
            long nativeSelectPopupSourceFrame,
            @JniType("std::vector<std::string>") String[] items,
            @JniType("std::vector<int32_t>") int[] enabled,
            boolean multiple,
            @JniType("std::vector<int32_t>") int[] selectedIndices,
            boolean rightAligned,
            int itemHeight,
            double fontSize) {
        if (mContainerView == null
                || mContainerView.getParent() == null
                || mContainerView.getVisibility() != View.VISIBLE) {
            mNativeSelectPopupSourceFrame = nativeSelectPopupSourceFrame;
            selectMenuItems(null);
            return;
        }

        PopupController.hidePopupsAndClearSelection(mWebContents);
        assert mNativeSelectPopupSourceFrame == 0 : "Zombie popup did not clear the frame source";

        Context context = mWebContents.getContext();
        if (context == null) {
            mNativeSelectPopupSourceFrame = nativeSelectPopupSourceFrame;
            selectMenuItems(null);
            return;
        }

        assert items.length == enabled.length;
        List<SelectPopupItem> popupItems = new ArrayList<SelectPopupItem>();
        for (int i = 0; i < items.length; i++) {
            popupItems.add(new SelectPopupItem(items[i], enabled[i]));
        }
        if (DeviceFormFactor.isNonMultiDisplayContextOnTablet(context)
                && !multiple
                && !AccessibilityState.isTouchExplorationEnabled()) {
            mPopupView =
                    new SelectPopupDropdown(
                            context,
                            this::selectMenuItems,
                            anchorView,
                            popupItems,
                            selectedIndices,
                            rightAligned,
                            itemHeight,
                            fontSize,
                            mWebContents);
        } else {
            mPopupView =
                    new SelectPopupDialog(
                            context, this::selectMenuItems, popupItems, multiple, selectedIndices);
        }
        mNativeSelectPopupSourceFrame = nativeSelectPopupSourceFrame;
        mPopupView.show();
    }

    /** Called when the &lt;select&gt; popup needs to be hidden. */
    @CalledByNative
    public void hideWithoutCancel() {
        if (mPopupView == null) return;
        mPopupView.hide(false);
        mPopupView = null;
        mNativeSelectPopupSourceFrame = 0;
    }

    @CalledByNative
    private void onNativeDestroyed() {
        mNativeSelectPopup = 0;
    }

    /**
     * @return {@code true} if select popup is being shown.
     */
    public boolean isVisibleForTesting() {
        return mPopupView != null;
    }

    /**
     * Notifies that items were selected in the currently showing select popup.
     * @param indices Array of indices of the selected items.
     */
    public void selectMenuItems(int @Nullable [] indices) {
        if (mNativeSelectPopup != 0) {
            SelectPopupJni.get()
                    .selectMenuItems(mNativeSelectPopup, mNativeSelectPopupSourceFrame, indices);
        }
        mNativeSelectPopupSourceFrame = 0;
        mPopupView = null;
    }

    @NativeMethods
    interface Natives {
        void selectMenuItems(
                long nativeSelectPopup,
                long nativeSelectPopupSourceFrame,
                int @Nullable [] indices);
    }
}
