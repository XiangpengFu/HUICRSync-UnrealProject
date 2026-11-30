[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('PC','Quest')][string]$Platform,
    [Parameter(Mandatory)][string]$EngineRoot,
    [string]$ArchiveDirectory,
    [switch]$SkipCompile
)

$ErrorActionPreference = 'Stop'
$pluginRoot = (Resolve-Path (Join-Path $PSScriptRoot '../..')).Path
$projectRoot = (Resolve-Path (Join-Path $pluginRoot '../..')).Path
$editorBuild = Join-Path $EngineRoot 'Engine/Build/BatchFiles/Build.bat'
$uat = Join-Path $EngineRoot 'Engine/Build/BatchFiles/RunUAT.bat'
$projectName = 'HUICRPluginProject'
$projectFile = Join-Path $projectRoot "$projectName.uproject"
$isQuest = $Platform -eq 'Quest'
$target = if ($isQuest) { 'HUICRPluginProjectHMD' } else { 'HUICRPluginProjectPC' }
$uePlatform = if ($isQuest) { 'Android' } else { 'Win64' }
$side = if ($isQuest) { 'HMD' } else { 'PC' }
$mapName = "Main_$side"
$map = "/HUICRSync/Maps/$side/$mapName"
$puzzleMap = "/HUICRSync/Maps/$side/Assembly_$side"
$appId = 'com.huicrsync.assembly'
if (!(Test-Path -LiteralPath $uat)) { throw "UE source build not found in $EngineRoot" }
foreach ($requiredMap in @($map, $puzzleMap)) {
    $mapFile = Join-Path $pluginRoot ($requiredMap.Replace('/HUICRSync/', 'Content/') + '.umap')
    if (!(Test-Path -LiteralPath $mapFile)) { throw "Missing map $requiredMap" }
}
if (!$ArchiveDirectory) { $ArchiveDirectory = Join-Path $projectRoot "Build/Mybuild/Assembly/$Platform" }
$ArchiveDirectory = [IO.Path]::GetFullPath($ArchiveDirectory)

if (!$SkipCompile) {
    & $editorBuild "-Target=HUICRPluginProjectEditor Win64 Development" "-Target=ShaderCompileWorker Win64 Development" "-Target=UnrealPak Win64 Development" "-Target=$target $uePlatform Development -skipdeploy" "-Project=$projectFile" -WaitMutex -NoHotReloadFromIDE
    if ($LASTEXITCODE) { throw "Compilation failed ($LASTEXITCODE)." }
}

