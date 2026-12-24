#!/bin/sh
# Те же сценарии под контролем памяти (AddressSanitizer). Нужна сборка build-asan.
cd "$(dirname "$0")"; rm -f e2e/asan.* ; export ASAN_OPTIONS="windows_hook_rtl_allocators=true:log_path=asan:symbolize=1"
export NORD_TEST_EXE='C:\claude\NordTorrent\build-asan\bin\NordTorrentTest.exe' NORD_TEST_WORK='C:\claude\NordTorrent\tests\work-asan'
mkdir -p logs-asan; cd e2e
for t in ${*:-test_transfer test_tray test_failures test_delete test_create test_extras test_stream test_player test_seek test_antivirus test_vpn dialogs}; do
  python -u $t.py > ../logs-asan/$t.txt 2>&1; code=$?
  echo "$t: код $code, $(tail -1 ../logs-asan/$t.txt | cut -c1-200)"
done
ls asan.* 2>/dev/null && echo "НАЙДЕНЫ ОШИБКИ ПАМЯТИ" || echo "ошибок памяти нет"
