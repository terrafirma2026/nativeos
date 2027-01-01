@echo off
setlocal
set "LAB=%LOCALAPPDATA%\OptiPlexLab"
if not exist "%LAB%\lab_ed25519" goto :missing
if not exist "%LAB%\known_hosts" goto :missing
echo Dell 3050 / Bare Metal
echo SFTP mounts /workspace and /efi. Use ls, put, get, mkdir, rename, rm and bye.
"%SystemRoot%\System32\OpenSSH\sftp.exe" -F none -o BatchMode=yes -o IdentitiesOnly=yes -o ConnectTimeout=8 -o StrictHostKeyChecking=yes -o "UserKnownHostsFile=%LAB%\known_hosts" -o GlobalKnownHostsFile=none -o UpdateHostKeys=no -i "%LAB%\lab_ed25519" -P 2222 lab@192.168.1.223
if errorlevel 1 goto :failed
exit /b 0
:missing
echo This launcher needs the original X570 workstation key and pinned host key.
pause
exit /b 1
:failed
echo Check that Bare Metal is online, its address matches and the console is free.
pause
exit /b 1
