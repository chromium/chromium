// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      '../resources/indexeddb.html',
      'Tests that IndexedDB commands validate keys and key ranges.');

  await dp.IndexedDB.enable();
  await session.evaluateAsync('window.dbPromise');

  async function requestData(description, keyRange) {
    const {result, error} = await dp.IndexedDB.requestData({
      securityOrigin: 'file://',
      databaseName: 'testDatabase1',
      objectStoreName: 'testStore1',
      skipCount: 0,
      pageSize: 10,
      keyRange,
    });
    if (error) {
      testRunner.log(`${description}: error ${error.code}: ${error.message}`);
    } else {
      const keys = result.objectStoreDataEntries.map(({key}) => key.value);
      testRunner.log(`${description}: keys [${keys.join(', ')}]`);
    }
  }

  async function deleteObjectStoreEntries(description, keyRange) {
    const {error} = await dp.IndexedDB.deleteObjectStoreEntries({
      securityOrigin: 'file://',
      databaseName: 'testDatabase1',
      objectStoreName: 'testStore1',
      keyRange,
    });
    if (error) {
      testRunner.log(`${description}: error ${error.code}: ${error.message}`);
    } else {
      testRunner.log(`${description}: success`);
    }
  }

  const one = {type: 'number', number: 1};
  const four = {type: 'number', number: 4};

  testRunner.log('Incomplete KeyRange bounds are rejected:');
  await requestData('missing upper bound with upperOpen=false',
                    {lower: one, lowerOpen: true, upperOpen: false});
  await requestData('missing lower bound with lowerOpen=false',
                    {upper: four, lowerOpen: false, upperOpen: true});
  await requestData(
      'missing both bounds with lowerOpen=false and upperOpen=false',
      {lowerOpen: false, upperOpen: false});
  await requestData(
      'missing both bounds with lowerOpen=true and upperOpen=true',
      {lowerOpen: true, upperOpen: true});

  testRunner.log('Malformed keys are rejected:');
  await requestData(
      'unknown key type',
      {lower: {type: 'bogus'}, lowerOpen: false, upperOpen: true});
  await requestData(
      'number key without number',
      {lower: {type: 'number'}, lowerOpen: false, upperOpen: true});
  await requestData(
      'string key without string',
      {lower: {type: 'string'}, lowerOpen: false, upperOpen: true});
  await requestData('date key without date',
                    {lower: {type: 'date'}, lowerOpen: false, upperOpen: true});
  await requestData(
      'array key without array',
      {lower: {type: 'array'}, lowerOpen: false, upperOpen: true});
  await requestData('array key with a malformed element', {
    lower: {type: 'array', array: [one, {type: 'number'}]},
    lowerOpen: false,
    upperOpen: true,
  });
  await requestData('array key with an element of unknown type', {
    upper: {type: 'array', array: [{type: 'bogus'}]},
    lowerOpen: true,
    upperOpen: false,
  });
  await requestData('nested array key with a malformed element', {
    lower: {type: 'array', array: [{type: 'array', array: [{type: 'date'}]}]},
    lowerOpen: false,
    upperOpen: true,
  });
  await requestData('array key with a null element', {
    lower: {type: 'array', array: [null]},
    lowerOpen: false,
    upperOpen: true,
  });

  testRunner.log('deleteObjectStoreEntries rejections:');
  await deleteObjectStoreEntries(
      'missing upper bound with upperOpen=false',
      {lower: one, lowerOpen: false, upperOpen: false});
  await deleteObjectStoreEntries(
      'missing lower bound with lowerOpen=false',
      {upper: four, lowerOpen: false, upperOpen: false});
  await deleteObjectStoreEntries(
      'missing lower bound with lowerOpen=false and upperOpen=true',
      {upper: four, lowerOpen: false, upperOpen: true});
  await deleteObjectStoreEntries(
      'missing both bounds with lowerOpen=true and upperOpen=true',
      {lowerOpen: true, upperOpen: true});
  await deleteObjectStoreEntries('array key with a malformed element', {
    lower: {type: 'array', array: [{type: 'string'}]},
    lowerOpen: false,
    upperOpen: true,
  });
  await deleteObjectStoreEntries('array key with a null element', {
    lower: {type: 'array', array: [null]},
    lowerOpen: false,
    upperOpen: true,
  });

  testRunner.log('Valid key ranges:');
  await requestData('valid lower bound with upperOpen=true',
                    {lower: one, lowerOpen: true, upperOpen: true});
  await requestData('valid upper bound with lowerOpen=true',
                    {upper: four, lowerOpen: true, upperOpen: false});
  await requestData(
      'valid empty array upper bound',
      {upper: {type: 'array', array: []}, lowerOpen: true, upperOpen: false});
  await requestData('valid nested array upper bound', {
    upper: {
      type: 'array',
      array: [{type: 'date', date: 0}, {type: 'string', string: 'a'}],
    },
    lowerOpen: true,
    upperOpen: false,
  });
  await deleteObjectStoreEntries('valid range matching no entries', {
    lower: {type: 'number', number: 100},
    lowerOpen: false,
    upperOpen: true
  });
  await deleteObjectStoreEntries(
      'valid range deleting key 4',
      {lower: four, upper: four, lowerOpen: false, upperOpen: false});
  await requestData('entries after deletion', undefined);

  testRunner.completeTest();
});
