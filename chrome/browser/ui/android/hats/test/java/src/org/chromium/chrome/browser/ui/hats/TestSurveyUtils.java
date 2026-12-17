// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.ui.hats;

import android.app.Activity;
import android.content.Context;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.junit.rules.TestRule;
import org.junit.runner.Description;
import org.junit.runners.model.Statement;

import org.chromium.base.ThreadUtils;
import org.chromium.base.shared_preferences.SharedPreferencesManager;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabmodel.TabModelSelector;

import java.util.Map;

/** Util class for survey related testing. */
public class TestSurveyUtils {
    public static final String TRIGGER_ID_PARAM_NAME = "en_site_id";
    public static final String TEST_TRIGGER_ID_FOO = "test_trigger_id_foo";

    /**
     * Assume a test SurveyConfig exists for trigger with given PSD. Use to bypass survey config
     * parsing from native.
     */
    public static void setTestSurveyConfigForTrigger(
            String trigger, String[] psdBitFields, String[] psdStringFields) {
        SurveyConfig.setSurveyConfigForTesting(
                new SurveyConfig(
                        trigger,
                        TEST_TRIGGER_ID_FOO,
                        1.0f,
                        false,
                        psdBitFields,
                        psdStringFields,
                        RequestedBrowserType.REGULAR,
                        ProfileAgeRequirement.ANY_AGE));
    }

    /** Sets the flag that determines if we should forcefully use the testing configuration. */
    public static void setSurveyConfigForceUsingTestingConfig(boolean shouldForce) {
        SurveyConfig.setSurveyConfigForceUsingTestingConfig(shouldForce);
    }

    /**
     * Force survey to show if SurveyClientImpl is used in test. This will bypass the throttler
     * check in the background.
     */
    static void forceShowSurveyForTesting(Boolean doForce) {
        SurveyClientImpl.setForceShowSurveyForTesting(doForce);
    }

    static TestSurveyFactory setUpTestSurveyFactory() {
        TestSurveyFactory factory = ThreadUtils.runOnUiThreadBlocking(TestSurveyFactory::new);
        SurveyClientFactory.setInstanceForTesting(factory);
        return factory;
    }

    /**
     * Create a test-only survey component. In test environment:
     *  - The survey throttler check will be ignored and always pass.
     *  - Crash upload will be allowed all the time.
     */
    public static class TestSurveyComponentRule implements TestRule {
        private TestSurveyFactory mTestSurveyFactory;

        /** Return the trigger ID of the last shown survey. */
        public String getLastShownTriggerId() {
            return mTestSurveyFactory.getLastShownTriggerId();
        }

        /** Return the set of PSD of the last shown survey. */
        public Map<String, String> getLastShownSurveyPsd() {
            return mTestSurveyFactory.getLastShownSurveyPsd();
        }

        /** Return whether the given trigger ID has been attempted to show. */
        public boolean isPromptShownForTriggerId(String triggerId) {
            return mTestSurveyFactory.isPromptShownForTriggerId(triggerId);
        }

        @Override
        public Statement apply(Statement base, Description description) {
            return new Statement() {
                @Override
                public void evaluate() throws Throwable {
                    mTestSurveyFactory = setUpTestSurveyFactory();
                    try {
                        base.evaluate();
                    } finally {
                        mTestSurveyFactory.clearMetadata();
                        mTestSurveyFactory = null;
                    }
                }
            };
        }
    }

    /** Test impl of factory that generate SurveyClient using test set up. */
    static class TestSurveyFactory extends SurveyClientFactory {
        private final AlwaysSucceedSurveyController mTestController;
        private @Nullable SharedPreferencesManager mMetadata;

        TestSurveyFactory() {
            super(null);
            mTestController = new AlwaysSucceedSurveyController();
            mCrashUploadPermissionSupplier.set(true);

            SurveyMetadata.setDateForTesting(1);
        }

        /** Return the trigger ID of the last shown survey. */
        String getLastShownTriggerId() {
            return mTestController.mLastShownTriggerId;
        }

        /** Return the set of PSD of the last shown survey. */
        Map<String, String> getLastShownSurveyPsd() {
            return mTestController.mLastShownSurveyPsd;
        }

        boolean isPromptShownForTriggerId(String triggerId) {
            return mMetadata != null
                    && mMetadata.contains(
                            SurveyMetadata.KEY_PREFIX_DATE_PROMPT_DISPLAYED + triggerId);
        }

        void clearMetadata() {
            if (mMetadata != null) {
                mMetadata.getEditor().clear().apply();
                mMetadata = null;
            }
        }

        @Override
        @Nullable
        public SurveyClient createClient(
                @NonNull SurveyConfig config,
                @NonNull SurveyUiDelegate uiDelegate,
                Profile profile,
                TabModelSelector tabModelSelector) {
            SharedPreferencesManager store =
                    SurveyMetadata.getSharedPrefs(profile.getOriginalProfile());
            if (mMetadata == null) {
                store.getEditor().clear().apply();
                mMetadata = store;
            } else {
                assert mMetadata == store : "TestSurveyFactory only supports one profile.";
            }
            return new SurveyClientImpl(
                    config,
                    uiDelegate,
                    mTestController,
                    mCrashUploadPermissionSupplier,
                    profile,
                    tabModelSelector);
        }
    }

