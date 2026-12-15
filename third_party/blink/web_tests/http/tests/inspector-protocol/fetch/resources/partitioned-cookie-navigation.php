<!doctype html>
<!-- Copyright 2026 The Chromium Authors
     Use of this source code is governed by a BSD-style license that can be
     found in the LICENSE file. -->
<script>
parent.postMessage(
    <?php echo json_encode('HTTP_COOKIE: ' . ($_SERVER['HTTP_COOKIE'] ?? ''), JSON_HEX_TAG); ?>,
    'https://localhost:8443');
</script>
