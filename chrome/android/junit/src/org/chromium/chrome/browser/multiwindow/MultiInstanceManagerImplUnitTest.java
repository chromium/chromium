// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multiwindow;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.when;

import android.app.Activity;

import androidx.test.ext.junit.rules.ActivityScenarioRule;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.supplier.ObservableSuppliers;
import org.chromium.base.supplier.SettableMonotonicObservableSupplier;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.UserActionTester;
import org.chromium.chrome.R;
import org.chromium.chrome.browser.app.tabmodel.TabModelOrchestrator;
import org.chromium.chrome.browser.flags.ChromeFeatureList;
import org.chromium.chrome.browser.incognito.IncognitoUtils;
import org.chromium.chrome.browser.incognito.IncognitoUtilsJni;
import org.chromium.chrome.browser.lifecycle.ActivityLifecycleDispatcher;
import org.chromium.chrome.browser.multiwindow.MultiInstanceManager.NewWindowAppSource;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.profiles.ProfileManager;
import org.chromium.chrome.browser.tab.Tab;
import org.chromium.chrome.browser.tabmodel.TabModel;
import org.chromium.chrome.browser.tabmodel.TabModelSelectorBase;
import org.chromium.components.browser_ui.widget.MenuOrKeyboardActionController;
import org.chromium.ui.base.TestActivity;

import java.util.Collections;

