// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.autofill;

import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;

import android.app.Activity;
import android.content.Context;
import android.content.res.Resources;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.autofill.AutofillSaveCardPromptBase.AutofillSaveCardPromptBaseDelegate;
import org.chromium.ui.base.TestActivity;
import org.chromium.ui.modaldialog.DialogDismissalCause;
import org.chromium.ui.modaldialog.ModalDialogManager;
import org.chromium.ui.modelutil.PropertyModel;

/** Unit tests for {@link AutofillSaveCardPromptBase}. */
@RunWith(BaseRobolectricTestRunner.class)
public class AutofillSaveCardPromptBaseTest {
    private static final class TestAutofillSaveCardPrompt extends AutofillSaveCardPromptBase {
        TestAutofillSaveCardPrompt(Context context, AutofillSaveCardPromptBaseDelegate delegate) {
            super(
                    context,
                    delegate,
                    /* contentLayoutId= */ Resources.ID_NULL,
                    /* customTitleLayoutId= */ Resources.ID_NULL,
                    /* title= */ "Title",
                    /* titleIcon= */ Resources.ID_NULL,
                    /* confirmButtonLabel= */ "Confirm",
                    /* filledConfirmButton= */ false);
        }

        @Override
        public void onClick(PropertyModel model, int buttonType) {}

        @Override
        public void onDismiss(PropertyModel model, int dismissalCause) {}
    }

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private AutofillSaveCardPromptBaseDelegate mDelegate;
    @Mock private ModalDialogManager mModalDialogManager;

    private ActivityController<TestActivity> mActivityController;
    private Activity mActivity;
    private TestAutofillSaveCardPrompt mPrompt;

    @Before
    public void setUp() {
        mActivityController = Robolectric.buildActivity(TestActivity.class).setup();
        mActivity = mActivityController.get();
        mActivity.setTheme(R.style.Theme_BrowserUI_DayNight);
        mPrompt = new TestAutofillSaveCardPrompt(mActivity, mDelegate);
    }

    @After
    public void tearDown() {
        if (mActivity != null && !mActivity.isDestroyed()) {
            mActivityController.destroy();
        }
    }

    @Test
    public void testDismiss_BeforeShow_IsNoOp() {
        // Should not throw.
        mPrompt.dismiss(DialogDismissalCause.DISMISSED_BY_NATIVE);
    }

    @Test
    public void testDismiss_AfterShowWithNullModalDialogManager_IsNoOp() {
        mPrompt.show(mActivity, /* modalDialogManager= */ null);
        // Should not throw.
        mPrompt.dismiss(DialogDismissalCause.DISMISSED_BY_NATIVE);
    }

    @Test
    public void testDismiss_AfterShowWithNullActivity_IsNoOp() {
        mPrompt.show(/* activity= */ null, mModalDialogManager);
        mPrompt.dismiss(DialogDismissalCause.DISMISSED_BY_NATIVE);
        verifyNoInteractions(mModalDialogManager);
    }

    @Test
    public void testDismiss_AfterShow_DismissesModalDialog() {
        mPrompt.show(mActivity, mModalDialogManager);
        mPrompt.dismiss(DialogDismissalCause.DISMISSED_BY_NATIVE);

        verify(mModalDialogManager)
                .dismissDialog(mPrompt.mDialogModel, DialogDismissalCause.DISMISSED_BY_NATIVE);
    }
}
