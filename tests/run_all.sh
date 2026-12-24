#!/bin/sh
# Запускает все сценарии по очереди, журналы складывает рядом.
cd "$(dirname "$0")/e2e" && mkdir -p ../logs
for t in ${*:-test_transfer test_tray test_failures test_delete test_queue test_create test_extras test_stream test_player test_seek test_antivirus test_vpn test_interop}; do
  python -u $t.py > ../logs/$t.txt 2>&1; code=$?
  echo "$t: код $code, $(tail -1 ../logs/$t.txt)"
done
