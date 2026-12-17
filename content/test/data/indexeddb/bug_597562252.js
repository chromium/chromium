// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

let db;
let reader;
let bytesRead = 0;

async function createDatabase(blobSize) {
  db = await new Promise((resolve, reject) => {
    const request = indexedDB.open('bug_597562252', 1);
    request.onupgradeneeded = () => request.result.createObjectStore('blobs');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
  await new Promise((resolve, reject) => {
    const transaction = db.transaction('blobs', 'readwrite');
    transaction.objectStore('blobs').put(
        new Blob([new Uint8Array(blobSize)]), 'blob');
    transaction.oncomplete = resolve;
    transaction.onabort = () => reject(transaction.error);
  });
}

// Reads a Blob, creates a ReadableStreamDefaultReader out of it, and drops the
// reference to the Blob.
async function readFirstChunk() {
  const blob = await new Promise((resolve, reject) => {
    const request = db.transaction('blobs').objectStore('blobs').get('blob');
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
  });
  reader = new Response(blob).body.getReader();
  const {value, done} = await reader.read();
  if (done || value.byteLength === 0) {
    throw new Error('Expected the first blob chunk');
  }
  bytesRead = value.byteLength;
  return bytesRead;
}

// Reads more from the saved reader. Throws on failure.
async function readToEnd() {
  while (true) {
    const {value, done} = await reader.read();
    if (done) {
      return bytesRead;
    }
    bytesRead += value.byteLength;
  }
}
