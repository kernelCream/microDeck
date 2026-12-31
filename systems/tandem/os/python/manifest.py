# What is built in besides MicroPython's own modules: ours, and the ready-made ones that do as they are.
freeze("lib", opt=2)
package("asyncio", ("__init__.py", "core.py", "event.py", "funcs.py", "lock.py", "stream.py"), base_path="$(MPY_DIR)/extmod", opt=2)
for m in ("bisect", "gzip", "keyword", "stat", "zlib"):
    module(m + ".py", base_path="$(MPY_LIB_DIR)/python-stdlib/" + m, opt=2)
package("unittest", base_path="$(MPY_LIB_DIR)/python-stdlib/unittest", opt=2)
