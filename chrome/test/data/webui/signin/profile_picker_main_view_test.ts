// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://profile-picker/profile_picker.js';

import type {ProfileCardElement, ProfilePickerMainViewElement, ProfileState} from 'chrome://profile-picker/profile_picker.js';
import {loadTimeData, ManageProfilesBrowserProxyImpl, navigateTo, NavigationMixin, ProfileOrderUpdateType, Routes} from 'chrome://profile-picker/profile_picker.js';
import type {CrCheckboxElement} from 'chrome://resources/cr_elements/cr_checkbox/cr_checkbox.js';
import type {CrToggleElement} from 'chrome://resources/cr_elements/cr_toggle/cr_toggle.js';
import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {CrLitElement} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import type {PropertyValues} from 'chrome://resources/lit/v3_0/lit.rollup.js';
import {assertDeepEquals, assertEquals, assertFalse, assertGE, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {isChildVisible, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestManageProfilesBrowserProxy} from './test_manage_profiles_browser_proxy.js';

const NavigationTestElementBase = NavigationMixin(CrLitElement);

class NavigationTestElement extends NavigationTestElementBase {
  static get is() {
    return 'navigation-test';
  }

  changeCalled: boolean = false;
  route: string = '';

  override firstUpdated(changedProperties: PropertyValues<this>) {
    super.firstUpdated(changedProperties);
    this.reset();
  }

  override onRouteChange(route: Routes, _step: string) {
    this.changeCalled = true;
    this.route = route;
  }

  reset() {
    this.changeCalled = false;
    this.route = '';
  }
}

declare global {
  interface HTMLElementTagNameMap {
    'navigation-test': NavigationTestElement;
  }
}

customElements.define(NavigationTestElement.is, NavigationTestElement);

/**
 * @param n Indicates the desired number of profiles.
 */
function generateProfilesList(n: number): ProfileState[] {
  return Array(n)
      .fill(0)
      .map((_x, i) => i % 2 === 0)
      .map((sync, i) => ({
             profilePath: `profilePath${i}`,
             localProfileName: `profile${i}`,
             isSyncing: sync,
             needsSignin: false,
             gaiaName: sync ? `User${i}` : '',
             userName: sync ? `User${i}@gmail.com` : '',
             avatarIcon: `AvatarUrl-${i}`,
             avatarBadge: i % 4 === 0 ? 'cr:domain' : '',
             profileCardButtonLabel: '',
             hasEnterpriseLabel: false,
             hasAvatarRing: i % 3 === 0,
           }));
}

suite('ProfilePickerMainViewTest', function() {
  let mainViewElement: ProfilePickerMainViewElement;
  let browserProxy: TestManageProfilesBrowserProxy;
  let navigationElement: NavigationTestElement;

  function resetTest() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    navigationElement = document.createElement('navigation-test');
    document.body.appendChild(navigationElement);
    mainViewElement = document.createElement('profile-picker-main-view');
    document.body.appendChild(mainViewElement);
  }

  function resetPolicies() {
    // This is necessary as |loadTimeData| state leaks between tests.
    // Any load time data manipulated by the tests needs to be reset here.
    loadTimeData.overrideValues({
      isGuestModeEnabled: true,
      isProfileCreationAllowed: true,
      isAskOnStartupAllowed: true,
      profilesReorderingEnabled: true,
      maxProfilesCountToShowOpenAllProfilesButton: 0,
      useRefreshedUI: false,
      isOmniboxEverywhereVersion: false,
    });
  }

  setup(function() {
    browserProxy = new TestManageProfilesBrowserProxy();
    ManageProfilesBrowserProxyImpl.setInstance(browserProxy);
    resetPolicies();
    resetTest();
  });

  async function simulateProfilesListChanged(profiles: ProfileState[]) {
    webUIListenerCallback('profiles-list-changed', [...profiles]);

    // Await for the profiles to be rendered before proceeding.
    await microtasksFinished();
  }

  async function simulateProfileRemoved(profilePath: string) {
    webUIListenerCallback('profile-removed', profilePath);

    // Await for the profiles to be rendered before proceeding.
    await microtasksFinished();
  }

  async function verifyProfileCard(
      expectedProfiles: ProfileState[],
      profiles: NodeListOf<ProfileCardElement>) {
    assertEquals(expectedProfiles.length, profiles.length);
    for (let i = 0; i < expectedProfiles.length; i++) {
      const profile = profiles[i]!;
      const expectedProfile = expectedProfiles[i]!;
      assertTrue(!!profile.shadowRoot.querySelector('profile-card-menu'));
      profile.$.profileCardButton.click();
      await browserProxy.whenCalled('launchSelectedProfile');
      webUIListenerCallback('reset-picker-buttons');
      await microtasksFinished();
      assertEquals(
          profile.shadowRoot
              .querySelector<HTMLElement>('#forceSigninContainer')!.hidden,
          !expectedProfile.needsSignin);

      const gaiaName = profile.$.gaiaName;
      assertEquals(gaiaName.hidden, expectedProfile.needsSignin);
      assertEquals(gaiaName.innerText.trim(), expectedProfile.gaiaName);

      assertEquals(profile.$.nameInput.value, expectedProfile.localProfileName);
      assertEquals(
          profile.shadowRoot.querySelector<HTMLElement>(
                                '#iconContainer')!.hidden,
          !expectedProfile.avatarBadge);
      const avatarElement = profile.shadowRoot.querySelector<HTMLImageElement>(
          '.profile-avatar')!;
      assertEquals(
          avatarElement.src.split('/').pop(), expectedProfile.avatarIcon);
      assertEquals(
          avatarElement.classList.contains('with-avatar-ring'),
          expectedProfile.hasAvatarRing);
      assertFalse(avatarElement.draggable);
    }
  }

  test('MainViewWithDefaultPolicies', async function() {
    assertTrue(navigationElement.changeCalled);
    assertEquals(navigationElement.route, Routes.MAIN);
    await browserProxy.whenCalled('initializeMainView');
    const askOnStartup =
        mainViewElement.shadowRoot
            .querySelector<CrCheckboxElement|CrToggleElement>('#askOnStartup');
    assertTrue(!!askOnStartup);
    // Hidden while profiles list is not yet defined.
    assertTrue(mainViewElement.$.profilesWrapper.hidden);
    assertTrue(askOnStartup.hidden);
    const profiles = generateProfilesList(6);
    await simulateProfilesListChanged(profiles);
    // Profiles list defined.
    assertTrue(!mainViewElement.$.profilesWrapper.hidden);
    assertTrue(!askOnStartup.hidden);
    assertTrue(askOnStartup.checked);
    // Verify profile card.
    await verifyProfileCard(
        profiles, mainViewElement.shadowRoot.querySelectorAll('profile-card'));
    // Browse as guest.
    assertTrue(isVisible(mainViewElement.$.browseAsGuestButton));
    // Add profile
    assertTrue(isVisible(mainViewElement.$.addProfile));
    mainViewElement.$.browseAsGuestButton.click();
    await browserProxy.whenCalled('launchGuestProfile');
    webUIListenerCallback('reset-picker-buttons');
    await microtasksFinished();
    // Ask when chrome opens.
    askOnStartup.click();
    await browserProxy.whenCalled('askOnStartupChanged');
    assertTrue(!askOnStartup.checked);
    // Update profile data.
    profiles[1] = profiles[4]!;
    await simulateProfilesListChanged(profiles);
    await verifyProfileCard(
        profiles, mainViewElement.shadowRoot.querySelectorAll('profile-card'));
    // Profiles update on remove.
    await simulateProfileRemoved(profiles[3]!.profilePath);
    profiles.splice(3, 1);
    await verifyProfileCard(
        profiles, mainViewElement.shadowRoot.querySelectorAll('profile-card'));
  });

  test('EditLocalProfileNameDisabledForWorkProfile', async function() {
    await browserProxy.whenCalled('initializeMainView');
    const profiles = Array({
      profilePath: 'profilePath',
      localProfileName: 'Work Profile',
      isSyncing: true,
      needsSignin: false,
      gaiaName: 'User',
      userName: 'User@example.com',
      avatarIcon: 'AvatarUrl',
      avatarBadge: 'cr:domain',
      profileCardButtonLabel: '',
      hasEnterpriseLabel: true,
      hasAvatarRing: false,
    });
    await simulateProfilesListChanged(profiles);

    // Verify that the input field is disabled.
    const localProfileName =
        mainViewElement.shadowRoot.querySelector('profile-card')!.$.nameInput;
    assertEquals(localProfileName.value, profiles[0]!.localProfileName);
    assertTrue(localProfileName.disabled);
    // Verify that the hover line is hidden.
    const hoverUnderline =
        mainViewElement.shadowRoot.querySelector('profile-card')!.shadowRoot
            .querySelector<HTMLElement>('#hoverUnderline');
    assertTrue(!!hoverUnderline && hoverUnderline?.hidden);
  });

  test('OmniboxEverywhereDisablesEditAndMenu', async function() {
    loadTimeData.overrideValues({isOmniboxEverywhereVersion: true});
    resetTest();
    await browserProxy.whenCalled('initializeMainView');
    const profiles = [{
      profilePath: 'profilePath',
      localProfileName: 'Profile',
      isSyncing: true,
      needsSignin: false,
      gaiaName: 'User',
      userName: 'User@example.com',
      avatarIcon: 'AvatarUrl',
      avatarBadge: '',
      profileCardButtonLabel: '',
      hasEnterpriseLabel: false,
      hasAvatarRing: false,
    }];
    await simulateProfilesListChanged(profiles);

    const profileCard =
        mainViewElement.shadowRoot.querySelector('profile-card')!;
    assertTrue(profileCard.$.nameInput.disabled);
    const hoverUnderline =
        profileCard.shadowRoot.querySelector<HTMLElement>('#hoverUnderline');
    assertTrue(!!hoverUnderline && hoverUnderline.hidden);
    const profileCardMenu =
        profileCard.shadowRoot.querySelector<HTMLElement>('profile-card-menu');
    assertTrue(!!profileCardMenu && profileCardMenu.hidden);
  });

  test('EditLocalProfileName', async function() {
    await browserProxy.whenCalled('initializeMainView');
    const profiles = generateProfilesList(1);
    await simulateProfilesListChanged(profiles);
    const localProfileName =
        mainViewElement.shadowRoot.querySelector('profile-card')!.$.nameInput;
    assertEquals(localProfileName.value, profiles[0]!.localProfileName);

    // Set to valid profile name.
    localProfileName.value = 'Alice';
    localProfileName.fire('change');
    const args = await browserProxy.whenCalled('setProfileName');
    assertEquals(args[0], profiles[0]!.profilePath);
    assertEquals(args[1], 'Alice');
    assertEquals(localProfileName.value, 'Alice');

    // Set to invalid profile name
    localProfileName.value = '';
    await localProfileName.updateComplete;
    assertTrue(localProfileName.invalid);
  });

  test('GuestModeDisabled', async function() {
    loadTimeData.overrideValues({
      isGuestModeEnabled: false,
    });
    resetTest();
    assertFalse(isVisible(mainViewElement.$.browseAsGuestButton));
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    assertFalse(isVisible(mainViewElement.$.browseAsGuestButton));
  });

  test('ProfileCreationNotAllowed', async function() {
    loadTimeData.overrideValues({
      isProfileCreationAllowed: false,
    });
    resetTest();
    const addProfileButton = mainViewElement.$.addProfile;
    assertFalse(isVisible(addProfileButton));
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    navigationElement.reset();
    assertFalse(isVisible(addProfileButton));
    addProfileButton.click();
    await microtasksFinished();
    assertFalse(navigationElement.changeCalled);
  });

  function assertPickerButtonsDisabled(
      profileCards: NodeListOf<ProfileCardElement>, expectedDisabled: boolean) {
    assertEquals(expectedDisabled, mainViewElement.$.addProfile.disabled);
    assertEquals(
        expectedDisabled, mainViewElement.$.browseAsGuestButton.disabled);
    profileCards.forEach(profileCard => {
      assertEquals(expectedDisabled, profileCard.$.profileCardButton.disabled);
      const menu = profileCard.shadowRoot.querySelector('profile-card-menu')!;
      assertEquals(expectedDisabled, menu.$.moreActionsButton.disabled);
    });
  }

  test('ProfileCreationDisableButtons', async function() {
    resetTest();
    const addProfileButton = mainViewElement.$.addProfile;
    assertFalse(isVisible(addProfileButton));
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    navigationElement.reset();
    assertTrue(isVisible(addProfileButton));
    const profileCards =
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card');
    assertPickerButtonsDisabled(profileCards, false);

    // Clicking on the add profile button should disable all buttons.
    addProfileButton.click();
    await microtasksFinished();
    assertTrue(navigationElement.changeCalled);
    assertEquals(navigationElement.route, Routes.NEW_PROFILE);
    assertPickerButtonsDisabled(profileCards, true);

    // Navigating back to the main route should re-enable the buttons.
    navigationElement.reset();
    navigateTo(Routes.MAIN);
    await microtasksFinished();
    assertTrue(navigationElement.changeCalled);
    assertEquals(navigationElement.route, Routes.MAIN);
    assertPickerButtonsDisabled(profileCards, false);
  });

  test('ProfileCardClickDisableButtons', async function() {
    resetTest();
    const addProfileButton = mainViewElement.$.addProfile;
    assertFalse(isVisible(addProfileButton));
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    assertTrue(isVisible(addProfileButton));
    const profileCards =
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card');
    assertPickerButtonsDisabled(profileCards, false);

    // Clicking on a profile button should disable all buttons.
    assertGE(profileCards.length, 1);
    const firstProfileCard = profileCards[0]!;
    firstProfileCard.$.profileCardButton.click();
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, true);

    // Receiving the signal that the step was completed should re-enable the
    // buttons.
    webUIListenerCallback('reset-picker-buttons');
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, false);
  });

  test('ProfileCardMenuCustomizeDisableButtons', async function() {
    resetTest();
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    const profileCards =
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card');
    assertGE(profileCards.length, 1);
    assertPickerButtonsDisabled(profileCards, false);

    const firstCardMenu =
        profileCards[0]!.shadowRoot.querySelector('profile-card-menu')!;
    firstCardMenu.$.moreActionsButton.click();
    firstCardMenu.$.actionMenu
        .querySelector<HTMLButtonElement>('.dropdown-item')!.click();
    const profilePath =
        await browserProxy.whenCalled('openManageProfileSettingsSubPage');
    assertEquals('profilePath0', profilePath);
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, true);

    webUIListenerCallback('reset-picker-buttons');
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, false);
  });

  test('SigninErrorDialogReauthDisableButtons', async function() {
    resetTest();
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    const profileCards =
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card');
    assertGE(profileCards.length, 1);
    assertPickerButtonsDisabled(profileCards, false);

    webUIListenerCallback(
        'display-signin-error-dialog', 'title', 'body', 'profilePath0');
    await microtasksFinished();
    const signinErrorDialog = mainViewElement.$.signinErrorDialog;
    assertTrue(signinErrorDialog.$.dialog.open);
    signinErrorDialog.shadowRoot.querySelector<HTMLElement>(
                                    '#button-sign-in')!.click();
    const profilePath = await browserProxy.whenCalled('launchSelectedProfile');
    assertEquals('profilePath0', profilePath);
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, true);

    webUIListenerCallback('reset-picker-buttons');
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, false);
  });

  test('BrowseAsGuestDisableButtons', async function() {
    resetTest();
    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));
    const profileCards =
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card');
    assertGE(profileCards.length, 1);
    assertTrue(isVisible(mainViewElement.$.browseAsGuestButton));
    assertPickerButtonsDisabled(profileCards, false);

    mainViewElement.$.browseAsGuestButton.click();
    await browserProxy.whenCalled('launchGuestProfile');
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, true);

    webUIListenerCallback('reset-picker-buttons');
    await microtasksFinished();
    assertPickerButtonsDisabled(profileCards, false);
  });

  [true, false].forEach(isRefreshedUI => {
    test(
        `AskOnStartupSingleToMultipleProfiles${
            isRefreshedUI ? 'RefreshedUI' : ''}`,
        async function() {
          loadTimeData.overrideValues({
            useRefreshedUI: isRefreshedUI,
          });
          resetTest();
          await browserProxy.whenCalled('initializeMainView');
          // Hidden while profiles list is not yet defined.
          assertTrue(mainViewElement.$.profilesWrapper.hidden);
          assertFalse(isChildVisible(mainViewElement, '#askOnStartup'));
          let profiles = generateProfilesList(1);
          await simulateProfilesListChanged(profiles);
          await verifyProfileCard(
              profiles,
              mainViewElement.shadowRoot.querySelectorAll('profile-card'));
          // The checkbox 'Ask when chrome opens' should only be visible to
          // multi-profile users.
          assertFalse(isChildVisible(mainViewElement, '#askOnStartup'));
          // Add a second profile.
          profiles = generateProfilesList(2);
          await simulateProfilesListChanged(profiles);
          await verifyProfileCard(
              profiles,
              mainViewElement.shadowRoot.querySelectorAll('profile-card'));
          assertTrue(isChildVisible(mainViewElement, '#askOnStartup'));
          const askOnStartup =
              mainViewElement.shadowRoot
                  .querySelector<CrCheckboxElement|CrToggleElement>(
                      '#askOnStartup');
          assertTrue(!!askOnStartup);
          assertTrue(askOnStartup.checked);
          askOnStartup.click();
          await browserProxy.whenCalled('askOnStartupChanged');
          assertTrue(!askOnStartup.checked);
        });
  });

  [true, false].forEach(isRefreshedUI => {
    test(
        `AskOnStartupMultipleToSingleProfile${
            isRefreshedUI ? 'RefreshedUI' : ''}`,
        async function() {
          loadTimeData.overrideValues({
            useRefreshedUI: isRefreshedUI,
          });
          resetTest();
          await browserProxy.whenCalled('initializeMainView');
          // Hidden while profiles list is not yet defined.
          assertTrue(mainViewElement.$.profilesWrapper.hidden);
          assertFalse(isChildVisible(mainViewElement, '#askOnStartup'));
          const profiles = generateProfilesList(2);
          await simulateProfilesListChanged(profiles);
          await verifyProfileCard(
              profiles,
              mainViewElement.shadowRoot.querySelectorAll('profile-card'));
          assertTrue(isChildVisible(mainViewElement, '#askOnStartup'));
          // Remove profile.
          await simulateProfileRemoved(profiles[0]!.profilePath);
          await verifyProfileCard(
              [profiles[1]!],
              mainViewElement.shadowRoot.querySelectorAll('profile-card'));
          assertFalse(isChildVisible(mainViewElement, '#askOnStartup'));
        });
  });

  [true, false].forEach(isRefreshedUI => {
    test(
        `AskOnStartupMulipleProfiles${isRefreshedUI ? 'RefreshedUI' : ''}`,
        async function() {
          // Disable AskOnStartup
          loadTimeData.overrideValues({
            isAskOnStartupAllowed: false,
            useRefreshedUI: isRefreshedUI,
          });
          resetTest();

          await browserProxy.whenCalled('initializeMainView');
          // Hidden while profiles list is not yet defined.
          assertTrue(mainViewElement.$.profilesWrapper.hidden);
          assertFalse(isChildVisible(mainViewElement, '#askOnStartup'));
          const profiles = generateProfilesList(2);
          await simulateProfilesListChanged(profiles);
          await verifyProfileCard(
              profiles,
              mainViewElement.shadowRoot.querySelectorAll('profile-card'));

          // Checkbox hidden even if there are multiple profiles.
          assertFalse(isChildVisible(mainViewElement, '#askOnStartup'));
        });
  });

  test('ForceSigninIsEnabled', async function() {
    loadTimeData.overrideValues({isForceSigninEnabled: true});
    resetTest();

    await browserProxy.whenCalled('initializeMainView');
    const profiles = generateProfilesList(2);
    profiles[0]!.needsSignin = true;
    await simulateProfilesListChanged(profiles);
    await verifyProfileCard(
        profiles, mainViewElement.shadowRoot.querySelectorAll('profile-card'));
  });

  test('LearnMoreClickedInFooterText', async function() {
    loadTimeData.overrideValues({isGlicVersion: true});
    resetTest();

    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(2));

    const footerText =
        mainViewElement.shadowRoot.querySelector('#footer-text')!;
    assertTrue(isVisible(footerText));

    const learnMoreLink = mainViewElement.shadowRoot.querySelector<HTMLElement>(
        '.learn-more-link')!;
    assertTrue(isVisible(learnMoreLink));

    learnMoreLink.click();
    await browserProxy.whenCalled('onLearnMoreClicked');
  });

  test('LearnMoreClickedWithNoProfiles', async function() {
    loadTimeData.overrideValues({isGlicVersion: true});
    resetTest();

    await browserProxy.whenCalled('initializeMainView');
    await simulateProfilesListChanged(generateProfilesList(0));

    const footerText =
        mainViewElement.shadowRoot.querySelector('#footer-text')!;
    assertFalse(isVisible(footerText));

    const learnMoreLink = mainViewElement.shadowRoot.querySelector<HTMLElement>(
        '.learn-more-link')!;
    assertTrue(isVisible(learnMoreLink));

    learnMoreLink.click();
    await browserProxy.whenCalled('onLearnMoreClicked');
  });
});

