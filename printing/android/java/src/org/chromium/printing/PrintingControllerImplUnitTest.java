// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.printing;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import android.app.Activity;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import android.print.PageRange;
import android.print.PrintAttributes;
import android.print.PrintDocumentAdapter;
import android.print.PrintDocumentInfo;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.printing.PrintDocumentAdapterWrapper.LayoutResultCallbackWrapper;
import org.chromium.printing.PrintDocumentAdapterWrapper.PdfGenerator;
import org.chromium.printing.PrintDocumentAdapterWrapper.WriteResultCallbackWrapper;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.WindowAndroid;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;

/** Unit tests for {@link PrintingControllerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class PrintingControllerImplUnitTest {
    @Rule public TemporaryFolder mTempFolder = new TemporaryFolder();

    private static class FakePrintable implements Printable {
        @Override
        public boolean initiatePrint(int renderProcessId, int renderFrameId) {
            return true;
        }

        @Override
        public boolean print(
                int renderProcessId,
                int renderFrameId,
                int fd,
                int dpi,
                int width,
                int height,
                int @Nullable [] pages) {
            Printable.closeFd(fd);
            return true;
        }

        @Override
        public void finishPrint(int renderProcessId, int renderFrameId) {}

        @Override
        public String getTitle() {
            return "Test Title";
        }

        @Override
        public String getErrorMessage() {
            return "Test Error";
        }

        @Override
        public boolean canPrint() {
            return true;
        }

        @Override
        public @Nullable InputStream getPdfInputStream() {
            return null;
        }
    }

    @Test
    public void testStartPrintWhenActivityIsFinishing() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);

        PrintManagerDelegate failIfCalledPrintManager =
                new PrintManagerDelegate() {
                    @Override
                    public boolean print(
                            String printJobName,
                            PrintDocumentAdapter documentAdapter,
                            @Nullable PrintAttributes attributes) {
                        fail("print() must not be called for a finishing Activity.");
                        return false;
                    }
                };

        activity.finish();
        assertTrue(activity.isFinishing());

        assertFalse(
                printingController.startPrint(
                        new FakePrintable(),
                        failIfCalledPrintManager,
                        /* renderProcessId= */ -1,
                        /* renderFrameId= */ -1));

        assertFalse(printingController.isBusy());
        assertFalse(printingController.hasCurrentSessionForTesting());
        assertNull(printingController.getPrintable());

        printingController.onActivityDestroyed();
        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testReentrantStartPrintFromOnWriteFailedDuringDestroy() throws IOException {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);
        PdfGenerator[] capturedGenerator = new PdfGenerator[1];
        PrintManagerDelegate printManager =
                (printJobName, documentAdapter, attributes) -> {
                    capturedGenerator[0] =
                            ((PrintDocumentAdapterWrapper) documentAdapter)
                                    .getPdfGeneratorForTesting();
                    return true;
                };

        Printable firstPrintable =
                new FakePrintable() {
                    @Override
                    public boolean isPdf() {
                        return true;
                    }

                    @Override
                    public @Nullable InputStream getPdfInputStream() {
                        return new ByteArrayInputStream(new byte[] {1, 2, 3});
                    }
                };
        Printable secondPrintable = new FakePrintable();
        assertTrue(printingController.startPrint(firstPrintable, printManager));
        capturedGenerator[0].onStart();

        PrintAttributes attributes =
                new PrintAttributes.Builder()
                        .setMediaSize(PrintAttributes.MediaSize.ISO_A4)
                        .setResolution(new PrintAttributes.Resolution("id", "label", 300, 300))
                        .setMinMargins(PrintAttributes.Margins.NO_MARGINS)
                        .build();
        capturedGenerator[0].onLayout(
                attributes,
                attributes,
                new CancellationSignal(),
                new LayoutResultCallbackWrapper() {
                    @Override
                    public void onLayoutFinished(PrintDocumentInfo info, boolean changed) {}

                    @Override
                    public void onLayoutFailed(@Nullable CharSequence error) {}

                    @Override
                    public void onLayoutCancelled() {}
                },
                null);

        boolean[] reentrantStarted = new boolean[1];
        ParcelFileDescriptor destination =
                ParcelFileDescriptor.open(
                        mTempFolder.newFile(),
                        ParcelFileDescriptor.MODE_READ_WRITE | ParcelFileDescriptor.MODE_TRUNCATE);
        capturedGenerator[0].onWrite(
                new PageRange[] {PageRange.ALL_PAGES},
                destination,
                new CancellationSignal(),
                new WriteResultCallbackWrapper() {
                    @Override
                    public void onWriteFinished(PageRange[] pages) {}

                    @Override
                    public void onWriteFailed(@Nullable CharSequence error) {
                        reentrantStarted[0] =
                                printingController.startPrint(secondPrintable, printManager);
                    }

                    @Override
                    public void onWriteCancelled() {}
                });

        printingController.onActivityDestroyed();
        assertTrue(reentrantStarted[0]);
        assertTrue(printingController.isBusy());
        assertTrue(printingController.hasCurrentSessionForTesting());
        assertSame(secondPrintable, printingController.getPrintable());

        printingController.onActivityDestroyed();
        assertFalse(printingController.hasCurrentSessionForTesting());
        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testReentrantStartPrintFromFinishPrintDuringOnFinish() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);
        PdfGenerator[] capturedGenerator = new PdfGenerator[1];
        PrintManagerDelegate printManager =
                (printJobName, documentAdapter, attributes) -> {
                    capturedGenerator[0] =
                            ((PrintDocumentAdapterWrapper) documentAdapter)
                                    .getPdfGeneratorForTesting();
                    return true;
                };

        Printable secondPrintable = new FakePrintable();
        boolean[] reentrantStarted = new boolean[1];
        Printable firstPrintable =
                new FakePrintable() {
                    @Override
                    public void finishPrint(int renderProcessId, int renderFrameId) {
                        reentrantStarted[0] =
                                printingController.startPrint(secondPrintable, printManager);
                    }
                };

        assertTrue(printingController.startPrint(firstPrintable, printManager));
        capturedGenerator[0].onFinish();

        assertTrue(reentrantStarted[0]);
        assertTrue(printingController.isBusy());
        assertTrue(printingController.hasCurrentSessionForTesting());
        assertSame(secondPrintable, printingController.getPrintable());

        capturedGenerator[0].onFinish();
        assertFalse(printingController.hasCurrentSessionForTesting());
        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testOnFinishDetachesSession() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);
        PrintDocumentAdapterWrapper[] capturedAdapter = new PrintDocumentAdapterWrapper[1];
        PrintManagerDelegate printManager =
                (printJobName, documentAdapter, attributes) -> {
                    capturedAdapter[0] = (PrintDocumentAdapterWrapper) documentAdapter;
                    return true;
                };

        Printable printable = new FakePrintable();
        assertTrue(printingController.startPrint(printable, printManager));
        assertTrue(printingController.isBusy());
        assertTrue(printingController.hasCurrentSessionForTesting());
        assertSame(printable, printingController.getPrintable());

        capturedAdapter[0].getPdfGeneratorForTesting().onFinish();
        assertFalse(printingController.isBusy());
        assertFalse(printingController.hasCurrentSessionForTesting());
        assertNull(printingController.getPrintable());

        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testStartPrintDefaultDelegateRejectsFinishingActivity() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);

        activity.finish();
        assertTrue(activity.isFinishing());
        assertFalse(printingController.startPrint(new FakePrintable()));
        assertFalse(printingController.isBusy());
        assertNull(printingController.getPrintable());

        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testStartPrintDefaultDelegateRejectsWindowWithoutActivity() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        WindowAndroid window =
                new WindowAndroid(
                        activityController.get().getApplicationContext(),
                        /* occlusionTrackingAllowed= */ false);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);

        assertFalse(printingController.startPrint(new FakePrintable()));
        assertFalse(printingController.isBusy());
        assertNull(printingController.getPrintable());

        window.destroy();
        activityController.destroy();
    }

    @Test
    public void testStartPrintWhenBusyKeepsExistingSession() {
        ActivityController<Activity> activityController =
                Robolectric.buildActivity(Activity.class).setup();
        Activity activity = activityController.get();
        ActivityWindowAndroid window =
                new ActivityWindowAndroid(
                        activity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(activity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ true);

        PrintingControllerImpl printingController =
                (PrintingControllerImpl) PrintingControllerImpl.getInstance(window);
        PrintManagerDelegate acceptingManager = (printJobName, documentAdapter, attributes) -> true;
        PrintManagerDelegate failingManager =
                (printJobName, documentAdapter, attributes) -> {
                    fail("Second print() must not be invoked while busy.");
                    return false;
                };

        Printable first = new FakePrintable();
        assertTrue(printingController.startPrint(first, acceptingManager));
        assertFalse(printingController.startPrint(new FakePrintable(), failingManager));
        assertTrue(printingController.isBusy());
        assertSame(first, printingController.getPrintable());

        printingController.onActivityDestroyed();
        window.destroy();
        activityController.destroy();
    }
}
