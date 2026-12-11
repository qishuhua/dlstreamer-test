@echo off
chcp 65001 >nul
title 人脸识别告警服务
cd /d %~dp0
echo 正在启动服务（本窗口保持开启，Ctrl+C 或关闭窗口即停止服务）...
echo 服务地址: http://127.0.0.1:48080
powershell -ExecutionPolicy Bypass -File run_local.ps1 -NoBuild
pause
