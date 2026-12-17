// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview chrome://ttc-internals: a live view of the current (or last)
 * TTC session. Shows pipeline health, a timeline, turns with the exact audio
 * sent and received, the transcript, tool calls traced to their effect,
 * problems detected in real time and the session's events.
 */

import type {TimeDelta} from '//resources/mojo/mojo/public/mojom/base/time.mojom-webui.js';

import {exportWav, playRange} from './audio.js';
import {BrowserProxy} from './browser_proxy.js';
import {hasSession, isLive, markAllDirty, markTimelineDirty, scheduleRender, sessionNowMs, setFrameCallback, state} from './state.js';
import {drawTimeline, initTimeline, issueSeverity, jumpToTime, setLive} from './timeline.js';
import {AudioStream, Health, IssueCategory, IssueSeverity, ToolEffect, ToolStatus} from './ttc_debug.mojom-webui.js';
import type {AudioSegment, Issue, Snapshot, State, TabSnapshot, TimelineEvent, ToolCall, Turn} from './ttc_debug.mojom-webui.js';
import {$, download, el, flash, formatClock, formatMs, kvTable, logError, num, prettyJson, toMs, TOOL_EFFECT_NAME, TOOL_STATUS_NAME, toolEffectText, TURN_STATUS_NAME} from './util.js';

const HEALTH: Record<Health, string> = {
  [Health.kIdle]: 'idle',
  [Health.kOk]: 'ok',
  [Health.kWarning]: 'warning',
  [Health.kError]: 'error',
};
// The record's names for severities, used as labels and in class names.
const SEVERITY_NAME: Record<IssueSeverity, string> = {
  [IssueSeverity.kInfo]: 'info',
  [IssueSeverity.kWarning]: 'warning',
  [IssueSeverity.kError]: 'error',
};
const SEVERITY_ICON: Record<IssueSeverity, string> = {
  [IssueSeverity.kInfo]: '🔵',
  [IssueSeverity.kWarning]: '🟠',
  [IssueSeverity.kError]: '🔴',
};
const CATEGORY_NAME: Record<IssueCategory, string> = {
  [IssueCategory.kTool]: 'tool',
  [IssueCategory.kServer]: 'server',
  [IssueCategory.kTransport]: 'transport',
  [IssueCategory.kAudio]: 'audio',
  [IssueCategory.kPageContext]: 'page context',
  [IssueCategory.kModel]: 'model',
  [IssueCategory.kActor]: 'actor',
};
// Events too frequent or too detailed for the Events list: the record's
// frequent events, and actor journal entries. The timeline shows them.
const VERBOSE_KINDS =
    new Set(['mic_level', 'output_level', 'chunk_sent', 'playback', 'actor']);
// Events that mean something went wrong or data was lost. Problems (`issue`
// events) are colored by severity.
const ERROR_KINDS = new Set([
  'error',
  'frame_dropped',
  'no_response_suspected',
  'items_truncated',
  'audio_cap_reached',
]);
// Shown in place of text that the record left out.
const TEXT_DROPPED = '(not recorded: the session\'s text limit was reached)';
// Events that end a run of transcript text, so that separate utterances
// and replies get their own lines.
const TRANSCRIPT_BREAKS =
    new Set(['speech_start', 'turn_complete', 'interrupted', 'tool_start']);
// Events that change the transcript.
const TRANSCRIPT_KINDS =
    new Set(['transcript_in', 'transcript_out', ...TRANSCRIPT_BREAKS]);
// How much input audio before and after the speech a turn's "Said" button
// plays, and how much it plays when the start of the speech is unknown.
const TURN_AUDIO_PADDING_MS = 300;
const FALLBACK_SPEECH_MS = 4000;
// The most actor steps the record keeps per tool call.
// LINT.IfChange(MaxActorSteps)
const MAX_ACTOR_STEPS = 60;
// LINT.ThenChange(//chrome/browser/ttc/debug/ttc_debug_session.h:MaxActorSteps)
// Title of the Target cell of a dispatched call that reported no tab.
const NO_TARGET_TITLE = 'No target tab reported (browser-level tools, ' +
    'get_screenshot and get_pointer don\'t act on a tab)';
// How many of the most recent events the Events list shows.
const MAX_LISTED_EVENTS = 400;
// How close to the bottom (in pixels) a list counts as scrolled to the end.
const AT_BOTTOM_SLACK_PX = 4;

