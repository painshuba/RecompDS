# emulator_crash.py: which part of the emulator went down, from the crash file that it leaves (pip install minidump)
import glob, os, sys, struct
from minidump.minidumpfile import MinidumpFile
for f in sorted((p for d in ('/tmp', os.path.expanduser('~/.android')) for p in glob.glob(d + '/**/*.dmp', recursive=True)), key=os.path.getmtime)[-2:]:
    print('crash file', f, os.path.getsize(f))
    try:
        m = MinidumpFile.parse(f)
        mods = sorted((x.baseaddress, x.baseaddress + x.size, os.path.basename(x.name)) for x in m.modules.modules)
        where = lambda a: next(('%s+0x%x' % (n, a - lo) for lo, hi, n in mods if lo <= a < hi), None)
        names = {}
        if getattr(m, 'thread_names', None): print('names', m.thread_names)
        for e in m.exception.exception_records:
            r = e.ExceptionRecord
            print('  code', r.ExceptionCode_raw, 'at', hex(r.ExceptionAddress), where(r.ExceptionAddress), 'about', [hex(x) for x in r.ExceptionInformation[:3]], 'thread', e.ThreadId)
            for t in m.threads.threads:
                if t.ThreadId != e.ThreadId: continue
                with open(f, 'rb') as h: h.seek(t.Stack.MemoryLocation.Rva); b = h.read(t.Stack.MemoryLocation.DataSize)
                seen = [w for w in (where(v) for v, in struct.iter_unpack('<Q', b[:len(b) // 8 * 8])) if w]
                print('  on its stack:', *seen[:60], sep='\n    ')
    except Exception as x: print('  cannot be read:', repr(x))
