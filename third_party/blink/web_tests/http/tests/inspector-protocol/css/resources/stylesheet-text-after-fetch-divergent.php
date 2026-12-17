<?php
header("Cache-Control: no-store");
if (isset($_SERVER["HTTP_X_FETCH_ERROR"]) &&
    $_SERVER["HTTP_X_FETCH_ERROR"] === "1") {
  header("HTTP/1.1 404 Not Found");
  header("Content-Type: text/plain");
  echo "Not found";
  exit;
}
header("Content-Type: text/css");
echo "/* original comment */\n.target { color: red; }\n";
?>