// ---------------------------------------------------------------------------
// State updates

// Asks the browser for the full state, unless a request is already pending.
// The reply arrives as onState(), ordered with onUpdate().
function requestState() {
  if (state.awaitingState) {
    return;
  }
  state.awaitingState = true;
  BrowserProxy.getInstance().handler.requestState();
}

function onState({snapshot, events, turns, toolCalls, issues}: State) {
  state.awaitingState = false;
  state.events = events;
  state.turns = new Map(turns.map(turn => [turn.index, turn]));
  state.toolCalls = new Map(toolCalls.map(call => [call.id, call]));
  state.issues = new Map(issues.map(issue => [issue.id, issue]));
  setSnapshot(snapshot);
  markAllDirty();
}

// Whether the Events list shows `event`.
function isListedEvent(event: TimelineEvent, showFrames: boolean): boolean {
  return !VERBOSE_KINDS.has(event.kind) &&
      (showFrames || event.kind !== 'server_frame');
}

function setSnapshot(snapshot: Snapshot) {
  state.snapshot = snapshot;
  state.snapshotReceivedAt = performance.now();
  renderHeader();
  renderPipeline();
  scheduleRender();
}

function onUpdate(
    snapshot: Snapshot, firstEventIndex: bigint, newEvents: TimelineEvent[],
    changedTurns: Turn[], changedToolCalls: ToolCall[],
    changedIssues: Issue[]) {
  // The pending OnState() already includes this update.
  if (state.awaitingState) {
    return;
  }
  // Events may overlap with what OnState() had; skip those. A gap means
  // updates were missed, so start over.
  const first = Number(firstEventIndex);
  if (first > state.events.length) {
    requestState();
    return;
  }
  // Only rebuild the lists whose content changed.
  const dirty = state.dirty;
  const showFrames = $<HTMLInputElement>('show-frames').checked;
  const added = newEvents.slice(state.events.length - first);
  for (const event of added) {
    state.events.push(event);
    if (TRANSCRIPT_KINDS.has(event.kind)) {
      dirty.transcript = true;
    }
    if (isListedEvent(event, showFrames)) {
      dirty.events = true;
    }
  }
  if (changedTurns.length) {
    dirty.turns = true;
  }
  for (const turn of changedTurns) {
    state.turns.set(turn.index, turn);
  }
  if (changedToolCalls.length) {
    dirty.toolCalls = true;
    // Tool call lines in the transcript show the call's status.
    dirty.transcript = true;
  }
  for (const call of changedToolCalls) {
    // The Turns table counts tool calls per turn.
    if (!state.toolCalls.has(call.id)) {
      dirty.turns = true;
    }
    state.toolCalls.set(call.id, call);
  }
  if (changedIssues.length) {
    dirty.problems = true;
  }
  let newError = false;
  for (const issue of changedIssues) {
    const previous = state.issues.get(issue.id);
    if (issue.severity === IssueSeverity.kError && issue.resolvedMs === null &&
        (!previous || previous.count !== issue.count)) {
      newError = true;
    }
    // The Turns table counts problems per turn, and the Tool calls table shows
    // the problems of each call.
    if (!previous && issue.turnIndex !== null) {
      dirty.turns = true;
    }
    if (issue.toolCallId !== null) {
      dirty.toolCalls = true;
    }
    state.issues.set(issue.id, issue);
  }
  setSnapshot(snapshot);
  if (newError) {
    flash($('problems-card'));
    flash($('problems-badge'));
  }
  markTimelineDirty();
}

// ---------------------------------------------------------------------------
// Header, banners, pipeline

