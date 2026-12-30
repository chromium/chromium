// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.selection;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.annotation.SuppressLint;
import android.app.RemoteAction;
import android.content.Context;
import android.graphics.drawable.Drawable;
import android.os.Build;
import android.os.Handler;
import android.os.LocaleList;
import android.view.textclassifier.TextClassification;
import android.view.textclassifier.TextClassificationManager;
import android.view.textclassifier.TextClassifier;
import android.view.textclassifier.TextSelection;

import androidx.annotation.IntDef;

import org.chromium.base.Log;
import org.chromium.base.task.AsyncTask;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.WindowEventObserver;
import org.chromium.content.browser.WindowEventObserverManager;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.selection.SelectionClient;
import org.chromium.ui.base.WindowAndroid;

import java.lang.annotation.Retention;
import java.lang.annotation.RetentionPolicy;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Executor;

/** Controls Smart Text selection. Talks to the Android TextClassificationManager API. */
@NullMarked
public class SmartSelectionProvider {
    private static final String TAG = "SmartSelProvider";

    @IntDef({RequestType.CLASSIFY, RequestType.SUGGEST_AND_CLASSIFY})
    @Retention(RetentionPolicy.SOURCE)
    private @interface RequestType {
        int CLASSIFY = 0;
        int SUGGEST_AND_CLASSIFY = 1;
    }

    private final SelectionClient.ResultCallback mResultCallback;
    private @Nullable WebContents mWebContents;
    private @Nullable WindowAndroid mWindowAndroid;
    private @Nullable ClassificationTask mClassificationTask;
    // The task that timed out, until its result is delivered as a late result.
    private @Nullable ClassificationTask mTimedOutTask;
    private @Nullable TextClassifier mTextClassifier;

    private final Handler mHandler;
    private final Runnable mFailureResponseRunnable;
    private final @Nullable SmartSelectionEventProcessor mSelectionEventProcessor;

    private Executor mExecutor = AsyncTask.SERIAL_EXECUTOR;

    private final Runnable mClassificationTimeoutRunnable =
            new Runnable() {
                @Override
                public void run() {
                    stopWaitingForClassificationResult(/* timedOut= */ true);
                    mResultCallback.onClassified(new SelectionClient.Result());
                }
            };

    public SmartSelectionProvider(
            SelectionClient.ResultCallback callback,
            WebContents webContents,
            @Nullable SmartSelectionEventProcessor selectionEventProcessor) {
        mResultCallback = callback;
        mWebContents = webContents;
        mWindowAndroid = webContents.getTopLevelNativeWindow();
        WindowEventObserverManager manager = WindowEventObserverManager.maybeFrom(webContents);
        if (manager != null) {
            manager.addObserver(
                    new WindowEventObserver() {
                        @Override
                        public void onWindowAndroidChanged(
                                @Nullable WindowAndroid newWindowAndroid) {
                            mWindowAndroid = newWindowAndroid;
                        }
                    });
        }

        mHandler = new Handler();
        mFailureResponseRunnable =
                new Runnable() {
                    @Override
                    public void run() {
                        mResultCallback.onClassified(new SelectionClient.Result());
                    }
                };
        mSelectionEventProcessor = selectionEventProcessor;
    }

    /**
     * Sets the executor to be used for running the classification tasks.
     *
     * @param executor The executor to use.
     */
    public void setExecutorForTesting(Executor executor) {
        mExecutor = executor;
    }

    public void sendSuggestAndClassifyRequest(CharSequence text, int start, int end) {
        sendSmartSelectionRequest(RequestType.SUGGEST_AND_CLASSIFY, text, start, end);
    }

    public void sendClassifyRequest(CharSequence text, int start, int end) {
        sendSmartSelectionRequest(RequestType.CLASSIFY, text, start, end);
    }

    public void cancelAllRequests() {
        stopWaitingForClassificationResult(/* timedOut= */ false);
        mHandler.removeCallbacks(mClassificationTimeoutRunnable);
    }

    public void destroy() {
        cancelAllRequests();
        mWebContents = null;
    }

