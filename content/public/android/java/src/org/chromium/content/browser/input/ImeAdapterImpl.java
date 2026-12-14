// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.input;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Color;
import android.graphics.Point;
import android.graphics.Rect;
import android.graphics.RectF;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.ResultReceiver;
import android.os.SystemClock;
import android.text.SpannableString;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.style.BackgroundColorSpan;
import android.text.style.CharacterStyle;
import android.text.style.ForegroundColorSpan;
import android.text.style.SuggestionSpan;
import android.text.style.UnderlineSpan;
import android.util.LongSparseArray;
import android.util.SparseArray;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.CorrectionInfo;
import android.view.inputmethod.DeleteGesture;
import android.view.inputmethod.DeleteRangeGesture;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.ExtractedText;
import android.view.inputmethod.HandwritingGesture;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.view.inputmethod.InsertGesture;
import android.view.inputmethod.JoinOrSplitGesture;
import android.view.inputmethod.RemoveSpaceGesture;
import android.view.inputmethod.SelectGesture;
import android.view.inputmethod.SelectRangeGesture;

import androidx.annotation.VisibleForTesting;
import androidx.core.view.inputmethod.EditorInfoCompat;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.base.TraceEvent;
import org.chromium.base.UserData;
import org.chromium.blink.mojom.EventType;
import org.chromium.blink.mojom.FocusType;
import org.chromium.blink.mojom.HandwritingGestureResult;
import org.chromium.blink.mojom.InputCursorAnchorInfo;
import org.chromium.blink.mojom.StylusWritingGestureData;
import org.chromium.blink_public.web.WebInputEventModifier;
import org.chromium.blink_public.web.WebTextInputFlags;
import org.chromium.blink_public.web.WebTextInputMode;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.content.browser.GestureListenerManagerImpl;
import org.chromium.content.browser.RenderCoordinatesImpl;
import org.chromium.content.browser.WindowEventObserver;
import org.chromium.content.browser.WindowEventObserverManager;
import org.chromium.content.browser.picker.InputDialogContainer;
import org.chromium.content.browser.webcontents.WebContentsImpl;
import org.chromium.content.common.ContentInternalFeatures;
import org.chromium.content_public.browser.ContentFeatureList;
import org.chromium.content_public.browser.ContentFeatureMap;
import org.chromium.content_public.browser.GlobalRenderFrameHostId;
import org.chromium.content_public.browser.ImeAdapter;
import org.chromium.content_public.browser.ImeEventObserver;
import org.chromium.content_public.browser.InputMethodManagerWrapper;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.StylusWritingImeCallback;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContents.UserDataFactory;
import org.chromium.content_public.common.ContentFeatures;
import org.chromium.mojo.system.MessagePipeHandle;
import org.chromium.mojo.system.MojoException;
import org.chromium.mojo.system.impl.CoreImpl;
import org.chromium.ui.base.EventForwarder;
import org.chromium.ui.base.EventForwarder.TouchSequenceObserver;
import org.chromium.ui.base.ViewAndroidDelegate;
import org.chromium.ui.base.ViewUtils;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.base.ime.TextInputAction;
import org.chromium.ui.base.ime.TextInputType;
import org.chromium.ui.mojom.ImeTextSpanType;
import org.chromium.ui.mojom.VirtualKeyboardPolicy;
import org.chromium.ui.mojom.VirtualKeyboardVisibilityRequest;

import java.lang.ref.WeakReference;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Set;

/**
 * Implementation of the interface {@link ImeAdapter} providing an interface in both ways native <->
 * java:
 *
 * <p>1. InputConnectionAdapter notifies native code of text composition state and dispatch key
 * events from java -> WebKit. 2. Native ImeAdapter notifies java side to clear composition text.
 *
 * <p>The basic flow is: 1. When InputConnectionAdapter gets called with composition or result text:
 * If we receive a composition text or a result text, then we just need to dispatch a synthetic key
 * event with special keycode 229, and then dispatch the composition or result text. 2. Intercept
 * dispatchKeyEvent() method for key events not handled by IME, we need to dispatch them to webkit
 * and check webkit's reply. Then inject a new key event for further processing if webkit didn't
 * handle it.
 *
 * <p>Note that the native peer object does not take any strong reference onto the instance of this
 * java object, hence it is up to the client of this class (e.g. the ViewEmbedder implementor) to
 * hold a strong reference to it for the required lifetime of the object.
 */
