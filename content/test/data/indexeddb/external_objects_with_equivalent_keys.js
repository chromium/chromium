// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

async function test() {
  try {
    const db = await promiseDeleteThenOpenDb(
        'equivalent_keys', db => db.createObjectStore('store'));
    // -0 and 0 are equivalent keys. Overwrite a record with a key of -0 with 0,
    // and vice versa, and make sure that overwriting works as expected,
    // specifically within a single transaction where the records contain blobs.
    for (const keys of [[-0, 0], [0, -0]]) {
      const direction = Object.is(keys[0], -0) ? '-0 to 0' : '0 to -0';
      debug(`Testing ${direction}`);
      const transaction = db.transaction('store', 'readwrite');
      const completed = new Promise((resolve, reject) => {
        transaction.oncomplete = resolve;
        transaction.onabort = () => reject(transaction.error);
      });
      const store = transaction.objectStore('store');
      store.put({value: 'first', blob: new Blob(['first blob'])}, keys[0]);
      store.put({value: 'second', blob: new Blob(['second blob'])}, keys[1]);

      // Queue both reads before the transaction can commit.
      const records = [];
      for (const key of keys) {
        const request = store.get(key);
        request.onsuccess = () => records.push(request.result);
      }
      await completed;

      for (const record of records) {
        if (record.value !== 'second') {
          throw new Error(`${direction}: expected the second record`);
        }
        const contents = await record.blob.text();
        if (contents !== 'second blob') {
          throw new Error(
              `${direction}: unexpected blob contents: ${contents}`);
        }
      }
    }
    db.close();
    done();
  } catch (error) {
    fail(error);
  }
}
