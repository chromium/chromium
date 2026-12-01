// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.printing;

import android.app.Activity;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.base.ThreadUtils;
import org.chromium.build.annotations.NullMarked;
import org.chromium.ui.base.WindowAndroid;

/**
 * Entry points that native PrintingContextAndroid calls into to drive the framework print dialog
 * through a {@link PrintingController}.
 */
@JNINamespace("printing")
@NullMarked
public class PrintingContext {
    private PrintingContext() {}

    @CalledByNative
    public static void pdfWritingDone(int pageCount, WindowAndroid window) {
        ThreadUtils.assertOnUiThread();

        PrintingControllerImpl.getInstance(window).pdfWritingDone(pageCount);
    }

    @CalledByNative
    private static boolean startPrint(
            WindowAndroid window, Printable printable, int renderProcessId, int renderFrameId) {
        ThreadUtils.assertOnUiThread();
        Activity activity = window.getActivity().get();
        if (activity == null || activity.isFinishing() || activity.isDestroyed()) return false;

        PrintingController controller = PrintingControllerImpl.getInstance(window);
        if (controller.isBusy()) return false;
        controller.setPendingPrint(
                printable, new PrintManagerDelegateImpl(activity), renderProcessId, renderFrameId);
        controller.startPendingPrint();
        return controller.isBusy();
    }
}
