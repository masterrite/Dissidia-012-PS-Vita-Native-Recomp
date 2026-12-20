@echo off
setlocal
rem Builds D012Native.vpk in WSL's Ubuntu from d012-vita-src.tar.gz beside this file.
rem
rem Put beside this file:
rem   d012-vita-src.tar.gz   the source tree (rename the archive you were sent)
rem   EBOOT.ELF              your decrypted executable, and from your disc's
rem   OVL_BATTLE_APP.ELF     PSP_GAME/USRDIR/data/module folder these four
rem   OVL_MENU_APP.ELF       (needed once each: they are kept in /root/d012/game,
rem   OVL_EXTRA_APP.ELF      and the game code and its overlays are generated
rem   LIBSUPPREACC.PRX       from them)
rem
rem The source in /root/d012 is made exactly the archive's: source files no longer
rem in it are removed. Never touched: vita/work (the generated game code),
rem build, build-tools and game. build.sh regenerates the game code by itself
rem when the recompiler, its settings or EBOOT.ELF changed.
rem The copy goes by content and gives changed files the current time (rsync -rlpc, no -t):
rem with the package dates kept, an older package built after a newer one kept its compiled code.
rem The VPK is copied back beside this file.
rem This variant builds with line tables (LINE_TABLES=1: the same code, the ELF maps it back to
rem the generated C++) and copies the ELF beside it too, as D012Native_lines.elf.

rem A package can also be dropped onto this file: then that one is built, whatever its name.
rem A GitHub release's "Source code (zip)" works too, dropped onto this file or as the only .zip
rem beside it when there is no d012-vita-src.tar.gz: its one top folder is unpacked as the source.
rem The test number found in the package is shown before the build starts, and the old
rem D012Native.vpk beside this file is deleted first, so a failed build leaves none behind.
rem When the test number is older than the last build's, /root/d012/build is deleted first and
rem everything is compiled again (unchanged game code comes back from ccache).

set "HERE=%~dp0"
set "SRC=%HERE%d012-vita-src.tar.gz"
if not exist "%SRC%" for %%Z in ("%HERE%*.zip") do set "SRC=%%~fZ"
if not "%~1"=="" set "SRC=%~f1"
if not exist "%SRC%" (
    echo %SRC% is not there. Put d012-vita-src.tar.gz or a release's source zip
    echo beside this file, or drop one onto this file.
    pause
    exit /b 1
)
for /f "delims=" %%P in ('wsl -d Ubuntu -u root --exec wslpath -a "%SRC%"') do set "SRCW=%%P"
for /f "delims=" %%P in ('wsl -d Ubuntu -u root --exec wslpath -a "%HERE%."') do set "WHERE=%%P"

wsl -d Ubuntu -u root --exec bash -lc "set -e; rm -rf /root/d012-unpack; mkdir -p /root/d012-unpack /root/d012/game; rm -f '%WHERE%/D012Native.vpk' '%WHERE%/D012Native_lines.elf'; case '%SRCW%' in *.zip) command -v unzip >/dev/null || { apt-get update && apt-get install -y unzip; }; unzip -q '%SRCW%' -d /root/d012-unpack; top=$(ls -A /root/d012-unpack); if [ $(echo $top | wc -w) -eq 1 ] && [ -d /root/d012-unpack/$top ]; then mv /root/d012-unpack/$top /root/d012-top; rm -rf /root/d012-unpack; mv /root/d012-top /root/d012-unpack; fi;; *) tar -xzf '%SRCW%' -C /root/d012-unpack;; esac; find /root/d012-unpack -maxdepth 3 -name '*.sh' -exec sed -i 's/\r$//' {} +; echo; echo Building: $(basename '%SRCW%'), $(grep -o 'kGraphicsTest = [0-9]*' /root/d012-unpack/PortableKit/host/platform/vita_build.hpp | sed 's/kGraphicsTest = /graphics test /'); echo; rsync -rlpc --delete --exclude=/vita/work/ --exclude=/build/ --exclude=/build-tools/ --exclude=/game/ /root/d012-unpack/ /root/d012/; rm -rf /root/d012-unpack; for f in EBOOT.ELF OVL_BATTLE_APP.ELF OVL_MENU_APP.ELF OVL_EXTRA_APP.ELF LIBSUPPREACC.PRX; do if [ -f '%WHERE%'/$f ]; then cp -u '%WHERE%'/$f /root/d012/game/; fi; done; t=$(grep -o 'kGraphicsTest = [0-9]*' /root/d012/PortableKit/host/platform/vita_build.hpp | grep -o '[0-9]*$'); last=$(cat /root/d012/build/.d012_test 2>/dev/null || echo 0); if [ $t -lt $last ]; then echo Last build was test $last, this is the older test $t: deleting the old build folder, so nothing compiled for the newer test is kept.; rm -rf /root/d012/build; fi; cd /root/d012 && GENERATED_OPT=3 LINE_TABLES=1 VITASDK=/root/vitasdk ./build.sh && echo $t > build/.d012_test && cp build/D012Native.vpk '%WHERE%/D012Native.vpk' && cp build/D012Native '%WHERE%/D012Native_lines.elf' && { [ -f build/d012_pmu.skprx ] && cp build/d012_pmu.skprx '%WHERE%/d012_pmu.skprx' && echo d012_pmu.skprx copied too; true; } && echo && echo Built: D012Native.vpk and D012Native_lines.elf are beside this file, $(grep -o 'kGraphicsTest = [0-9]*' /root/d012/PortableKit/host/platform/vita_build.hpp | sed 's/kGraphicsTest = /graphics test /')."
if errorlevel 1 (
    echo.
    echo The build failed: the lines above say why.
)
pause
