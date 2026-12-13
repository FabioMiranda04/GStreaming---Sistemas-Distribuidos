@echo off
powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -Command ". '%~dp0ambiente.ps1'; Start-Process '%~dp0streamsala.exe' -WindowStyle Normal"
