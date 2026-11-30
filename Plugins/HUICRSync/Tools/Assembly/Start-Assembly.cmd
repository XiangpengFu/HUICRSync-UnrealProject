@echo off
setlocal
pushd "%~dp0"
"HUICRPluginProjectPC.exe" /HUICRSync/Maps/PC/Main_PC -UserDir="%LOCALAPPDATA%\HUICRAssembly" -dc_cluster -dc_cfg="%~dp0Assembly.ndisplay" -dc_node=Node_0 -dc_dev_mono -windowed -nosplash -NoScreenMessages ^
 "-ini:Engine:[/Script/Engine.Engine]:GameEngine=/Script/DisplayCluster.DisplayClusterGameEngine,[/Script/Engine.Engine]:GameViewportClientClassName=/Script/DisplayCluster.DisplayClusterViewportClient,[/Script/Engine.UserInterfaceSettings]:bAllowHighDPIInGameMode=True" ^
 "-ini:Game:[/Script/EngineSettings.GeneralProjectSettings]:bUseBorderlessWindow=True" ^
 "-ini:Input:[/Script/Engine.InputSettings]:DefaultPlayerInputClass=/Script/DisplayCluster.DisplayClusterPlayerInput" %*
set result=%errorlevel%
popd
exit /b %result%
