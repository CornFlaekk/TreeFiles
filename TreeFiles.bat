@echo off
rem Doble clic: abre tu carpeta de usuario.
rem Arrastra una carpeta o un disco encima de este archivo para abrirlo.
setlocal
title TreeFiles
set "EXE=%~dp0build\windows-release\treefiles.exe"
set "DIR=%~1"
if not defined DIR set "DIR=%USERPROFILE%"
if "%DIR:~-1%"=="\" set "DIR=%DIR%."
if not exist "%EXE%" (
    echo No encuentro TreeFiles. Hay que compilarlo antes con scripts\build_windows.ps1
    pause
    exit /b 1
)
rem Con Windows Terminal se abre maximizado para que quepan mas elementos.
where wt >nul 2>nul
if not errorlevel 1 (
    start "" wt -w new -M --title TreeFiles -- "%EXE%" --lang es "%DIR:;=\;%"
    exit /b 0
)
"%EXE%" --lang es "%DIR%"
if errorlevel 1 pause
