// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.ui;

import static org.chromium.build.NullUtil.assumeNonNull;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.text.SpannableString;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.style.ClickableSpan;
import android.view.View;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.JniRepeatingCallback;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.ui.bubble.BubbleAnchor;
import org.chromium.ui.bubble.BubbleAnchorSlot;
import org.chromium.ui.bubble.BubbleManager;
import org.chromium.ui.bubble.BubbleManagerProvider;
import org.chromium.ui.bubble.BubbleSpec;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modaldialog.ModalDialogProperties;
import org.chromium.ui.modelutil.PropertyModel;

import java.util.ArrayList;

@JNINamespace("ui")
@NullMarked
public class ModalDialogWrapper implements ModalDialogProperties.Controller {
    @JniType("::ui::ModalDialogWrapper")
    interface NativeModalDialogWrapper extends JniTypeToken {}

    /** The native-side counterpart of this class */
    private @Nullable JniRawPtr<NativeModalDialogWrapper> mNativeDelegatePtr;

    private final @Nullable ModalDialogManager mModalDialogManager;
    private final WindowAndroid mWindow;
    private boolean mIsBubble;
    private @Nullable BubbleManager mBubbleManager;
    private @Nullable PropertyModel mActiveModel;

    private final PropertyModel.Builder mPropertyModelBuilder;

    private final @Nullable Context mContext;

    private final ArrayList<JniRepeatingCallback> mLinkCallbacks = new ArrayList<>();

    @CalledByNative
    static ModalDialogWrapper create(
            JniRawPtr<NativeModalDialogWrapper> nativeDelegatePtr, WindowAndroid window) {
        return new ModalDialogWrapper(nativeDelegatePtr, window);
    }

    @CalledByNative
    static boolean canShowBubble(WindowAndroid window) {
        return BubbleManagerProvider.from(window) != null;
    }

    @CalledByNative
    void clearNativePtr() {
        assert mNativeDelegatePtr != null;
        for (JniRepeatingCallback callback : mLinkCallbacks) {
            callback.destroy();
        }
        mLinkCallbacks.clear();
        mBubbleManager = null;
        mActiveModel = null;
        mNativeDelegatePtr.release();
        mNativeDelegatePtr = null;
    }

    private ModalDialogWrapper(
            JniRawPtr<NativeModalDialogWrapper> nativeDelegatePtr, WindowAndroid window) {
        mNativeDelegatePtr = nativeDelegatePtr;
        mWindow = window;
        mModalDialogManager = window.getModalDialogManager();
        mContext = window.getContext().get();
        mPropertyModelBuilder =
                new PropertyModel.Builder(ModalDialogProperties.ALL_KEYS)
                        .with(ModalDialogProperties.CONTROLLER, this);
    }

    public PropertyModel getPropertyModel() {
        return mPropertyModelBuilder.build();
    }

    @CalledByNative
    boolean showBubble(
            @BubbleAnchorSlot int anchorSlot,
            int rectLeftDp,
            int rectTopDp,
            int rectRightDp,
            int rectBottomDp,
            boolean hasRect,
            boolean cancelOnTouchOutside,
            boolean dismissOnNarrowResize,
            boolean tabScoped) {
        BubbleManager bubbleManager = BubbleManagerProvider.from(mWindow);
        if (bubbleManager == null) return false;

        BubbleAnchor anchor =
                hasRect
                        ? BubbleAnchor.fromWindowRectDp(
                                new Rect(rectLeftDp, rectTopDp, rectRightDp, rectBottomDp))
                        : BubbleAnchor.fromSlot(anchorSlot);
        BubbleSpec spec =
                new BubbleSpec.Builder(anchor)
                        .setDismissOnNarrowResize(dismissOnNarrowResize)
                        .setTabScoped(tabScoped)
                        .build();
        mPropertyModelBuilder.with(
                ModalDialogProperties.CANCEL_ON_TOUCH_OUTSIDE, cancelOnTouchOutside);
        mIsBubble = true;
        mBubbleManager = bubbleManager;
        mActiveModel = getPropertyModel();
        bubbleManager.showBubble(mActiveModel, spec);
        return true;
    }

    @CalledByNative
    void dismissBubble() {
        if (mBubbleManager != null && mActiveModel != null) {
            mBubbleManager.dismissBubble(mActiveModel, DialogDismissalCause.DISMISSED_BY_NATIVE);
        }
    }

    @CalledByNative
    private void withTitleAndButtons(
            @JniType("std::u16string") String title,
            @Nullable @JniType("std::optional<std::u16string>") String positiveButton,
            @Nullable @JniType("std::optional<std::u16string>") String negativeButton,
            int buttonStyles) {
        mPropertyModelBuilder
                .with(ModalDialogProperties.TITLE, title)
                .with(ModalDialogProperties.POSITIVE_BUTTON_TEXT, positiveButton)
                .with(ModalDialogProperties.NEGATIVE_BUTTON_TEXT, negativeButton)
                .with(ModalDialogProperties.BUTTON_STYLES, buttonStyles);
    }

    @CalledByNative
    private void withTitleIcon(@JniType("SkBitmap") Bitmap iconBitmap) {
        if (mContext == null) return;
        Drawable iconDrawable = new BitmapDrawable(mContext.getResources(), iconBitmap);
        mPropertyModelBuilder.with(ModalDialogProperties.TITLE_ICON, iconDrawable);
    }

