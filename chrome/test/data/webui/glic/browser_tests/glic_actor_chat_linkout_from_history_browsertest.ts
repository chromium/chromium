// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// cc_file_path:
// chrome/browser/glic/actor/glic_actor_chat_linkout_from_history_browsertest.cc

import {ActorTaskStopReason, InvocationSource} from '/glic/glic_api/glic_api.js';
import type {PanelOpeningData, PerformActionsOptions} from '/glic/glic_api/glic_api.js';

import {ApiTestFixtureBase, assertDefined, assertEquals, assertTrue, observeSequence, testMain} from './browser_test_base.js';
import type {SequencedSubscriber} from './browser_test_base.js';

// Must match `kConversationId` in the .cc file.
const CONVERSATION_ID = 'c_chat_linkout_test';

class GlicActorChatLinkoutFromHistoryBrowserTest extends ApiTestFixtureBase {
  override async setUpTest() {
    await this.client.waitForFirstOpen();
  }

  // Registers the conversation, opens a page with an `echo` WebMCP tool and
  // creates a task. Returns the task ID.
  async startTaskOnScriptToolPage(): Promise<number> {
    assertDefined(this.host.registerConversation);
    assertDefined(this.host.createTask);
    // Critical actions are saved with the conversation of their task.
    await this.host.registerConversation(
        {conversationId: CONVERSATION_ID, conversationTitle: 'Chat linkout'});
    assertTrue(await this.browser.navigateActiveTab(
        this.getHttpsUrl('/actor/script_tool.html')));
    const taskId = await this.host.createTask();
    assertTrue(taskId > 0);
    return taskId;
  }

  async performActionsAndExpectOk(
      actions: ArrayBuffer, options?: PerformActionsOptions) {
    assertDefined(this.host.performActions);
    const result = options === undefined ?
        await this.host.performActions(actions) :
        await this.host.performActions(actions, options);
    assertEquals('kOk', await this.browser.parseActionsResult(result));
  }

  // Runs the `echo` WebMCP tool, which saves a critical action.
  async runEchoTool(taskId: number, options?: PerformActionsOptions) {
    const echoAction = await this.browser.makeScriptToolAction(
        taskId, 'echo', JSON.stringify({text: 'hello'}));
    await this.performActionsAndExpectOk(echoAction, options);
  }

  async stopTask(taskId: number) {
    assertDefined(this.host.stopActorTask);
    await this.host.stopActorTask(taskId, ActorTaskStopReason.TASK_COMPLETE);
  }

  // Waits until the panel is opened from the chrome://history chat linkout at
  // `expectedTurnId`, and checks that it opens the conversation.
  async waitForOpenFromHistory(
      panelOpenings: SequencedSubscriber<PanelOpeningData>,
      expectedTurnId: string|undefined) {
    const data = await panelOpenings.waitFor(data => {
      return data.invocationSource ===
          InvocationSource.HISTORY_PAGE_CHAT_LINKOUT &&
          data.conversationInfo?.turnId === expectedTurnId;
    });
    assertEquals(CONVERSATION_ID, data.conversationInfo?.conversationId);
  }

  async testOpenChatLandsOnRecordedTurn() {
    const taskId = await this.startTaskOnScriptToolPage();
    await this.runEchoTool(taskId, {turnId: 'r_e2e_turn_42'});
    await this.stopTask(taskId);

    // The browser clicks "Go to Gemini chat" on chrome://history.
    const panelOpenings = observeSequence(this.client.panelOpenData);
    await this.advanceToNextStep({taskId});
    await this.waitForOpenFromHistory(panelOpenings, 'r_e2e_turn_42');
  }

  async testGoToGeminiChatPrefersAnchoredActionOnVisit() {
    const taskId = await this.startTaskOnScriptToolPage();
    await this.runEchoTool(taskId, {turnId: 'r_turn_anchored'});
    await this.stopTask(taskId);

    // The browser adds a newer unanchored action on the same visit and clicks
    // "Go to Gemini chat" on chrome://history.
    const panelOpenings = observeSequence(this.client.panelOpenData);
    await this.advanceToNextStep({taskId});
    await this.waitForOpenFromHistory(panelOpenings, 'r_turn_anchored');
  }

  async testOpenChatWithoutTurnId() {
    const taskId = await this.startTaskOnScriptToolPage();
    await this.runEchoTool(taskId);
    await this.stopTask(taskId);

    const panelOpenings = observeSequence(this.client.panelOpenData);
    await this.advanceToNextStep({taskId});
    await this.waitForOpenFromHistory(panelOpenings, undefined);
  }

  async testOpenChatSelectsTurnOfClickedAction() {
    const taskId = await this.startTaskOnScriptToolPage();
    await this.runEchoTool(taskId, {turnId: 'r_turn_1'});
    await this.runEchoTool(taskId, {turnId: 'r_turn_2'});
    await this.stopTask(taskId);

    const panelOpenings = observeSequence(this.client.panelOpenData);
    // The browser opens the conversation for the first action.
    await this.advanceToNextStep({taskId});
    await this.waitForOpenFromHistory(panelOpenings, 'r_turn_1');
    // The browser opens the conversation for the second action.
    await this.advanceToNextStep();
    await this.waitForOpenFromHistory(panelOpenings, 'r_turn_2');
  }

  async testOpenChatWhileTaskIsOngoing() {
    const actuatingTabId = this.testParams as string;
    const taskId = await this.startTaskOnScriptToolPage();
    await this.runEchoTool(taskId, {turnId: 'r_turn_ongoing_1'});

    // Keep the task running while the browser opens the linkout in another tab.
    const panelOpenings = observeSequence(this.client.panelOpenData);
    await this.advanceToNextStep({taskId});
    await this.waitForOpenFromHistory(panelOpenings, 'r_turn_ongoing_1');

    // The ongoing task should still accept actions on the actuating tab and
    // record the new turn's anchor.
    const secondEchoAction = await this.browser.makeScriptToolAction(
        taskId, 'echo', JSON.stringify({text: 'still running'}),
        actuatingTabId);
    await this.performActionsAndExpectOk(
        secondEchoAction, {turnId: 'r_turn_ongoing_2'});
    await this.stopTask(taskId);
  }
}

testMain([
  GlicActorChatLinkoutFromHistoryBrowserTest,
]);
