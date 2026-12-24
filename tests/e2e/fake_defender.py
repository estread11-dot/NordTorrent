"""Отвечает так же, как MpCmdRun.exe защитника Windows, но «угрозой» считает безобидную метку.
Так можно проверить поведение программы при находке, не создавая ничего похожего на вирус."""
import ctypes, os, pathlib, sys, time

THREAT, SLOW, BROKEN = b"NORD-TEST-THREAT", b"NORD-TEST-SLOW", b"NORD-TEST-BROKEN"


def say(text):
    sys.stdout.buffer.write((text + "\r\n").encode(f"cp{ctypes.windll.kernel32.GetOEMCP()}", "replace"))  # как консоль этой Windows


args = sys.argv[1:]
if args[:3] != ["-Scan", "-ScanType", "3"] or args[3] != "-File" or args[5:] != ["-DisableRemediation"]:
    say("CmdTool: Invalid command line argument")
    sys.exit(2)
target = pathlib.Path(args[4])
with open(os.environ["NORD_FAKE_LOG"], "a", encoding="utf-8") as log:
    log.write(str(target) + "\n")
files = [target] if target.is_file() else sorted(p for p in target.rglob("*") if p.is_file())
found = []
for f in files:
    data = f.read_bytes()
    if SLOW in data:
        time.sleep(4)
    if BROKEN in data:
        say("CmdTool: Failed with hr = 0x80508023. Check C:\\Temp\\MpCmdRun.log for more information")
        sys.exit(2)
    if THREAT in data:
        found.append(f)
say("Scan starting...")
say("Scan finished.")
if not found:
    say(f"Scanning {target} found no threats.")
    sys.exit(0)
say(f"Scanning {target} found {len(found)} threats.")
say("")
say("<===========================LIST OF DETECTED THREATS==========================>")
for f in found:
    say("----------------------------- Threat information ------------------------------")
    say("Threat                  : Virus:Test/NordHarmless")
    say("Resources               : 1 total")
    say(f"    file                : {f}")
    say("-------------------------------------------------------------------------------")
sys.exit(2)
