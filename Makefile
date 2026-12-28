# Tests and command-line tools for a PC (Linux). The app itself is built from android/ (see README.md).
CC = cc
CFLAGS = -O3 -g -std=gnu11 -w
CORE = $(wildcard aot/*.c) runtime/interp.c runtime/cpu.c
GL = -lz -l:libEGL.so.1 -l:libGLESv2.so.2
ALL = $(wildcard aot/*.c runtime/*.c)
HDR = $(wildcard aot/*.h runtime/*.h tests/*.h)
CASES ?= 300000

tools: build/compile build/headless
build/compile: tools/compile.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ tools/compile.c $(ALL) -lpthread -lm -ldl $(GL)
build/play: tools/play.c tools/edges.h tools/gaps.h tests/a64sim.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ tools/play.c tests/a64sim.c $(ALL) -lpthread -lm -ldl $(GL)
build/nullgl/libGLESv2.so.2: tools/nullgl.c
	mkdir -p build/nullgl && $(CC) -O2 -w -shared -fPIC -o $@ $< -ldl && ln -sf libGLESv2.so.2 build/nullgl/libEGL.so.1
build/headless: tools/headless.c tests/a64sim.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ tools/headless.c tests/a64sim.c $(ALL) -lpthread -lm -ldl $(GL)
build/difftest build/test_overlay: build/%: tests/%.c tests/a64sim.c $(CORE) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ $< tests/a64sim.c $(CORE)
build/test_save: tests/test_save.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ $< $(ALL) -lpthread -lm -ldl $(GL)
build/test_hires: tests/test_hires.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ $< $(ALL) -lpthread -lm -ldl $(GL)
build/test_hd build/test_scene build/test_side build/test_hud build/test_widen build/test_aspect build/test_moves: build/%: tests/%.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ $< $(ALL) -lpthread -lm -ldl $(GL)
build/test_fit: tests/test_fit.c android/app/src/main/cpp/fit.h | build
	$(CC) $(CFLAGS) -o $@ $<
build/test_state: tests/test_state.c tests/a64sim.c $(ALL) $(HDR) | build
	$(CC) $(CFLAGS) -o $@ $< tests/a64sim.c $(ALL) -lpthread -lm -ldl $(GL)
build/fuzz: tests/fuzz_rom.c tests/a64sim.c $(CORE) $(HDR) | build
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-sanitize=shift -o $@ $< tests/a64sim.c $(CORE)
build/rom/test.nds: tests/rom/build.py $(wildcard tests/rom/*) | build
	python3 tests/rom/build.py build/rom
build:
	mkdir -p build

# clang, lld and llvm (for the test ROM and the encoding check), python3 with Pillow
test: tools build/difftest build/test_overlay build/test_save build/test_hires build/test_hd build/test_scene build/test_side build/test_hud build/test_widen build/test_aspect build/test_moves build/test_fit build/test_state build/fuzz build/rom/test.nds
	build/difftest $(CASES) 1
	build/difftest 20000 2 build/code.bin && python3 tests/check_encoding.py build/code.bin
	build/test_overlay build/rom/arm9.bin
	build/test_save 2>/dev/null
	build/test_hires
	build/test_hd
	build/test_scene
	build/test_side
	build/test_hud
	build/test_moves
	build/test_fit
	build/test_widen
	build/test_aspect build/rom/test.nds
	ASAN_OPTIONS=detect_leaks=0 build/fuzz build/rom/test.nds 200 2>/dev/null
	python3 tests/test_machine.py
	build/test_state build/rom/test.nds build/rom/test.twp
clean:
	rm -rf build
.PHONY: tools test clean
