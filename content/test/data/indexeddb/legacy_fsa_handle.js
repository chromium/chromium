// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

function openDatabase() {
  return new Promise((resolve, reject) => {
    const request = indexedDB.open('legacy-fsa');
    request.onupgradeneeded = () => {
      request.transaction.abort();
      reject(new Error('The persisted database must already exist'));
    };
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
}

async function readFile(platform) {
  const db = await openDatabase();
  const tx = db.transaction('handles');
  const handle = await new Promise((resolve, reject) => {
    const request = tx.objectStore('handles').get(platform);
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
  db.close();
  if (handle.kind !== 'file' || handle.name !== 'legacy.txt') {
    throw new Error('The persisted file handle did not round trip');
  }
  return (await handle.getFile()).text();
}