@JNINamespace("content")
@NullMarked
public class ImeAdapterImpl
        implements ImeAdapter,
                WindowEventObserver,
                ViewAndroidDelegate.ContainerViewObserver,
                UserData,
                InputMethodManagerWrapper.Delegate,
                AutocorrectManager.Delegate,
                TouchSequenceObserver {
    private static final String TAG = "Ime";
    private static final boolean DEBUG_LOGS = false;

    private static final float SUGGESTION_HIGHLIGHT_BACKGROUND_TRANSPARENCY = 0.4f;

    public static final int COMPOSITION_KEY_CODE = ImeAdapter.COMPOSITION_KEY_CODE;

    // Color used by AOSP Android for a SuggestionSpan with FLAG_EASY_CORRECT set
    private static final int DEFAULT_SUGGESTION_SPAN_COLOR = 0x88C8C8C8;

    // A map of native helper objects to their Java counterparts allows unlimited scaling in number
    // of tabs. The UserDataHost owns the ImeAdapterImpl objects. This is used since
    // UserData#destroy() is not always called when the WebContents are destroyed, leading to memory
    // leaks.
    private static final LongSparseArray<WeakReference<ImeAdapterImpl>> sNativeHelperMap =
            new LongSparseArray<>();

    private long mNativeImeAdapterAndroid;
    private InputMethodManagerWrapper mInputMethodManagerWrapper;
    private @Nullable ChromiumBaseInputConnection mInputConnection;
    private ChromiumBaseInputConnection.@Nullable Factory mInputConnectionFactory;
    private @Nullable WeakReference<View> mInputConnectionView;
    private @Nullable ViewAndroidDelegate mLastViewDelegate;

    // NOTE: This object will not be released by Android framework until the matching
    // ResultReceiver in the InputMethodService (IME app) gets gc'ed.
    private @Nullable ShowKeyboardResultReceiver mShowKeyboardResultReceiver;

    private final WebContentsImpl mWebContents;

    // This holds the information necessary for constructing CursorAnchorInfo, and notifies to
    // InputMethodManager on appropriate timing, depending on how IME requested the information
    // via InputConnection. The update request is per InputConnection, hence for each time it is
    // re-created, the monitoring status will be reset.
    private final CursorAnchorInfoController mCursorAnchorInfoController;

    private final List<ImeEventObserver> mEventObservers = new ArrayList<>();

    private int mTextInputType = TextInputType.NONE;
    private int mTextInputFlags;
    private int mTextInputMode = WebTextInputMode.DEFAULT;
    private int mTextInputAction = TextInputAction.DEFAULT;
    private int mTextInputNodeId;
    private boolean mNodeEditable;
    private boolean mNodePassword;

    // Viewport rect before the OSK was brought up.
    // Used to tell whether the current viewport rect changed because of the OSK.
    private final Rect mFocusPreOSKViewportRect = new Rect();

    // Reusable scratch rect for querying the current visible display frame.
    private final Rect mCurrentDisplayFrameRect = new Rect();

    // Keep the current configuration to detect the change when onConfigurationChanged() is called.
    private Configuration mCurrentConfig;

    private int mLastSelectionStart;
    private int mLastSelectionEnd;

    private String mLastText = "";

    private int mLastCompositionStart;
    private int mLastCompositionEnd;
    private boolean mRestartInputOnNextStateUpdate;
    // True if a restartInput() was skipped while the keyboard was hidden, so the IME still has the
    // EditorInfo of a previously focused field.
    private boolean mPendingRestartInput;
    // Do not access directly, use getStylusWritingImeCallback() instead.
    private @Nullable StylusWritingImeCallback mStylusWritingImeCallback;
    private final SparseArray<OngoingGesture> mOngoingGestures = new SparseArray<>();

    // True if ImeAdapter is connected to render process.
    private boolean mIsConnected;

    private boolean mAllowFullscreenIme;

    private boolean mKeyboardSuppressed;

    // Whether to force show keyboard during stylus handwriting. We do not show it when writing
    // system is active and stylus is used to edit input text. This is used to show the soft
    // keyboard from Direct writing toolbar.
    private boolean mForceShowKeyboardDuringStylusWriting;

    private boolean mPendingShowKeyboardOnTouchUp;

    private final ImeKeyEventReplayer mImeKeyEventReplayer =
            new ImeKeyEventReplayer(this::sendReplayedKeyEvent);

    private String[] mSupportedMimeTypes = {};

    private @Nullable AutocorrectManager mAutocorrectManager;

    private @Nullable ImeRenderWidgetHostImpl mBoundImeRenderWidgetHost;

    /**
     * {@link ResultReceiver} passed in InputMethodManager#showSoftInput}. We need this to scroll to
     * the editable node at the right timing, which is after input method window shows up.
     */
    private static class ShowKeyboardResultReceiver extends ResultReceiver {
        // Unfortunately, the memory life cycle of ResultReceiver object, once passed in
        // showSoftInput(), is in the control of Android's input method framework and IME app,
        // so we use a weakref to avoid tying ImeAdapter's lifetime to that of ResultReceiver
        // object.
        private final WeakReference<ImeAdapterImpl> mImeAdapter;

        public ShowKeyboardResultReceiver(ImeAdapterImpl imeAdapter, Handler handler) {
            super(handler);
            mImeAdapter = new WeakReference<>(imeAdapter);
        }

        @Override
        public void onReceiveResult(int resultCode, Bundle resultData) {
            ImeAdapterImpl imeAdapter = mImeAdapter.get();
            if (imeAdapter == null) return;
            imeAdapter.onShowKeyboardReceiveResult(resultCode);
        }
    }

    private static final class UserDataFactoryLazyHolder {
        private static final UserDataFactory<ImeAdapterImpl> INSTANCE = ImeAdapterImpl::new;
    }

    private static final class ImeRenderWidgetHostImpl
            implements org.chromium.blink.mojom.ImeRenderWidgetHost {
        private final WeakReference<ImeAdapterImpl> mImeAdapter;
        private final MessagePipeHandle mHandle;

        ImeRenderWidgetHostImpl(ImeAdapterImpl imeAdapter, MessagePipeHandle handle) {
            mImeAdapter = new WeakReference<>(imeAdapter);
            mHandle = handle;
            org.chromium.blink.mojom.ImeRenderWidgetHost.MANAGER.bind(this, mHandle);
        }

        @Override
        public void updateCursorAnchorInfo(InputCursorAnchorInfo cursorAnchorInfo) {
            ImeAdapterImpl imeAdapter = mImeAdapter.get();
            if (imeAdapter != null) {
                imeAdapter.updateCursorAnchorInfo(cursorAnchorInfo);
            }
        }

        @Override
        public void onConnectionError(MojoException e) {}

        @Override
        public void close() {
            mHandle.close();
        }
    }

    /**
     * Get {@link ImeAdapter} object used for the give WebContents. {@link #create()} should precede
     * any calls to this. Returns null if the web contents are not initialized or if UserDataHost
     * can't be found.
     *
     * @param webContents {@link WebContents} object.
     * @return {@link ImeAdapter} object.
     */
    public static @Nullable ImeAdapterImpl fromWebContents(WebContents webContents) {
        return webContents.getOrSetUserData(
                ImeAdapterImpl.class, UserDataFactoryLazyHolder.INSTANCE);
    }

    @CalledByNative
    private static @Nullable ImeAdapterImpl get(long nativeObj) {
        WeakReference<ImeAdapterImpl> imeAdapterRef = sNativeHelperMap.get(nativeObj);
        return imeAdapterRef != null ? imeAdapterRef.get() : null;
    }

    /** Returns an instance of the default {@link InputMethodManagerWrapper} */
    public static InputMethodManagerWrapper createDefaultInputMethodManagerWrapper(
            Context context,
            @Nullable WindowAndroid windowAndroid,
            InputMethodManagerWrapper.@Nullable Delegate delegate) {
        return new InputMethodManagerWrapperImpl(context, windowAndroid, delegate);
    }

    /**
     * Create {@link ImeAdapterImpl} instance.
     *
     * @param webContents WebContents instance.
     */
    @VisibleForTesting
    ImeAdapterImpl(WebContents webContents) {
        mWebContents = (WebContentsImpl) webContents;

        // Use application context here to avoid leaking the activity context.
        InputMethodManagerWrapper wrapper =
                createDefaultInputMethodManagerWrapper(
                        ContextUtils.getApplicationContext(),
                        mWebContents.getTopLevelNativeWindow(),
                        this);

        // Deep copy newConfig so that we can notice the difference.
        mCurrentConfig = new Configuration(getContainerView().getResources().getConfiguration());

        mCursorAnchorInfoController =
                CursorAnchorInfoController.create(
                        wrapper,
                        new CursorAnchorInfoController.ComposingTextDelegate() {
                            @Override
                            public @Nullable CharSequence getText() {
                                return mLastText;
                            }

                            @Override
                            public int getSelectionStart() {
                                return mLastSelectionStart;
                            }

                            @Override
                            public int getSelectionEnd() {
                                return mLastSelectionEnd;
                            }

                            @Override
                            public int getComposingTextStart() {
                                return mLastCompositionStart;
                            }

                            @Override
                            public int getComposingTextEnd() {
                                return mLastCompositionEnd;
                            }
                        });
        mInputMethodManagerWrapper = wrapper;
        mNativeImeAdapterAndroid = ImeAdapterImplJni.get().create(mWebContents);
        sNativeHelperMap.put(mNativeImeAdapterAndroid, new WeakReference<>(this));
        ImeAdapterImplJni.get().initialize(mNativeImeAdapterAndroid);
        WindowEventObserverManager.from(mWebContents).addObserver(this);
        ensureViewAndroidDelegate();
        if (ContentFeatureMap.isEnabled(ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE)
                || ContentFeatureMap.isEnabled(
                        ContentFeatures.ANDROID_PK_AUTOCORRECT_UNDERLINE_V2)) {
            mAutocorrectManager = new AutocorrectManager(this);
        }
    }

    @Override
    public @Nullable InputConnection getActiveInputConnection() {
        return mInputConnection;
    }

    @Override
    public @Nullable InputConnection onCreateInputConnection(EditorInfo outAttrs) {
        boolean allowKeyboardLearning = mWebContents != null && !mWebContents.isIncognito();
        InputConnection inputConnection = onCreateInputConnection(outAttrs, allowKeyboardLearning);

        if (mWebContents.getStylusWritingHandler() != null) {
            mWebContents.getStylusWritingHandler().updateEditorInfo(outAttrs);
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
            List<Class<? extends HandwritingGesture>> supportedGestures =
                    Arrays.asList(
                            SelectGesture.class,
                            InsertGesture.class,
                            DeleteGesture.class,
                            RemoveSpaceGesture.class,
                            JoinOrSplitGesture.class,
                            SelectRangeGesture.class,
                            DeleteRangeGesture.class);
            outAttrs.setSupportedHandwritingGestures(supportedGestures);
            outAttrs.setSupportedHandwritingGesturePreviews(
                    Set.of(
                            SelectGesture.class,
                            DeleteGesture.class,
                            SelectRangeGesture.class,
                            DeleteRangeGesture.class));
        }
        // Update whether stylus handwriting should be enabled in editor info.
        // This prevents the stylus handwriting toolbar from appearing and ensures the
        // keyboard appears normally on views that do not support stylus handwriting.
        // The null check for StylusWritingHandler indicates whether the feature is
        // enabled and supported for this device.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.VANILLA_ICE_CREAM
                && mWebContents.getStylusWritingHandler() != null) {
            outAttrs.setStylusHandwritingEnabled(true);
        }
        return inputConnection;
    }

    // Offset the gesture rectangles to convert from screen coordinates to window coordinates.
    private void adjustForWindowPosition(StylusWritingGestureData gestureData) {
        int[] screenLocation = new int[2];
        getContainerView().getLocationOnScreen(screenLocation);
        gestureData.startRect.x -= screenLocation[0];
        gestureData.startRect.y -= screenLocation[1];
        if (gestureData.endRect != null) {
            gestureData.endRect.x -= screenLocation[0];
            gestureData.endRect.y -= screenLocation[1];
        }
    }

    /**
     * Sends preview gesture data to blink for handling
     *
     * @param gestureData Instance of StylusWritingGestureData that contains the data of the gesture
     *     like coordinates
     */
    public void previewGesture(StylusWritingGestureData gestureData) {
        adjustForWindowPosition(gestureData);
        getStylusWritingImeCallback().handleStylusWritingGestureAction(-1, gestureData);
    }

    /** Signals to Blink to cancel and clear any active handwriting preview spans. */
    public void cancelPreviewGesture() {
        if (mNativeImeAdapterAndroid == 0) {
            Log.e(TAG, "cancelPreviewGesture called after native adapter was destroyed.");
            return;
        }
        ImeAdapterImplJni.get().cancelPreviewGesture(mNativeImeAdapterAndroid);
    }

    void handleGesture(OngoingGesture request) {
        mOngoingGestures.put(request.getId(), request);
        StylusWritingGestureData gestureData = request.getGestureData();
        adjustForWindowPosition(gestureData);
        getStylusWritingImeCallback()
                .handleStylusWritingGestureAction(request.getId(), gestureData);
    }

    @CalledByNative
    private void onStylusWritingGestureActionCompleted(
            int id, @HandwritingGestureResult.EnumType int result) {
        OngoingGesture gesture = mOngoingGestures.get(id);
        if (gesture != null) {
            gesture.onGestureHandled(result);
            mOngoingGestures.remove(id);
        } else {
            assert id == -1;
        }
    }

    @Override
    public boolean onCheckIsTextEditor() {
        return isTextInputType(mTextInputType);
    }

    @Override
    public void onKeyPreIme(int keyCode, KeyEvent event) {
        mImeKeyEventReplayer.maybeCaptureKeyEventOnKeyPreIme(keyCode, event);
    }

    /** Whether the focused node is editable or not. */
    @Override
    public boolean focusedNodeEditable() {
        return mTextInputType != TextInputType.NONE;
    }

    private boolean isHardwareKeyboardAttached() {
        return mCurrentConfig.keyboard != Configuration.KEYBOARD_NOKEYS;
    }

    @Override
    public void addEventObserver(ImeEventObserver eventObserver) {
        mEventObservers.add(eventObserver);
    }

    @Override
    public void removeEventObserver(ImeEventObserver imeEventObserver) {
        mEventObservers.remove(imeEventObserver);
    }

    private void createInputConnectionFactory() {
        if (mInputConnectionFactory != null) return;
        mInputConnectionFactory = new ThreadedInputConnectionFactory(mInputMethodManagerWrapper);
    }

    // Tells if the ImeAdapter in valid state (i.e. not in destroyed state), and is
    // connected to render process. The former check guards against the call via
    // ThreadedInputConnection from Android framework after ImeAdapter.destroy() is called.
    @VisibleForTesting
    public boolean isValid() {
        return mNativeImeAdapterAndroid != 0 && mIsConnected;
    }

    // Whether the focused node allows the soft keyboard to be displayed. A content editable
    // region is editable but may disallow the soft keyboard from being displayed. Composition
    // should still be allowed with a physical keyboard so mInputConnection will be non-null.
    private boolean focusedNodeAllowsSoftKeyboard() {
        return mTextInputType != TextInputType.NONE && mTextInputMode != WebTextInputMode.NONE;
    }

    private void ensureViewAndroidDelegate() {
        if (mNativeImeAdapterAndroid == 0) return;
        ViewAndroidDelegate viewDelegate = mWebContents.getViewAndroidDelegate();
        if (mLastViewDelegate == viewDelegate) return;
        if (mLastViewDelegate != null) {
            mLastViewDelegate.removeObserver(this);
        }
        mLastViewDelegate = viewDelegate;
        if (viewDelegate != null) {
            viewDelegate.addObserver(this);
        }
        resetInputConnectionIfContainerViewChanged(
                viewDelegate != null ? viewDelegate.getContainerView() : null);
    }

    private View getContainerView() {
        ensureViewAndroidDelegate();
        var viewDelegate = assumeNonNull(mWebContents.getViewAndroidDelegate());
        if (viewDelegate == null) {
            // This may be null on destruction.
            return assumeNonNull(null);
        }
        return assumeNonNull(viewDelegate.getContainerView());
    }

    /**
     * @see View#onCreateInputConnection(EditorInfo)
     * @param allowKeyboardLearning Whether to allow keyboard (IME) app to do personalized learning.
     */
    public @Nullable ChromiumBaseInputConnection onCreateInputConnection(
            EditorInfo outAttrs, boolean allowKeyboardLearning) {
        outAttrs.imeOptions = 0;

        // InputMethodService evaluates fullscreen mode even when the new input connection is
        // null. This makes sure IME doesn't enter fullscreen mode or open custom UI.
        if (!mAllowFullscreenIme) {
            outAttrs.imeOptions |=
                    EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI;
        }

        if (ContentFeatureMap.isEnabled(ContentFeatureList.ANDROID_MEDIA_INSERTION)) {
            mSupportedMimeTypes =
                    ImeAdapterImplJni.get().getSupportedMimeTypes(mNativeImeAdapterAndroid);
            outAttrs.contentMimeTypes = mSupportedMimeTypes;
        }

        if (!allowKeyboardLearning) {
            outAttrs.imeOptions |= EditorInfoCompat.IME_FLAG_NO_PERSONALIZED_LEARNING;
        }

        // Without this line, some third-party IMEs will try to compose text even when
        // not on an editable node. Even when we return null here, key events can still go
        // through ImeAdapter#dispatchKeyEvent().
        if (!focusedNodeEditable()) {
            setInputConnection(null);
            if (DEBUG_LOGS) Log.i(TAG, "onCreateInputConnection returns null.");
            return null;
        }
        if (mInputConnectionFactory == null) return null;
        View containerView = getContainerView();
        mInputConnectionView = new WeakReference<>(containerView);
        if (DEBUG_LOGS) Log.i(TAG, "Last text: " + mLastText);
        setInputConnection(
                mInputConnectionFactory.initializeAndGet(
                        containerView,
                        this,
                        mTextInputType,
                        mTextInputFlags,
                        mTextInputMode,
                        mTextInputAction,
                        mLastSelectionStart,
                        mLastSelectionEnd,
                        mLastText,
                        outAttrs));
        if (DEBUG_LOGS) Log.i(TAG, "onCreateInputConnection: " + mInputConnection);

        if (mCursorAnchorInfoController != null) {
            mCursorAnchorInfoController.onRequestCursorUpdates(
                    false /* not an immediate request */,
                    false /* disable monitoring */,
                    containerView);
        }
        if (isValid()) {
            ImeAdapterImplJni.get()
                    .requestCursorUpdate(
                            mNativeImeAdapterAndroid,
                            false /* not an immediate request */,
                            false /* disable monitoring */);
        }

        if (mInputConnection != null) mInputMethodManagerWrapper.onInputConnectionCreated();
        return mInputConnection;
    }

    private void setInputConnection(@Nullable ChromiumBaseInputConnection inputConnection) {
        if (mInputConnection == inputConnection) return;
        // The previous input connection might be waiting for state update.
        if (mInputConnection != null) mInputConnection.unblockOnUiThread();
        mInputConnection = inputConnection;
    }

    @Override
    public boolean hasInputConnection() {
        return mInputConnection != null;
    }

    @Override
    public void setInputMethodManagerWrapper(InputMethodManagerWrapper immw) {
        mInputMethodManagerWrapper = immw;
        if (mCursorAnchorInfoController != null) {
            mCursorAnchorInfoController.setInputMethodManagerWrapper(immw);
        }
    }

    @Override
    public InputMethodManagerWrapper getInputMethodManagerWrapper() {
        return mInputMethodManagerWrapper;
    }

    @Override
    public void setAllowFullscreenIme(boolean allow) {
        mAllowFullscreenIme = allow;
    }

    @Override
    public void setKeyboardSuppressed(boolean suppressed) {
        mKeyboardSuppressed = suppressed;
        if (mKeyboardSuppressed) {
            hideKeyboard();
        }
    }

    @VisibleForTesting
    void setInputConnectionFactory(ChromiumBaseInputConnection.Factory factory) {
        mInputConnectionFactory = factory;
    }

    void setAutocorrectManagerForTesting(AutocorrectManager autocorrectManager) {
        mAutocorrectManager = autocorrectManager;
    }

    @Nullable AutocorrectManager getAutocorrectManagerForTesting() {
        return mAutocorrectManager;
    }

    @VisibleForTesting
    ChromiumBaseInputConnection.@Nullable Factory getInputConnectionFactoryForTest() {
        return mInputConnectionFactory;
    }

    public void setTriggerDelayedOnCreateInputConnectionForTest(boolean trigger) {
        assumeNonNull(mInputConnectionFactory);
        mInputConnectionFactory.setTriggerDelayedOnCreateInputConnection(trigger);
    }

    /** Get the current input connection for testing purposes. */
    @VisibleForTesting
    @Override
    public @Nullable InputConnection getInputConnectionForTest() {
        return mInputConnection;
    }

    @VisibleForTesting
    @Override
    public void setComposingTextForTest(final CharSequence text, final int newCursorPosition) {
        ChromiumBaseInputConnection inputConnection = assumeNonNull(mInputConnection);
        inputConnection
                .getHandler()
                .post(() -> inputConnection.setComposingText(text, newCursorPosition));
    }

    private static int getModifiers(int metaState) {
        int modifiers = 0;
        if ((metaState & KeyEvent.META_SHIFT_ON) != 0) {
            modifiers |= WebInputEventModifier.SHIFT_KEY;
        }
        if ((metaState & KeyEvent.META_ALT_LEFT_ON) != 0) {
            modifiers |= WebInputEventModifier.ALT_KEY;
        }
        if ((metaState & KeyEvent.META_ALT_RIGHT_ON) != 0) {
            modifiers |= WebInputEventModifier.ALT_GR_KEY;
        }
        if ((metaState & (KeyEvent.META_ALT_LEFT_ON | KeyEvent.META_ALT_RIGHT_ON)) == 0
                && (metaState & KeyEvent.META_ALT_ON) != 0) {
            modifiers |= WebInputEventModifier.ALT_KEY;
        }
        if ((metaState & KeyEvent.META_CTRL_ON) != 0) {
            modifiers |= WebInputEventModifier.CONTROL_KEY;
        }
        if ((metaState & KeyEvent.META_CAPS_LOCK_ON) != 0) {
            modifiers |= WebInputEventModifier.CAPS_LOCK_ON;
        }
        if ((metaState & KeyEvent.META_NUM_LOCK_ON) != 0) {
            modifiers |= WebInputEventModifier.NUM_LOCK_ON;
        }
        return modifiers;
    }

    private void updateInputStateForStylusWriting() {
        if (mWebContents.getStylusWritingHandler() == null) return;
        mWebContents
                .getStylusWritingHandler()
                .updateInputState(mLastText, mLastSelectionStart, mLastSelectionEnd);
    }

    /** Retrieves the supported MIME types of the current input field. */
    public String[] getSupportedMimeTypes() {
        return mSupportedMimeTypes;
    }

    /** Retrieves the focused frame's GlobalRenderFrameHostId, or null if none is focused. */
    public @Nullable GlobalRenderFrameHostId getFocusedFrameId() {
        ImeUtils.checkOnUiThread();
        RenderFrameHost rfh = mWebContents != null ? mWebContents.getFocusedFrame() : null;
        return rfh != null ? rfh.getGlobalRenderFrameHostId() : null;
    }

    /**
     * Updates internal representation of the text being edited and its selection and composition
     * properties.
     *
     * @param textInputType Text input type for the currently focused field in renderer.
     * @param textInputFlags Text input flags.
     * @param textInputMode Text input mode.
     * @param textInputAction Text input mode action.
     * @param showIfNeeded Whether the keyboard should be shown if it is currently hidden.
     * @param alwaysHide Whether the keyboard should be unconditionally hidden.
     * @param text The String contents of the field being edited.
     * @param selectionStart The character offset of the selection start, or the caret position if
     *     there is no selection.
     * @param selectionEnd The character offset of the selection end, or the caret position if there
     *     is no selection.
     * @param compositionStart The character offset of the composition start, or -1 if there is no
     *     composition.
     * @param compositionEnd The character offset of the composition end, or -1 if there is no
     *     selection.
     * @param replyToRequest True when the update was requested by IME.
     * @param lastVkVisibilityRequest VK visibility request type if show/hide APIs are called from
     *     JS.
     * @param vkPolicy VK policy type whether it is manual or automatic.
     * @param nodeId The DOM node ID of the focused editable element, or 0 if none.
     * @param imeTextSpans an array of span information (such as spelling and grammar markers).
     */
    @VisibleForTesting
    @CalledByNative
    /*package*/ void updateState(
            int textInputType,
            int textInputFlags,
            int textInputMode,
            int textInputAction,
            boolean showIfNeeded,
            boolean alwaysHide,
            String text,
            int selectionStart,
            int selectionEnd,
            int compositionStart,
            int compositionEnd,
            boolean replyToRequest,
            int lastVkVisibilityRequest,
            int vkPolicy,
            int nodeId,
            ImeTextSpan[] imeTextSpans) {
        TraceEvent.begin("ImeAdapter.updateState");
        try {
            if (DEBUG_LOGS) {
                Log.i(
                        TAG,
                        "updateState: type [%d->%d], flags [%d], mode[%d], action[%d], show [%b],"
                                + " hide [%b]",
                        mTextInputType,
                        textInputType,
                        textInputFlags,
                        textInputMode,
                        textInputAction,
                        showIfNeeded,
                        alwaysHide);
            }
            boolean needsRestart = false;
            boolean hide = false;
            if (mRestartInputOnNextStateUpdate) {
                if (mTextInputNodeId != nodeId || nodeId == 0) {
                    needsRestart = true;
                }
                mRestartInputOnNextStateUpdate = false;
            }
            if (mTextInputNodeId != nodeId) {
                mTextInputNodeId = nodeId;
                if (textInputType != TextInputType.NONE) {
                    needsRestart = true;
                }
            }

            mTextInputFlags = textInputFlags;
            if (mTextInputMode != textInputMode) {
                mTextInputMode = textInputMode;
                hide = textInputMode == WebTextInputMode.NONE && !isHardwareKeyboardAttached();
                needsRestart = true;
            }
            if (mTextInputType != textInputType) {
                mTextInputType = textInputType;
                if (textInputType == TextInputType.NONE) {
                    hide = true;
                } else {
                    needsRestart = true;
                }
            } else if (textInputType == TextInputType.NONE) {
                hide = true;
            }
            if (mTextInputAction != textInputAction) {
                mTextInputAction = textInputAction;
                needsRestart = true;
            }

            boolean editable = focusedNodeEditable();
            boolean password =
                    textInputType == TextInputType.PASSWORD
                            || (textInputFlags & WebTextInputFlags.HAS_BEEN_PASSWORD_FIELD) != 0
                            || (textInputFlags & WebTextInputFlags.HAS_BEEN_CUSTOM_PASSWORD) != 0;
            updateNodeAttributes(editable, password);
            if (mCursorAnchorInfoController != null
                    && (!TextUtils.equals(mLastText, text)
                            || mLastSelectionStart != selectionStart
                            || mLastSelectionEnd != selectionEnd
                            || mLastCompositionStart != compositionStart
                            || mLastCompositionEnd != compositionEnd)) {
                mCursorAnchorInfoController.invalidateLastCursorAnchorInfo();
            }
            mLastText = text;
            mLastSelectionStart = selectionStart;
            mLastSelectionEnd = selectionEnd;
            mLastCompositionStart = compositionStart;
            mLastCompositionEnd = compositionEnd;

            // Check for the visibility request and policy if VK APIs are enabled.
            if (vkPolicy == VirtualKeyboardPolicy.MANUAL) {
                // policy is manual.
                if (lastVkVisibilityRequest == VirtualKeyboardVisibilityRequest.SHOW) {
                    showSoftKeyboard();
                } else if (lastVkVisibilityRequest == VirtualKeyboardVisibilityRequest.HIDE) {
                    hideKeyboard();
                }
            } else {
                if (hide || alwaysHide) {
                    // Don't restart input while hidden, since the IME may react to the new
                    // EditorInfo (e.g. by switching keyboards). Restart before the next show.
                    if (needsRestart
                            && ContentFeatureMap.isEnabled(
                                    ContentInternalFeatures
                                            .ANDROID_RESTART_INPUT_AFTER_HIDDEN_STATE_UPDATE)) {
                        mPendingRestartInput = true;
                    }
                    hideKeyboard();
                } else {
                    if (needsRestart || mPendingRestartInput) restartInput();
                    if (showIfNeeded && focusedNodeAllowsSoftKeyboard()) {
                        // There is no API for us to get notified of user's dismissal of keyboard.
                        // Therefore, we should try to show keyboard even when text input type
                        // hasn't changed.
                        showSoftKeyboard();
                    }
                }
            }

            if (mInputConnection != null) {
                boolean singleLine =
                        mTextInputType != TextInputType.TEXT_AREA
                                && mTextInputType != TextInputType.CONTENT_EDITABLE;

                CharSequence textParam;
                if (imeTextSpans == null || imeTextSpans.length == 0) {
                    textParam = text;
                } else {
                    SpannableString spannable = new SpannableString(text);
                    for (ImeTextSpan info : imeTextSpans) {
                        int flags = 0;

                        // Autocorrect spans are intentionally omitted here. They are used
                        // internally for rendering the underline but are not reported to the IME
                        // to prevent unexpected behavior in the IME.
                        if (mAutocorrectManager != null
                                && info.getType() == ImeTextSpanType.AUTOCORRECT) {
                            continue;
                        }

                        if (info.getType() == ImeTextSpanType.MISSPELLING_SUGGESTION) {
                            flags = SuggestionSpan.FLAG_MISSPELLED;
                        } else if (info.getType() == ImeTextSpanType.GRAMMAR_SUGGESTION) {
                            flags = SuggestionSpan.FLAG_GRAMMAR_ERROR;
                        }

                        // When we decide to show the system's suggestion menu, then we should use
                        // FLAG_EASY_CORRECT to tell the IME not to show their custom suggestion
                        // menu.
                        if (!info.shouldHideSuggestionMenu()) {
                            flags = flags | SuggestionSpan.FLAG_EASY_CORRECT;
                        }

                        SuggestionSpan suggestionSpan =
                                new SuggestionSpan(
                                        ContextUtils.getApplicationContext(),
                                        info.getSuggestions(),
                                        flags);

                        spannable.setSpan(
                                suggestionSpan,
                                info.getStartOffset(),
                                info.getEndOffset(),
                                Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                    }
                    textParam = spannable;
                }

                mInputConnection.updateStateOnUiThread(
                        textParam,
                        selectionStart,
                        selectionEnd,
                        compositionStart,
                        compositionEnd,
                        singleLine,
                        replyToRequest);
            }
        } finally {
            TraceEvent.end("ImeAdapter.updateState");
        }

        // Update input state to stylus writing service.
        updateInputStateForStylusWriting();
    }

    /** Show soft keyboard only if it is the current keyboard configuration. */
    private void showSoftKeyboard() {
        if (!isValid()) return;
        if (mKeyboardSuppressed) {
            Log.d(TAG, "showSoftKeyboard: blocked because keyboard is suppressed");
            return;
        }
        if (DEBUG_LOGS) Log.i(TAG, "showSoftKeyboard");
        View containerView = getContainerView();
        EventForwarder forwarder = mWebContents.getEventForwarder();

        // Block showing soft keyboard during stylus handwriting.
        int lastToolType = forwarder.getLastToolType();
        if (mWebContents.getStylusWritingHandler() != null
                && !mWebContents.getStylusWritingHandler().canShowSoftKeyboard()
                && (lastToolType == MotionEvent.TOOL_TYPE_STYLUS
                        || lastToolType == MotionEvent.TOOL_TYPE_ERASER)
                && mTextInputType != TextInputType.PASSWORD
                && !mForceShowKeyboardDuringStylusWriting) {
            if (DEBUG_LOGS) Log.i(TAG, "showSoftKeyboard: blocked during stylus writing");
            return;
        }

        if (isRestrictInteractionsInSwipeRegionEnabled()
                && isFullscreenOrImmersive(mWebContents, containerView)
                && forwarder.hasTouchOriginatingInGestureInsets(containerView)) {
            if (DEBUG_LOGS) {
                Log.i(
                        TAG,
                        "showSoftKeyboard: deferred or suppressed due to touch in gesture insets");
            }
            if (!forwarder.hasCurrentTouchExceededTouchSlop()) {
                setPendingShowKeyboardOnTouchUp(true);
            }
            return;
        }

        mInputMethodManagerWrapper.showSoftInput(containerView, 0, getNewShowKeyboardReceiver());
        if (containerView.getResources().getConfiguration().keyboard
                != Configuration.KEYBOARD_NOKEYS) {
            mWebContents.scrollFocusedEditableNodeIntoView();
        }
    }

    @Override
    public void onTouchSequenceEnded(boolean hasExceededTouchSlop) {
        if (!mPendingShowKeyboardOnTouchUp) return;

        setPendingShowKeyboardOnTouchUp(false);
        if (!hasExceededTouchSlop && focusedNodeAllowsSoftKeyboard()) {
            showSoftKeyboard();
        }
    }

    /**
     * Updates whether a soft keyboard show request is pending touch release, and manages {@link
     * TouchSequenceObserver} registration accordingly.
     *
     * <p>The observer is registered lazily only while a deferred request is pending rather than in
     * the constructor. {@link EventForwarder} instances are retained in the static {@code
     * EventForwarder.sEventForwarders} map until native teardown, whereas {@link ImeAdapterImpl} is
     * owned by {@code UserDataHost} (referenced weakly from {@code sNativeHelperMap}) and holds
     * strong references back to {@code AwContents} via {@link ImeEventObserver}. Holding a
     * permanent strong reference from {@link EventForwarder} to {@link ImeAdapterImpl} would bypass
     * {@code AwContents}'s weak internals holder and prevent {@code AwContents} from being
     * garbage-collected before native cleanup.
     */
    private void setPendingShowKeyboardOnTouchUp(boolean pending) {
        if (mPendingShowKeyboardOnTouchUp == pending) return;
        mPendingShowKeyboardOnTouchUp = pending;
        if (pending) {
            mWebContents.getEventForwarder().addTouchSequenceObserver(this);
        } else {
            mWebContents.getEventForwarder().removeTouchSequenceObserver(this);
        }
    }

    private void updateNodeAttributes(boolean isEditable, boolean isPassword) {
        if (mNodeEditable != isEditable || mNodePassword != isPassword) {
            for (ImeEventObserver observer : mEventObservers) {
                observer.onNodeAttributeUpdated(isEditable, isPassword);
            }
            mNodeEditable = isEditable;
            mNodePassword = isPassword;
        }
    }

    @Override
    public void onShowKeyboardReceiveResult(int resultCode) {
        if (!isValid()) return;
        View containerView = getContainerView();
        if (containerView == null) return;
        if (resultCode == InputMethodManager.RESULT_SHOWN) {
            // If OSK is newly shown, delay the form focus until
            // the onSizeChanged (in order to adjust relative to the
            // new size).
            // TODO(jdduke): We should not assume that onSizeChanged will
            // always be called, crbug.com/294908.
            containerView.getWindowVisibleDisplayFrame(mFocusPreOSKViewportRect);
        } else if (ViewUtils.hasFocus(containerView)
                && resultCode == InputMethodManager.RESULT_UNCHANGED_SHOWN) {
            // If the OSK was already there, focus the form immediately.
            // Also, the VR soft keyboard always reports RESULT_UNCHANGED_SHOWN as it
            // doesn't affect the size of the web contents.
            if (isReshrinkScrollEnabled() && mFocusPreOSKViewportRect.isEmpty()) {
                containerView.getWindowVisibleDisplayFrame(mFocusPreOSKViewportRect);
            }
            mWebContents.scrollFocusedEditableNodeIntoView();
        }
    }

    @CalledByNative
    private void updateOnTouchDown() {
        cancelRequestToScrollFocusedEditableNodeIntoView();
    }

    public void cancelRequestToScrollFocusedEditableNodeIntoView() {
        mFocusPreOSKViewportRect.setEmpty();
    }

    Rect getFocusPreOSKViewportRectForTesting() {
        return new Rect(mFocusPreOSKViewportRect);
    }

    private static boolean isReshrinkScrollEnabled() {
        return ContentFeatureMap.isEnabled(
                ContentInternalFeatures.SCROLL_FOCUSED_NODE_ON_OSK_VIEWPORT_RESHRINK);
    }

    @Override
    public ResultReceiver getNewShowKeyboardReceiver() {
        if (mShowKeyboardResultReceiver == null) {
            // Note: the returned object will get leaked by Android framework.
            mShowKeyboardResultReceiver = new ShowKeyboardResultReceiver(this, new Handler());
        }
        return mShowKeyboardResultReceiver;
    }

    /** Hide soft keyboard. */
    private void hideKeyboard() {
        setPendingShowKeyboardOnTouchUp(false);
        cancelRequestToScrollFocusedEditableNodeIntoView();
        if (!isValid()) return;
        if (DEBUG_LOGS) Log.i(TAG, "hideKeyboard");
        View view = getContainerView();
        if (view != null && mInputMethodManagerWrapper.isActive(view)) {
            // NOTE: we should not set ResultReceiver here. Otherwise, IMM will own
            // ImeAdapter even after input method goes away and result gets received.
            mInputMethodManagerWrapper.hideSoftInputFromWindow(view.getWindowToken(), 0, null);
        }
        // Detach input connection by returning null from onCreateInputConnection().
        if (!focusedNodeEditable() && mInputConnection != null) {
            ChromiumBaseInputConnection inputConnection = mInputConnection;
            restartInput(); // resets mInputConnection
            // crbug.com/666982: Restart input may not happen if view is detached from window, but
            // we need to unblock in any case. We want to call this after restartInput() to
            // ensure that there is no additional IME operation in the queue.
            inputConnection.unblockOnUiThread();
        }
    }

    // ViewAndroidDelegate.ContainerViewObserver

    @Override
    public void onUpdateContainerView(@Nullable ViewGroup view) {
        resetInputConnectionIfContainerViewChanged(view);
    }

    private void resetInputConnectionIfContainerViewChanged(@Nullable View view) {
        if (view != null && mInputConnectionView != null && view == mInputConnectionView.get()) {
            return;
        }
        // The input connection and factory hold the previous container view. Drop them so they
        // don't keep the old view (and its Activity) alive or reuse a connection bound to it when
        // the WebContents moves to a new container view.
        setInputConnection(null);
        mInputConnectionView = null;
        if (mInputConnectionFactory != null) {
            mInputConnectionFactory.onUpdateContainerView();
        }
    }

    // WindowEventObserver

    @Override
    public void onConfigurationChanged(Configuration newConfig) {
        if (!isValid()) return;
        // If configuration unchanged, do nothing.
        if (mCurrentConfig.keyboard == newConfig.keyboard
                && mCurrentConfig.keyboardHidden == newConfig.keyboardHidden
                && mCurrentConfig.hardKeyboardHidden == newConfig.hardKeyboardHidden) {
            return;
        }

        // Deep copy newConfig so that we can notice the difference.
        mCurrentConfig = new Configuration(newConfig);
        if (DEBUG_LOGS) {
            Log.i(TAG, "onKeyboardConfigurationChanged: mTextInputType [%d]", mTextInputType);
        }
        if (focusedNodeAllowsSoftKeyboard()) {
            restartInput();
            // By default, we show soft keyboard on keyboard changes. This is useful
            // when the user switches from hardware keyboard to software keyboard.
            // TODO(changwan): check if we can skip this for hardware keyboard configurations.
            showSoftKeyboard();
        } else if (focusedNodeEditable()) {
            // The focused node is editable but disllows the virtual keyboard. We may need to
            // show soft keyboard (for IME composition window only) if a hardware keyboard is
            // present.
            restartInput();
            if (!isHardwareKeyboardAttached()) {
                hideKeyboard();
            } else {
                showSoftKeyboard();
            }
        }
    }

    @Override
    public void onWindowFocusChanged(boolean gainFocus) {
        if (DEBUG_LOGS) Log.i(TAG, "onWindowFocusChanged: gainFocus [%b]", gainFocus);

        // Preserve editable state on window focus loss so Android keeps the soft keyboard visible
        // across transient overlays (crbug.com/592235213). On focus regain with a hardware
        // keyboard, post showSoftKeyboard() to restore IME window visibility (for IME accessory
        // UI such as Quick Insert / dictation) cleared on focus loss (crbug.com/558115274).
        if (gainFocus
                && isValid()
                && focusedNodeEditable()
                && isHardwareKeyboardAttached()
                && ContentFeatureMap.isEnabled(
                        ContentFeatures.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_WINDOW_FOCUS)) {
            View containerView = getContainerView();
            if (containerView != null) {
                containerView.post(
                        () -> {
                            if (focusedNodeEditable() && containerView.hasWindowFocus()) {
                                // Despite the name, showSoftKeyboard() drives both virtual and
                                // hardware-keyboard IME UI via InputMethodManager#showSoftInput().
                                showSoftKeyboard();
                            }
                        });
            }
        }

        if (mInputConnectionFactory != null) {
            mInputConnectionFactory.onWindowFocusChanged(gainFocus);
        }
    }

    @Override
    public void onWindowAndroidChanged(@Nullable WindowAndroid windowAndroid) {
        ensureViewAndroidDelegate();
        if (mInputMethodManagerWrapper != null) {
            mInputMethodManagerWrapper.onWindowAndroidChanged(windowAndroid);
        }
    }

    @Override
    public void onAttachedToWindow() {
        if (mInputConnectionFactory != null) {
            mInputConnectionFactory.onViewAttachedToWindow();
        }
    }

    @Override
    public void onDetachedFromWindow() {
        resetAndHideKeyboard();
        if (mInputConnectionFactory != null) {
            mInputConnectionFactory.onViewDetachedFromWindow();
        }
    }

    @Override
    public void onViewFocusChanged(boolean gainFocus, boolean hideKeyboardOnBlur) {
        if (DEBUG_LOGS) Log.i(TAG, "onViewFocusChanged: gainFocus [%b]", gainFocus);
        if (!gainFocus && hideKeyboardOnBlur) resetAndHideKeyboard();
        if (gainFocus
                && isValid()
                && ContentFeatureMap.isEnabled(
                        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS)) {
            requestTextInputStateUpdate();
        }
        if (mInputConnectionFactory != null) {
            mInputConnectionFactory.onViewFocusChanged(gainFocus);
        }
    }

    /** Resets IME adapter. */
    public void reset() {
        if (DEBUG_LOGS) Log.i(TAG, "reset");
        mTextInputType = TextInputType.NONE;
        mTextInputFlags = 0;
        mTextInputMode = WebTextInputMode.DEFAULT;
        mTextInputNodeId = 0;
        mRestartInputOnNextStateUpdate = false;
        updateNodeAttributes(/* isEditable= */ false, mNodePassword);
    }

    /** Resets IME adapter and hides keyboard. Note that this will also unblock input connection. */
    @Override
    public void resetAndHideKeyboard() {
        if (DEBUG_LOGS) Log.i(TAG, "resetAndHideKeyboard");
        reset();
        // This will trigger unblocking if necessary.
        hideKeyboard();
    }

    private static boolean isTextInputType(int type) {
        return type != TextInputType.NONE && !InputDialogContainer.isDialogInputType(type);
    }

    private static boolean isFullscreenOrImmersive(WebContents webContents, View containerView) {
        return webContents.isFullscreenForCurrentTab()
                || ViewUtils.isStickyImmersiveMode(containerView);
    }

    private static boolean isRestrictInteractionsInSwipeRegionEnabled() {
        return ContentFeatureMap.isEnabled(
                ContentFeatures.RESTRICT_INTERACTIONS_IN_SWIPE_REGION_ON_FULLSCREEN);
    }

    /** See {@link View#dispatchKeyEvent(KeyEvent)} */
    public boolean dispatchKeyEvent(KeyEvent event) {
        if (DEBUG_LOGS) {
            Log.i(
                    TAG,
                    "dispatchKeyEvent: action [%d], keycode [%d]",
                    event.getAction(),
                    event.getKeyCode());
        }
        if (mInputConnection != null) return mInputConnection.sendKeyEventOnUiThread(event);
        return sendKeyEvent(event);
    }

    @CalledByNative
    @VisibleForTesting
    void destroyFromNative() {
        if (mNativeImeAdapterAndroid == 0) return;

        setPendingShowKeyboardOnTouchUp(false);
        resetAndHideKeyboard();
        mIsConnected = false;
        if (mCursorAnchorInfoController != null) {
            mCursorAnchorInfoController.focusedNodeChanged(false);
        }
        mStylusWritingImeCallback = null;
        if (mWebContents.getStylusWritingHandler() != null) {
            mWebContents.getStylusWritingHandler().onImeAdapterDestroyed();
        }

        if (mBoundImeRenderWidgetHost != null) {
            mBoundImeRenderWidgetHost.close();
            mBoundImeRenderWidgetHost = null;
        }

        WeakReference<ImeAdapterImpl> oldValue = sNativeHelperMap.get(mNativeImeAdapterAndroid);
        sNativeHelperMap.remove(mNativeImeAdapterAndroid);
        assert oldValue != null;
        assert oldValue.get() == this;
        mNativeImeAdapterAndroid = 0;
        if (mLastViewDelegate != null) {
            mLastViewDelegate.removeObserver(this);
            mLastViewDelegate = null;
        }
        mInputConnectionView = null;
    }

    /**
     * Update selection to input method manager.
     *
     * @param selectionStart The selection start.
     * @param selectionEnd The selection end.
     * @param compositionStart The composition start.
     * @param compositionEnd The composition end.
     */
    void updateSelection(
            int selectionStart, int selectionEnd, int compositionStart, int compositionEnd) {
        mInputMethodManagerWrapper.updateSelection(
                getContainerView(), selectionStart, selectionEnd, compositionStart, compositionEnd);
    }

    /** Update extracted text to input method manager. */
    void updateExtractedText(int token, @Nullable ExtractedText extractedText) {
        mInputMethodManagerWrapper.updateExtractedText(getContainerView(), token, extractedText);
    }

    /** Restart input (finish composition and change EditorInfo, such as input type). */
    void restartInput() {
        if (!isValid()) return;
        mPendingRestartInput = false;
        // This will eventually cause input method manager to call View#onCreateInputConnection().
        mInputMethodManagerWrapper.restartInput(getContainerView());
        if (mInputConnection != null) mInputConnection.onRestartInputOnUiThread();
    }

    /**
     * @see BaseInputConnection#performContextMenuAction(int)
     */
    boolean performContextMenuAction(int id) {
        if (DEBUG_LOGS) Log.i(TAG, "performContextMenuAction: id [%d]", id);
        switch (id) {
            case android.R.id.selectAll:
                mWebContents.selectAll();
                return true;
            case android.R.id.cut:
                mWebContents.cut();
                return true;
            case android.R.id.copy:
                mWebContents.copy();
                return true;
            case android.R.id.paste:
                mWebContents.paste();
                return true;
            default:
                return false;
        }
    }

    public boolean performEditorAction(int actionCode) {
        if (!isValid()) return false;

        // Only hide the keyboard on DONE if fullscreen IME is allowed/enabled.
        // See crbug.com/498324340.
        if (actionCode == EditorInfo.IME_ACTION_DONE && mAllowFullscreenIme) {
            hideKeyboard();
        }

        // If mTextInputAction has been specified (indicating an enterKeyHint
        // has been specified in the HTML) then we do will send the enter key
        // events. Otherwise we fallback to having the enter key move focus
        // between the elements.
        if (mTextInputAction == TextInputAction.DEFAULT) {
            switch (actionCode) {
                case EditorInfo.IME_ACTION_NEXT:
                    advanceFocusForIME(FocusType.FORWARD);
                    return true;
                case EditorInfo.IME_ACTION_PREVIOUS:
                    advanceFocusForIME(FocusType.BACKWARD);
                    return true;
            }
        }
        sendSyntheticKeyPress(
                KeyEvent.KEYCODE_ENTER,
                KeyEvent.FLAG_SOFT_KEYBOARD
                        | KeyEvent.FLAG_KEEP_TOUCH_MODE
                        | KeyEvent.FLAG_EDITOR_ACTION);
        return true;
    }

    /**
     * @see InputConnection#performPrivateCommand(java.lang.String, android.os.Bundle)
     */
    public void performPrivateCommand(String action, Bundle data) {
        assertNonNull(mWebContents.getViewAndroidDelegate());
        mWebContents.getViewAndroidDelegate().performPrivateImeCommand(action, data);
    }

    @Override
    public void advanceFocusForIME(int focusType) {
        if (mNativeImeAdapterAndroid == 0) return;
        ImeAdapterImplJni.get().advanceFocusForIME(mNativeImeAdapterAndroid, focusType);
    }

    public void sendSyntheticKeyPress(int keyCode, int flags) {
        long eventTime = SystemClock.uptimeMillis();
        sendKeyEvent(
                new KeyEvent(
                        eventTime,
                        eventTime,
                        KeyEvent.ACTION_DOWN,
                        keyCode,
                        0,
                        0,
                        KeyCharacterMap.VIRTUAL_KEYBOARD,
                        0,
                        flags));
        sendKeyEvent(
                new KeyEvent(
                        eventTime,
                        eventTime,
                        KeyEvent.ACTION_UP,
                        keyCode,
                        0,
                        0,
                        KeyCharacterMap.VIRTUAL_KEYBOARD,
                        0,
                        flags));
    }

    private void onImeEvent() {
        for (ImeEventObserver observer : mEventObservers) observer.onImeEvent();
        if (mNodeEditable && mWebContents.getRenderWidgetHostView() != null) {
            mWebContents.getRenderWidgetHostView().dismissTextHandles();
        }
    }

    boolean sendCompositionToNative(
            CharSequence text, int newCursorPosition, boolean isCommit, int unicodeFromKeyEvent) {
        return sendCompositionToNative(
                text, newCursorPosition, isCommit, unicodeFromKeyEvent, false);
    }

    boolean sendCompositionToNative(
            CharSequence text,
            int newCursorPosition,
            boolean isCommit,
            int unicodeFromKeyEvent,
            boolean isTextSuggestionSelected) {
        if (!isValid()) return false;
        onImeEvent();
        long timestampMs = SystemClock.uptimeMillis();

        // HACK: When the user types text using a physical keyboard, Gboard consumes key down events
        // and commits the typed characters even if there is no conversion happening. This doesn't
        // work well with web apps expecting keypress DOM events. b/416494348
        // Ideally Gboard should be fixed to send the consumed key events back to chrome using the
        // sendKeyEvent() API, but as a workaround here we send the corresponding key down event
        // captured in onKeyPreIme() if any.
        if (isCommit && mImeKeyEventReplayer.willReplayKeyDownEventWithMatchingCommitText(text)) {
            return true;
        }

        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        null,
                        EventType.RAW_KEY_DOWN,
                        0,
                        timestampMs,
                        COMPOSITION_KEY_CODE,
                        0,
                        false,
                        unicodeFromKeyEvent);

        if (isCommit) {
            ImeAdapterImplJni.get()
                    .commitText(
                            mNativeImeAdapterAndroid,
                            ImeAdapterImpl.this,
                            text,
                            text.toString(),
                            newCursorPosition);
            // Gboard signals autocorrect by calling commitCorrection() after a deletion,
            // followed by commitText(). We append the underline here because the text
            // must be committed before the span can be applied to it.
            if (mAutocorrectManager != null) {
                mAutocorrectManager.maybeApplyDeferredUnderline();
                mAutocorrectManager.onCommitTextOrSendKeyEvent();
            }

        } else {
            ImeAdapterImplJni.get()
                    .setComposingText(
                            mNativeImeAdapterAndroid,
                            ImeAdapterImpl.this,
                            text,
                            text.toString(),
                            newCursorPosition,
                            isTextSuggestionSelected);
        }

        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        null,
                        EventType.KEY_UP,
                        0,
                        timestampMs,
                        COMPOSITION_KEY_CODE,
                        0,
                        false,
                        unicodeFromKeyEvent);
        return true;
    }

    boolean finishComposingText() {
        if (!isValid()) return false;
        ImeAdapterImplJni.get().finishComposingText(mNativeImeAdapterAndroid);
        return true;
    }

    boolean sendKeyEvent(KeyEvent event) {
        if (!isValid()) return false;

        int action = event.getAction();
        int type;
        if (action == KeyEvent.ACTION_DOWN) {
            type = EventType.KEY_DOWN;
        } else if (action == KeyEvent.ACTION_UP) {
            type = EventType.KEY_UP;
        } else {
            // In theory, KeyEvent.ACTION_MULTIPLE is a valid value, but in practice
            // this seems to have been quietly deprecated and we've never observed
            // a case where it's sent (holding down physical keyboard key also
            // sends ACTION_DOWN), so it's fine to silently drop it.
            return false;
        }

        for (ImeEventObserver observer : mEventObservers) observer.onBeforeSendKeyEvent(event);
        onImeEvent();

        if (action == KeyEvent.ACTION_DOWN && mAutocorrectManager != null) {
            mAutocorrectManager.onCommitTextOrSendKeyEvent();
        }

        return ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        event,
                        type,
                        getModifiers(event.getMetaState()),
                        event.getEventTime(),
                        event.getKeyCode(),
                        event.getScanCode(),
                        /* isSystemKey= */ false,
                        event.getUnicodeChar());
    }

    private void sendReplayedKeyEvent(KeyEvent event) {
        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        event,
                        EventType.KEY_DOWN,
                        getModifiers(event.getMetaState()),
                        event.getEventTime(),
                        event.getKeyCode(),
                        event.getScanCode(),
                        /* isSystemKey= */ false,
                        event.getUnicodeChar());

        if (mAutocorrectManager != null) {
            mAutocorrectManager.onCommitTextOrSendKeyEvent();
        }
    }

    /**
     * Send a request to the native counterpart to delete a given range of characters.
     *
     * @param beforeLength Number of characters to extend the selection by before the existing
     *     selection.
     * @param afterLength Number of characters to extend the selection by after the existing
     *     selection.
     * @return Whether the native counterpart of ImeAdapter received the call.
     */
    boolean deleteSurroundingText(int beforeLength, int afterLength) {
        onImeEvent();
        if (!isValid()) return false;

        if (mImeKeyEventReplayer.willReplayBackspaceKeyDownEventWithMatchingDeleteSurroundingText(
                beforeLength, afterLength)) {
            return true;
        }

        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        null,
                        EventType.RAW_KEY_DOWN,
                        0,
                        SystemClock.uptimeMillis(),
                        COMPOSITION_KEY_CODE,
                        0,
                        false,
                        0);
        ImeAdapterImplJni.get()
                .deleteSurroundingText(mNativeImeAdapterAndroid, beforeLength, afterLength);
        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        null,
                        EventType.KEY_UP,
                        0,
                        SystemClock.uptimeMillis(),
                        COMPOSITION_KEY_CODE,
                        0,
                        false,
                        0);
        return true;
    }

    /**
     * Send a request to the native counterpart to delete a given range of characters.
     *
     * @param beforeLength Number of code points to extend the selection by before the existing
     *     selection.
     * @param afterLength Number of code points to extend the selection by after the existing
     *     selection.
     * @return Whether the native counterpart of ImeAdapter received the call.
     */
    boolean deleteSurroundingTextInCodePoints(int beforeLength, int afterLength) {
        onImeEvent();
        if (!isValid()) return false;

        if (mImeKeyEventReplayer.willReplayBackspaceKeyDownEventWithMatchingDeleteSurroundingText(
                beforeLength, afterLength)) {
            return true;
        }

        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        null,
                        EventType.RAW_KEY_DOWN,
                        0,
                        SystemClock.uptimeMillis(),
                        COMPOSITION_KEY_CODE,
                        0,
                        false,
                        0);
        ImeAdapterImplJni.get()
                .deleteSurroundingTextInCodePoints(
                        mNativeImeAdapterAndroid, beforeLength, afterLength);
        ImeAdapterImplJni.get()
                .sendKeyEvent(
                        mNativeImeAdapterAndroid,
                        null,
                        EventType.KEY_UP,
                        0,
                        SystemClock.uptimeMillis(),
                        COMPOSITION_KEY_CODE,
                        0,
                        false,
                        0);
        return true;
    }

    /**
     * Send a request to the native counterpart to replace a given range of characters with the
     * given text.
     *
     * @param start The character index where the replacement should start. Value is 0 or greater
     * @param end the character index where the replacement should end. Value is 0 or greater
     * @param text the text to replace.
     * @param nextCursorPosition the new cursor position around the text.
     * @return Whether the native counterpart of ImeAdapter received the call.
     */
    boolean replaceText(int start, int end, CharSequence text, int newCursorPosition) {
        if (!isValid()) return false;

        ImeAdapterImplJni.get().finishComposingText(mNativeImeAdapterAndroid);
        ImeAdapterImplJni.get()
                .replaceText(
                        mNativeImeAdapterAndroid,
                        ImeAdapterImpl.this,
                        start,
                        end,
                        text,
                        text.toString(),
                        newCursorPosition);
        return true;
    }

    /**
     * Send a request to the native counterpart to set the selection to given range.
     *
     * @param start Selection start index.
     * @param end Selection end index.
     * @return Whether the native counterpart of ImeAdapter received the call.
     */
    boolean setEditableSelectionOffsets(int start, int end) {
        if (!isValid()) return false;
        // Blink code expects start <= end.
        if (start <= end) {
            ImeAdapterImplJni.get()
                    .setEditableSelectionOffsets(mNativeImeAdapterAndroid, start, end);
        } else {
            ImeAdapterImplJni.get()
                    .setEditableSelectionOffsets(mNativeImeAdapterAndroid, end, start);
        }
        return true;
    }

    /**
     * Send a request to the native counterpart to set composing region to given indices.
     *
     * @param start The start of the composition.
     * @param end The end of the composition.
     * @return Whether the native counterpart of ImeAdapter received the call.
     */
    boolean setComposingRegion(int start, int end) {
        if (!isValid()) return false;
        if (start <= end) {
            ImeAdapterImplJni.get().setComposingRegion(mNativeImeAdapterAndroid, start, end);
        } else {
            ImeAdapterImplJni.get().setComposingRegion(mNativeImeAdapterAndroid, end, start);
        }
        return true;
    }

    @VisibleForTesting
    @CalledByNative
    /*package*/ void focusedNodeChanged(
            boolean isEditable,
            int nodeLeftDip,
            int nodeTopDip,
            int nodeRightDip,
            int nodeBottomDip) {
        if (DEBUG_LOGS) Log.i(TAG, "focusedNodeChanged: isEditable [%b]", isEditable);

        // Update controller before the connection is restarted.
        if (mCursorAnchorInfoController != null) {
            mCursorAnchorInfoController.focusedNodeChanged(isEditable);
        }

        if (mTextInputType != TextInputType.NONE && mInputConnection != null && isEditable) {
            mRestartInputOnNextStateUpdate = true;
        }

        View containerView = getContainerView();

        // Update edit bounds to stylus writing service.
        if (mWebContents.getStylusWritingHandler() != null) {
            RenderCoordinatesImpl coords = mWebContents.getRenderCoordinates();
            Rect editableNodeBounds = new Rect();
            if (isEditable) {
                editableNodeBounds.set(nodeLeftDip, nodeTopDip, nodeRightDip, nodeBottomDip);
            }
            mWebContents
                    .getStylusWritingHandler()
                    .onFocusedNodeChanged(
                            editableNodeBounds,
                            isEditable,
                            containerView,
                            coords.getDeviceScaleFactor(),
                            coords.getContentOffsetTopPixInt());
        }

        // Request view system keeps focused element on screen.
        // Note: `SDK_INT_FULL` added in `BAKLAVA`, hence two checks.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1
                && ContentFeatureList.isAccessibilityMagnificationFollowsFocusEnabled()) {
            Rect nodePix =
                    fromViewportDipToViewContentPix(
                            nodeLeftDip, nodeTopDip, nodeRightDip, nodeBottomDip, containerView);
            if (nodePix != null && !nodePix.isEmpty()) {
                containerView.requestRectangleOnScreen(
                        nodePix,
                        /* immediate= */ false,
                        View.RECTANGLE_ON_SCREEN_REQUEST_SOURCE_INPUT_FOCUS);
            }
        }
        // Do nothing if new 36.1 `requestRectangleOnScreen()` API with request source
        // parameter is unavailable.
    }

    @CalledByNative
    private boolean shouldInitiateStylusWriting() {
        if (mWebContents.getStylusWritingHandler() == null) return false;

        // It is possible that current view is not focused when stylus writing is started just after
        // interaction with some other view like Url bar, or share view. We need to focus it so that
        // current web page also gets focused, allowing us to commit text into web input elements.
        View containerView = getContainerView();
        if (!ViewUtils.hasFocus(containerView)) ViewUtils.requestFocus(containerView);

        updateInputStateForStylusWriting();
        return mWebContents.getStylusWritingHandler().shouldInitiateStylusWriting();
    }

    @CalledByNative
    void onEditElementFocusedForStylusWriting(
            int focusedEditLeft,
            int focusedEditTop,
            int focusedEditRight,
            int focusedEditBottom,
            int caretX,
            int caretY) {
        if (mWebContents.getStylusWritingHandler() == null) {
            return;
        }
        float scaleFactor = mWebContents.getRenderCoordinates().getDeviceScaleFactor();
        RectF focusedEditBounds =
                new RectF(focusedEditLeft, focusedEditTop, focusedEditRight, focusedEditBottom);
        Point cursorPosition = new Point(caretX, caretY);
        if (focusedEditBounds.isEmpty()) return;

        int[] screenLocation = new int[2];
        getContainerView().getLocationOnScreen(screenLocation);
        int contentOffsetY = mWebContents.getRenderCoordinates().getContentOffsetTopPixInt();
        cursorPosition.offset(screenLocation[0], screenLocation[1] + contentOffsetY);

        Rect roundedBounds = new Rect();
        focusedEditBounds.round(roundedBounds);
        // Send focused edit bounds and caret center position to Stylus writing service.
        mWebContents
                .getStylusWritingHandler()
                .onEditElementFocusedForStylusWriting(
                        roundedBounds,
                        cursorPosition,
                        scaleFactor,
                        contentOffsetY,
                        getContainerView());
    }

    /** Send a request to the native counterpart to give the latest text input state update. */
    boolean requestTextInputStateUpdate() {
        if (!isValid()) return false;
        if (mInputConnection == null
                && !ContentFeatureMap.isEnabled(
                        ContentFeatureList.ANDROID_FORCE_TEXT_INPUT_STATE_UPDATE_UPON_FOCUS)) {
            return false;
        }
        return ImeAdapterImplJni.get().requestTextInputStateUpdate(mNativeImeAdapterAndroid);
    }

    /** Notified when IME requested Chrome to change the cursor update mode. */
    public boolean onRequestCursorUpdates(int cursorUpdateMode) {
        final boolean immediateRequest =
                (cursorUpdateMode & InputConnection.CURSOR_UPDATE_IMMEDIATE) != 0;
        final boolean monitorRequest =
                (cursorUpdateMode & InputConnection.CURSOR_UPDATE_MONITOR) != 0;

        if (isValid()) {
            ImeAdapterImplJni.get()
                    .requestCursorUpdate(
                            mNativeImeAdapterAndroid, immediateRequest, monitorRequest);
        }
        return mCursorAnchorInfoController.onRequestCursorUpdates(
                immediateRequest, monitorRequest, getContainerView());
    }

    /**
     * Sends rich content into the target text field, if currently focused.
     *
     * @param targetFrameId the GlobalRenderFrameHostId targeted for media insertion
     * @param bytes binary data of the rich content to be inserted
     * @param extension the file extension of the rich content to be inserted
     * @return whether the insertion is successful.
     */
    boolean commitContent(
            @Nullable GlobalRenderFrameHostId targetFrameId, byte[] bytes, String extension) {
        onImeEvent();
        boolean result =
                isValid()
                        && targetFrameId != null
                        && ImeAdapterImplJni.get()
                                .insertMediaFromBytes(
                                        mNativeImeAdapterAndroid,
                                        targetFrameId.childId(),
                                        targetFrameId.frameRoutingId(),
                                        bytes,
                                        extension);
        ImeMetricsUtils.recordCommitContentSuccess(extension, result);
        return result;
    }

    /** Lazily creates/returns a StylusWritingImeCallback object. */
    public StylusWritingImeCallback getStylusWritingImeCallback() {
        if (mStylusWritingImeCallback == null) {
            mStylusWritingImeCallback =
                    new StylusWritingImeCallback() {
                        @Override
                        public void setEditableSelectionOffsets(int start, int end) {
                            ImeAdapterImpl.this.setEditableSelectionOffsets(start, end);
                        }

                        @Override
                        public void sendCompositionToNative(
                                CharSequence text, int newCursorPosition, boolean isCommit) {
                            ImeAdapterImpl.this.sendCompositionToNative(
                                    text, newCursorPosition, isCommit, 0);
                        }

                        @Override
                        public void performEditorAction(int actionCode) {
                            ImeAdapterImpl.this.performEditorAction(actionCode);
                        }

                        @Override
                        public void showSoftKeyboard() {
                            mForceShowKeyboardDuringStylusWriting = true;
                            ImeAdapterImpl.this.showSoftKeyboard();
                            mForceShowKeyboardDuringStylusWriting = false;
                        }

                        @Override
                        public void hideKeyboard() {
                            ImeAdapterImpl.this.hideKeyboard();
                        }

                        @Override
                        public View getContainerView() {
                            return ImeAdapterImpl.this.getContainerView();
                        }

                        @Override
                        public void resetGestureDetection() {
                            GestureListenerManagerImpl gestureListenerManager =
                                    GestureListenerManagerImpl.fromWebContents(mWebContents);
                            if (gestureListenerManager != null) {
                                gestureListenerManager.resetGestureDetection();
                            }
                        }

                        @Override
                        public void handleStylusWritingGestureAction(
                                int id, StylusWritingGestureData gestureData) {
                            if (mNativeImeAdapterAndroid == 0) return;
                            int contentOffsetY =
                                    (int)
                                            mWebContents
                                                    .getRenderCoordinates()
                                                    .getContentOffsetTopPix();
                            gestureData.startRect.y -= contentOffsetY;
                            if (gestureData.endRect != null) {
                                gestureData.endRect.y -= contentOffsetY;
                            }
                            ImeAdapterImplJni.get()
                                    .handleStylusWritingGestureAction(
                                            mNativeImeAdapterAndroid, id, gestureData.serialize());
                        }

                        @Override
                        public void finishComposingText() {
                            ImeAdapterImpl.this.finishComposingText();
                        }
                    };
        }
        return mStylusWritingImeCallback;
    }

    /**
     * Converts bounds from device-independent pixels in viewport space to device pixels in
     * view-content space, clamped to the visible rectangle of the container view.
     *
     * @param left left X coordinate in Blink viewport-relative DIPs
     * @param top top Y coordinate in Blink viewport-relative DIPs
     * @param right right X coordinate in Blink viewport-relative DIPs
     * @param bottom bottom Y coordinate in Blink viewport-relative DIPs
     * @param containerView view to clamp coordinates to
     * @return {@link Rect} with the device pixel equivalents of the provided coordinates in
     *     view-content space, clamped to the visible portion of the container view, or null if the
     *     bounds do not intersect the visible portion of the container view.
     */
    private @Nullable Rect fromViewportDipToViewContentPix(
            float left, float top, float right, float bottom, View containerView) {
        // Get container view's visible area in view-content coordinates.
        // Chrome team trial-and-error has determined that (inconsistently with other View
        // documentation), "top left" in the View#getLocalVisibleRect is in content space rather
        // than viewport space for the view.
        Rect visibleRect = new Rect();
        if (!containerView.getLocalVisibleRect(visibleRect)) {
            return null; // The container is entirely offscreen.
        }

        // Scale bounds to device pixels in Android view coordinates.
        RenderCoordinatesImpl coords = mWebContents.getRenderCoordinates();
        final int topOffset = coords.getContentOffsetTopPixInt(); // Offset for Chrome address bar.
        final float scale = coords.getDeviceScaleFactor();
        Rect bounds =
                new Rect(
                        (int) (left * scale),
                        (int) (top * scale) + topOffset,
                        (int) (right * scale),
                        (int) (bottom * scale) + topOffset);

        // Translate bounds to view-content coordinates by adding Android view scroll. This is a
        // no-op for Chrome (which always reports zero scroll), but will adjust for WebView scroll.
        bounds.offset(containerView.getScrollX(), containerView.getScrollY());

        // Clamp to visible area and return clamped bounds in view-content coordinates.
        if (!bounds.intersect(visibleRect)) {
            return null; // The bounds are entirely offscreen.
        }
        return bounds;
    }

    /**
     * Update the cached CursorAnchorInfo data. This may or may not trigger an update to the
     * platform.
     *
     * @param cursorAnchorInfo the Blink representation of CursorAnchorInfo. Null attributes imply
     *     that no update is needed.
     */
    void updateCursorAnchorInfo(InputCursorAnchorInfo cursorAnchorInfo) {
        View containerView = getContainerView();
        if (containerView == null) {
            return;
        }
        boolean isSelectionMove =
                mCursorAnchorInfoController.updateCursorAnchorInfoData(
                        cursorAnchorInfo, containerView);

        // Request view system keep caret on screen when moved.
        if (isSelectionMove
                && cursorAnchorInfo.insertionMarker != null
                && ContentFeatureList.isAccessibilityMagnificationFollowsFocusEnabled()) {
            // Convert caret bounds from CSS pixels to device pixels relative to root view.
            var caretCss = cursorAnchorInfo.insertionMarker;
            Rect caretPix =
                    fromViewportDipToViewContentPix(
                            caretCss.x,
                            caretCss.y,
                            caretCss.x + caretCss.width,
                            caretCss.y + caretCss.height,
                            containerView);

            if (caretPix != null) {
                // Note: `SDK_INT_FULL` added in `BAKLAVA`, hence two checks.
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.BAKLAVA
                        && Build.VERSION.SDK_INT_FULL >= Build.VERSION_CODES_FULL.BAKLAVA_1) {
                    containerView.requestRectangleOnScreen(
                            caretPix,
                            /* immediate= */ false,
                            View.RECTANGLE_ON_SCREEN_REQUEST_SOURCE_TEXT_CURSOR);
                } else {
                    // Fallback to previous API (where `requestRectangleOnScreen()` calls are
                    // assumed to come from text cursor moves).
                    containerView.requestRectangleOnScreen(caretPix);
                }
            }
        }
    }

    /**
     * This connects the native mojo receiver to its Java implementation. We don't need to keep a
     * reference to the ImeRenderWidgetHost implementation as Mojo will. The implementation does
     * however have a reference to this so that it can call methods on the ImeAdapter.
     *
     * @param nativeHandle the native Mojo receiver's pipe as a native pointer.
     */
    @CalledByNative
    private void bindImeRenderHost(long nativeHandle) {
        if (mBoundImeRenderWidgetHost != null) {
            mBoundImeRenderWidgetHost.close();
            mBoundImeRenderWidgetHost = null;
        }
        MessagePipeHandle handle =
                CoreImpl.getInstance().acquireNativeHandle(nativeHandle).toMessagePipeHandle();
        mBoundImeRenderWidgetHost = new ImeRenderWidgetHostImpl(this, handle);
    }

    /**
     * Notified when a frame has been produced by the renderer and all the associated metadata.
     *
     * @param scaleFactor device scale factor.
     * @param contentOffsetYPix Y offset below the browser controls.
     * @param hasInsertionMarker Whether the insertion marker is visible or not.
     * @param insertionMarkerHorizontal X coordinates (in view-local DIP pixels) of the insertion
     *     marker if it exists. Will be ignored otherwise.
     * @param insertionMarkerTop Y coordinates (in view-local DIP pixels) of the top of the
     *     insertion marker if it exists. Will be ignored otherwise.
     * @param insertionMarkerBottom Y coordinates (in view-local DIP pixels) of the bottom of the
     *     insertion marker if it exists. Will be ignored otherwise.
     */
    @CalledByNative
    private void updateFrameInfo(
            float scaleFactor,
            float contentOffsetYPix,
            boolean hasInsertionMarker,
            boolean isInsertionMarkerVisible,
            float insertionMarkerHorizontal,
            float insertionMarkerTop,
            float insertionMarkerBottom) {
        View containerView = getContainerView();
        if (containerView == null) return;

        mCursorAnchorInfoController.onUpdateFrameInfo(
                scaleFactor,
                contentOffsetYPix,
                hasInsertionMarker,
                isInsertionMarkerVisible,
                insertionMarkerHorizontal,
                insertionMarkerTop,
                insertionMarkerBottom,
                containerView);
    }

    @CalledByNative
    @VisibleForTesting
    void onResizeScrollableViewport(boolean contentsHeightReduced) {
        if (!isValid()) return;
        if (!focusedNodeEditable()) {
            cancelRequestToScrollFocusedEditableNodeIntoView();
            return;
        }
        View containerView = getContainerView();
        if (containerView == null) return;

        if (!contentsHeightReduced) {
            // Note: When the keyboard is shown, the viewport height can grow and shrink as various
            // pieces of state are updated asynchronously. If we're waiting to scroll (non-empty
            // mFocusPreOSKViewportRect), don't scroll yet, but don't cancel the request either.
            // TODO(b/462636368): Avoid excessive churn in the Blink viewport height.
            if (!ContentFeatureMap.isEnabled(
                    ContentInternalFeatures.SCROLL_AFTER_OSK_VIEWPORT_SHRINK_FIX)) {
                cancelRequestToScrollFocusedEditableNodeIntoView();
                return;
            }
            if (!mFocusPreOSKViewportRect.isEmpty()) {
                containerView.getWindowVisibleDisplayFrame(mCurrentDisplayFrameRect);
                if (mCurrentDisplayFrameRect.width() != mFocusPreOSKViewportRect.width()) {
                    cancelRequestToScrollFocusedEditableNodeIntoView();
                    return;
                }
                // Update the baseline when the visible display frame expands (e.g. switching the
                // keyboard to floating mode) so a subsequent re-docking shrink scrolls into view.
                // Non-IME viewport changes such as browser controls do not alter
                // getWindowVisibleDisplayFrame().
                if (isReshrinkScrollEnabled()
                        && mCurrentDisplayFrameRect.height() > mFocusPreOSKViewportRect.height()) {
                    mFocusPreOSKViewportRect.set(mCurrentDisplayFrameRect);
                }
            }
            return;
        }

        // Execute a delayed form focus operation because the OSK was brought up earlier.
        if (!mFocusPreOSKViewportRect.isEmpty()) {
            containerView.getWindowVisibleDisplayFrame(mCurrentDisplayFrameRect);
            if (!mCurrentDisplayFrameRect.equals(mFocusPreOSKViewportRect)) {
                // Only assume the OSK triggered the onSizeChanged if width was preserved.
                if (mCurrentDisplayFrameRect.width() != mFocusPreOSKViewportRect.width()) {
                    cancelRequestToScrollFocusedEditableNodeIntoView();
                    return;
                }
                if (mCurrentDisplayFrameRect.height() < mFocusPreOSKViewportRect.height()) {
                    mWebContents.scrollFocusedEditableNodeIntoView();
                }
                if (isReshrinkScrollEnabled()) {
                    // Keep tracking the display frame so later keyboard growth
                    // (e.g. Gboard Translate) re-scrolls the node into view.
                    mFocusPreOSKViewportRect.set(mCurrentDisplayFrameRect);
                } else {
                    // Legacy: only scroll once per keyboard show.
                    cancelRequestToScrollFocusedEditableNodeIntoView();
                }
            }
        }
    }

    private int getUnderlineColorForSuggestionSpan(SuggestionSpan suggestionSpan) {
        try {
            Method getUnderlineColorMethod = SuggestionSpan.class.getMethod("getUnderlineColor");
            return (int) getUnderlineColorMethod.invoke(suggestionSpan);
        } catch (IllegalAccessException e) {
            return DEFAULT_SUGGESTION_SPAN_COLOR;
        } catch (InvocationTargetException e) {
            return DEFAULT_SUGGESTION_SPAN_COLOR;
        } catch (NoSuchMethodException e) {
            return DEFAULT_SUGGESTION_SPAN_COLOR;
        }
    }

    @CalledByNative
    @VisibleForTesting
    void populateImeTextSpansFromJava(CharSequence text, long imeTextSpans) {
        if (DEBUG_LOGS) {
            Log.i(
                    TAG,
                    "populateImeTextSpansFromJava: text [%s], ime_text_spans [%d]",
                    text,
                    imeTextSpans);
        }
        if (!(text instanceof SpannableString)) return;

        SpannableString spannableString = ((SpannableString) text);
        CharacterStyle[] spans = spannableString.getSpans(0, text.length(), CharacterStyle.class);

        for (CharacterStyle span : spans) {
            final int spanFlags = spannableString.getSpanFlags(span);
            if (span instanceof BackgroundColorSpan) {
                ImeAdapterImplJni.get()
                        .appendBackgroundColorSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(span),
                                spannableString.getSpanEnd(span),
                                ((BackgroundColorSpan) span).getBackgroundColor());
            } else if (span instanceof ForegroundColorSpan) {
                ImeAdapterImplJni.get()
                        .appendForegroundColorSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(span),
                                spannableString.getSpanEnd(span),
                                ((ForegroundColorSpan) span).getForegroundColor());
            } else if (span instanceof UnderlineSpan) {
                ImeAdapterImplJni.get()
                        .appendUnderlineSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(span),
                                spannableString.getSpanEnd(span));
            } else if (span instanceof SuggestionSpan) {
                final SuggestionSpan suggestionSpan = (SuggestionSpan) span;
                // See android.text.Spanned#SPAN_COMPOSING, We are using this flag to determine if
                // we need to remove the SuggestionSpan after IMEs done with composing state.
                final boolean removeOnFinishComposing = (spanFlags & Spanned.SPAN_COMPOSING) != 0;
                // We support all three flags of SuggestionSpans with caveat:
                // - FLAG_EASY_CORRECT, full support.
                // - FLAG_MISSPELLED, full support.
                // - FLAG_AUTO_CORRECTION, no animation support for this flag for
                //   commitCorrection().
                // Note that FLAG_AUTO_CORRECTION has precedence than the other two flags.

                // Other cases:
                // - Some IMEs (e.g. the AOSP keyboard on Jelly Bean) add SuggestionSpans with no
                //   flags set and no underline color to add suggestions to words marked as
                //   misspelled (instead of having the spell checker return the suggestions when
                //   called). We don't support these either.
                final boolean isEasyCorrectSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_EASY_CORRECT) != 0;
                final boolean isMisspellingSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_MISSPELLED) != 0;
                final boolean isGrammarSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_GRAMMAR_ERROR) != 0;
                final boolean isAutoCorrectionSpan =
                        (suggestionSpan.getFlags() & SuggestionSpan.FLAG_AUTO_CORRECTION) != 0;

                if (!isEasyCorrectSpan
                        && !isMisspellingSpan
                        && !isGrammarSpan
                        && !isAutoCorrectionSpan) {
                    continue;
                }

                // Copied from Android's Editor.java so we use the same colors
                // as the native Android text widget.
                final int underlineColor = getUnderlineColorForSuggestionSpan(suggestionSpan);
                final int newAlpha =
                        (int)
                                (Color.alpha(underlineColor)
                                        * SUGGESTION_HIGHLIGHT_BACKGROUND_TRANSPARENCY);
                final int suggestionHighlightColor =
                        (underlineColor & 0x00FFFFFF) + (newAlpha << 24);

                // In native side, we treat FLAG_AUTO_CORRECTION span as kAutocorrect
                // marker with 0 suggestion.
                @ImeTextSpanType.EnumType int type = ImeTextSpanType.SUGGESTION;
                if (isAutoCorrectionSpan) {
                    type = ImeTextSpanType.AUTOCORRECT;
                } else if (isMisspellingSpan) {
                    type = ImeTextSpanType.MISSPELLING_SUGGESTION;
                } else if (isGrammarSpan) {
                    type = ImeTextSpanType.GRAMMAR_SUGGESTION;
                }

                ImeAdapterImplJni.get()
                        .appendSuggestionSpan(
                                imeTextSpans,
                                spannableString.getSpanStart(suggestionSpan),
                                spannableString.getSpanEnd(suggestionSpan),
                                type,
                                removeOnFinishComposing,
                                underlineColor,
                                suggestionHighlightColor,
                                isAutoCorrectionSpan
                                        ? new String[0]
                                        : suggestionSpan.getSuggestions(),
                                /* shouldHideSuggestionMenu= */ !isEasyCorrectSpan);
            }
        }
    }

    @CalledByNative
    private void cancelComposition() {
        if (DEBUG_LOGS) Log.i(TAG, "cancelComposition");
        if (mInputConnection != null) restartInput();
    }

    @CalledByNative
    @VisibleForTesting
    void onConnectedToRenderProcess() {
        if (DEBUG_LOGS) Log.i(TAG, "onConnectedToRenderProcess");
        mIsConnected = true;
        createInputConnectionFactory();
        resetAndHideKeyboard();
    }

    void performSpellCheck() {
        if (!isValid()) return;
        ImeAdapterImplJni.get().performSpellCheck(mNativeImeAdapterAndroid);
    }

    void commitCorrection(CorrectionInfo correctionInfo) {
        if (!isValid()) return;
        if (mAutocorrectManager == null) return;
        mAutocorrectManager.handlePendingCorrection(correctionInfo);
    }

    @Override
    public void appendAutocorrectUnderlineSpan(int start, int end) {
        if (!isValid()) return;
        if (mAutocorrectManager == null) return;
        if (DEBUG_LOGS) {
            Log.i(TAG, "appendAutocorrectUnderlineSpan: start=[%d], end=[%d]", start, end);
        }
        ImeAdapterImplJni.get()
                .appendAutocorrectUnderlineSpan(mNativeImeAdapterAndroid, start, end);
    }

    @Override
    public void clearAllAutocorrectUnderlineSpans() {
        if (!isValid()) return;
        if (mAutocorrectManager == null) return;
        if (DEBUG_LOGS) Log.i(TAG, "clearAllAutocorrectUnderlineSpans");
        ImeAdapterImplJni.get().clearAllAutocorrectUnderlineSpans(mNativeImeAdapterAndroid);
    }

    @NativeMethods
    interface Natives {
        long create(@JniType("WebContents*") WebContents webContents);

        void initialize(long nativeImeAdapterAndroid);

        boolean sendKeyEvent(
                long nativeImeAdapterAndroid,
                @Nullable KeyEvent event,
                int type,
                int modifiers,
                long timestampMs,
                int keyCode,
                int scanCode,
                boolean isSystemKey,
                int unicodeChar);

        void appendUnderlineSpan(long spanPtr, int start, int end);

        void appendBackgroundColorSpan(long spanPtr, int start, int end, int backgroundColor);

        void appendForegroundColorSpan(long spanPtr, int start, int end, int backgroundColor);

        void appendSuggestionSpan(
                long spanPtr,
                int start,
                int end,
                @ImeTextSpanType.EnumType int type,
                boolean removeOnFinishComposing,
                int underlineColor,
                int suggestionHighlightColor,
                String[] suggestions,
                boolean shouldHideSuggestionMenu);

        void setComposingText(
                long nativeImeAdapterAndroid,
                ImeAdapterImpl self,
                CharSequence text,
                String textStr,
                int newCursorPosition,
                boolean isTextSuggestionSelected);

        void commitText(
                long nativeImeAdapterAndroid,
                ImeAdapterImpl self,
                CharSequence text,
                String textStr,
                int newCursorPosition);

        void replaceText(
                long nativeImeAdapterAndroid,
                ImeAdapterImpl self,
                int start,
                int end,
                CharSequence text,
                String textStr,
                int newCursorPosition);

        boolean insertMediaFromBytes(
                long nativeImeAdapterAndroid,
                int renderProcessId,
                int renderFrameId,
                byte[] bytes,
                String extension);

        void finishComposingText(long nativeImeAdapterAndroid);

        void setEditableSelectionOffsets(long nativeImeAdapterAndroid, int start, int end);

        void setComposingRegion(long nativeImeAdapterAndroid, int start, int end);

        void deleteSurroundingText(long nativeImeAdapterAndroid, int before, int after);

        void deleteSurroundingTextInCodePoints(long nativeImeAdapterAndroid, int before, int after);

        boolean requestTextInputStateUpdate(long nativeImeAdapterAndroid);

        void requestCursorUpdate(
                long nativeImeAdapterAndroid, boolean immediateRequest, boolean monitorRequest);

        void advanceFocusForIME(long nativeImeAdapterAndroid, int focusType);

        String[] getSupportedMimeTypes(long nativeImeAdapterAndroid);

        // Stylus Writing
        void handleStylusWritingGestureAction(
                long nativeImeAdapterAndroid, int id, ByteBuffer gestureData);

        void cancelPreviewGesture(long nativeImeAdapterAndroid);

        void performSpellCheck(long nativeImeAdapterAndroid);

        void appendAutocorrectUnderlineSpan(long nativeImeAdapterAndroid, int start, int end);

        void clearAllAutocorrectUnderlineSpans(long nativeImeAdapterAndroid);
    }
}
