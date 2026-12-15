<?php
// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
header('Content-Type: application/javascript');
header('Cache-Control: no-store');
?>
onconnect = event => {
  event.ports[0].postMessage(<?php echo json_encode('HTTP_COOKIE: ' . ($_SERVER['HTTP_COOKIE'] ?? '')); ?>);
  close();
};
