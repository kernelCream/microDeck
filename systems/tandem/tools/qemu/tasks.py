# gdb: every FreeRTOS task's call stack, for a stopped emulator.   source tasks.py
import gdb
inf = gdb.selected_inferior()
u32 = lambda a: int.from_bytes(inf.read_memory(a, 4).tobytes(), "little")
tcbt = gdb.lookup_type("TCB_t").pointer()
seen = set()
def name(pc):
    f = gdb.block_for_pc(pc); sal = gdb.find_pc_line(pc)
    while f and not f.function: f = f.superblock
    return f"{str(f.function)[:90] if f else hex(pc)} {sal.symtab.filename.split('/')[-1] if sal.symtab else ''}:{sal.line}"
def lst(l, what):
    n = int(l["uxNumberOfItems"]); it = l["xListEnd"]["pxNext"]
    for _ in range(n):
        t = it["pvOwner"].cast(tcbt); a = int(t)
        if a and a not in seen:
            seen.add(a); sp = int(t["pxTopOfStack"]); print(f"== {t['pcTaskName'].string()} ({what}) prio {int(t['uxPriority'])}")
            if u32(sp) == 0: pc, a0, a1 = u32(sp + 4), u32(sp + 16), u32(sp + 20); pcs = [pc]; r, s = a0, a1
            else: pcs = [u32(sp + 4)]; r, s = u32(sp + 12), u32(sp + 16)
            if u32(sp) == 0: r, s = u32(sp + 4), sp + 32; pcs = []
            for _ in range(22):
                pc = (r & 0x3FFFFFFF) | 0x40000000
                if pc < 0x40370000: break
                pcs.append(pc)
                try: r, s = u32(s - 16), u32(s - 12)
                except Exception: break
                if not r: break
            for p in pcs[:22]:
                try: print("    ", name(((p & 0x3FFFFFFF) | 0x40000000) - 3))
                except Exception as x: print("     ?", hex(p))
        it = it["pxNext"]
g = lambda n: gdb.parse_and_eval(n)
for i in range(25): lst(g(f"pxReadyTasksLists[{i}]"), "ready")
for n in ("xDelayedTaskList1", "xDelayedTaskList2"): lst(g(n), "waiting")
lst(g("xSuspendedTaskList"), "waiting for ever")
