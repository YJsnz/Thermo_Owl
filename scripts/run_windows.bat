@echo off
REM Run Thermo_Owl Windows skeleton entry.
setlocal
pushd "%~dp0.." || exit /b 1
if not exist build\thermo_owl.exe (
    echo [run] thermo_owl.exe not found, building first ...
    call "%~dp0build_windows.bat" || goto fail
)
build\thermo_owl.exe
popd
goto :eof

:fail
popd
exit /b 1
