@echo off
rem Doble clic: pregunta que carpeta o disco abrir.
rem Arrastra una carpeta o un disco encima de este archivo para abrirlo.
setlocal
title TreeFiles
set "EXE=%~dp0build\windows-release\treefiles.exe"
set "DIR=%~1"
set "TARGET="
set "WT_TARGET="
if not defined DIR goto start
if "%DIR:~-1%"=="\" set "DIR=%DIR%."
set TARGET="%DIR%"
set WT_TARGET="%DIR:;=\;%"
:start
if not exist "%EXE%" (
    echo No encuentro TreeFiles. Hay que compilarlo antes con scripts\build_windows.ps1
    pause
    exit /b 1
)
rem Con Windows Terminal se abre maximizado para que quepan mas elementos.
where wt >nul 2>nul
if not errorlevel 1 (
    start "" wt -w new -M --title TreeFiles -- "%EXE%" --lang es %WT_TARGET%
    exit /b 0
)
"%EXE%" --lang es %TARGET%
if errorlevel 1 pause
