// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {html} from '//resources/lit/v3_0/lit.rollup.js';

import type {BrowserActuatorInternalsAppElement} from './app.js';
import {TRUNCATED_LABEL, TRUNCATED_NOTE} from './app.js';
import {TaskIngressExecutionMode} from './browser_actuator_internals.mojom-webui.js';

export function getHtml(this: BrowserActuatorInternalsAppElement) {
  return html`
<header class="page-header">
  <div class="header-top">
    <div>
      <h1 class="page-title">chrome://browser-actuator-internals</h1>
      <p class="subtitle session-count">
        Total Sessions: ${this.sessions_.length}
      </p>
      <p class="subtitle hint">
        Sessions refresh automatically on task ingress updates, or click Refresh
        Sessions.
      </p>
    </div>
    <div class="header-actions">
      ${
        this.actorTaskUiSupported_
          ? html`
        <button id="show-actor-task-ui-btn"
            @click="${this.onShowActorTaskUiClick_}">
          Show actor task UI
        </button>
        <button id="hide-actor-task-ui-btn"
            @click="${this.onHideActorTaskUiClick_}">
          Hide actor task UI
        </button>
      `
          : ''
      }
      <cr-button id="refresh-btn" @click="${this.onRefreshClick_}">
        Refresh Sessions
      </cr-button>
      <cr-button id="export-btn" ?disabled="${this.sessions_.length === 0}"
          @click="${this.onExportClick_}">
        Export JSON
      </cr-button>
      <cr-button id="copy-btn" ?disabled="${this.sessions_.length === 0}"
          @click="${this.onCopyClick_}">
        Copy JSON
      </cr-button>
    </div>
  </div>
</header>

<section id="task-ingress-section" class="card task-ingress-card">
  <div class="task-ingress-header">
    <h2 class="section-title">Task Ingress Launcher</h2>
    ${
      this.taskIngressLoaded_
        ? html`
      <span id="task-ingress-status-badge"
          class="badge ${this.getTaskIngressStatusBadge_().cssClass}">
        ${this.getTaskIngressStatusBadge_().label}
      </span>
    `
        : ''
    }
  </div>

  ${
    !this.taskIngressLoaded_
      ? html`
    <div id="task-ingress-loading" class="subtitle">
      Loading task ingress availability...
    </div>
  `
      : html`
    ${
      !this.taskIngressAvailable_
        ? html`
      <div id="task-ingress-unavailable" class="unavailable-notice">
        Task ingress is unavailable for this profile.
      </div>
    `
        : html`
      <div id="task-ingress-form" class="task-ingress-form">
        <div class="form-field">
          <label for="use-case-select" class="field-label">Use Case</label>
          <select id="use-case-select" class="md-select"
              @change="${this.onUseCaseChange_}">
            <option value="autoPasswordChange"
                ?selected="${this.useCase_ === 'autoPasswordChange'}">
              Auto Password Change
            </option>
          </select>
        </div>

        <div class="form-field">
          <label for="execution-mode-select" class="field-label">
            Execution Mode
          </label>
          <select id="execution-mode-select" class="md-select"
              @change="${this.onExecutionModeChange_}">
            <option value="${TaskIngressExecutionMode.kUnspecified}"
                ?selected="${
                  this.executionMode_ === TaskIngressExecutionMode.kUnspecified
                }">
              Default (Unspecified)
            </option>
            <option value="${TaskIngressExecutionMode.kHeaded}"
                ?selected="${
                  this.executionMode_ === TaskIngressExecutionMode.kHeaded
                }">
              Headed
            </option>
            <option value="${TaskIngressExecutionMode.kHeadless}"
                ?selected="${
                  this.executionMode_ === TaskIngressExecutionMode.kHeadless
                }">
              Headless
            </option>
          </select>
        </div>

        <cr-input id="change-password-url-input" class="form-input full-width"
            type="url" label="Change Password URL"
            placeholder="https://example.com/change-password"
            .value="${this.changePasswordUrl_}"
            @value-changed="${this.onChangePasswordUrlValueChanged_}">
        </cr-input>

        <cr-input id="domain-input" class="form-input full-width" type="text"
            label="Domain" placeholder="example.com" .value="${this.domain_}"
            @value-changed="${this.onDomainValueChanged_}">
        </cr-input>
      </div>

      <div class="task-ingress-actions">
        <cr-button id="start-task-btn" class="action-button"
            ?disabled="${this.isTaskActive_() || this.startingTask_}"
            @click="${this.onStartTaskClick_}">
          Start Task
        </cr-button>
        <cr-button id="cancel-task-btn" ?disabled="${!this.isTaskActive_()}"
            @click="${this.onCancelTaskClick_}">
          Cancel Task
        </cr-button>
      </div>

      ${
        this.getDisplayedError_()
          ? html`
        <div id="task-ingress-error" class="error-banner" role="alert">
          ${this.getDisplayedError_()}
        </div>
      `
          : ''
      }

      <div class="worklog-section">
        <h3 class="worklog-title">Worklog</h3>
        ${
          this.taskIngressStatus_.worklogSteps.length > 0
            ? html`
          <ol id="task-ingress-worklog" class="worklog-list">
            ${this.taskIngressStatus_.worklogSteps.map(
              (item) => html`
              <li class="worklog-step">${item}</li>
            `,
            )}
          </ol>
        `
            : html`
          <p id="task-ingress-worklog-empty" class="subtitle">
            No worklog steps recorded yet.
          </p>
        `
        }
      </div>
    `
    }
  `
  }
</section>

<section id="client-session-starts-section" class="client-starts-section">
  <h2 class="section-title client-starts-title">
    Client-Initiated Starts (${this.clientSessionStarts_.length})
  </h2>
  ${
    this.clientSessionStarts_.length === 0
      ? html`
    <div id="client-starts-empty-state" class="empty-state">
      No client-initiated session starts recorded yet.
    </div>
  `
      : html`
    <div id="client-starts-list">
      ${this.clientSessionStarts_.map(
        (start) => html`
        <div class="card client-start-card"
            data-session-id="${start.sessionId}">
          <div class="session-header">
            <span class="session-id">Session: ${start.sessionId}</span>
            <span
                class="badge ${
                  this.getClientStartStatusBadge_(start.status).cssClass
                }">
              ${this.getClientStartStatusBadge_(start.status).label}
            </span>
          </div>
          <div class="stat-grid">
            <div class="stat-tile">
              <div class="stat-label">HTTP Status</div>
              <div class="stat-value">
                <span class="http-status">
                  ${this.formatHttpResponseCode_(start.httpResponseCode)}
                </span>
              </div>
            </div>
            <div class="stat-tile">
              <div class="stat-label">Created</div>
              <div class="stat-value">
                <span class="created-time">
                  ${this.formatTime_(start.createdWallTime)}
                </span>
              </div>
            </div>
            <div class="stat-tile">
              <div class="stat-label">Completed</div>
              <div class="stat-value">
                ${
                  start.completedWallTime !== null
                    ? html`
                  <span class="completed-time">
                    ${this.formatTime_(start.completedWallTime)}
                  </span>
                `
                    : html`
                  &mdash;
                `
                }
              </div>
            </div>
          </div>
          ${
            start.events.length > 0
              ? html`
            <details class="events">
              <summary class="events-summary">
                ${`Events (${start.events.length})`}
              </summary>
              <table class="events-table">
                <thead>
                  <tr>
                    <th>Time</th>
                    <th>Direction</th>
                    <th>Payload Types</th>
                    <th>Status</th>
                    <th>Message</th>
                  </tr>
                </thead>
                <tbody>
                  ${start.events.map(
                    (event) => html`
                    <tr class="event-row">
                      <td class="event-time">
                        ${this.formatTime_(event.timestamp)}
                      </td>
                      <td class="event-direction">
                        <span
                            class="direction-pill ${this.getDirectionClass_(
                              event.direction,
                            )}">
                          ${this.getDirectionLabel_(event.direction)}
                        </span>
                      </td>
                      <td class="event-payload-types">
                        ${event.payloadTypes.join(', ')}
                      </td>
                      <td class="event-status">
                        ${this.getStatusLabel_(event)}
                      </td>
                      <td class="event-message">
                        ${
                          event.message.length > 80
                            ? html`
                          <details class="message-details">
                            <summary>
                              <span class="message-text">
                                ${event.message.slice(0, 80)}...
                              </span>
                              ${
                                event.messageTruncated
                                  ? html`
                                <span class="truncated-marker">
                                  ${TRUNCATED_LABEL}
                                </span>
                              `
                                  : ''
                              }
                            </summary>
                            <pre class="message-full">${event.message}</pre>
                            ${
                              event.messageTruncated
                                ? html`
                              <div class="truncated-note">
                                ${TRUNCATED_NOTE}
                              </div>
                            `
                                : ''
                            }
                          </details>
                        `
                            : html`
                          <span class="message-text">${event.message}</span>
                          ${
                            event.messageTruncated
                              ? html`
                            <span class="truncated-marker">
                              ${TRUNCATED_LABEL}
                            </span>
                          `
                              : ''
                          }
                        `
                        }
                      </td>
                    </tr>
                  `,
                  )}
                </tbody>
              </table>
            </details>
          `
              : ''
          }
        </div>
      `,
      )}
    </div>
  `
  }
</section>

<section id="sessions-section" class="sessions-section">
  <h2 class="section-title sessions-title">
    Session History (${this.sessions_.length})
  </h2>
${
  this.sessions_.length === 0
    ? html`
  <div id="empty-state">
    No sessions recorded yet. A session is recorded from the moment it is
    created, which is usually its first FCM wake-up message.
  </div>
`
    : html`
  <div id="sessions-list">
    ${this.sessions_.map(
      (session) => html`
      <div class="card session-card" data-session-id="${session.sessionId}">
        <div class="session-header">
          <span class="session-id">Session: ${session.sessionId}</span>
          <span
              class="badge ${
                session.endWallTime === null ? 'active' : 'closed'
              }">
            ${session.endWallTime === null ? 'Active' : 'Closed'}
          </span>
        </div>
        <div class="stat-grid">
          <div class="stat-tile">
            <div class="stat-label">Downstream</div>
            <div class="stat-value downstream">
              <span class="downstream-count">
                ${session.totalDownstreamMessages}
              </span>
            </div>
          </div>
          <div class="stat-tile">
            <div class="stat-label">Upstream</div>
            <div class="stat-value upstream">
              <span class="upstream-count">
                ${session.totalUpstreamMessages}
              </span>
            </div>
          </div>
          <div class="stat-tile">
            <div class="stat-label">Start</div>
            <div class="stat-value">
              <span class="start-time">
                ${this.formatTime_(session.startWallTime)}
              </span>
            </div>
          </div>
          <div class="stat-tile">
            <div class="stat-label">End</div>
            <div class="stat-value">
              ${
                session.endWallTime !== null
                  ? html`
                <span class="end-time">
                  ${this.formatTime_(session.endWallTime)}
                </span>
              `
                  : html`
                &mdash;
              `
              }
            </div>
          </div>
        </div>

        ${
          session.events.length > 0
            ? html`
          <details class="events">
            <summary class="events-summary">
              ${this.getEventsSummary_(session)}
            </summary>
            <table class="events-table">
              <thead>
                <tr>
                  <th>Time</th>
                  <th>Direction</th>
                  <th>Payload Types</th>
                  <th>Status</th>
                  <th>Message</th>
                </tr>
              </thead>
              <tbody>
                ${session.events.map(
                  (event) => html`
                  <tr class="event-row">
                    <td class="event-time">
                      ${this.formatTime_(event.timestamp)}
                    </td>
                    <td class="event-direction">
                      <span
                          class="direction-pill ${this.getDirectionClass_(
                            event.direction,
                          )}">
                        ${this.getDirectionLabel_(event.direction)}
                      </span>
                    </td>
                    <td class="event-payload-types">
                      ${event.payloadTypes.join(', ')}
                    </td>
                    <td class="event-status">
                      ${this.getStatusLabel_(event)}
                    </td>
                    <td class="event-message">
                      ${
                        event.message.length > 80
                          ? html`
                        <details class="message-details">
                          <summary>
                            <span class="message-text">
                              ${event.message.slice(0, 80)}...
                            </span>
                            ${
                              event.messageTruncated
                                ? html`
                              <span class="truncated-marker">
                                ${TRUNCATED_LABEL}
                              </span>
                            `
                                : ''
                            }
                          </summary>
                          <pre class="message-full">${event.message}</pre>
                          ${
                            event.messageTruncated
                              ? html`
                            <div class="truncated-note">
                              ${TRUNCATED_NOTE}
                            </div>
                          `
                              : ''
                          }
                        </details>
                      `
                          : html`
                        <span class="message-text">${event.message}</span>
                        ${
                          event.messageTruncated
                            ? html`
                          <span class="truncated-marker">
                            ${TRUNCATED_LABEL}
                          </span>
                        `
                            : ''
                        }
                      `
                      }
                    </td>
                  </tr>
                `,
                )}
              </tbody>
            </table>
          </details>
        `
            : ''
        }
      </div>
    `,
    )}
  </div>
`
}
</section>

<cr-toast id="copyToast" duration="3000">
  <div>Copied to clipboard</div>
</cr-toast>`;
}