function renderHeader() {
  const snapshot = state.snapshot;
  const session = hasSession();
  $('empty-state').hidden = session;

  const chip = $('transport-chip');
  if (!state.connected) {
    chip.className = 'chip error';
    chip.textContent = 'Disconnected from browser';
  } else if (!snapshot || !session) {
    chip.className = 'chip idle';
    chip.textContent = 'No session';
  } else if (snapshot.ended) {
    chip.className = 'chip idle';
    chip.textContent = 'Session ended';
  } else if (snapshot.transportConnected) {
    chip.className = 'chip ok';
    chip.textContent =
        snapshot.speaking ? 'Connected · user speaking' : 'Connected';
  } else {
    chip.className = 'chip error';
    chip.textContent = 'Transport disconnected';
  }

  const badge = $('problems-badge');
  badge.hidden = !session;
  if (snapshot && session) {
    const errors = snapshot.openErrors;
    const warnings = snapshot.openWarnings;
    const parts = [];
    if (errors) {
      parts.push(`${errors} error${errors === 1 ? '' : 's'}`);
    }
    if (warnings) {
      parts.push(`${warnings} warning${warnings === 1 ? '' : 's'}`);
    }
    // Only swaps the severity class: updates must not cut a flash short.
    badge.classList.remove('idle', 'ok', 'warning', 'error');
    badge.classList.add(errors ? 'error' : warnings ? 'warning' : 'ok');
    badge.textContent = parts.length ? parts.join(' · ') : 'No problems';
  }

  const sessionId = snapshot && session ? snapshot.serverSessionId : '';
  $('session-id').textContent = sessionId ? `server session ${sessionId}` : '';
  $('copy-session-id').hidden = !sessionId;
  // Without a session there is nothing to export.
  for (const id of ['export-json', 'export-input-wav', 'export-output-wav']) {
    $<HTMLButtonElement>(id).disabled = !session;
  }

  const banner = $('banner');
  banner.hidden = !(snapshot && session && snapshot.noResponseSuspected);
  banner.textContent = snapshot && !banner.hidden ?
      `⚠ No response suspected. ${snapshot.noResponseDetail}` :
      '';

  const errorBanner = $('error-banner');
  errorBanner.hidden = !(snapshot && session && snapshot.lastError);
  errorBanner.textContent = snapshot && !errorBanner.hidden ?
      `Last error: ${snapshot.lastError}` :
      '';

  const counters = $('counters');
  counters.replaceChildren();
  if (snapshot && session) {
    const items: Array<[string, string | number, string?]> = [
      ['Chunks sent', num(snapshot.chunksSent)],
      ['Sent', `${(num(snapshot.bytesSent) / 1024).toFixed(0)} KB`],
      ['Frames dropped', num(snapshot.framesDropped)],
      ['Server frames', num(snapshot.serverFrames)],
      ['Audio chunks received', num(snapshot.audioChunksReceived)],
      ['Played', num(snapshot.audioChunksPlayed)],
      [
        'Recorded audio',
        `${(num(snapshot.audioBytes) / 1048576).toFixed(1)} / ` +
            `${(num(snapshot.audioCapBytes) / 1048576).toFixed(0)} MB` +
            (snapshot.audioCapReached ? ' (cap reached)' : ''),
      ],
      ['Session time', formatClock(sessionNowMs())],
    ];
    const droppedItems = num(snapshot.droppedItems);
    if (droppedItems > 0) {
      items.push([
        'Items not fully recorded',
        droppedItems,
        'Tool calls, problems and turns that were dropped, or kept without ' +
            'all their text, because the session reached its limits',
      ]);
    }
    if (snapshot.eventsTruncated || snapshot.frequentEventsTruncated) {
      items.push([
        'Events not recorded',
        snapshot.frequentEventsTruncated ?
            (snapshot.eventsTruncated ? 'levels and others' : 'levels') :
            'some',
        'The session reached its event limit; later events of this kind ' +
            'were not recorded. Levels include mic and output levels, ' +
            'chunks sent and playback',
      ]);
    }
    for (const [label, value, title] of items) {
      counters.append(
          el('span', {title}, `${label}: `, el('b', {}, String(value))));
    }
  }
}

function renderPipeline() {
  const pipeline = $('pipeline');
  pipeline.replaceChildren();
  const snapshot = state.snapshot;
  if (!snapshot || !snapshot.hasSession) {
    return;
  }
  snapshot.stages.forEach((stage, i) => {
    if (i > 0) {
      pipeline.append(el('div', {className: 'arrow'}, '→'));
    }
    const health = HEALTH[stage.health];
    pipeline.append(
        el('div', {className: `stage ${health}`, title: stage.detail},
           el('div', {className: 'name'}, el('span', {className: 'light'}),
              stage.name),
           el('div', {className: 'detail'}, stage.detail)));
  });
}

// ---------------------------------------------------------------------------
// Problems

