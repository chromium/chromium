// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests Page.handleFileChooser in chrome-headless-shell.');

  const filePath = testRunner.params('filePath');
  const dirPath = testRunner.params('dirPath');
  const savePath = testRunner.params('savePath');

  const intercept = await dp.Page.setInterceptFileChooserDialog(
      {enabled: true, mode: 'handle'});
  if (intercept.error) {
    testRunner.log('FAIL setIntercept: ' + intercept.error.message);
  }

  async function openAndAccept(triggerFn, path) {
    const eventPromise = dp.Page.onceFileChooserOpened();
    const resultPromise = triggerFn();
    const event = await eventPromise;
    const res = await dp.Page.handleFileChooser({
      requestId: event.params.requestId,
      action: 'accept',
      paths: [path],
    });
    if (res.error) {
      testRunner.log('FAIL handleFileChooser: ' + res.error.message);
    }
    return {type: event.params.type, result: await resultPromise};
  }

  async function triggerInput(attrs = {}) {
    await session.evaluateAsyncWithUserGesture(() => {});
    return session.evaluateAsync(async (attrs) => {
      return await new Promise(resolve => {
        const input = document.createElement('input');
        input.type = 'file';
        Object.assign(input, attrs);
        input.addEventListener('change', () => {
          resolve(Array.from(input.files, f => f.name).sort());
        });
        input.click();
      });
    }, attrs);
  }

  async function triggerPicker(code) {
    await session.evaluateAsyncWithUserGesture(() => {});
    return session.evaluateAsync(code);
  }

  const inputFile = await openAndAccept(() => triggerInput(), filePath);
  testRunner.log('input: ' + JSON.stringify(inputFile));

  const inputDir =
      await openAndAccept(() => triggerInput({webkitdirectory: true}), dirPath);
  testRunner.log('webkitdirectory: ' + JSON.stringify(inputDir));

  const openPicker = await openAndAccept(
      () => triggerPicker(
          'window.showOpenFilePicker().then(hs => hs.map(h => h.name))'),
      filePath);
  testRunner.log('showOpenFilePicker: ' + JSON.stringify(openPicker));

  const savePicker = await openAndAccept(
      () => triggerPicker(`(async () => {
        const h = await window.showSaveFilePicker();
        const w = await h.createWritable();
        await w.write('saved');
        await w.close();
        return h.name;
      })()`),
      savePath);
  testRunner.log('showSaveFilePicker: ' + JSON.stringify(savePicker));

  const dirPicker = await openAndAccept(
      () => triggerPicker('window.showDirectoryPicker().then(h => h.name)'),
      dirPath);
  testRunner.log('showDirectoryPicker: ' + JSON.stringify(dirPicker));

  testRunner.completeTest();
});