/** Unit tests for {@link MultiInstanceManagerImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
public class MultiInstanceManagerImplUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Rule
    public ActivityScenarioRule<TestActivity> mActivityScenarioRule =
            new ActivityScenarioRule<>(TestActivity.class);

    @Mock private MultiWindowModeStateDispatcher mMultiWindowModeStateDispatcher;
    @Mock private ActivityLifecycleDispatcher mActivityLifecycleDispatcher;
    @Mock private MenuOrKeyboardActionController mMenuOrKeyboardActionController;
    @Mock private TabModelSelectorBase mTabModelSelector;
    @Mock private TabModel mTabModel;
    @Mock private Profile mProfile;
    @Mock private Profile mIncognitoProfile;
    @Mock private IncognitoUtils.Natives mIncognitoUtilsJniMock;
    @Mock private MultiInstanceOrchestrator mMockMultiInstanceOrchestrator;
    @Mock private TabModelOrchestrator mTabModelOrchestrator;
    @Mock private Tab mTab;

    private Activity mActivity;
    private UserActionTester mUserActionTester;

    private final SettableMonotonicObservableSupplier<TabModelOrchestrator>
            mTabModelOrchestratorSupplier = ObservableSuppliers.createMonotonic();

    @Before
    public void setUp() {
        mActivityScenarioRule.getScenario().onActivity(activity -> mActivity = activity);
        IncognitoUtilsJni.setInstanceForTesting(mIncognitoUtilsJniMock);
        ProfileManager.setLastUsedProfileForTesting(mProfile);
        MultiInstanceOrchestratorFactory.setInstanceForTesting(mMockMultiInstanceOrchestrator);
        mUserActionTester = new UserActionTester();
    }

    @After
    public void tearDown() {
        mUserActionTester.tearDown();
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testCreateNewWindow_ForcedIncognito() {
        when(mIncognitoUtilsJniMock.getIncognitoModeForced(any())).thenReturn(true);
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        when(mProfile.getOrCreatePrimaryOtrProfile()).thenReturn(mIncognitoProfile);
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);

        MultiInstanceManagerImpl multiInstanceManager = createMultiInstanceManager();

        assertTrue(multiInstanceManager.handleMenuOrKeyboardAction(R.id.new_window_menu_id, true));

        verify(mMockMultiInstanceOrchestrator)
                .createNewWindow(
                        eq(mActivity),
                        /* profile= */ eq(mIncognitoProfile),
                        /* additionalIntentExtras= */ isNull(),
                        /* startActivityOptions= */ isNull(),
                        /* source= */ eq(NewWindowAppSource.MENU));
        assertEquals(1, mUserActionTester.getActionCount("MobileMenuNewWindow"));
    }

    @Test
    public void testCreateNewWindow_FromKeyboardShortcut_DoesNotRecordMenuAction() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        when(mTabModelSelector.getCurrentModel()).thenReturn(mTabModel);
        when(mTabModel.getProfile()).thenReturn(mProfile);
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);

        MultiInstanceManagerImpl multiInstanceManager = createMultiInstanceManager();

        assertTrue(
                multiInstanceManager.handleMenuOrKeyboardAction(
                        R.id.new_window_menu_id, /* fromMenu= */ false));

        verify(mMockMultiInstanceOrchestrator)
                .createNewWindow(
                        eq(mActivity),
                        /* profile= */ eq(mProfile),
                        /* additionalIntentExtras= */ isNull(),
                        /* startActivityOptions= */ isNull(),
                        /* source= */ eq(NewWindowAppSource.KEYBOARD_SHORTCUT));
        assertEquals(0, mUserActionTester.getActionCount("MobileMenuNewWindow"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testCreateNewWindow_OrchestratorNull_Aborts() {
        MultiInstanceManagerImpl multiInstanceManager = createMultiInstanceManager();

        assertTrue(multiInstanceManager.handleMenuOrKeyboardAction(R.id.new_window_menu_id, true));

        verifyNoInteractions(mMockMultiInstanceOrchestrator);
        assertEquals(0, mUserActionTester.getActionCount("MobileMenuNewWindow"));
    }

    @Test
    @EnableFeatures(ChromeFeatureList.INCOGNITO_MODE_FORCED_ANDROID)
    public void testCreateNewWindow_ProfileNull_Aborts() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(null);
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);

        MultiInstanceManagerImpl multiInstanceManager = createMultiInstanceManager();

        assertTrue(multiInstanceManager.handleMenuOrKeyboardAction(R.id.new_window_menu_id, true));

        verifyNoInteractions(mMockMultiInstanceOrchestrator);
        assertEquals(0, mUserActionTester.getActionCount("MobileMenuNewWindow"));
    }

    @Test
    public void testMoveToOtherWindow_recordsUserActionOnlyFromMenu() {
        when(mTabModelOrchestrator.getTabModelSelector()).thenReturn(mTabModelSelector);
        mTabModelOrchestratorSupplier.set(mTabModelOrchestrator);
        MultiInstanceManagerImpl multiInstanceManager = createMultiInstanceManager();

        when(mTabModelSelector.getCurrentTab()).thenReturn(null);
        assertTrue(
                multiInstanceManager.handleMenuOrKeyboardAction(
                        R.id.move_to_other_window_menu_id, /* fromMenu= */ true));
        assertEquals(0, mUserActionTester.getActionCount("MobileMenuMoveToOtherWindow"));
        verifyNoInteractions(mMockMultiInstanceOrchestrator);

        when(mTabModelSelector.getCurrentTab()).thenReturn(mTab);
        assertTrue(
                multiInstanceManager.handleMenuOrKeyboardAction(
                        R.id.move_to_other_window_menu_id, /* fromMenu= */ false));
        assertEquals(0, mUserActionTester.getActionCount("MobileMenuMoveToOtherWindow"));
        verify(mMockMultiInstanceOrchestrator)
                .moveTabsToOtherWindow(
                        Collections.singletonList(mTab), NewWindowAppSource.KEYBOARD_SHORTCUT);

        assertTrue(
                multiInstanceManager.handleMenuOrKeyboardAction(
                        R.id.move_to_other_window_menu_id, /* fromMenu= */ true));
        assertEquals(1, mUserActionTester.getActionCount("MobileMenuMoveToOtherWindow"));
        verify(mMockMultiInstanceOrchestrator)
                .moveTabsToOtherWindow(Collections.singletonList(mTab), NewWindowAppSource.MENU);
    }

    private MultiInstanceManagerImpl createMultiInstanceManager() {
        return new MultiInstanceManagerImpl(
                mActivity,
                mTabModelOrchestratorSupplier,
                mMultiWindowModeStateDispatcher,
                mActivityLifecycleDispatcher,
                mMenuOrKeyboardActionController);
    }
}
