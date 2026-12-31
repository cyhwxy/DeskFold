@echo off
call "D:\VS2022BT\VC\Auxiliary\Build\vcvars64.bat" 2>&1
cl /nologo /std:c++20 /O2 /EHsc /utf-8 /DUNICODE /D_UNICODE /Fo:build\ /Fe:build\enum_test.exe tools\enum_test.cpp src\shell_util.cpp user32.lib gdi32.lib oleacc.lib shlwapi.lib
