<?php
    header("Expires: Thu, 01 Dec 2003 16:00:00 GMT");
    header("Cache-Control: no-store, no-cache, must-revalidate");
    header("Pragma: no-cache");
    header("Content-Type: text/plain");
    header("Access-Control-Allow-Origin: http://127.0.0.1:8000");
    $length = isset($_GET["length"]) ? (int) $_GET["length"] : 0;
    if ($length < 1) {
      setcookie("TestCookie", "TestCookieValue");
      setcookie("TestCookie2", "TestCookieValue2");
    } else {
      $valueLength = $length - 1;
      $data = str_repeat("a", $valueLength);
      header("Set-Cookie: a=$data");
      $data = str_repeat("b", $valueLength);
      header("Set-Cookie: b=$data", false);
    }
    echo("Cookie set.");
?>
