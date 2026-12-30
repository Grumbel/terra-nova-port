@echo off
rem SPDX-FileCopyrightText: Ingo Ruhnke
rem SPDX-License-Identifier: GPL-3.0-or-later
rem Starts the game and keeps the window open after an error. A game folder
rem can be dragged onto this file.
"%~dp0terranova.exe" %*
if errorlevel 1 pause