    private static class AlwaysSucceedSurveyController implements SurveyController {
        String mLastShownTriggerId;
        Map<String, String> mLastShownSurveyPsd;

        @Override
        public void downloadSurvey(
                Context context,
                String triggerId,
                Runnable onSuccessRunnable,
                Runnable onFailureRunnable) {
            onSuccessRunnable.run();
        }

        @Override
        public void showSurveyIfAvailable(
                Activity activity,
                String triggerId,
                int displayLogoResId,
                @Nullable ActivityLifecycleDispatcher lifecycleDispatcher,
                @Nullable Map<String, String> psd) {
            mLastShownTriggerId = triggerId;
            mLastShownSurveyPsd = psd;
        }

        @Override
        public boolean isSurveyExpired(String triggerId) {
            return false;
        }

        @Override
        public void destroy() {
            mLastShownTriggerId = null;
            mLastShownSurveyPsd = null;
        }
    }

    /** Test implementation of a SurveyController. */
    static class TestSurveyController implements SurveyController {
        private String mShownSurveyTriggerId;
        private SurveyEntry mSurveyEntry;

        @Override
        public void downloadSurvey(
                Context context,
                String triggerId,
                Runnable onSuccessRunnable,
                Runnable onFailureRunnable) {
            assert mSurveyEntry == null;
            mSurveyEntry = new SurveyEntry(triggerId, onSuccessRunnable, onFailureRunnable);
        }

        @Override
        public void showSurveyIfAvailable(
                Activity activity,
                String triggerId,
                int displayLogoResId,
                @Nullable ActivityLifecycleDispatcher lifecycleDispatcher,
                @Nullable Map<String, String> psd) {
            assert triggerId.equals(mSurveyEntry.triggerId) : "Survey not downloaded yet.";
            assert mShownSurveyTriggerId == null : "Survey already shown: " + mShownSurveyTriggerId;

            mShownSurveyTriggerId = triggerId;
        }

        @Override
        public boolean isSurveyExpired(String triggerId) {
            assert triggerId.equals(mSurveyEntry.triggerId);
            return mSurveyEntry.isExpired;
        }

        @Override
        public void destroy() {
            mSurveyEntry = null;
            mShownSurveyTriggerId = null;
        }

        /** Simulate download being successful with a given survey. */
        public void simulateDownloadFinished(String triggerId, boolean succeed) {
            assert mSurveyEntry != null && triggerId.equals(mSurveyEntry.triggerId);

            Runnable callback =
                    succeed ? mSurveyEntry.onSuccessRunnable : mSurveyEntry.onFailureRunnable;
            callback.run();
        }

        public void simulateSurveyExpired(String triggerId) {
            assert mSurveyEntry != null && triggerId.equals(mSurveyEntry.triggerId);
            mSurveyEntry.isExpired = true;
        }

        /** Whether the given survey is shown. */
        public boolean isSurveyShown(String triggerId) {
            return triggerId.equals(mShownSurveyTriggerId);
        }

        /** Whether there are any survey being downloaded. */
        public boolean hasSurveyDownloadInQueue() {
            return mSurveyEntry != null;
        }

        private static class SurveyEntry {
            public final String triggerId;
            public final Runnable onSuccessRunnable;
            public final Runnable onFailureRunnable;

            public boolean isShown;
            public boolean isExpired;

            SurveyEntry(String triggerId, Runnable onSuccessRunnable, Runnable onFailureRunnable) {
                this.triggerId = triggerId;
                this.onSuccessRunnable = onSuccessRunnable;
                this.onFailureRunnable = onFailureRunnable;
            }
        }
    }

    /** Test implementation of a SurveyUiDelegate. */
    static class TestSurveyUiDelegate implements SurveyUiDelegate {
        private Runnable mOnSurveyAcceptedCallable;
        private Runnable mOnSurveyDeclinedCallable;
        private Runnable mOnSurveyPresentationFailedCallable;

        private boolean mIsShowing;
        private boolean mPresentationWillFail;

        @Override
        public void showSurveyInvitation(
                Runnable onSurveyAccepted,
                Runnable onSurveyDeclined,
                Runnable onSurveyPresentationFailed) {
            mOnSurveyAcceptedCallable = onSurveyAccepted;
            mOnSurveyDeclinedCallable = onSurveyDeclined;
            mOnSurveyPresentationFailedCallable = onSurveyPresentationFailed;

            if (mPresentationWillFail) {
                mOnSurveyPresentationFailedCallable.run();
            } else {
                mIsShowing = true;
            }
        }

        @Override
        public void dismiss() {
            if (mOnSurveyDeclinedCallable == null) return;
            mIsShowing = false;
            mOnSurveyDeclinedCallable.run();
        }

        public void acceptSurvey() {
            assert mOnSurveyAcceptedCallable != null;
            mIsShowing = false;
            mOnSurveyAcceptedCallable.run();
        }

        public boolean isShowing() {
            return mIsShowing;
        }

        public void setPresentationWillFail() {
            mPresentationWillFail = true;
        }
    }
}
