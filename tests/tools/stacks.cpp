// stacks <pid> [где искать .pdb] — чем заняты потоки процесса. Нужна, когда программа зависла.
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdlib>
int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    const DWORD pid = DWORD(atoi(argv[1]));
    HANDLE p = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!p) { printf("open: %lu\n", GetLastError()); return 1; }
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
    if (!SymInitialize(p, argc > 2 ? argv[2] : nullptr, TRUE)) { printf("sym: %lu\n", GetLastError()); return 1; }
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te{sizeof te};
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid) continue;
        HANDLE t = OpenThread(THREAD_ALL_ACCESS, FALSE, te.th32ThreadID);
        if (!t) continue;
        PWSTR name = nullptr; GetThreadDescription(t, &name);
        printf("== thread %lu %ls\n", te.th32ThreadID, name ? name : L"");
        SuspendThread(t);
        alignas(16) CONTEXT c{}; c.ContextFlags = CONTEXT_FULL;
        GetThreadContext(t, &c);
        STACKFRAME64 f{}; f.AddrPC = {c.Rip, 0, AddrModeFlat}; f.AddrFrame = {c.Rbp, 0, AddrModeFlat}; f.AddrStack = {c.Rsp, 0, AddrModeFlat};
        for (int i = 0; i < 60 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, p, t, &f, &c, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) && f.AddrPC.Offset; ++i) {
            char buf[sizeof(SYMBOL_INFO) + 512]{}; auto *s = reinterpret_cast<SYMBOL_INFO *>(buf); s->SizeOfStruct = sizeof(SYMBOL_INFO); s->MaxNameLen = 500;
            DWORD64 d = 0; IMAGEHLP_MODULE64 m{sizeof m}; SymGetModuleInfo64(p, f.AddrPC.Offset, &m);
            IMAGEHLP_LINE64 l{sizeof l}; DWORD ld = 0;
            const bool named = SymFromAddr(p, f.AddrPC.Offset, &d, s), line = SymGetLineFromAddr64(p, f.AddrPC.Offset, &ld, &l);
            printf("   %s!%s+0x%llx", m.ModuleName, named ? s->Name : "?", named ? d : f.AddrPC.Offset - m.BaseOfImage);
            if (line) printf("  %s:%lu", strrchr(l.FileName, '\\') ? strrchr(l.FileName, '\\') + 1 : l.FileName, l.LineNumber);
            printf("\n");
        }
        ResumeThread(t); CloseHandle(t);
    }
}