function showToolCall(id: number) {
  state.expandedToolCalls.add(id);
  renderToolCalls();
  // The table is up to date: a frame that is already requested would rebuild
  // it and cut the flash short.
  state.dirty.toolCalls = false;
  const row =
      document.querySelector<HTMLElement>(`#tool-calls tr[data-id="${id}"]`);
  if (row) {
    row.scrollIntoView({behavior: 'smooth', block: 'center'});
    flash(row);
  }
}

function renderProblems() {
  const showResolved = $<HTMLInputElement>('show-resolved').checked;
  const all = [...state.issues.values()];
  const issues =
      all.filter(issue => showResolved || issue.resolvedMs === null)
          .sort(
              (a, b) => (Number(a.resolvedMs !== null) -
                         Number(b.resolvedMs !== null)) ||
                  (b.severity - a.severity) || (b.lastMs - a.lastMs));
  const resolvedCount = all.filter(issue => issue.resolvedMs !== null).length;
  $('problems-summary').textContent = all.length ?
      `${all.length - resolvedCount} open, ${resolvedCount} resolved` :
      '';

  $('problems').replaceChildren(...issues.map(issue => {
    const evidence =
        el('details', {open: state.openEvidence.has(issue.id)},
           el('summary', {}, 'Evidence'),
           kvTable(issue.evidence.map(item => [item.key, item.value])));
    evidence.addEventListener('toggle', () => {
      if (evidence.open) {
        state.openEvidence.add(issue.id);
      } else {
        state.openEvidence.delete(issue.id);
      }
    });
    const when = issue.count > 1 ?
        `${formatClock(issue.firstMs)}–${formatClock(issue.lastMs)}` :
        formatClock(issue.firstMs);
    const toolCallId = issue.toolCallId;
    return el(
        'div', {
          className: `problem sev-${SEVERITY_NAME[issue.severity]}` +
              (issue.resolvedMs !== null ? ' resolved' : ''),
          attributes: {'data-key': issue.key},
        },
        el('div', {className: 'title-row'},
           el('span', {attributes: {'aria-hidden': 'true'}},
              SEVERITY_ICON[issue.severity]),
           el('span', {className: 'visually-hidden'},
              `${SEVERITY_NAME[issue.severity]}:`),
           el('span', {className: 'title'}, issue.title),
           issue.count > 1 ?
               el('span', {className: 'chip idle'}, `×${issue.count}`) :
               null,
           el('span', {className: 'hint'}, when),
           el('span', {className: 'hint'}, CATEGORY_NAME[issue.category]),
           issue.turnIndex !== null ?
               el('span', {className: 'hint'}, `turn ${issue.turnIndex}`) :
               null,
           issue.resolvedMs !== null ?
               el('span', {className: 'chip ok'},
                  `resolved at ${formatClock(issue.resolvedMs)}`) :
               null),
        el('div', {className: 'detail'},
           issue.detail || (issue.textDropped ? TEXT_DROPPED : '')),
        issue.evidence.length ? evidence : null,
        el('button', {onclick: () => jumpToTime(issue.firstMs)},
           'Show on timeline'),
        toolCallId !== null ?
            el('button', {onclick: () => showToolCall(toolCallId)},
               `Show tool call #${toolCallId}`) :
            null);
  }));
}

// ---------------------------------------------------------------------------
// Tool calls

// The record has no id for a tab that it doesn't know.
function tabName(tab: TabSnapshot): string {
  return tab.tabId !== null ? `tab ${tab.tabId}` : 'unknown tab';
}

function describeTab(tab: TabSnapshot|null): HTMLElement|null {
  if (!tab) {
    return null;
  }
  const flag = !tab.visible ?
      el('span', {className: 'tab-flag hidden'}, 'not visible') :
      !tab.activeInWindow ?
      el('span', {className: 'tab-flag inactive'}, 'not active') :
      el('span', {className: 'tab-flag visible'}, 'visible');
  const name = tab.title || tab.url || tabName(tab);
  return el(
      'span', {className: 'tab-target', title: `${name}\n${tab.url}`},
      el('span', {className: 'tab-title'}, name), flag);
}

function tabText(tab: TabSnapshot|null): string {
  if (!tab) {
    return '';
  }
  return `${tabName(tab)} "${tab.title}" ${tab.url} (` +
      `${tab.visible ? 'visible' : 'not visible'}, ` +
      `${tab.activeInWindow ? 'active' : 'not active'} in its window)`;
}

function toolIssues(call: ToolCall): Issue[] {
  return [...state.issues.values()].filter(
      issue => issue.toolCallId === call.id);
}