    /**
     * Stop waiting for the classification task result. We cancel the task with
     * mayInterruptIfRunning=false to allow the background OS classification to complete and cache
     * its result on the platform side.
     *
     * @param timedOut Whether the task is cancelled because it timed out. If true, the task is kept
     *     in {@link #mTimedOutTask} and its result is delivered as a late result when it arrives.
     *     If false, the result is discarded when it arrives, and so is the result of a task that
     *     timed out earlier.
     */
    private void stopWaitingForClassificationResult(boolean timedOut) {
        mTimedOutTask = timedOut ? mClassificationTask : null;
        if (mClassificationTask != null) {
            mClassificationTask.cancel(/* mayInterruptIfRunning= */ false);
            mClassificationTask = null;
        }
    }

    public void setTextClassifier(@Nullable TextClassifier textClassifier) {
        assumeNonNull(mWindowAndroid);
        mTextClassifier = textClassifier;

        Context context = mWindowAndroid.getContext().get();
        if (context == null) {
            return;
        }
        ((TextClassificationManager) context.getSystemService(Context.TEXT_CLASSIFICATION_SERVICE))
                .setTextClassifier(textClassifier);
    }

    // TODO(wnwen): Remove this suppression once the constant is added to lint.
    @SuppressLint("WrongConstant")
    public @Nullable TextClassifier getTextClassifier() {
        if (mTextClassifier != null) return mTextClassifier;

        if (mWindowAndroid == null) {
            return null;
        }
        Context context = mWindowAndroid.getContext().get();
        if (context == null) return null;

        return ((TextClassificationManager)
                        context.getSystemService(Context.TEXT_CLASSIFICATION_SERVICE))
                .getTextClassifier();
    }

    public @Nullable TextClassifier getCustomTextClassifier() {
        return mTextClassifier;
    }

    private @Nullable TextClassifier getTextClassificationSession() {
        if (mWindowAndroid == null) {
            return null;
        }
        Context context = mWindowAndroid.getContext().get();
        if (context == null) {
            return null;
        }
        if (mSelectionEventProcessor == null) {
            return getTextClassifier();
        }
        TextClassifier textClassifierSession = mSelectionEventProcessor.getTextClassifierSession();
        if (textClassifierSession == null || textClassifierSession.isDestroyed()) {
            return getTextClassifier();
        }
        return textClassifierSession;
    }

    private boolean shouldForwardTextSelectionToSystemUi() {
        WebContents webContents = mWebContents;
        if (webContents == null || webContents.isDestroyed()) {
            mWebContents = null;
            return false;
        }
        return SelectionPopupControllerImpl.shouldForwardTextSelectionToSystemUi(
                SelectionPopupControllerImpl.fromWebContentsNoCreate(webContents), mTextClassifier);
    }

    private void sendSmartSelectionRequest(
            @RequestType int requestType, CharSequence text, int start, int end) {
        // A new request supersedes the previous one even if no classifier is available.
        cancelAllRequests();

        boolean skipTextClassification = shouldForwardTextSelectionToSystemUi();
        if (skipTextClassification && requestType == RequestType.CLASSIFY) {
            SelectionClient.Result result = new SelectionClient.Result();
            result.text = text.toString();
            result.start = start;
            result.end = end;
            mResultCallback.onClassified(result);
            return;
        }

        TextClassifier classifier = getTextClassificationSession();
        if (classifier == null || classifier == TextClassifier.NO_OP) {
            mHandler.post(mFailureResponseRunnable);
            return;
        }
        assumeNonNull(mWindowAndroid);

        // We checked mWindowAndroid.getContext().get() is not null in getTextClassifier(), so pass
        // the value directly here.
        mClassificationTask =
                new ClassificationTask(
                        classifier,
                        requestType,
                        text,
                        start,
                        end,
                        mWindowAndroid.getContext().get(),
                        skipTextClassification);
        mClassificationTask.executeOnExecutor(mExecutor);
        if (ContentFeatureList.sTextClassifierTimeout.isEnabled()) {
            int timeoutMs = ContentFeatureList.sTextClassifierTimeoutMs.getValue();
            mHandler.postDelayed(mClassificationTimeoutRunnable, timeoutMs);
        }
    }

