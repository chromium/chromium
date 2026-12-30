// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webapps;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.graphics.Bitmap;
import android.util.Pair;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.JniUniquePtr;
import org.jni_zero.NativeMethods;

import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content_public.browser.WebContents;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.modelutil.PropertyModel;

/**
 * The mediator class in the MVC architecture of the add-to-homescreen component. The C++
 * counterpart of this class calls various Java set methods ({@link #setIcon}, {@link
 * #setWebAppInfo}, {@link #setWebAppInfoWithIcon}, and {@link #setNativeAppInfo}) when more
 * information about the app is available. These methods modify the model that lives on the Java
 * side.
 */
@JNINamespace("webapps")
@NullMarked
class AddToHomescreenMediator implements AddToHomescreenViewDelegate {
    @JniType("::webapps::AddToHomescreenMediator")
    interface NativeAddToHomescreenMediator extends JniTypeToken {}

    private @Nullable JniUniquePtr<NativeAddToHomescreenMediator> mNativeAddToHomescreenMediator;
    private final PropertyModel mModel;
    private final WindowAndroid mWindowAndroid;
    private @Nullable AppData mNativeAppData;
    private final Runnable mOnFlowCompleted;

    AddToHomescreenMediator(
            PropertyModel model,
            WindowAndroid windowAndroid,
            WebContents webContents,
            Runnable onFlowCompleted) {
        mModel = model;
        mWindowAndroid = windowAndroid;
        mNativeAddToHomescreenMediator =
                AddToHomescreenMediatorJni.get().initialize(this, webContents);
        mOnFlowCompleted = onFlowCompleted;
    }

    @CalledByNative
    void setIcon(Bitmap icon, boolean isAdaptive) {
        Bitmap iconToShow = icon;
        if (isAdaptive) {
            iconToShow =
                    WebappsIconUtils.createHomeScreenIconFromWebIcon(icon, /* maskable= */ true);
        }

        mModel.set(AddToHomescreenProperties.ICON, new Pair<>(iconToShow, isAdaptive));
        mModel.set(AddToHomescreenProperties.CAN_SUBMIT, true);
    }

    @CalledByNative
    void setWebAppInfo(
            @JniType("std::u16string") String title,
            @JniType("std::u16string") String url,
            @AppType int appType) {
        mModel.set(AddToHomescreenProperties.TITLE, title);
        mModel.set(AddToHomescreenProperties.URL, url);
        mModel.set(AddToHomescreenProperties.TYPE, appType);
    }

    @CalledByNative
    void setNativeAppInfo(AppData nativeAppData) {
        mNativeAppData = nativeAppData;
        mModel.set(AddToHomescreenProperties.TITLE, nativeAppData.title());
        mModel.set(AddToHomescreenProperties.TYPE, AppType.NATIVE);
        mModel.set(AddToHomescreenProperties.NATIVE_APP_RATING, nativeAppData.rating());
        mModel.set(AddToHomescreenProperties.CAN_SUBMIT, true);
        mModel.set(
                AddToHomescreenProperties.NATIVE_INSTALL_BUTTON_TEXT,
                nativeAppData.installButtonText());
    }

    @Nullable JniPtr<NativeAddToHomescreenMediator> getNativeMediator() {
        return mNativeAddToHomescreenMediator;
    }

    @Override
    public void onAddToHomescreen(String title) {
        if (mNativeAddToHomescreenMediator == null) return;

        AddToHomescreenMediatorJni.get().addToHomescreen(mNativeAddToHomescreenMediator, title);
        onFlowCompleted();
    }

    @Override
    public boolean onAppDetailsRequested() {
        if (mModel.get(AddToHomescreenProperties.TYPE) != AppType.NATIVE) {
            return false;
        }

        assumeNonNull(mNativeAppData);
        mWindowAndroid.showIntent(mNativeAppData.detailsIntent(), null, null);

        if (mNativeAddToHomescreenMediator != null) {
            AddToHomescreenMediatorJni.get().onNativeDetailsShown(mNativeAddToHomescreenMediator);
        }
        return true;
    }

    @Override
    public void onViewDismissed() {
        if (mNativeAddToHomescreenMediator == null) return;

        AddToHomescreenMediatorJni.get().onUiDismissed(mNativeAddToHomescreenMediator);
        onFlowCompleted();
    }

    private void onFlowCompleted() {
        destroy();
        mOnFlowCompleted.run();
    }

    void destroy() {
        if (mNativeAddToHomescreenMediator != null) {
            mNativeAddToHomescreenMediator.destroy();
            mNativeAddToHomescreenMediator = null;
        }
    }

    @NativeMethods
    interface Natives {
        JniUniquePtr<NativeAddToHomescreenMediator> initialize(
                AddToHomescreenMediator instance, WebContents webContents);

        void addToHomescreen(JniPtr<NativeAddToHomescreenMediator> self, String title);

        void onNativeDetailsShown(JniPtr<NativeAddToHomescreenMediator> self);

        void onUiDismissed(JniPtr<NativeAddToHomescreenMediator> self);
    }
}
