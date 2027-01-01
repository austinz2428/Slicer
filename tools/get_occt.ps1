# Downloads OpenCascade 7.9.3, which the STEP reader needs, into third_party/occt.
#   powershell -ExecutionPolicy Bypass -File tools\get_occt.ps1
# About 250 MB comes down and 125 MB of it is kept. Run build.bat afterwards.
param([string]$From = "https://github.com/Open-Cascade-SAS/OCCT/releases/download/V7_9_3")
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"   # the progress bar makes downloads many times slower
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
Add-Type -AssemblyName System.IO.Compression.FileSystem

$packs = @(
  @{ Zip = "opencascade-7.9.3-vc14-64.zip"; Hash = "2A4F5E187992427674869E89477882D1ACE4D67695D4B27173830D93F8CF11BE" },
  @{ Zip = "3rdparty-vc14-64.zip"; Hash = "F25BE51AF6160A2DB74D19A4ADC0C08728517822167B01459F8E775927A2A2F6" }
)
$libs = "TKBO TKBRep TKCAF TKCDF TKDE TKDESTEP TKG2d TKG3d TKGeomAlgo TKGeomBase TKHLR TKLCAF TKMath TKMesh TKPrim TKService TKShHealing TKTopAlgo TKV3d TKVCAF TKXCAF TKXSBase TKernel".Split(" ")
# Libraries that TKService loads at start, although reading STEP never uses them.
$others = "ffmpeg-3.3.4-64/bin/avcodec-57.dll ffmpeg-3.3.4-64/bin/avformat-57.dll ffmpeg-3.3.4-64/bin/avutil-55.dll ffmpeg-3.3.4-64/bin/swscale-4.dll freeimage-3.18.0-x64/bin/FreeImage.dll freetype-2.13.3-x64/bin/freetype.dll jemalloc-vc14-64/bin/jemalloc.dll openvr-1.14.15-64/bin/win64/openvr_api.dll tbb-2021.13.0-x64/bin/tbb12.dll".Split(" ")

$to = Join-Path (Split-Path $PSScriptRoot) "third_party\occt"
$tmp = Join-Path ([IO.Path]::GetTempPath()) ("occt_" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force $tmp, "$to\inc", "$to\lib", "$to\bin" | Out-Null
try {
  foreach ($p in $packs) {
    $file = Join-Path $tmp $p.Zip
    Write-Host "Downloading $($p.Zip)"
    (New-Object Net.WebClient).DownloadFile("$From/$($p.Zip)", $file)
    if ((Get-FileHash $file -Algorithm SHA256).Hash -ne $p.Hash) { throw "$($p.Zip) is not the file this script was written for. Nothing was installed from it." }
    $want = @{}
    foreach ($l in $libs) { $want["win64/vc14/bin/$l.dll"] = "bin"; $want["win64/vc14/lib/$l.lib"] = "lib" }
    foreach ($o in $others) { $want[$o] = "bin" }
    foreach ($t in "LICENSE_LGPL_21.txt", "OCCT_LGPL_EXCEPTION.txt") { $want[$t] = "." }
    $zip = [IO.Compression.ZipFile]::OpenRead($file)
    try {
      foreach ($e in $zip.Entries) {
        if (-not $e.Name) { continue }
        $path = $e.FullName.Replace("\", "/"); $path = $path.Substring($path.IndexOf("/") + 1)   # without the top folder
        $dir = $want[$path]
        if (-not $dir -and $path -match "^inc/[^/]+\.(hxx|lxx|gxx|h)$") { $dir = "inc" }
        if ($dir) { [IO.Compression.ZipFileExtensions]::ExtractToFile($e, (Join-Path "$to\$dir" $e.Name), $true) }
      }
    } finally { $zip.Dispose() }
  }
  $missing = @($libs | Where-Object { -not (Test-Path "$to\bin\$_.dll") -or -not (Test-Path "$to\lib\$_.lib") }) + @($others | Where-Object { -not (Test-Path "$to\bin\$(Split-Path $_ -Leaf)") })
  if ($missing) { throw "These files were not in the download: $($missing -join ', ')" }
  Write-Host "OpenCascade is in third_party\occt. Run build.bat to add STEP files to the slicer."
} finally { Remove-Item -Recurse -Force $tmp }