    /**
     * Sets the message paragraphs building from text spans.
     *
     * @param paragraphSpans A 2D array of strings. The outer array represents paragraphs. Each
     *     inner array contains the text for each span within that paragraph.
     * @param paragraphCallbacks A 2D array of JniRepeatingCallback objects with the exact same
     *     dimensions as {@code paragraphSpans}. For each text span, this array holds either null
     *     for plain text, or a callback for a clickable link.
     */
    @CalledByNative
    private void withMessageParagraphs(
            @JniType("std::vector<std::vector<std::u16string>>") String[][] paragraphSpans,
            @JniType("std::vector<std::vector<base::RepeatingClosure>>")
                    JniRepeatingCallback<@Nullable Void>[][] paragraphCallbacks) {
        ArrayList<CharSequence> charSequences = new ArrayList<>();
        for (int i = 0; i < paragraphSpans.length; i++) {
            SpannableStringBuilder paragraphBuilder = new SpannableStringBuilder();
            String[] spans = paragraphSpans[i];
            JniRepeatingCallback<@Nullable Void>[] callbacks = assumeNonNull(paragraphCallbacks[i]);
            assert spans.length == callbacks.length
                    : "ModalDialogWrapper.withMessageParagraphs() received invalid inputs:"
                            + " paragraphSpans and paragraphCallbacks did not have the same"
                            + " dimension";

            for (int j = 0; j < spans.length; j++) {
                String text = spans[j];
                JniRepeatingCallback<@Nullable Void> callback = callbacks[j];

                if (callback == null) {
                    paragraphBuilder.append(text);
                } else {
                    mLinkCallbacks.add(callback);
                    SpannableString clickableText = new SpannableString(text);
                    clickableText.setSpan(
                            new ClickableSpan() {
                                @Override
                                public void onClick(View view) {
                                    callback.onResult(null);
                                }
                            },
                            0,
                            text.length(),
                            Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                    paragraphBuilder.append(clickableText);
                }
            }
            charSequences.add(paragraphBuilder);
        }

        mPropertyModelBuilder.with(ModalDialogProperties.MESSAGE_PARAGRAPHS, charSequences);
    }

    @CalledByNative
    private void withMenuItems(
            @JniType("std::vector<SkBitmap>") Bitmap[] icons,
            @JniType("std::vector<std::u16string>") String[] texts) {
        if (mContext == null) return;
        assert icons.length == texts.length
                : "Menu item icons and texts must have the same length.";

        ArrayList<ModalDialogProperties.ModalDialogMenuItem> menuItems = new ArrayList<>();
        for (int i = 0; i < icons.length; i++) {
            final int index = i;
            Drawable iconDrawable = new BitmapDrawable(mContext.getResources(), icons[i]);
            Runnable callback =
                    () -> {
                        if (mNativeDelegatePtr == null) return;
                        ModalDialogWrapperJni.get().menuItemClicked(mNativeDelegatePtr, index);
                    };
            menuItems.add(
                    new ModalDialogProperties.ModalDialogMenuItem(
                            iconDrawable, texts[i], callback));
        }
        mPropertyModelBuilder.with(ModalDialogProperties.MENU_ITEMS, menuItems);
    }

    @CalledByNative
    private void withCheckbox(@JniType("std::u16string") String text, boolean isChecked) {
        mPropertyModelBuilder.with(ModalDialogProperties.CHECKBOX_TEXT, text);
        mPropertyModelBuilder.with(ModalDialogProperties.CHECKBOX_CHECKED, isChecked);
    }

    @Override
    public void onCheckboxChecked(boolean isChecked) {
        if (mNativeDelegatePtr == null) return;
        ModalDialogWrapperJni.get().checkboxToggled(mNativeDelegatePtr, isChecked);
    }

    @Override
    public void onClick(PropertyModel model, int buttonType) {
        @DialogDismissalCause
        int dismissalCause =
                buttonType == ModalDialogProperties.ButtonType.POSITIVE
                        ? DialogDismissalCause.POSITIVE_BUTTON_CLICKED
                        : DialogDismissalCause.NEGATIVE_BUTTON_CLICKED;
        if (mIsBubble) {
            if (mBubbleManager != null) {
                mBubbleManager.dismissBubble(model, dismissalCause);
            }
            return;
        }
        if (mModalDialogManager != null) {
            mModalDialogManager.dismissDialog(model, dismissalCause);
        }
    }

    @Override
    public void onDismiss(PropertyModel model, @DialogDismissalCause int dismissalCause) {
        if (mNativeDelegatePtr == null) return;

        mBubbleManager = null;
        mActiveModel = null;

        switch (dismissalCause) {
            case DialogDismissalCause.POSITIVE_BUTTON_CLICKED:
                ModalDialogWrapperJni.get().positiveButtonClicked(mNativeDelegatePtr);
                break;
            case DialogDismissalCause.NEGATIVE_BUTTON_CLICKED:
                ModalDialogWrapperJni.get().negativeButtonClicked(mNativeDelegatePtr);
                break;
            default:
                ModalDialogWrapperJni.get().dismissed(mNativeDelegatePtr, dismissalCause);
                break;
        }
        for (JniRepeatingCallback callback : mLinkCallbacks) {
            callback.destroy();
        }
        mLinkCallbacks.clear();
        ModalDialogWrapperJni.get().destroy(mNativeDelegatePtr);
    }

    @NativeMethods
    interface Natives {
        void positiveButtonClicked(JniPtr<NativeModalDialogWrapper> self);

        void negativeButtonClicked(JniPtr<NativeModalDialogWrapper> self);

        void checkboxToggled(JniPtr<NativeModalDialogWrapper> self, boolean isChecked);

        void menuItemClicked(JniPtr<NativeModalDialogWrapper> self, int index);

        void dismissed(
                JniPtr<NativeModalDialogWrapper> self, @DialogDismissalCause int dismissalCause);

        void destroy(JniPtr<NativeModalDialogWrapper> self);
    }
}