function modelCell(call: ToolCall): HTMLTableCellElement {
  if (call.responseDropped) {
    return el('td', {className: 'status-error'}, 'never told');
  }
  if (call.modelFollowedUp) {
    return el('td', {className: 'effect-verified'}, 'replied');
  }
  if (call.responseSentTime === null) {
    return el('td', {}, '—');
  }
  const silent = toolIssues(call).some(
      issue => issue.key.startsWith('model_silent_after_tool') &&
          issue.resolvedMs === null);
  return silent ? el('td', {className: 'status-error'}, 'silent') :
                  el('td', {className: 'status-running'}, 'waiting');
}

function since(call: ToolCall, time: TimeDelta|null): string {
  return time !== null ? `+${formatMs(toMs(time) - toMs(call.receivedTime))}` :
                         '';
}

// `text`, or a note that the record left it out because the session's text
// limit for tool calls was reached.
function callText(call: ToolCall, text: string): string {
  return text || (call.textDropped ? TEXT_DROPPED : '');
}

// A successful call has no result message, so only a failed or rejected one
// can have lost it to the text limit.
function resultMessage(call: ToolCall): string {
  const failed =
      call.status === ToolStatus.kError || call.status === ToolStatus.kRejected;
  return failed ? callText(call, call.resultMessage) : call.resultMessage;
}

// What the Result column shows: the status, with the error code of a call
// that failed or was rejected.
function resultText(call: ToolCall): string {
  if (call.status === ToolStatus.kError) {
    return call.resultCode || TOOL_STATUS_NAME[call.status];
  }
  if (call.status === ToolStatus.kRejected && call.resultCode) {
    return `rejected · ${call.resultCode}`;
  }
  return TOOL_STATUS_NAME[call.status];
}

function actorSteps(call: ToolCall): HTMLElement {
  const count = call.actorSteps.length;
  if (!count) {
    return el(
        'div', {className: 'hint'},
        call.textDropped ?
            `Actor steps ${TEXT_DROPPED}` :
            'No actor journal entries were recorded for this call.');
  }
  const notes = [];
  if (count === MAX_ACTOR_STEPS) {
    notes.push(`first ${MAX_ACTOR_STEPS} shown`);
  }
  if (call.textDropped) {
    notes.push('later ones may be missing: the text limit was reached');
  }
  return el(
      'div', {},
      el('div', {className: 'hint'},
         `Actor steps (${count}${notes.map(n => `, ${n}`).join('')})`),
      el('ol', {className: 'steps'},
         ...call.actorSteps.map(step => el('li', {}, step))));
}

function toolCallDetails(call: ToolCall): HTMLTableRowElement {
  return el(
      'tr', {className: 'expanded'},
      el('td', {colSpan: 9}, kvTable([
           ['call id', call.callId],
           // Turn 0 means the call belongs to no turn.
           ['turn', call.turnIndex > 0 ? call.turnIndex : null],
           ['arguments', callText(call, prettyJson(call.argumentsJson))],
           ['target at dispatch', tabText(call.targetBefore)],
           ['target at finish', tabText(call.targetAfter)],
           ['result code', call.resultCode],
           ['result message', resultMessage(call)],
           [
             'effect',
             `${toolEffectText(call.effect)} ${call.effectDetail}`.trim(),
           ],
           ['dispatched', since(call, call.dispatchedTime)],
           ['finished', since(call, call.finishedTime)],
           [
             'response sent',
             since(call, call.responseSentTime) +
                 (call.responseDropped ? ' (dropped: no session)' : ''),
           ],
           [
             'response',
             call.responseSentTime !== null && !call.responseDropped ?
                 callText(call, prettyJson(call.responseJson)) :
                 '',
           ],
           [
             'problems',
             toolIssues(call)
                 .map(
                     issue => issue.title +
                         (issue.resolvedMs !== null ? ' (resolved)' : ''))
                 .join('\n'),
           ],
         ]),
         actorSteps(call),
         el('button', {onclick: () => jumpToTime(toMs(call.receivedTime))},
            'Show on timeline')));
}