    private class ClassificationTask extends AsyncTask<SelectionClient.Result> {
        private final TextClassifier mTextClassifier;
        private final @RequestType int mRequestType;
        private final CharSequence mText;
        private final int mOriginalStart;
        private final int mOriginalEnd;
        private final @Nullable Context mContext;
        private final boolean mSkipTextClassification;

        ClassificationTask(
                TextClassifier classifier,
                @RequestType int requestType,
                CharSequence text,
                int start,
                int end,
                @Nullable Context context,
                boolean skipTextClassification) {
            mTextClassifier = classifier;
            mRequestType = requestType;
            mText = text;
            mOriginalStart = start;
            mOriginalEnd = end;
            mContext = context;
            mSkipTextClassification = skipTextClassification;
        }

        @Override
        protected SelectionClient.Result doInBackground() {
            int start = mOriginalStart;
            int end = mOriginalEnd;

            TextSelection textSelection = null;
            TextClassification textClassification = null;

            try {
                if (mRequestType == RequestType.SUGGEST_AND_CLASSIFY) {
                    textSelection = suggestSelection(start, end);
                    start = Math.max(0, textSelection.getSelectionStartIndex());
                    end = Math.min(mText.length(), textSelection.getSelectionEndIndex());
                }

                if (mSkipTextClassification) {
                    return makeResult(start, end, null, textSelection);
                }

                if (textSelection != null && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                    textClassification = textSelection.getTextClassification();
                }

                if (textClassification == null) {
                    textClassification =
                            mTextClassifier.classifyText(
                                    mText, start, end, LocaleList.getAdjustedDefault());
                }
                return makeResult(start, end, textClassification, textSelection);
            } catch (IllegalStateException ex) {
                // An IllegalStateException will be thrown if the text classifier session is
                // destroyed. This could happen if the selection is ended before text classifier
                // finishes processing the text.
                Log.e(TAG, "Failed to use text classifier for smart selection", ex);
                return new SelectionClient.Result();
            }
        }

        private TextSelection suggestSelection(int start, int end) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                return mTextClassifier.suggestSelection(
                        new TextSelection.Request.Builder(mText, start, end)
                                .setDefaultLocales(LocaleList.getAdjustedDefault())
                                .setIncludeTextClassification(!mSkipTextClassification)
                                .build());
            }
            return mTextClassifier.suggestSelection(
                    mText, start, end, LocaleList.getAdjustedDefault());
        }

        private SelectionClient.Result makeResult(
                int start, int end, @Nullable TextClassification tc, @Nullable TextSelection ts) {
            SelectionClient.Result result = new SelectionClient.Result();

            result.text = mText.toString();
            result.start = start;
            result.end = end;
            result.startAdjust = start - mOriginalStart;
            result.endAdjust = end - mOriginalEnd;
            result.textSelection = ts;
            result.textClassification = tc;
            result.additionalIcons = loadIconDrawables(mContext, result.textClassification);

            return result;
        }

        // Because Icon#loadDrawable() should not be called on UI thread, we pre-load the icons on
        // background thread right after we get the text classification result in
        // SmartSelectionProvider. TextClassification#getActions() is only available on P and above,
        // so
        private @Nullable List<Drawable> loadIconDrawables(
                @Nullable Context context, @Nullable TextClassification tc) {
            if (context == null || tc == null) return null;

            ArrayList<Drawable> res = new ArrayList<>();
            for (RemoteAction action : tc.getActions()) {
                res.add(action.getIcon().loadDrawable(context));
            }
            return res;
        }

        @Override
        protected void onPostExecute(SelectionClient.Result result) {
            mHandler.removeCallbacks(mClassificationTimeoutRunnable);
            mResultCallback.onClassified(result);
        }

        @Override
        protected void onCancelled(SelectionClient.@Nullable Result result) {
            if (mTimedOutTask != this) return;
            mTimedOutTask = null;
            if (result != null) {
                mResultCallback.onClassifiedLate(result);
            }
        }
    }
}
