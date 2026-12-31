@echo off
call "D:\VS2022BT\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cl /nologo /std:c++20 /O2 /EHsc /utf-8 /DUNICODE /D_UNICODE /Fo:build\ /Fe:build\enum_test2.exe tools\enum_test2.cpp user32.lib gdi32.lib ole32.lib oleaut32.lib shell32.lib shlwapi.lib