// Makes the details rows of the Tool calls table span the columns that are
// shown: narrow cards hide some.
function updateToolCallDetailsSpan() {
  const table = $<HTMLTableElement>('tool-calls');
  const shown = [...table.tHead!.rows[0]!.cells]
                    .filter(th => th.getClientRects().length > 0)
                    .length;
  for (const cell of table.querySelectorAll<HTMLTableCellElement>(
           'tr.expanded > td')) {
    cell.colSpan = shown || cell.colSpan;
  }
}

function renderToolCalls() {
  const body = $<HTMLTableElement>('tool-calls').tBodies[0]!;
  // Keep keyboard focus on the disclosure button across the rebuild.
  const focused = document.activeElement;
  const focusedId = focused instanceof HTMLElement &&
          focused.classList.contains('disclosure') && body.contains(focused) ?
      focused.closest('tr')?.getAttribute('data-id') :
      null;
  const calls = [...state.toolCalls.values()].sort((a, b) => b.id - a.id);
  $('tool-calls-empty').hidden = calls.length > 0;
  $('tool-calls').hidden = calls.length === 0;
  const rows: HTMLTableRowElement[] = [];
  for (const call of calls) {
    const start = call.dispatchedTime ?? call.receivedTime;
    const expanded = state.expandedToolCalls.has(call.id);
    rows.push(el(
        'tr', {
          className: 'summary' + (expanded ? ' selected' : ''),
          attributes: {'data-id': String(call.id)},
          // Clicks anywhere on the row, including the disclosure button,
          // toggle the details.
          onclick: () => {
            if (state.expandedToolCalls.has(call.id)) {
              state.expandedToolCalls.delete(call.id);
            } else {
              state.expandedToolCalls.add(call.id);
            }
            renderToolCalls();
          },
        },
        el('td', {},
           el('button', {
             className: 'disclosure',
             attributes: {
               'aria-expanded': String(expanded),
               'aria-label': `Details of tool call ${call.id}`,
             },
           },
              String(call.id))),
        el('td', {}, formatClock(toMs(call.receivedTime))),
        el('td', {}, el('b', {}, call.name || '?')),
        el('td', {className: 'args', title: callText(call, call.argumentsJson)},
           callText(call, call.argumentsJson)),
        el('td', {
          className: 'target',
          title: !call.targetBefore && call.dispatchedTime !== null ?
              NO_TARGET_TITLE :
              '',
        },
           describeTab(call.targetBefore) ?? '—'),
        el('td', {
          className: `status-${TOOL_STATUS_NAME[call.status]}`,
          title: call.resultMessage,
        },
           resultText(call)),
        el('td', {
          className: `effect-${TOOL_EFFECT_NAME[call.effect]}`,
          title: call.effectDetail,
        },
           toolEffectText(call.effect)),
        el('td', {},
           call.finishedTime !== null ?
               formatMs(toMs(call.finishedTime) - toMs(start)) :
               '—'),
        modelCell(call)));
    if (expanded) {
      rows.push(toolCallDetails(call));
    }
  }
  body.replaceChildren(...rows);
  updateToolCallDetailsSpan();
  if (focusedId) {
    body.querySelector<HTMLElement>(`tr[data-id="${focusedId}"] .disclosure`)
        ?.focus({preventScroll: true});
  }
}

// ---------------------------------------------------------------------------
// Turns, transcript, events

function countText(count: number|undefined): string {
  return count ? String(count) : '—';
}

function inputRangeForTurn(turn: Turn): AudioSegment|null {
  const end = turn.speechEndMs + TURN_AUDIO_PADDING_MS;
  const start =
      (turn.speechStartMs ?? (turn.speechEndMs - FALLBACK_SPEECH_MS)) -
      TURN_AUDIO_PADDING_MS;
  // Clamped before the comparison, so that a turn that ended before the
  // session started has no range.
  const startMs = Math.max(0, start);
  return end > startMs ? {startMs, endMs: end} : null;
}

function outputRangeForTurn(turn: Turn): AudioSegment|null {
  const range = turn.audioOut;
  // After a barge-in, a reply may have no audio left.
  return range && range.endMs > range.startMs ? range : null;
}

