// META: title=Language Model Thoughts - Expected Types
// META: script=/resources/testdriver.js
// META: script=/resources/testdriver-vendor.js
// META: script=../../../resources/util.js
// META: timeout=long

'use strict';

promise_test(async t => {
  const thought = [{type: 'thought'}];
  for (const options of [{expectedOutputs: thought},
                         {expectedOutputs: thought, thinkingEffort: 'none'},
                         {expectedInputs: thought, thinkingEffort: 'low'},
  ]) {
    await promise_rejects_js(t, TypeError, LanguageModel.availability(options));
    await promise_rejects_js(t, TypeError, createLanguageModel(options));
  }
  assert_in_array(await LanguageModel.availability(
                      {expectedOutputs: thought, thinkingEffort: 'low'}),
                  kValidAvailabilities);
}, 'Thoughts are only valid as an expected output when thinking is enabled');
