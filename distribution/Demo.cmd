@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "out=Neuron-preview-%RANDOM%-%RANDOM%"
pair720.exe 71 2 "%out%" --crossing
if errorlevel 1 (
  echo Could not create the preview. Extract the entire ZIP into a writable directory.
  pause
  popd
  exit /b 1
)
start "" "%out%\index.html"
popd