function renderTurns() {
  const body = $<HTMLTableElement>('turns').tBodies[0]!;
  const toolCallsByTurn = new Map<number, number>();
  for (const call of state.toolCalls.values()) {
    toolCallsByTurn.set(
        call.turnIndex, (toolCallsByTurn.get(call.turnIndex) || 0) + 1);
  }
  const issuesByTurn = new Map<number, {count: number, errors: number}>();
  for (const issue of state.issues.values()) {
    if (issue.turnIndex === null) {
      continue;
    }
    const entry = issuesByTurn.get(issue.turnIndex) || {count: 0, errors: 0};
    entry.count++;
    entry.errors += issue.severity === IssueSeverity.kError ? 1 : 0;
    issuesByTurn.set(issue.turnIndex, entry);
  }

  const turns = [...state.turns.values()].sort((a, b) => b.index - a.index);
  $('turns-empty').hidden = turns.length > 0;
  $('turns').hidden = turns.length === 0;
  body.replaceChildren(...turns.map(turn => {
    const rel = (t: number|null) =>
        t !== null ? `+${formatMs(t - turn.speechEndMs)}` : '—';
    const saidRange = inputRangeForTurn(turn);
    const replyRange = outputRangeForTurn(turn);
    const turnIssues = issuesByTurn.get(turn.index);
    return el(
        'tr', {}, el('td', {}, String(turn.index)),
        el('td', {className: `status-${TURN_STATUS_NAME[turn.status]}`},
           TURN_STATUS_NAME[turn.status].replaceAll('_', ' ')),
        el('td', {}, formatClock(turn.speechEndMs)),
        el('td', {title: turn.inputTranscript}, rel(turn.firstTranscriptMs),
           turn.textDropped ? el('span', {
             className: 'hint',
             title: 'Some transcript text was not recorded: the ' +
                 'session\'s text limit was reached',
           },
                                 ' (text cut)') :
                              null),
        el('td', {}, rel(turn.firstAudioMs)),
        el('td', {}, rel(turn.firstPlaybackMs)),
        el('td', {}, countText(toolCallsByTurn.get(turn.index))),
        el('td', {className: turnIssues?.errors ? 'status-error' : ''},
           countText(turnIssues?.count)),
        el('td', {},
           el('button', {
             disabled: !saidRange,
             title: 'Play exactly what was sent to the server',
             onclick: () => {
               if (saidRange) {
                 playRange(AudioStream.kInput, saidRange);
               }
             },
           },
              '\u25B6\uFE0E Said'),
           el('button', {
             disabled: !replyRange,
             title: 'Play exactly what the server sent back',
             onclick: () => {
               if (replyRange) {
                 playRange(AudioStream.kOutput, replyRange);
               }
             },
           },
              '\u25B6\uFE0E Reply')));
  }));
}

function transcriptLine(
    tMs: number, who: string, text: HTMLElement,
    className = ''): HTMLDivElement {
  return el(
      'div', {className: `line ${className}`.trim()},
      el('span', {className: 'time'}, formatClock(tMs)),
      el('span', {className: 'who'}, who), text);
}

function toolCallSummary(call: ToolCall): string {
  const parts = [resultText(call)];
  if (call.effect !== ToolEffect.kNotChecked) {
    parts.push(toolEffectText(call.effect));
  }
  return parts.join(' · ');
}

// Whether `container` is scrolled to the end, so that it should stay there
// when content is added.
function isAtBottom(container: HTMLElement): boolean {
  return container.scrollTop + container.clientHeight >=
      container.scrollHeight - AT_BOTTOM_SLACK_PX;
}

function renderTranscript() {
  const container = $('transcript');
  const atBottom = isAtBottom(container);
  const lines: HTMLDivElement[] = [];
  let last: {who: string, text: HTMLElement}|null = null;
  for (const event of state.events) {
    if (TRANSCRIPT_BREAKS.has(event.kind)) {
      last = null;
    }
    if (event.kind === 'tool_start') {
      const call = state.toolCalls.get(event.value);
      if (!call) {
        continue;
      }
      const text = el(
          'button', {
            className: 'tool-line',
            title: 'Show tool call details',
            onclick: () => showToolCall(call.id),
          },
          el('b', {}, call.name), ' ',
          el('span', {className: 'mono'}, call.argumentsJson), ' ',
          el('span',
             {className: `tool-status status-${TOOL_STATUS_NAME[call.status]}`},
             toolCallSummary(call)));
      lines.push(transcriptLine(event.tMs, 'Tool call', text, 'tool'));
      continue;
    }
    if (event.kind !== 'transcript_in' && event.kind !== 'transcript_out') {
      continue;
    }
    const who = event.kind === 'transcript_in' ? 'You' : 'TTC';
    if (last && last.who === who) {
      last.text.textContent += event.label;
      continue;
    }
    const text = el('span', {className: 'text'}, event.label);
    lines.push(
        transcriptLine(event.tMs, who, text, who === 'You' ? 'user' : 'model'));
    last = {who, text};
  }
  container.replaceChildren(...lines);
  $('transcript-empty').hidden = lines.length > 0;
  container.hidden = lines.length === 0;
  if (atBottom) {
    container.scrollTop = container.scrollHeight;
  }
}

