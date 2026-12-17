// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.educational_tip;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.chrome.browser.educational_tip.two_cell.EducationalTipModuleTwoCellBuilder;
import org.chromium.chrome.browser.magic_stack.ModuleDelegate.ModuleType;
import org.chromium.chrome.browser.magic_stack.ModuleRegistry;
import org.chromium.chrome.browser.setup_list.SetupListManager;
import org.chromium.chrome.browser.setup_list.SetupListModuleUtils;

import java.util.Collection;
import java.util.HashSet;
import java.util.List;

/** Test relating to {@link HomeTipsModulesProvider} */
@RunWith(BaseRobolectricTestRunner.class)
public class HomeTipsModulesProviderUnitTest {
    @Rule
    public final MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);

    @Mock private ModuleRegistry mModuleRegistry;
    @Mock private EducationTipModuleActionDelegate mActionDelegate;
    @Mock private SetupListManager mSetupListManager;

    @Before
    public void setUp() {
        SetupListManager.setInstanceForTesting(mSetupListManager);
    }

    @Test
    public void testRegisterTipModules_TwoCell() {
        when(mSetupListManager.isSetupListActive()).thenReturn(true);
        when(mSetupListManager.shouldShowTwoCellLayout()).thenReturn(true);

        HomeTipsModulesProvider.registerTipModules(mActionDelegate, mModuleRegistry);

        verify(mModuleRegistry)
                .registerModule(
                        eq(SetupListModuleUtils.getTwoCellContainerModuleTypes().get(0)),
                        any(EducationalTipModuleTwoCellBuilder.class));
    }

    @Test
    public void testRegisterTipModules_SetupListSingleCell() {
        when(mSetupListManager.isSetupListActive()).thenReturn(true);
        when(mSetupListManager.shouldShowTwoCellLayout()).thenReturn(false);

        HomeTipsModulesProvider.registerTipModules(mActionDelegate, mModuleRegistry);

        List<Integer> setupListModules = SetupListManager.BASE_SETUP_LIST_ORDER;
        for (@ModuleType int moduleType : setupListModules) {
            verify(mModuleRegistry)
                    .registerModule(eq(moduleType), any(EducationalTipModuleBuilder.class));
        }
    }

    @Test
    public void testRegisterTipModules_EducationalTips() {
        when(mSetupListManager.isSetupListActive()).thenReturn(false);

        HomeTipsModulesProvider.registerTipModules(mActionDelegate, mModuleRegistry);

        Collection<Integer> educationalTipModules = EducationalTipModuleUtils.getModuleTypes();
        for (@ModuleType int moduleType : educationalTipModules) {
            verify(mModuleRegistry)
                    .registerModule(eq(moduleType), any(EducationalTipModuleBuilder.class));
        }
        verify(mModuleRegistry, never())
                .registerModule(eq(ModuleType.SETUP_LIST_TWO_CELL_CONTAINER), any());
        verify(mModuleRegistry, never())
                .registerModule(eq(ModuleType.ENHANCED_SAFE_BROWSING_PROMO), any());
    }

    @Test
    public void testGetModulesToRegister_returnsEducationalTipsWhenInactive() {
        Collection<Integer> expectedModules = EducationalTipModuleUtils.getModuleTypes();
        Collection<Integer> actualModules =
                HomeTipsModulesProvider.getModuleTypesToRegister(
                        /* isSetupListActive= */ false, /* showTwoCell= */ false);
        assertEquals(new HashSet<>(expectedModules), new HashSet<>(actualModules));
    }

    @Test
    public void
            testGetModulesToRegister_returnsTwoCellContainerWhenSetupListActiveAndTwoCellEnabled() {
        Collection<Integer> actualModules =
                HomeTipsModulesProvider.getModuleTypesToRegister(
                        /* isSetupListActive= */ true, /* showTwoCell= */ true);
        assertTrue(actualModules.contains(ModuleType.SETUP_LIST_TWO_CELL_CONTAINER));
    }
}
