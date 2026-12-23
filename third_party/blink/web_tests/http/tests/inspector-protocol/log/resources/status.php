<?php
$code = isset($_GET['code']) ? intval($_GET['code']) : 200;
http_response_code($code);
?>
