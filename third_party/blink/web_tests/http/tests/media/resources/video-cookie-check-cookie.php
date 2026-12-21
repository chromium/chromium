<?php
    if($_COOKIE["TEST"])
    {
        $extension = pathinfo($_COOKIE["TEST"], PATHINFO_EXTENSION);

        if ($extension == 'mp4') {
               header("Content-Type: video/mp4");
               $fileName = "test.mp4";
        } else if ($extension == 'webm') {
               header("Content-Type: video/webm");
               $fileName = "test-320x240.webm";
        } else
               die;

        header("Cache-Control: no-store");
        header("Connection: close");

        $fn = fopen($fileName, "r");
        fpassthru($fn);
        fclose($fn);
        exit;
    }
?>
