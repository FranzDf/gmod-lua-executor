$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs) { throw 'MSVC x64 required' }
$cmake = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninja = "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
$dev = "$vs\Common7\Tools\Launch-VsDevShell.ps1"
& $dev -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
Set-Location $PSScriptRoot
$files = @{
 'webview.zip'='EF128016DD1E51C59178C827ED5B8AA3322C57AFA8675D930F8109505542AD74'
 'lua.tgz'='2640FC56A795F29D28EF15E13C34A47E223960B0240E8CB0A82D9B0738695333'
 'cm.tgz'='396119102B345FC7A91B33FE395BF6B09FBF5703FAF16E84A2241533919D6D39'
 'font.tgz'='7A28955AE798992B00A9F86CFFF20A191F0A740128612F33798704DD17E78395'
 'icons.tgz'='CAB2924552D273DA12DE0BEAB51D81EF2E2D397B0AC0EEF010EAA02FD4AE5764'
}
foreach ($file in $files.Keys) {
 $path = "vendor/$file"
 if ((Get-FileHash $path).Hash -ne $files[$file]) { throw "Checksum mismatch: $path" }
 $dest = "build/" + [IO.Path]::GetFileNameWithoutExtension($file)
 New-Item -ItemType Directory -Force $dest | Out-Null
 $selection = switch ($file) {
  'font.tgz' { 'package/LICENSE'; 'package/files/inter-*-normal.woff2' }
  'icons.tgz' { 'package/LICENSE'; 'package/dist/umd/lucide.min.js' }
  'cm.tgz' { 'package/LICENSE'; 'package/lib/codemirror.js'; 'package/lib/codemirror.css'; 'package/addon/search/searchcursor.js' }
  'webview.zip' { 'LICENSE.txt'; 'build/native/include'; 'build/native/x64/WebView2LoaderStatic.lib' }
 }
 & tar.exe -xf $path -C $dest @selection
 if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
& $cmake -S . -B build -G Ninja "-DCMAKE_MAKE_PROGRAM=$ninja" -DCMAKE_BUILD_TYPE=Release
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build build
if ($LASTEXITCODE) { exit $LASTEXITCODE }
New-Item -ItemType Directory -Force dist-auto/ui,dist-auto/licenses | Out-Null
Copy-Item ui/*,build/cm/package/lib/*,build/cm/package/addon/search/searchcursor.js,build/icons/package/dist/umd/lucide.min.js dist-auto/ui
foreach ($weight in 400,500,600) {
 foreach ($subset in 'latin','cyrillic') {
  Copy-Item "build/font/package/files/inter-$subset-$weight-normal.woff2" dist-auto/ui
 }
}
foreach ($package in 'cm','font','icons') { Copy-Item "build/$package/package/LICENSE" "dist-auto/licenses/$package.txt" }
Copy-Item build/webview/LICENSE.txt dist-auto/licenses/WebView2.txt
Copy-Item build/lua/lua-5.1.5/COPYRIGHT dist-auto/licenses/Lua.txt
Copy-Item samples dist-auto -Recurse -Force
Write-Host 'dist-auto/GLuaStudio.exe'

