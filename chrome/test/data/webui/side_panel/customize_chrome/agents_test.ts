// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://customize-chrome-side-panel.top-chrome/customize_agents/agents.js';

import type {AgentsElement} from 'chrome://customize-chrome-side-panel.top-chrome/customize_agents/agents.js';
import {AgentEntryPointPosition, AgentFlyoutContent, AgentHoverBehavior, AgentLeftClickAction, AgentSidePanelPosition, AgentTabIndicatorStyle, browserProxyFactory, CustomizeToolbarHandlerRemote} from 'chrome://customize-chrome-side-panel.top-chrome/customize_toolbar.mojom-webui.js';
import type {AgentSettings, CustomizeToolbarClientRemote, CustomizeToolbarHandlerInterface} from 'chrome://customize-chrome-side-panel.top-chrome/customize_toolbar.mojom-webui.js';
import type {CrRadioButtonElement} from 'chrome://resources/cr_elements/cr_radio_button/cr_radio_button.js';
import type {CrRadioGroupElement} from 'chrome://resources/cr_elements/cr_radio_group/cr_radio_group.js';
import type {CrSliderElement} from 'chrome://resources/cr_elements/cr_slider/cr_slider.js';
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from './test_support.js';

suite('CustomizeAgentsTest', () => {
  let handler: TestMock<CustomizeToolbarHandlerInterface>;
  let customizeToolbarCallbackRouterRemote: CustomizeToolbarClientRemote;
  let agentsElement: AgentsElement;

  function createAgentSettings(overrides: Partial<AgentSettings> = {}):
      AgentSettings {
    return {
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOff,
      hoverDelay: {microseconds: 300000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: false,
      showActuationOverlay: true,
      ...overrides,
    };
  }

  function getNotificationCenterButtonGroup(): CrRadioGroupElement {
    return agentsElement.$.agentsCard.querySelector<CrRadioGroupElement>(
        '#agentNotificationCenterButtonGroup')!;
  }

  function getActuationOverlayGroup(): CrRadioGroupElement {
    return agentsElement.$.agentsCard.querySelector<CrRadioGroupElement>(
        '#agentActuationOverlayGroup')!;
  }

  function createAgentsElement(
      agentSettings: AgentSettings = createAgentSettings({
        followGlicPositionSupported: true,
        aroundTabIndicatorSupported: true,
      }),
      isCustomized: boolean = false) {
    handler.setResultFor(
        'getAgentSettings', Promise.resolve({settings: agentSettings}));
    handler.setResultFor(
        'getIsAgentsCustomized', Promise.resolve({customized: isCustomized}));
    agentsElement = document.createElement('customize-chrome-agents');
    document.body.appendChild(agentsElement);
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(
        CustomizeToolbarHandlerRemote,
        (mock: CustomizeToolbarHandlerRemote) => {
          const {instance, remote} = browserProxyFactory.createForTest(mock);
          browserProxyFactory.setInstance(instance);
          customizeToolbarCallbackRouterRemote = remote;
        });
  });

  test('agents element added to side panel', () => {
    createAgentsElement();
    assertTrue(document.body.contains(agentsElement));
    assertEquals(1, handler.getCallCount('getAgentSettings'));
    assertEquals(1, handler.getCallCount('getIsAgentsCustomized'));
  });

  test('clicking back button creates event', async () => {
    createAgentsElement();
    const eventPromise = eventToPromise('back-click', agentsElement);
    agentsElement.$.heading.getBackButton().click();
    const event = await eventPromise;
    assertTrue(!!event);
  });

  test('controls update backend, reset independently, and sync', async () => {
    // Start with non-default settings to prove getAgentSettings() hydrates UI.
    createAgentsElement(
        {
          entryPointPosition: AgentEntryPointPosition.kLeftOfOmnibox,
          followGlicPositionSupported: true,
          leftClickAction: AgentLeftClickAction.kNewFullScreenChat,
          sidePanelPosition: AgentSidePanelPosition.kRight,
          hoverBehavior: AgentHoverBehavior.kOpenFlyoutNotPersistent,
          hoverDelay: {microseconds: 600000n},
          tabIndicatorStyle: AgentTabIndicatorStyle.kLeftOfFavicon,
          aroundTabIndicatorSupported: true,
          flyoutContent: AgentFlyoutContent.kChrome,
          showNotificationCenterButton: true,
          showActuationOverlay: true,
        },
        /*isCustomized=*/ false);
    await microtasksFinished();

    const agentsCard = agentsElement.$.agentsCard;
    const positionGroup =
        agentsCard.querySelector<CrRadioGroupElement>('#agentPositionGroup')!;
    const leftClickGroup =
        agentsCard.querySelector<CrRadioGroupElement>('#agentLeftClickGroup')!;
    const sidePanelPositionGroup =
        agentsCard.querySelector<CrRadioGroupElement>(
            '#agentSidePanelPositionGroup')!;
    const hoverGroup =
        agentsCard.querySelector<CrRadioGroupElement>('#agentHoverGroup')!;
    const delayRow =
        agentsCard.querySelector<HTMLElement>('#agentHoverDelayRow')!;
    const delaySlider =
        agentsCard.querySelector<CrSliderElement>('#agentHoverDelaySlider')!;
    const delayValue =
        agentsCard.querySelector<HTMLElement>('#agentHoverDelayValue')!;
    const tabIndicatorGroup = agentsCard.querySelector<CrRadioGroupElement>(
        '#agentTabIndicatorGroup')!;
    const resetButton =
        agentsElement.shadowRoot.querySelector<HTMLButtonElement>(
            '#resetToDefaultButton')!;

    assertEquals('left-of-omnibox', positionGroup.selected);
    assertEquals('new-full-screen-chat', leftClickGroup.selected);
    assertEquals('right', sidePanelPositionGroup.selected);
    assertEquals('open-flyout-not-persistent', hoverGroup.selected);
    assertEquals('left-of-favicon', tabIndicatorGroup.selected);
    assertFalse(delayRow.hidden);
    assertEquals(6, delaySlider.value);
    assertEquals('0.6s', delayValue.textContent.trim());
    assertTrue(resetButton.disabled);

    // Select Tab strip position and confirm Reset button enables when the
    // backend pushes setAgentSettings (without sending a duplicate
    // getIsAgentsCustomized IPC from the local click handler).
    assertEquals(1, handler.getCallCount('getIsAgentsCustomized'));
    handler.setResultFor(
        'getIsAgentsCustomized', Promise.resolve({customized: true}));
    positionGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="tab-strip"]')!.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAgentEntryPointPosition'));
    assertEquals(
        AgentEntryPointPosition.kTabStrip,
        handler.getArgs('setAgentEntryPointPosition')[0]);
    assertEquals(1, handler.getCallCount('getIsAgentsCustomized'));

    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kTabStrip,
      followGlicPositionSupported: true,
      leftClickAction: AgentLeftClickAction.kNewFullScreenChat,
      sidePanelPosition: AgentSidePanelPosition.kRight,
      hoverBehavior: AgentHoverBehavior.kOpenFlyoutNotPersistent,
      hoverDelay: {microseconds: 600000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kLeftOfFavicon,
      aroundTabIndicatorSupported: true,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('getIsAgentsCustomized'));
    assertFalse(resetButton.disabled);

    // Select Follow Gemini button position.
    positionGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="follow-glic"]')!.click();
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('setAgentEntryPointPosition'));
    assertEquals(
        AgentEntryPointPosition.kFollowGlic,
        handler.getArgs('setAgentEntryPointPosition')[1]);

    // Select Chat about current tab left-click action.
    leftClickGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="chat-about-current-tab"]')!.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAgentLeftClickAction'));
    assertEquals(
        AgentLeftClickAction.kChatAboutCurrentTab,
        handler.getArgs('setAgentLeftClickAction')[0]);

    // Select Left side panel position.
    sidePanelPositionGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="left"]')!.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAgentSidePanelPosition'));
    assertEquals(
        AgentSidePanelPosition.kLeft,
        handler.getArgs('setAgentSidePanelPosition')[0]);

    // Adjust slider to 0.7s (tick index 7 -> 700ms).
    delaySlider.value = 7;
    delaySlider.dispatchEvent(new CustomEvent('cr-slider-value-changed'));
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAgentHoverDelay'));
    assertEquals(
        700000n, handler.getArgs('setAgentHoverDelay')[0].microseconds);
    assertEquals('0.7s', delayValue.textContent.trim());

    // Switching hover behavior to Off hides the hover delay slider.
    hoverGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="off"]')!.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAgentHoverBehavior'));
    assertEquals(
        AgentHoverBehavior.kOff, handler.getArgs('setAgentHoverBehavior')[0]);
    assertTrue(delayRow.hidden);

    // Select Around favicon, then Around tab indicator styles.
    tabIndicatorGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="around-favicon"]')!.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('setAgentTabIndicatorStyle'));
    assertEquals(
        AgentTabIndicatorStyle.kAroundFavicon,
        handler.getArgs('setAgentTabIndicatorStyle')[0]);

    tabIndicatorGroup
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="around-tab"]')!.click();
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('setAgentTabIndicatorStyle'));
    assertEquals(
        AgentTabIndicatorStyle.kAroundTab,
        handler.getArgs('setAgentTabIndicatorStyle')[1]);

    // Clicking Reset to default calls resetAgentSettingsToDefault() and not
    // Toolbar's resetToDefault().
    resetButton.click();
    await microtasksFinished();
    assertEquals(1, handler.getCallCount('resetAgentSettingsToDefault'));
    assertEquals(0, handler.getCallCount('resetToDefault'));

    // External update from backend updates all controls and reset button state.
    handler.setResultFor(
        'getIsAgentsCustomized', Promise.resolve({customized: false}));
    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOpenFlyoutPermanent,
      hoverDelay: {microseconds: 500000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals('right-of-omnibox', positionGroup.selected);
    assertFalse(
        !!positionGroup.querySelector('cr-radio-button[name="follow-glic"]'));
    assertEquals('open-flyout', leftClickGroup.selected);
    assertEquals('left', sidePanelPositionGroup.selected);
    assertEquals('open-flyout-permanent', hoverGroup.selected);
    assertEquals('right-of-tab', tabIndicatorGroup.selected);
    assertFalse(!!tabIndicatorGroup.querySelector(
        'cr-radio-button[name="around-tab"]'));
    assertFalse(delayRow.hidden);
    assertEquals(5, delaySlider.value);
    assertEquals('0.5s', delayValue.textContent.trim());
    assertTrue(resetButton.disabled);
  });

  test('defaults notification center button off before load', async () => {
    const initialResolver = new PromiseResolver<{settings: AgentSettings}>();
    handler.setResultFor('getAgentSettings', initialResolver.promise);
    handler.setResultFor(
        'getIsAgentsCustomized', Promise.resolve({customized: false}));
    agentsElement = document.createElement('customize-chrome-agents');
    document.body.appendChild(agentsElement);
    await microtasksFinished();
    assertEquals('off', getNotificationCenterButtonGroup().selected);
  });

  test('hydrates notification center button on', async () => {
    createAgentsElement(
        createAgentSettings({showNotificationCenterButton: true}));
    await microtasksFinished();
    assertEquals('on', getNotificationCenterButtonGroup().selected);
  });

  test('hydrates notification center button off', async () => {
    createAgentsElement(
        createAgentSettings({showNotificationCenterButton: false}));
    await microtasksFinished();
    assertEquals('off', getNotificationCenterButtonGroup().selected);
  });

  test('selecting notification center button off updates backend', async () => {
    createAgentsElement(
        createAgentSettings({showNotificationCenterButton: true}));
    await microtasksFinished();
    getNotificationCenterButtonGroup()
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="off"]')!.click();
    await microtasksFinished();
    assertEquals(
        false, handler.getArgs('setAgentShowNotificationCenterButton')[0]);
  });

  test('selecting notification center button on updates backend', async () => {
    createAgentsElement(
        createAgentSettings({showNotificationCenterButton: false}));
    await microtasksFinished();
    getNotificationCenterButtonGroup()
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="on"]')!.click();
    await microtasksFinished();
    assertEquals(
        true, handler.getArgs('setAgentShowNotificationCenterButton')[0]);
  });

  test('syncs notification center button from backend push', async () => {
    createAgentsElement(
        createAgentSettings({showNotificationCenterButton: true}));
    await microtasksFinished();
    customizeToolbarCallbackRouterRemote.setAgentSettings(
        createAgentSettings({showNotificationCenterButton: false}));
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('off', getNotificationCenterButtonGroup().selected);
  });

  test('actuation overlay hydrates, updates backend, and syncs', async () => {
    createAgentsElement(createAgentSettings({showActuationOverlay: false}));
    await microtasksFinished();
    assertEquals('off', getActuationOverlayGroup().selected);

    getActuationOverlayGroup()
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="on"]')!.click();
    await microtasksFinished();
    assertEquals(true, handler.getArgs('setAgentShowActuationOverlay')[0]);

    getActuationOverlayGroup()
        .querySelector<CrRadioButtonElement>(
            'cr-radio-button[name="off"]')!.click();
    await microtasksFinished();
    assertEquals(false, handler.getArgs('setAgentShowActuationOverlay')[1]);

    customizeToolbarCallbackRouterRemote.setAgentSettings(
        createAgentSettings({showActuationOverlay: true}));
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals('on', getActuationOverlayGroup().selected);
  });

  test('ignores stale initial getAgentSettings after push', async () => {
    const initialResolver = new PromiseResolver<{settings: AgentSettings}>();
    handler.setResultFor('getAgentSettings', initialResolver.promise);
    handler.setResultFor(
        'getIsAgentsCustomized', Promise.resolve({customized: false}));
    agentsElement = document.createElement('customize-chrome-agents');
    document.body.appendChild(agentsElement);
    await microtasksFinished();

    // Newer push arrives before the initial getAgentSettings() resolves.
    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kTabStrip,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kChatAboutCurrentTab,
      sidePanelPosition: AgentSidePanelPosition.kRight,
      hoverBehavior: AgentHoverBehavior.kOpenFlyoutPermanent,
      hoverDelay: {microseconds: 800000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kAroundFavicon,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    // Resolving the stale snapshot must not overwrite the pushed state.
    initialResolver.resolve({
      settings: {
        entryPointPosition: AgentEntryPointPosition.kLeftOfOmnibox,
        followGlicPositionSupported: false,
        leftClickAction: AgentLeftClickAction.kOpenFlyout,
        sidePanelPosition: AgentSidePanelPosition.kLeft,
        hoverBehavior: AgentHoverBehavior.kOff,
        hoverDelay: {microseconds: 200000n},
        tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
        aroundTabIndicatorSupported: false,
        flyoutContent: AgentFlyoutContent.kChrome,
        showNotificationCenterButton: true,
        showActuationOverlay: true,
      },
    });
    await microtasksFinished();

    const agentsCard = agentsElement.$.agentsCard;
    assertEquals(
        'tab-strip',
        agentsCard.querySelector<CrRadioGroupElement>(
                      '#agentPositionGroup')!.selected);
    assertEquals(
        'chat-about-current-tab',
        agentsCard.querySelector<CrRadioGroupElement>(
                      '#agentLeftClickGroup')!.selected);
    assertEquals(
        'right',
        agentsCard
            .querySelector<CrRadioGroupElement>(
                '#agentSidePanelPositionGroup')!.selected);
    assertEquals(
        'open-flyout-permanent',
        agentsCard.querySelector<CrRadioGroupElement>(
                      '#agentHoverGroup')!.selected);
    assertEquals(
        8,
        agentsCard.querySelector<CrSliderElement>(
                      '#agentHoverDelaySlider')!.value);
  });

  test('applies deferred hoverDelay once slider interaction ends', async () => {
    createAgentsElement({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOpenFlyoutNotPersistent,
      hoverDelay: {microseconds: 400000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await microtasksFinished();

    const agentsCard = agentsElement.$.agentsCard;
    const delaySlider =
        agentsCard.querySelector<CrSliderElement>('#agentHoverDelaySlider')!;
    const delayValue =
        agentsCard.querySelector<HTMLElement>('#agentHoverDelayValue')!;
    assertEquals(4, delaySlider.value);

    // Mid-drag update defers hoverDelay until dragging ends.
    delaySlider.dragging = true;
    await microtasksFinished();
    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOpenFlyoutNotPersistent,
      hoverDelay: {microseconds: 900000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(4, delaySlider.value);
    assertEquals('0.4s', delayValue.textContent.trim());

    // Ending the drag flushes the deferred delay.
    delaySlider.dragging = false;
    await microtasksFinished();
    assertEquals(9, delaySlider.value);
    assertEquals('0.9s', delayValue.textContent.trim());

    // A local slider edit supersedes a deferred incoming delay.
    delaySlider.updatingFromKey = true;
    await microtasksFinished();
    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOpenFlyoutNotPersistent,
      hoverDelay: {microseconds: 100000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    delaySlider.value = 6;
    delaySlider.dispatchEvent(new CustomEvent('cr-slider-value-changed'));
    delaySlider.updatingFromKey = false;
    await microtasksFinished();
    assertEquals(6, delaySlider.value);
    assertEquals('0.6s', delayValue.textContent.trim());

    // Resetting hoverBehavior to kOff mid-drag applies the reset delay
    // immediately so re-enabling hover later shows the reset value.
    delaySlider.dragging = true;
    await microtasksFinished();
    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOff,
      hoverDelay: {microseconds: 300000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kChrome,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
    assertEquals(3, delaySlider.value);
    assertEquals('0.3s', delayValue.textContent.trim());
  });

  test('hydrates flyout content from initial settings', async () => {
    createAgentsElement({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOff,
      hoverDelay: {microseconds: 300000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kAgent,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await microtasksFinished();

    assertEquals(
        'agent',
        agentsElement.$.agentsCard
            .querySelector<CrRadioGroupElement>(
                '#agentFlyoutContentGroup')!.selected);
  });

  test('selecting agent flyout content updates backend', async () => {
    createAgentsElement();
    await microtasksFinished();

    agentsElement.$.agentsCard
        .querySelector<CrRadioButtonElement>(
            '#agentFlyoutContentGroup cr-radio-button[name="agent"]')!.click();
    await microtasksFinished();

    assertEquals(
        AgentFlyoutContent.kAgent, handler.getArgs('setAgentFlyoutContent')[0]);
  });

  test('pushed settings update flyout content', async () => {
    createAgentsElement();
    await microtasksFinished();

    customizeToolbarCallbackRouterRemote.setAgentSettings({
      entryPointPosition: AgentEntryPointPosition.kRightOfOmnibox,
      followGlicPositionSupported: false,
      leftClickAction: AgentLeftClickAction.kOpenFlyout,
      sidePanelPosition: AgentSidePanelPosition.kLeft,
      hoverBehavior: AgentHoverBehavior.kOff,
      hoverDelay: {microseconds: 300000n},
      tabIndicatorStyle: AgentTabIndicatorStyle.kRightOfTab,
      aroundTabIndicatorSupported: false,
      flyoutContent: AgentFlyoutContent.kAgent,
      showNotificationCenterButton: true,
      showActuationOverlay: true,
    });
    await customizeToolbarCallbackRouterRemote.$.flushForTesting();
    await microtasksFinished();

    assertEquals(
        'agent',
        agentsElement.$.agentsCard
            .querySelector<CrRadioGroupElement>(
                '#agentFlyoutContentGroup')!.selected);
  });
});