suite('ProfilePickerProfilesReorderingTest', function() {
  let mainViewElement: ProfilePickerMainViewElement;
  let browserProxy: TestManageProfilesBrowserProxy;

  setup(function() {
    browserProxy = new TestManageProfilesBrowserProxy();
    ManageProfilesBrowserProxyImpl.setInstance(browserProxy);
    loadTimeData.overrideValues({
      profilesReorderingEnabled: true,
    });

    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    mainViewElement = document.createElement('profile-picker-main-view');
    // Disable pointer events so that an OS mouse cursor sitting over a
    // profile card's `#nameInput` in the test window does not trigger
    // `pointerenter` (which dispatches `toggle-drag` with `{toggle: false}`
    // and prevents synthetic drag events from starting).
    mainViewElement.style.pointerEvents = 'none';
    document.body.appendChild(mainViewElement);
  });

  teardown(function() {
    document.documentElement.dir = 'ltr';
  });

  // Sets up the profile picker with the reorder functionality and creates
  // profiles.
  async function setupProfileReorderingTest(numberOfProfiles: number) {
    // Activates the profile reordering feature.
    loadTimeData.overrideValues({profilesReorderingEnabled: true});

    // Remove transition duration to avoid waiting during tests.
    mainViewElement.setDraggingTransitionDurationForTesting(0);

    // Create the profiles and push them to the main profile picker view.
    const profiles = generateProfilesList(numberOfProfiles);
    webUIListenerCallback('profiles-list-changed', [...profiles]);

    // Await for the profiles to be rendered before proceeding.
    await microtasksFinished();
  }

  // This function makes sure that the test data is valid and consistent.
  function checkTestData(
      expectedInitialProfileOrder: string[], dragEventCycles: Array<{
        dragIndex: number,
        dragEnterEvents:
            Array<{index: number, expectedResultIndices: number[]}>,
        expectedEndProfileOrder: string[],
      }>) {
    const profileSet = new Set();
    expectedInitialProfileOrder.forEach((profileName) => {
      assertFalse(
          profileSet.has(profileName),
          'Test setup error: Profile name is repeated in the initial profiles');
      profileSet.add(profileName);
    });

    const numberOfProfiles = expectedInitialProfileOrder.length;
    dragEventCycles.forEach((cycle) => {
      assertTrue(
          0 <= cycle.dragIndex && cycle.dragIndex < numberOfProfiles,
          'Test setup error: Drag index is out of bounds.');

      cycle.dragEnterEvents.forEach(event => {
        assertTrue(
            0 <= event.index && event.index < numberOfProfiles,
            'Test setup error:  Event index is out of bounds');
        const indicesSet = new Set();
        event.expectedResultIndices.forEach(resultIndex => {
          assertTrue(
              0 <= resultIndex && resultIndex < numberOfProfiles,
              'Test setup error:  Expected index result is out of bounds');
          assertFalse(
              indicesSet.has(resultIndex),
              'Test setup error: Expected indices should\'nt have a repeated index');
          indicesSet.add(resultIndex);
        });

        assertEquals(
            numberOfProfiles, event.expectedResultIndices.length,
            'Test setup error: `expectedResultIndices` length should match the profile count');
      });
    });
  }

  // This function tests the current DOMCRect of the elements in `cards` with
  // their expected positions in `expectedIndices` vs their initial positions
  // stored in `initialRects` with their initial position indices (that are
  // simply ordered).
  // This check works because we expect profile cards to take the spot of other
  // cards when they move due to drag events.
  function assertProfilesPositions(
      cards: ProfileCardElement[], draggingIndex: number|null,
      initialRects: DOMRect[], expectedIndices: number[],
      errorMessage: string = '') {
    for (let i = 0; i < expectedIndices.length; ++i) {
      const expectedIndex = expectedIndices[i]!;
      // Do not compare the dragging profile element position, as it does not
      // move, it is only hidden.
      if (draggingIndex != null && draggingIndex === expectedIndex) {
        assertTrue(cards[draggingIndex]!.classList.contains('dragging'));
        continue;
      }

      // Initial indices are ordered, so we can use the loop index as the
      // basis.
      assertDeepEquals(
          cards[expectedIndex]!.getBoundingClientRect(), initialRects[i],
          errorMessage);
    }
  }

  // This function compares the profile names in the ProfileState array versus
  // the given expected list.
  function assertProfileNamesOrder(
      profiles: ProfileState[], profileNames: string[],
      errorMessage: string = '') {
    assertEquals(profiles.length, profileNames.length);
    assertDeepEquals(
        profiles.map((profile) => {
          return profile.localProfileName;
        }),
        profileNames, errorMessage);
  }

  // This test function simulates drag event cycles.
  // It first creates multiple profiles based on `numberOfProfiles` and
  // initialize the profile picker main view.

  // In each cycle it performs some drag events:
  // - dragstart: with the given `dragIndex`.
  // - dragenter: multiple events through `dragEnterEvents`.
  // - dragend: with the given `dragIndex`.
  //
  // Multiple checks are done through the test to guarantee the state after each
  // drag event:
  //
  // The initial profile order list is first checked.
  // Then per drag cycle, we first make sure that the state at the start of the
  // cycle is coherent, it should either be the initial profile order if this is
  // the first cycle, or the ending expected profile order of the previous
  // cycle.
  // In each cycle the indices are reset and do not follow the profile state
  // positions, we use these indices to check the profile movements within one
  // cycle, where the indices will be swapped around.
  // And finally we check the `expectedEndProfileOrder` of profile names that is
  // resulted at the end of the cycle.
  //
  // Variables:
  // - `numberOfProfiles`: number of profiles created for the drag cycle.
  // - `expectedInitialProfileOrder`: initial order of the profile names.
  // - `dragEventCycles`: list of drag event cycles.
  //    - `dragIndex`: the index of the card being dragged in this cycle.
  //    - `dragEnterEvents`: the list of drag enters that will happen in the
  //    cycle.
  //       - `index`: the index of the card that will be entered, this will not
  //       necessarily match with the position of the card in the list
  //       (especially after multiple enters and resets), but rather the tile
  //       that has the index to be entered.
  //       - `expectedResultIndices`: the expected indices of profiles after the
  //    drag enter event.
  //    - `expectedEndProfileOrder`: expected profile name order at the end of
  //    the cycle.
  async function testProfileReorderingDragCycles(dragData: {
    expectedInitialProfileOrder: string[],
    dragEventCycles: Array<{
      dragIndex: number,
      dragEnterEvents: Array<{index: number, expectedResultIndices: number[]}>,
      expectedEndProfileOrder: string[],
    }>,
  }) {
    // Preliminary `dragData` checks before proceeding with the actual test.
    checkTestData(
        dragData.expectedInitialProfileOrder, dragData.dragEventCycles);

    const numberOfProfiles = dragData.expectedInitialProfileOrder.length;
    await setupProfileReorderingTest(numberOfProfiles);
    // Assert the initial profile order.
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        dragData.expectedInitialProfileOrder, 'Initial order check');

    // ----------------- Start of the Drag Cycles -----------------

    for (let c = 0; c < dragData.dragEventCycles.length; ++c) {
      let expectedPreviousEndProfileOrder: string[];
      // For the first cycle, the order is the initial order.
      // For the rest of the cycles, it is the ending order of the previous
      // cycle.
      if (c === 0) {
        expectedPreviousEndProfileOrder = dragData.expectedInitialProfileOrder;
      } else {
        expectedPreviousEndProfileOrder =
            dragData.dragEventCycles[c - 1]!.expectedEndProfileOrder;
      }
      assertProfileNamesOrder(
          mainViewElement.getProfileListForTesting(),
          expectedPreviousEndProfileOrder, `Cycle ${c} initial order check`);

      const cards = Array.from(
          mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
              'profile-card'));

      // Store the initial profile cards rects for later comparison.
      const initialRects = cards.map(card => card.getBoundingClientRect());

      // // Equivalent to an array {0, 1, 2. ... , numberOfProfiles - 1}.
      const initialIndices = Array.from(Array(numberOfProfiles).keys());
      // Check that the initial positions of the profiles are aligned.
      assertProfilesPositions(
          cards, null, initialRects, initialIndices,
          `Cycle ${c}: initial indicies check.`);

      // ----------------- Start of the Drag Events -----------------

      const cycle = dragData.dragEventCycles[c]!;
      // Focusing the card button simulates the mouse down event that precedes
      // the drag start event. Use `preventScroll: true` so focusing a card on a
      // lower row does not scroll the viewport and invalidate `initialRects`.
      cards[cycle.dragIndex]!.$.profileCardButton.focus({preventScroll: true});
      assertTrue(cards[cycle.dragIndex]!.matches(':focus-within'));

      // - Perform the Drag Start.
      let itemsCleared = false;
      const dragStartEvent = new DragEvent('dragstart');
      Object.defineProperty(dragStartEvent, 'dataTransfer', {
        value: {
          effectAllowed: 'uninitialized',
          items: {
            clear: () => {
              itemsCleared = true;
            },
          },
          setDragImage: () => {},
        },
      });
      cards[cycle.dragIndex]!.dispatchEvent(dragStartEvent);
      assertTrue(cards[cycle.dragIndex]!.classList.contains('dragging'));
      assertEquals(dragStartEvent.dataTransfer!.effectAllowed, 'move');
      assertTrue(itemsCleared);
      assertFalse(cards[cycle.dragIndex]!.matches(':focus-within'));

      // - Perform the list of Drag Enter events with position checks.
      for (let e = 0; e < cycle.dragEnterEvents.length; ++e) {
        const event = cycle.dragEnterEvents[e]!;
        // Perform the drag enter event.
        cards[event.index]!.dispatchEvent(new DragEvent('dragenter'));
        // Check that the positions of the cards are as expected after each
        // enter events.
        assertProfilesPositions(
            cards, cycle.dragIndex, initialRects, event.expectedResultIndices,
            `Cycle ${c}, Enter ${e}: profile card positions check.`);
      }

      // - Perform the Drag End.
      cards[cycle.dragIndex]!.dispatchEvent(new DragEvent('dragend'));
      assertFalse(cards[cycle.dragIndex]!.classList.contains('dragging'));
      assertFalse(cards[cycle.dragIndex]!.matches(':focus-within'));

      assertProfileNamesOrder(
          mainViewElement.getProfileListForTesting(),
          cycle.expectedEndProfileOrder, `Cycle ${c} end order check`);

      if (c < dragData.dragEventCycles.length - 1) {
        webUIListenerCallback(
            'profiles-list-changed',
            [...mainViewElement.getProfileListForTesting()]);
        await microtasksFinished();
      }
    }
  }

  // A helper function that test a single cycle of drag events.
  // It constructs the inputs for the main testing function.
  async function testProfileReorderingDragCycle(dragData: {
    expectedInitialProfileOrder: string[],
    dragIndex: number,
    dragEnterEvents: Array<{index: number, expectedResultIndices: number[]}>,
    expectedEndProfileOrder: string[],
  }) {
    // Adapts the function to 1 cycle.
    await testProfileReorderingDragCycles({
      expectedInitialProfileOrder: dragData.expectedInitialProfileOrder,
      dragEventCycles: [{
        dragIndex: dragData.dragIndex,
        dragEnterEvents: dragData.dragEnterEvents,
        expectedEndProfileOrder: dragData.expectedEndProfileOrder,
      }],
    });
  }

  test('ProfileReorder_DragStartEndNoEnter', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragIndex: 1,
      dragEnterEvents: [],
      expectedEndProfileOrder: ['profile0', 'profile1', 'profile2'],
    });
  });

  // This test simulates the dragged card to generate a 'dragenter' event on
  // itself (the hidden dragging card). This should have no effect on the order.
  test('ProfileReorder_DragEnterOnDraggedCardHasNoEffect', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragIndex: 1,
      dragEnterEvents: [{index: 1, expectedResultIndices: [0, 1, 2]}],
      expectedEndProfileOrder: ['profile0', 'profile1', 'profile2'],
    });
  });

  test('ProfileReorder_DragEnterOnNextCard', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragIndex: 1,
      dragEnterEvents: [{index: 2, expectedResultIndices: [0, 2, 1]}],
      expectedEndProfileOrder: ['profile0', 'profile2', 'profile1'],
    });
    const args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [1, 2, ProfileOrderUpdateType.DRAG_AND_DROP]);
  });

  // In this test, we make sure that even in the middle of a drag event cycle
  // (after performing at least one real shift), we still do no react to
  // entering the initial dragging tile.
  test('ProfileReorder_DragEnterItselfAfterShifts', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragIndex: 1,
      dragEnterEvents: [
        {index: 2, expectedResultIndices: [0, 2, 1]},
        {index: 1, expectedResultIndices: [0, 2, 1]},
      ],
      expectedEndProfileOrder: ['profile0', 'profile2', 'profile1'],
    });
  });

  test('ProfileReorder_DragEnterOnFurtherCard', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragIndex: 0,
      dragEnterEvents: [{index: 2, expectedResultIndices: [1, 2, 0]}],
      expectedEndProfileOrder: ['profile1', 'profile2', 'profile0'],
    });
  });

  test('ProfileReorder_DragMultipleEnters', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder:
          ['profile0', 'profile1', 'profile2', 'profile3'],
      dragIndex: 3,
      dragEnterEvents: [
        {index: 2, expectedResultIndices: [0, 1, 3, 2]},
        {index: 1, expectedResultIndices: [0, 3, 1, 2]},
        {index: 0, expectedResultIndices: [3, 0, 1, 2]},
      ],
      expectedEndProfileOrder: ['profile3', 'profile0', 'profile1', 'profile2'],
    });
  });

  // This test makes sure that if any draggable object (not a profile) triggers
  // a `dragenter` event for a profile-card the reordering is not triggered and
  // the profile order is not affected.
  test('ProfileReorder_DragEnterOutOfDragCycleHasNoEffect', async function() {
    await setupProfileReorderingTest(3);

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));

    // Store the initial profile cards rects for later comparison.
    const initialRects = cards.map(card => card.getBoundingClientRect());
    const initiIndices = [0, 1, 2];
    assertProfilesPositions(
        cards, null, initialRects, initiIndices, 'Initial indicies check.');

    // Simulate a dragenter event without having a prior dragstart that started
    // the drag cycle event.
    cards[0]!.dispatchEvent(new DragEvent('dragenter'));

    // Same assertion as the drag event should have no effect, or cause no
    // crash.
    assertProfilesPositions(
        cards, null, initialRects, initiIndices,
        'Expected same value as initial check');
  });

  test('ProfileReorder_SingleEnterWithReset', async function() {
    // Last enter event enters the shifted card.
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragIndex: 1,
      dragEnterEvents: [
        {index: 2, expectedResultIndices: [0, 2, 1]},
        {index: 2, expectedResultIndices: [0, 1, 2]},
      ],
      expectedEndProfileOrder: ['profile0', 'profile1', 'profile2'],
    });
  });

  test('ProfileReorder_MultipleEntersWithResets', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder:
          ['profile0', 'profile1', 'profile2', 'profile3'],
      dragIndex: 0,
      dragEnterEvents: [
        {index: 1, expectedResultIndices: [1, 0, 2, 3]},
        {index: 2, expectedResultIndices: [1, 2, 0, 3]},
        {index: 3, expectedResultIndices: [1, 2, 3, 0]},
        {index: 3, expectedResultIndices: [1, 2, 0, 3]},
        {index: 2, expectedResultIndices: [1, 0, 2, 3]},
        {index: 1, expectedResultIndices: [0, 1, 2, 3]},
      ],
      expectedEndProfileOrder: ['profile0', 'profile1', 'profile2', 'profile3'],
    });
  });

  test('ProfileReorder_MultipleEntersWithResetOnSameSide', async function() {
    await testProfileReorderingDragCycle({
      expectedInitialProfileOrder:
          ['profile0', 'profile1', 'profile2', 'profile3'],
      dragIndex: 3,
      dragEnterEvents: [
        {index: 1, expectedResultIndices: [0, 3, 1, 2]},
        // Note that entering 1 again here is not the position 1, but the
        // position of the card that has the index 1 (position 2 in the previous
        // expected results).
        {index: 1, expectedResultIndices: [0, 1, 3, 2]},
      ],
      expectedEndProfileOrder: ['profile0', 'profile1', 'profile3', 'profile2'],
    });
  });

  test(
      'ProfileReorder_MultipleEntersOnEachSidesOfTheDraggingCard',
      async function() {
        await testProfileReorderingDragCycle({
          expectedInitialProfileOrder:
              ['profile0', 'profile1', 'profile2', 'profile3'],
          dragIndex: 2,
          dragEnterEvents: [
            {index: 3, expectedResultIndices: [0, 1, 3, 2]},
            {index: 0, expectedResultIndices: [2, 0, 1, 3]},
          ],
          expectedEndProfileOrder:
              ['profile2', 'profile0', 'profile1', 'profile3'],
        });
      });

  test('ProfileReorder_SingleCycle', async function() {
    await testProfileReorderingDragCycles({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragEventCycles: [
        {
          dragIndex: 1,
          dragEnterEvents: [
            {index: 2, expectedResultIndices: [0, 2, 1]},
            {index: 0, expectedResultIndices: [1, 0, 2]},
          ],
          expectedEndProfileOrder: ['profile1', 'profile0', 'profile2'],
        },
      ],
    });
  });

  test('ProfileReorder_MultipleCycles', async function() {
    await testProfileReorderingDragCycles({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragEventCycles: [
        {
          dragIndex: 1,
          dragEnterEvents: [
            {index: 2, expectedResultIndices: [0, 2, 1]},
          ],
          expectedEndProfileOrder: ['profile0', 'profile2', 'profile1'],
        },
        {
          dragIndex: 0,
          dragEnterEvents: [
            {index: 2, expectedResultIndices: [1, 2, 0]},
          ],
          expectedEndProfileOrder: ['profile2', 'profile1', 'profile0'],
        },
      ],
    });
  });

  test('ProfileReorder_TwoIdenticalCyclesAreSymetric', async function() {
    await testProfileReorderingDragCycles({
      expectedInitialProfileOrder: ['profile0', 'profile1', 'profile2'],
      dragEventCycles: [
        {
          dragIndex: 1,
          dragEnterEvents: [
            {index: 2, expectedResultIndices: [0, 2, 1]},
          ],
          expectedEndProfileOrder: ['profile0', 'profile2', 'profile1'],
        },
        {
          dragIndex: 1,
          dragEnterEvents: [
            {index: 2, expectedResultIndices: [0, 2, 1]},
          ],
          expectedEndProfileOrder: ['profile0', 'profile1', 'profile2'],
        },
      ],
    });
  });

  test('ProfileReorder_MultipleCyclesWithMultipleEnters', async function() {
    await testProfileReorderingDragCycles({
      expectedInitialProfileOrder:
          ['profile0', 'profile1', 'profile2', 'profile3'],
      dragEventCycles: [
        {
          dragIndex: 0,
          dragEnterEvents: [
            {index: 1, expectedResultIndices: [1, 0, 2, 3]},
            {index: 2, expectedResultIndices: [1, 2, 0, 3]},
          ],
          expectedEndProfileOrder:
              ['profile1', 'profile2', 'profile0', 'profile3'],
        },
        {
          dragIndex: 3,
          dragEnterEvents: [
            {index: 1, expectedResultIndices: [0, 3, 1, 2]},
            {index: 0, expectedResultIndices: [3, 0, 1, 2]},
            {index: 1, expectedResultIndices: [0, 1, 3, 2]},
          ],
          expectedEndProfileOrder:
              ['profile1', 'profile2', 'profile3', 'profile0'],
        },
        {
          dragIndex: 0,
          dragEnterEvents: [
            {index: 1, expectedResultIndices: [1, 0, 2, 3]},
            {index: 2, expectedResultIndices: [1, 2, 0, 3]},
          ],
          expectedEndProfileOrder:
              ['profile2', 'profile3', 'profile1', 'profile0'],
        },
      ],
    });
  });

  function assertAllCardsClean(cards: ProfileCardElement[]) {
    for (const card of cards) {
      assertFalse(card.classList.contains('dragging'));
      assertFalse(card.classList.contains('shifting'));
      assertFalse(card.classList.contains('shifted'));
      assertEquals('', card.style.opacity);
      assertEquals('', card.style.transform);
      assertEquals('', card.style.transition);
      assertEquals('', card.style.zIndex);
    }
  }

  test('ProfileReorder_DragBlockedWhileOrderUpdateInFlight', async function() {
    await setupProfileReorderingTest(5);
    mainViewElement.setDraggingTransitionDurationForTesting(300);
    const initialProfiles = generateProfilesList(5);
    webUIListenerCallback('profiles-list-changed', [...initialProfiles]);
    await microtasksFinished();

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));
    assertEquals(5, cards.length);

    // Cycle 1: Drag card 0 -> card 3 and drop mid-transition.
    cards[0]!.dispatchEvent(new DragEvent('dragstart'));
    cards[3]!.dispatchEvent(new DragEvent('dragenter'));
    assertTrue(cards[0]!.classList.contains('dragging'));
    assertEquals('0.001', cards[0]!.style.opacity);
    cards[0]!.dispatchEvent(new DragEvent('dragend'));

    let args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [0, 3, ProfileOrderUpdateType.DRAG_AND_DROP]);
    browserProxy.resetResolver('updateProfileOrder');

    // Cycle 2: Immediately attempt a second drag before C++ replies with
    // 'profiles-list-changed'. The drag start must be prevented cleanly as
    // a no-op without throwing or leaving the card invisible.
    const blockedDragStart = new DragEvent('dragstart', {cancelable: true});
    cards[4]!.dispatchEvent(blockedDragStart);
    assertTrue(blockedDragStart.defaultPrevented);
    assertFalse(cards[4]!.classList.contains('dragging'));
    assertEquals('', cards[4]!.style.opacity);

    cards[1]!.dispatchEvent(new DragEvent('dragenter'));
    await microtasksFinished();

    // Async C++ 'profiles-list-changed' from Cycle 1 arrives.
    const cycle1BackendProfiles: ProfileState[] = [
      initialProfiles[1]!,
      initialProfiles[2]!,
      initialProfiles[3]!,
      initialProfiles[0]!,
      initialProfiles[4]!,
    ];
    webUIListenerCallback('profiles-list-changed', cycle1BackendProfiles);
    await microtasksFinished();

    // Releasing the blocked drag must be a safe no-op (no assertion error).
    cards[4]!.dispatchEvent(new DragEvent('dragend'));
    assertAllCardsClean(cards);
    assertEquals(0, browserProxy.getCallCount('updateProfileOrder'));
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile2', 'profile3', 'profile0', 'profile4'],
        'Order preserved after blocked mid-update drag');

    // Cycle 3: Now that 'profiles-list-changed' has arrived, dragging works
    // normally again.
    cards[4]!.dispatchEvent(new DragEvent('dragstart'));
    cards[1]!.dispatchEvent(new DragEvent('dragenter'));
    assertTrue(cards[4]!.classList.contains('dragging'));
    assertEquals('0.001', cards[4]!.style.opacity);
    cards[4]!.dispatchEvent(new DragEvent('dragend'));
    assertAllCardsClean(cards);

    args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [4, 1, ProfileOrderUpdateType.DRAG_AND_DROP]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile4', 'profile2', 'profile3', 'profile0'],
        'Order updated after subsequent drag');
  });

  test('ProfileReorder_NoOpDragDoesNotBlockSubsequentDrag', async function() {
    await setupProfileReorderingTest(3);

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));
    assertEquals(3, cards.length);

    // Drag card 1 onto card 2, then back onto card 2 (resetting to slot 1).
    cards[1]!.dispatchEvent(new DragEvent('dragstart'));
    cards[2]!.dispatchEvent(new DragEvent('dragenter'));
    cards[2]!.dispatchEvent(new DragEvent('dragenter'));
    cards[1]!.dispatchEvent(new DragEvent('dragend'));
    assertAllCardsClean(cards);
    assertEquals(0, browserProxy.getCallCount('updateProfileOrder'));

    // Because no order update was sent to C++, a subsequent drag can start
    // immediately without waiting for 'profiles-list-changed'.
    cards[0]!.dispatchEvent(new DragEvent('dragstart'));
    cards[2]!.dispatchEvent(new DragEvent('dragenter'));
    cards[0]!.dispatchEvent(new DragEvent('dragend'));
    assertAllCardsClean(cards);

    const args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [0, 2, ProfileOrderUpdateType.DRAG_AND_DROP]);
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile2', 'profile0'], 'Order updated after no-op drag');
  });

  test('ProfileReorder_MidDragUpdateCancelsCleanly', async function() {
    await setupProfileReorderingTest(3);
    mainViewElement.setDraggingTransitionDurationForTesting(300);
    const initialProfiles = generateProfilesList(3);
    webUIListenerCallback('profiles-list-changed', [...initialProfiles]);
    await microtasksFinished();

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));
    assertEquals(3, cards.length);

    cards[2]!.dispatchEvent(new DragEvent('dragstart'));
    cards[0]!.dispatchEvent(new DragEvent('dragenter'));
    assertTrue(cards[2]!.classList.contains('dragging'));
    assertEquals('0.001', cards[2]!.style.opacity);

    // An external 'profiles-list-changed' (e.g. avatar update) arriving
    // mid-drag resets the active drag cleanly instead of leaving the card
    // invisible or throwing on dragend.
    webUIListenerCallback('profiles-list-changed', [...initialProfiles]);
    await microtasksFinished();
    assertAllCardsClean(cards);

    cards[2]!.dispatchEvent(new DragEvent('dragend'));
    assertAllCardsClean(cards);
    assertEquals(0, browserProxy.getCallCount('updateProfileOrder'));
  });

  function getMenuButtons(card: ProfileCardElement): {
    moreActionsButton: HTMLElement,
    moveLeftButton: HTMLButtonElement|null,
    moveRightButton: HTMLButtonElement|null,
  } {
    const menu = card.shadowRoot.querySelector('profile-card-menu')!;
    return {
      moreActionsButton: menu.$.moreActionsButton,
      moveLeftButton:
          menu.shadowRoot.querySelector<HTMLButtonElement>('#moveLeftButton'),
      moveRightButton:
          menu.shadowRoot.querySelector<HTMLButtonElement>('#moveRightButton'),
    };
  }

  test('ProfileReorder_ContextMenuMoveSingleProfile', async function() {
    await setupProfileReorderingTest(1);

    const card = mainViewElement.shadowRoot.querySelector<ProfileCardElement>(
        'profile-card')!;
    const {moveLeftButton, moveRightButton} = getMenuButtons(card);
    assertFalse(!!moveLeftButton);
    assertFalse(!!moveRightButton);
  });

  test('ProfileReorder_ContextMenuMoveMultipleProfiles', async function() {
    await setupProfileReorderingTest(3);
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile0', 'profile1', 'profile2'], 'Initial order check');

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));
    assertEquals(cards.length, 3);

    // Check available move options on all 3 cards: extremities only have one
    // move direction, while middle cards have both.
    assertFalse(!!getMenuButtons(cards[0]!).moveLeftButton);
    assertTrue(!!getMenuButtons(cards[0]!).moveRightButton);
    assertTrue(!!getMenuButtons(cards[1]!).moveLeftButton);
    assertTrue(!!getMenuButtons(cards[1]!).moveRightButton);
    assertTrue(!!getMenuButtons(cards[2]!).moveLeftButton);
    assertFalse(!!getMenuButtons(cards[2]!).moveRightButton);

    // Move first profile right: [profile0, profile1, profile2] ->
    // [profile1, profile0, profile2].
    getMenuButtons(cards[0]!).moreActionsButton.focus();
    assertTrue(cards[0]!.matches(':focus-within'));
    getMenuButtons(cards[0]!).moreActionsButton.click();
    getMenuButtons(cards[0]!).moveRightButton!.click();
    assertFalse(cards[0]!.matches(':focus-within'));
    let args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [0, 1, ProfileOrderUpdateType.CONTEXT_MENU_BUTTON]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile0', 'profile2'],
        'Order after moving first profile right');

    // Move middle profile right: [profile1, profile0, profile2] ->
    // [profile1, profile2, profile0].
    browserProxy.resetResolver('updateProfileOrder');
    getMenuButtons(cards[1]!).moreActionsButton.focus();
    assertTrue(cards[1]!.matches(':focus-within'));
    getMenuButtons(cards[1]!).moreActionsButton.click();
    getMenuButtons(cards[1]!).moveRightButton!.click();
    assertFalse(cards[1]!.matches(':focus-within'));
    args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [1, 2, ProfileOrderUpdateType.CONTEXT_MENU_BUTTON]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile2', 'profile0'],
        'Order after moving middle profile right');

    // Move last profile left: [profile1, profile2, profile0] ->
    // [profile1, profile0, profile2].
    browserProxy.resetResolver('updateProfileOrder');
    getMenuButtons(cards[2]!).moreActionsButton.focus();
    assertTrue(cards[2]!.matches(':focus-within'));
    getMenuButtons(cards[2]!).moreActionsButton.click();
    getMenuButtons(cards[2]!).moveLeftButton!.click();
    assertFalse(cards[2]!.matches(':focus-within'));
    args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [2, 1, ProfileOrderUpdateType.CONTEXT_MENU_BUTTON]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile0', 'profile2'],
        'Order after moving last profile left');
  });

  test('ProfileReorder_ContextMenuMoveMultipleProfiles_RTL', async function() {
    document.documentElement.dir = 'rtl';
    await setupProfileReorderingTest(3);
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile0', 'profile1', 'profile2'], 'Initial order check');

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));
    assertEquals(cards.length, 3);
    assertTrue(
        cards[0]!.getBoundingClientRect().left >
        cards[1]!.getBoundingClientRect().left);

    // In RTL, cards[0] is visually rightmost and cards[2] is visually leftmost.
    assertTrue(!!getMenuButtons(cards[0]!).moveLeftButton);
    assertFalse(!!getMenuButtons(cards[0]!).moveRightButton);
    assertTrue(!!getMenuButtons(cards[1]!).moveLeftButton);
    assertTrue(!!getMenuButtons(cards[1]!).moveRightButton);
    assertFalse(!!getMenuButtons(cards[2]!).moveLeftButton);
    assertTrue(!!getMenuButtons(cards[2]!).moveRightButton);

    // Move first (rightmost) profile visually left: [profile0, profile1,
    // profile2] -> [profile1, profile0, profile2].
    getMenuButtons(cards[0]!).moreActionsButton.focus();
    assertTrue(cards[0]!.matches(':focus-within'));
    getMenuButtons(cards[0]!).moreActionsButton.click();
    getMenuButtons(cards[0]!).moveLeftButton!.click();
    assertFalse(cards[0]!.matches(':focus-within'));
    let args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [0, 1, ProfileOrderUpdateType.CONTEXT_MENU_BUTTON]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile0', 'profile2'],
        'Order after moving first profile visually left in RTL');

    // Move middle profile visually left: [profile1, profile0, profile2] ->
    // [profile1, profile2, profile0].
    browserProxy.resetResolver('updateProfileOrder');
    getMenuButtons(cards[1]!).moreActionsButton.focus();
    assertTrue(cards[1]!.matches(':focus-within'));
    getMenuButtons(cards[1]!).moreActionsButton.click();
    getMenuButtons(cards[1]!).moveLeftButton!.click();
    assertFalse(cards[1]!.matches(':focus-within'));
    args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [1, 2, ProfileOrderUpdateType.CONTEXT_MENU_BUTTON]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile2', 'profile0'],
        'Order after moving middle profile visually left in RTL');

    // Move last (leftmost) profile visually right: [profile1, profile2,
    // profile0] -> [profile1, profile0, profile2].
    browserProxy.resetResolver('updateProfileOrder');
    getMenuButtons(cards[2]!).moreActionsButton.focus();
    assertTrue(cards[2]!.matches(':focus-within'));
    getMenuButtons(cards[2]!).moreActionsButton.click();
    getMenuButtons(cards[2]!).moveRightButton!.click();
    assertFalse(cards[2]!.matches(':focus-within'));
    args = await browserProxy.whenCalled('updateProfileOrder');
    assertDeepEquals(args, [2, 1, ProfileOrderUpdateType.CONTEXT_MENU_BUTTON]);
    await microtasksFinished();
    assertProfileNamesOrder(
        mainViewElement.getProfileListForTesting(),
        ['profile1', 'profile0', 'profile2'],
        'Order after moving last profile visually right in RTL');
  });

  test('ProfileReorder_ScrollOnDragNearEdges', async function() {
    await setupProfileReorderingTest(4);

    const profilesContainer = mainViewElement.$.profilesContainer;
    profilesContainer.style.maxHeight = '200px';
    profilesContainer.style.width = '200px';

    assertTrue(profilesContainer.scrollHeight > profilesContainer.clientHeight);
    assertEquals(0, profilesContainer.scrollTop);

    const cards = Array.from(
        mainViewElement.shadowRoot.querySelectorAll<ProfileCardElement>(
            'profile-card'));
    const containerRect = profilesContainer.getBoundingClientRect();
    const card0Rect = cards[0]!.getBoundingClientRect();
    const dragX = card0Rect.left + card0Rect.width / 2;

    // Drag the first profile card near the bottom edge of the container to
    // trigger downward scrolling.
    cards[0]!.dispatchEvent(new DragEvent('dragstart', {
      clientX: dragX,
      clientY: card0Rect.top + card0Rect.height / 2,
    }));
    mainViewElement.dispatchEvent(new DragEvent('dragover', {
      clientX: dragX,
      clientY: containerRect.bottom - 10,
    }));

    while (profilesContainer.scrollTop + profilesContainer.clientHeight <
           profilesContainer.scrollHeight) {
      await new Promise(resolve => requestAnimationFrame(resolve));
    }
    assertTrue(profilesContainer.scrollTop > 0);

    // End drag; scrolling should stop.
    cards[0]!.dispatchEvent(new DragEvent('dragend'));
    await microtasksFinished();

    const scrollTopAfterEnd = profilesContainer.scrollTop;
    await new Promise(resolve => requestAnimationFrame(resolve));
    assertEquals(scrollTopAfterEnd, profilesContainer.scrollTop);

    // Drag the last profile card near the top edge to trigger upward scrolling.
    const card3Rect = cards[3]!.getBoundingClientRect();
    cards[3]!.dispatchEvent(new DragEvent('dragstart', {
      clientX: dragX,
      clientY: card3Rect.top + card3Rect.height / 2,
    }));
    mainViewElement.dispatchEvent(new DragEvent('dragover', {
      clientX: dragX,
      clientY: containerRect.top + 10,
    }));

    while (profilesContainer.scrollTop > 0) {
      await new Promise(resolve => requestAnimationFrame(resolve));
    }
    assertEquals(0, profilesContainer.scrollTop);

    cards[3]!.dispatchEvent(new DragEvent('dragend'));
    await microtasksFinished();
  });

});