# UAT's Android manifest generator and the packaged game both read project configuration.
# Give them a separate project directory so neither the original app ID nor its boot map is edited.
$cookRoot = Join-Path $projectRoot "Saved/HUICRDemoPackaging/$Platform"
$cookProject = Join-Path $cookRoot "$projectName.uproject"
[void](New-Item -ItemType Directory -Force -Path $cookRoot)
Copy-Item -LiteralPath $projectFile -Destination $cookProject -Force
function Copy-Inputs([string]$Relative, [string[]]$Options = @()) {
    $from = Join-Path $projectRoot $Relative
    $to = Join-Path $cookRoot $Relative
    if (!(Test-Path -LiteralPath $from)) { return }
    & robocopy.exe $from $to /E /R:1 /W:1 /NFL /NDL /NJH /NJS /NP @Options | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "Failed copying $Relative ($LASTEXITCODE)." }
}
Copy-Inputs 'Config' @('/IS')
Copy-Inputs 'Content'
Copy-Inputs 'Source'
Copy-Inputs 'Plugins' @('/XD','Intermediate','Saved','SourceArt','/XF','*.pdb')
# The cooker scans the entire staging copy, including maps left over from an earlier build.
$stagedPluginContent = Join-Path $cookRoot 'Plugins/HUICRSync/Content'
$sourcePluginContent = Join-Path $pluginRoot 'Content'
foreach ($stagedMap in Get-ChildItem -LiteralPath $stagedPluginContent -File -Recurse -Filter '*.umap') {
    $mapRelativePath = $stagedMap.FullName.Substring($stagedPluginContent.Length + 1)
    if (!(Test-Path -LiteralPath (Join-Path $sourcePluginContent $mapRelativePath))) {
        Remove-Item -LiteralPath $stagedMap.FullName
    }
}
Copy-Inputs 'Binaries/Win64' @('/XF','*.pdb')
if ($isQuest) {
    Copy-Inputs 'Binaries/Android' @('/XF','*.apk','*.obb','*.bat','*.txt','/XD','*Symbols*')
    # Generated Java from an earlier package has the original app ID. UE generates it for this package.
    Copy-Inputs 'Build/Android/res'
    $androidBuild = Join-Path $cookRoot 'Build/Android'
    [void](New-Item -ItemType Directory -Force -Path $androidBuild)
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'ManifestRequirementsAdditions.txt') -Destination $androidBuild -Force
}
$engineConfig = Join-Path $cookRoot 'Config/DefaultEngine.ini'
$gameConfig = Join-Path $cookRoot 'Config/DefaultGame.ini'
$utf8 = [Text.UTF8Encoding]::new($false)
$boot = "`r`n[/Script/EngineSettings.GameMapsSettings]`r`nGameDefaultMap=$map.$mapName`r`n"
$packaging = "`r`n[/Script/UnrealEd.ProjectPackagingSettings]`r`n!MapsToCook=ClearArray`r`n+MapsToCook=(FilePath=`"$map`")`r`n+MapsToCook=(FilePath=`"$puzzleMap`")`r`n"
# The headset receives mesh paths at runtime. Include the assets in its package even
# when no actor in its startup map references the PC's puzzle definition.
$packaging += "+DirectoriesToAlwaysCook=(Path=`"/HUICRSync/Demos/Assembly/Meshes`")`r`n+DirectoriesToAlwaysCook=(Path=`"/HUICRSync/Demos/Assembly/Materials`")`r`n"
if ($isQuest) {
    $androidSettings = "`r`n[/Script/AndroidRuntimeSettings.AndroidRuntimeSettings]`r`nPackageName=$appId`r`nApplicationDisplayName=HUICR Assembly`r`nbUseExternalFilesDir=True`r`n"
    [IO.File]::AppendAllText($engineConfig, $androidSettings + $boot, $utf8)
    [IO.File]::AppendAllText((Join-Path $cookRoot 'Config/Android/AndroidEngine.ini'), $boot + $androidSettings, $utf8)
    [IO.File]::AppendAllText((Join-Path $cookRoot 'Config/Android/AndroidGame.ini'), $packaging, $utf8)
} else {
    [IO.File]::AppendAllText($engineConfig, $boot, $utf8)
}
[IO.File]::AppendAllText($gameConfig, $packaging, $utf8)
$uatArgs = @('BuildCookRun', "-project=$cookProject", "-target=$target", "-platform=$uePlatform",
    '-clientconfig=Development', '-nop4', '-utf8output', '-unattended', '-skipbuild', '-skipbuildeditor',
    '-nocompileeditor', '-cook', "-map=$map+$puzzleMap", '-stage', '-pak', '-iostore', '-compressed', '-package',
    '-nodebuginfo', '-archive', "-archivedirectory=$ArchiveDirectory")
if ($isQuest) {
    $uatArgs += '-cookflavor=ASTC'
    $pcMaps = Join-Path $cookRoot 'Plugins/HUICRSync/Content/Maps/PC'
    $pcDisplays = Join-Path $cookRoot 'Plugins/HUICRSync/Content/Blueprints/BP_PC/nDisplays'
    $uatArgs += "-additionalcookeroptions=-ini:Engine:[/Script/EngineSettings.GameMapsSettings]:GameDefaultMap=$map.$mapName -NEVERCOOKDIR=`"$pcMaps+$pcDisplays`""
}
& $uat @uatArgs
if ($LASTEXITCODE) { throw "Packaging failed ($LASTEXITCODE)." }
if ($isQuest) {
    $obb = @(Get-ChildItem -LiteralPath $ArchiveDirectory -Recurse -File -Filter "main.*.$appId.obb")
    if ($obb.Count -ne 1) { throw "Expected one OBB for the separate Android application $appId." }
    $androidArchive = $obb[0].DirectoryName
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Install-Assembly.ps1') -Destination $androidArchive -Force
    # The standard UE install batch deletes the shared UnrealGame directory, including
    # files from the original example. Route this archive's installer through the demo updater.
    $installBatch = Join-Path $androidArchive 'Install_HUICRPluginProjectHMD-arm64.bat'
    [IO.File]::WriteAllText($installBatch, "@echo off`r`npowershell -NoProfile -ExecutionPolicy Bypass -File `"%~dp0Install-Assembly.ps1`" %*`r`nexit /b %errorlevel%`r`n", [Text.Encoding]::ASCII)
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Uninstall-Assembly.cmd') -Destination (Join-Path $androidArchive 'Uninstall_HUICRPluginProjectHMD-arm64.bat') -Force
} else {
    $windows = Join-Path $ArchiveDirectory 'Windows'
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Assembly.ndisplay') -Destination $windows -Force
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'Start-Assembly.cmd') -Destination $windows -Force
}
Write-Output "Assembly $Platform package: $ArchiveDirectory"
