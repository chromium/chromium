// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {WebUI} from './webui.js';

interface Log {
  text: string;
  time: string;
  file: string;
  line: number;
  severity: number;
}

export const Logs: {
  controller_: LogsListController|null,
  init(): void,
  saveLogs(): void,
} = {
  controller_: null,

  /**
   * Initializes the logs UI.
   */
  init(): void {
    Logs.controller_ = new LogsListController();

    const clearLogsButton =
        document.querySelector<HTMLElement>('#clear-logs-button')!;
    clearLogsButton.onclick = () => {
      WebUI.clearLogs();
    };

    const saveLogsButton =
        document.querySelector<HTMLElement>('#save-logs-button')!;
    saveLogsButton.onclick = () => {
      Logs.saveLogs();
    };

    WebUI.getLogMessages();
  },

  saveLogs(): void {
    const blob = new Blob(
        [document.querySelector<HTMLElement>('#logs-list')!.innerText],
        {type: 'text/plain;charset=utf-8'});
    const url = URL.createObjectURL(blob);

    const anchorEl = document.createElement('a');
    anchorEl.href = url;
    anchorEl.download = 'proximity_auth_logs_' + new Date().toJSON() + '.txt';
    document.body.appendChild(anchorEl);
    anchorEl.click();

    window.setTimeout(() => {
      document.body.removeChild(anchorEl);
      window.URL.revokeObjectURL(url);
    }, 0);
  },
};

/**
 * Interface with the native WebUI component for LogBuffer events. The functions
 * contained in this object will be invoked by the browser for each operation
 * performed on the native LogBuffer.
 */
const LogBufferInterface = {
  /**
   * Called when a new log message is added.
   */
  onLogMessageAdded(log: Log): void {
    if (Logs.controller_) {
      Logs.controller_.add(log);
    }
  },

  /**
   * Called when the log buffer is cleared.
   */
  onLogBufferCleared(): void {
    if (Logs.controller_) {
      Logs.controller_.clear();
    }
  },

  /**
   * Called in response to WebUI.getLogMessages() with the log messages
   * currently in the buffer.
   */
  onGotLogMessages(messages: Log[]): void {
    if (Logs.controller_) {
      Logs.controller_.set(messages);
    }
  },
};
Object.assign(window, {LogBufferInterface});

/**
 * Controller for the logs list element, updating it based on user input and
 * logs received from native code.
 */
class LogsListController {
  private logsList_: HTMLElement;
  private itemTemplate_: HTMLTemplateElement;
  private shouldSnapToBottom_: boolean;

  constructor() {
    this.logsList_ = document.querySelector<HTMLElement>('#logs-list')!;
    this.itemTemplate_ =
        document.querySelector<HTMLTemplateElement>('#item-template')!;
    this.shouldSnapToBottom_ = true;

    this.logsList_.onscroll = this.onScroll_.bind(this);
  }

  /**
   * Listener for scroll event of the logs list element, used for snap to bottom
   * logic.
   */
  private onScroll_(): void {
    const list = this.logsList_;
    this.shouldSnapToBottom_ =
        list.scrollTop + list.offsetHeight === list.scrollHeight;
  }

  /**
   * Clears all log items from the logs list.
   */
  clear(): void {
    const items = this.logsList_.querySelectorAll('.log-item');
    for (const item of items) {
      item.remove();
    }
    this.shouldSnapToBottom_ = true;
  }

  /**
   * Adds a log to the logs list.
   */
  add(log: Log): void {
    const directories = log.file.split('/');
    const source = directories[directories.length - 1] + ':' + log.line;

    const t = this.itemTemplate_.content;
    t.querySelector('.log-item')!.setAttribute(
        'severity', String(log.severity));
    t.querySelector('.item-time')!.textContent = log.time;
    t.querySelector('.item-source')!.textContent = source;
    t.querySelector('.item-text')!.textContent = log.text;

    const newLogItem = document.importNode(this.itemTemplate_.content, true);
    this.logsList_.appendChild(newLogItem);
    if (this.shouldSnapToBottom_) {
      this.logsList_.scrollTop = this.logsList_.scrollHeight;
    }
  }

  /**
   * Initializes the log list from an array of logs.
   */
  set(logs: Log[]): void {
    this.clear();
    for (const log of logs) {
      this.add(log);
    }
  }
}