function eventClass(event: TimelineEvent): string {
  if (event.kind === 'issue') {
    const severity = issueSeverity(event);
    return severity === 'error' || severity === 'warning' ? severity : '';
  }
  return ERROR_KINDS.has(event.kind) ? 'error' : '';
}

function renderEvents() {
  const container = $('events');
  // Follow new events only if the user hasn't scrolled up.
  const atBottom = isAtBottom(container);
  const showFrames = $<HTMLInputElement>('show-frames').checked;
  const lines = state.events.filter(event => isListedEvent(event, showFrames));
  $('events-empty').hidden = lines.length > 0;
  container.hidden = lines.length === 0;
  container.replaceChildren(
      ...lines.slice(-MAX_LISTED_EVENTS)
          .map(
              event =>
                  el('div', {className: eventClass(event)},
                     `${formatClock(event.tMs).padStart(8)}  ${
                         event.kind.padEnd(22)} ` +
                         `${event.label}`)));
  if (atBottom) {
    container.scrollTop = container.scrollHeight;
  }
}

// Rebuilds the lists whose content changed.
function renderDirtyLists() {
  const dirty = state.dirty;
  if (dirty.problems) {
    dirty.problems = false;
    renderProblems();
  }
  if (dirty.toolCalls) {
    dirty.toolCalls = false;
    renderToolCalls();
  }
  if (dirty.turns) {
    dirty.turns = false;
    renderTurns();
  }
  if (dirty.transcript) {
    dirty.transcript = false;
    renderTranscript();
  }
  if (dirty.events) {
    dirty.events = false;
    renderEvents();
  }
}

// ---------------------------------------------------------------------------
// Main

function frame() {
  renderDirtyLists();
  if (state.timelineDirty || (isLive() && state.live)) {
    state.timelineDirty = false;
    drawTimeline();
  }
  // A live session's timeline moves with the clock.
  if (isLive()) {
    scheduleRender();
  }
}

function main() {
  const proxy = BrowserProxy.getInstance();
  state.connected = true;
  proxy.handler.onConnectionError.addListener(() => {
    state.connected = false;
    renderHeader();
  });
  proxy.callbackRouter.onState.addListener(onState);
  proxy.callbackRouter.onUpdate.addListener(onUpdate);
  proxy.callbackRouter.onSessionChanged.addListener(() => {
    // Ids restart with the new session. If a request is already pending, its
    // reply comes after this message, so it has the new session.
    state.expandedToolCalls.clear();
    state.openEvidence.clear();
    setLive(true);
    requestState();
  });

  initTimeline();
  $('live-toggle').addEventListener('click', () => setLive(!state.live));
  $('show-frames').addEventListener('change', () => renderEvents());
  // The columns that are shown change with the width of the card.
  new ResizeObserver(updateToolCallDetailsSpan)
      .observe($('tool-calls').parentElement!);
  $('show-resolved').addEventListener('change', () => renderProblems());
  $('problems-badge').addEventListener('click', () => {
    $('problems-card').scrollIntoView({behavior: 'smooth', block: 'start'});
  });
  $('copy-session-id').addEventListener('click', () => {
    if (state.snapshot) {
      navigator.clipboard.writeText(state.snapshot.serverSessionId)
          .catch(logError);
    }
  });
  $('export-json').addEventListener('click', () => {
    proxy.handler.exportSession()
        .then(({json}) => {
          download(
              new Blob([json], {type: 'application/json'}),
              `ttc_session_${Date.now()}.json`);
        })
        .catch(logError);
  });
  $('export-input-wav').addEventListener('click', () => {
    exportWav(AudioStream.kInput, 'input').catch(logError);
  });
  $('export-output-wav').addEventListener('click', () => {
    exportWav(AudioStream.kOutput, 'output').catch(logError);
  });

  setFrameCallback(frame);
  requestState();
}

main();
