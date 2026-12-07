// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.web_distiller.core;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.NativeMethods;

import org.chromium.base.ThreadUtils;
import org.chromium.base.lifetime.Destroyable;
import org.chromium.build.annotations.NullMarked;

/** Wrapper for native web_distiller::WebDistillerService. */
@JNINamespace("web_distiller::android")
@NullMarked
public class WebDistillerService implements Destroyable {

    private final DistilledPagePrefs mDistilledPagePrefs;
    private long mNativeWebDistillerServiceAndroid;

    private WebDistillerService(long nativeWebDistillerAndroidServicePtr) {
        mNativeWebDistillerServiceAndroid = nativeWebDistillerAndroidServicePtr;
        mDistilledPagePrefs =
                new DistilledPagePrefs(
                        WebDistillerServiceJni.get()
                                .getDistilledPagePrefsPtr(mNativeWebDistillerServiceAndroid));
    }

    public DistilledPagePrefs getDistilledPagePrefs() {
        return mDistilledPagePrefs;
    }

    @Override
    public void destroy() {
        ThreadUtils.assertOnUiThread();
        mDistilledPagePrefs.destroy();
        if (mNativeWebDistillerServiceAndroid == 0) return;
        long ptr = mNativeWebDistillerServiceAndroid;
        mNativeWebDistillerServiceAndroid = 0;
        WebDistillerServiceJni.get().destroy(ptr);
    }

    @CalledByNative
    static WebDistillerService create(long nativeWebDistillerServiceAndroid) {
        ThreadUtils.assertOnUiThread();
        return new WebDistillerService(nativeWebDistillerServiceAndroid);
    }

    @NativeMethods
    interface Natives {
        long getDistilledPagePrefsPtr(long nativeWebDistillerServiceAndroid);

        void destroy(long nativeWebDistillerServiceAndroid);
    }
}
