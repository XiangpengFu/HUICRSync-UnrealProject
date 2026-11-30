[CmdletBinding()]
param(
    [string[]]$Serial,
    [string]$PackageDirectory = $PSScriptRoot
)

$ErrorActionPreference = 'Stop'
$appId = 'com.huicrsync.assembly'
$sdk = @($env:ANDROID_HOME, $env:ANDROID_SDK_ROOT, (Join-Path $env:LOCALAPPDATA 'Android/Sdk')) |
    Where-Object { $_ -and (Test-Path (Join-Path $_ 'platform-tools/adb.exe')) } | Select-Object -First 1
if (!$sdk) { throw 'Android SDK platform-tools could not be found.' }
$adb = Join-Path $sdk 'platform-tools/adb.exe'
$aapt = Get-ChildItem (Join-Path $sdk 'build-tools') -Filter 'aapt.exe' -Recurse | Sort-Object FullName -Descending | Select-Object -First 1
if (!$aapt) { throw 'Android SDK Build Tools are required to check the application ID.' }
$apk = Get-Item (Join-Path $PackageDirectory 'HUICRPluginProjectHMD-arm64.apk')
$badging = & $aapt.FullName dump badging $apk.FullName
$package = $badging | Select-String "^package: name='com\.huicrsync\.assembly' versionCode='(\d+)'"
if ($LASTEXITCODE -or !$package) { throw 'This APK is not the Assembly demo.' }
$version = $package.Matches[0].Groups[1].Value
$obb = Get-Item -LiteralPath (Join-Path $PackageDirectory "main.$version.$appId.obb")
if (!$Serial) {
    $Serial = @(& $adb devices | ForEach-Object { if ($_ -match '^(\S+)\s+device$') { $Matches[1] } })
    if ($Serial.Count -ne 1) { throw 'Specify the headset(s) to update with -Serial. Use adb devices to see their serials.' }
}
foreach ($device in $Serial) {
    & $adb -s $device install -r -t $apk.FullName
    if ($LASTEXITCODE) { throw "Could not install the APK on $device." }
    $dir = "/sdcard/Android/obb/$appId"
    & $adb -s $device shell mkdir -p $dir
    if ($LASTEXITCODE) { throw "Could not open the Assembly data directory on $device." }
    & $adb -s $device push $obb.FullName "$dir/$($obb.Name)"
    if ($LASTEXITCODE) { throw "Could not copy the scene data to $device." }
    Write-Output "Installed HUICR Assembly on $device."
}
