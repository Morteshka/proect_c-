@echo off

start "" "C:\Program Files\Epic Games\UE_5.8\Engine\Binaries\Win64\UnrealEditor.exe" "%~dp0TunnelWar.uproject" -game -windowed -ResX=1600 -ResY=900 -nosplash "-ini:Engine:[/Script/Engine.Engine]:bSuppressMapWarnings=True"
