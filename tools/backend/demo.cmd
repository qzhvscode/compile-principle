@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
for /f "tokens=2 delims=:" %%p in ('chcp') do set "oldcp=%%p"
chcp 65001 >nul
if not exist ".\bin\pl0.exe" goto missing
if not exist ".\examples\fact.pl0" goto missing
if not exist ".\examples\backend\partial_output.cm" goto missing
if not exist ".\examples\backend\outer_access.pl0" goto missing
if not exist ".\examples\licm_header.pl0" goto missing
if not exist ".\dap\panel\index.html" goto missing
if /i "%~1"=="--test" goto test

:menu
cls
echo.
echo    PL/0   编译原理课程设计                         金正扬
echo    ========================================================
echo.
echo    1   键盘输入阶乘                    现场运行源程序
echo    2   递归时，参数 k 存在哪里？       看三次调用的基址
echo    3   静态链与 Display                比较访问外层变量的开销
echo    4   循环优化                        比较 O0 与 O2
echo    5   数组越界                        看报错之前的输出
echo    6   活动记录回放                    打开离线网页
echo    0   退出
echo.
choice /c 1234560 /n /m "    请选择数字  "
set "page=%errorlevel%"
if %page% geq 7 goto done
if %page% equ 6 goto panel
if %page% lss 1 goto done
cls
call :page%page%
echo.
echo 按任意键返回菜单
pause >nul
goto menu

:page1
echo 01  递归阶乘     examples\fact.pl0
echo.
type examples\fact.pl0
echo.
echo 请输入 0 到 10 的整数，建议输入 3，再按回车。
.\bin\pl0.exe run examples\fact.pl0
if errorlevel 1 echo 请使用半角整数，返回菜单后可重试。
exit /b

:panel
start "" ".\dap\panel\index.html"
goto menu

:page2
echo 02  输入 3，跟踪 fact.pl0 第 6 行的 k
echo.
echo     if k ^<= 1 then r := 1
echo.
.\bin\pl0.exe explain examples\fact.pl0 --at 6:8 --input=3 | findstr /L /C:"PC=2 LOD 0,3 B="
echo.
echo 偏移始终为 3。每递归一层，基址 B 改变，实际地址 addr = B + 3。
exit /b

:page3
echo 03  内层过程读写外层变量 x
echo.
type examples\backend\outer_access.pl0
echo.
echo 静态链
.\bin\pl0.exe run examples\backend\outer_access.pl0 --nonlocal=chain --json
echo Display
.\bin\pl0.exe run examples\backend\outer_access.pl0 --nonlocal=display --json
echo.
echo 比较 output 和 linkHops。两次结果相同，Display 直接查表。
exit /b

:page4
echo 04  循环中的乘法     输入 n = 3
echo.
type examples\licm_header.pl0
echo.
echo O0
.\bin\pl0.exe run examples\licm_header.pl0 --input=3 -O0 --json
echo O2
.\bin\pl0.exe run examples\licm_header.pl0 --input=3 -O2 --json
echo.
echo 看 steps。循环里 n 不变，n * 2 可以移到循环之前计算。
exit /b

:page5
echo 05  数组下标检查     examples\backend\partial_output.cm
echo.
type examples\backend\partial_output.cm
echo.
echo 输入 1，正常读写
.\bin\pl0.exe run examples\backend\partial_output.cm --input=1 --json
echo 输入 2，第 6 行故意越界
.\bin\pl0.exe run examples\backend\partial_output.cm --input=2 --json 2>&1
echo.
echo 数组只有两个元素。报错时，output 仍保留此前输出的 7。
exit /b

:test
call :page1
if errorlevel 1 goto failed
call :page2
call :page3
call :page4
call :page5
goto done

:missing
echo 请先完整解压，再打开 DEMO.cmd。请勿单独复制脚本。
if /i not "%~1"=="--test" pause
:failed
popd
if defined oldcp chcp %oldcp% >nul
exit /b 1

:done
popd
if defined oldcp chcp %oldcp% >nul
exit /b 0
