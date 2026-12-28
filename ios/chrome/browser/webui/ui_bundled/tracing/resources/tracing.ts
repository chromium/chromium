// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

export {};

declare global {
  interface Window {
    onRecordingStarted: () => void;
    onFinishedProcessingTrace: () => void;
  }
}

const startButton =
    document.getElementById('start-button') as HTMLButtonElement;
const stopButton = document.getElementById('stop-button') as HTMLButtonElement;
const statusText = document.getElementById('status')!;

startButton.addEventListener('click', () => {
  startButton.disabled = true;
  stopButton.disabled = false;
  // TODO(crbug.com/493320491): Migrate from chrome.send to Mojo.
  chrome.send('startTracing');
});

stopButton.addEventListener('click', () => {
  startButton.disabled = true;
  stopButton.disabled = true;
  statusText.textContent = 'Status: Processing trace...';
  statusText.className = 'status-processing';
  // TODO(crbug.com/493320491): Migrate from chrome.send to Mojo.
  chrome.send('stopTracing');
});

window.onRecordingStarted = () => {
  statusText.textContent = 'Status: Recording';
  statusText.className = 'status-recording';
};

window.onFinishedProcessingTrace = () => {
  startButton.disabled = false;
  stopButton.disabled = true;
  statusText.textContent = 'Status: Ready';
  statusText.className = 'status-stopped';
};
