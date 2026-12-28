// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// TODO(crbug.com/493320491): Migrate chrome://on-device-llm-internals from
// chrome.send to Mojo.
export {};

declare global {
  interface Window {
    updateModelInformation: (information: string) => void;
    showResult: (result: string) => void;
  }
}

window.updateModelInformation = (information: string) => {
  document.getElementById('modelName')!.textContent = information;
};

window.showResult = (result: string) => {
  document.getElementById('response')!.textContent = result;
};

document.addEventListener('DOMContentLoaded', () => {
  // TODO(crbug.com/493320491): Migrate from chrome.send to Mojo.

  const form = document.getElementById('llmForm') as HTMLFormElement;
  form.addEventListener('submit', (e: SubmitEvent) => {
    e.preventDefault();

    const formData = new FormData(form);
    const args: FormDataEntryValue[] = [];
    for (const pair of formData.entries()) {
      args.push(pair[1]);
    }
    chrome.send('initAndGenerateResponse', args);
  });
  chrome.send('requestModelInformation');
});
