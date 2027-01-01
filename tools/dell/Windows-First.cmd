@echo off
setlocal
if /i not "%COMPUTERNAME%"=="DELL3050-WIN" goto :failed
"%SystemRoot%\System32\bcdedit.exe" /enum {83a5459a-cddd-11f1-be56-806e6f6e6963} | "%SystemRoot%\System32\findstr.exe" /i /l /c:"\EFI\Microsoft\Boot\bootmgfw.efi" >nul
if errorlevel 1 goto :failed
"%SystemRoot%\System32\bcdedit.exe" /set {fwbootmgr} displayorder {83a5459a-cddd-11f1-be56-806e6f6e6963} /addfirst
if errorlevel 1 goto :failed
echo Windows NVMe is now first. The lab entry is still available via F12.
pause
exit /b 0
:failed
echo No confirmed change. Run as administrator on the original Dell in Windows.
echo If the original entry is missing, use F2 to put Windows Boot Manager first.
pause
exit /b 1
