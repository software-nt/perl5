# Optional x86 MinGW targets. Include after GNUmakefile; normal targets retain
# their conventional executables. build-legacy.py assembles both CRT variants.
ifneq ($(CCTYPE),GCC)
$(error legacy-launcher.mk requires MinGW GCC)
endif
ifeq ($(WIN64),define)
$(error legacy-launcher.mk requires WIN64=undef)
endif

.PHONY: legacy-entry legacy-launchers
legacy-entry: ..\perlexe-start.dll ..\perlglob-start.dll
legacy-launchers: ..\perl-launcher.exe ..\wperl-launcher.exe ..\perlglob-launcher.exe

legacy-entry.def: legacy-entry.def.in
	copy $< $@

legacy-glob.def: legacy-glob.def.in
	copy $< $@

.PHONY: legacy-startup-check
legacy-startup-check: ..\runtime-check.exe ..\runtime-check.dll ..\runtime-tls-check.exe ..\runtime-tls-check.dll

legacy-dllmain$(o): legacy-dllmain.c
	$(CC) -c -Os -march=pentium -mno-sse -mno-sse2 -Wall -Wextra -o $@ $<

..\perlexe-start.dll: $(PERLEXE_OBJ) legacy-dllmain$(o) legacy-entry.def legacy-exe.specs $(PERLIMPLIB)
	$(LINK32) -shared -specs=legacy-exe.specs -o $@ $(BLINK_FLAGS) \
	    -Wl,--entry,_PerlExeDllMain@12 $(PERLEXE_OBJ) legacy-dllmain$(o) \
	    legacy-entry.def $(PERLIMPLIB) $(LIBFILES)

legacy-globmain$(o): perlglob.c
	$(CC) $(CFLAGS_O) -c -o $@ $<

..\perlglob-start.dll: legacy-globmain$(o) legacy-dllmain$(o) legacy-glob.def legacy-exe.specs
	$(LINK32) -shared -specs=legacy-exe.specs -o $@ $(BLINK_FLAGS) \
	    -Wl,--entry,_PerlExeDllMain@12 legacy-globmain$(o) legacy-dllmain$(o) \
	    legacy-glob.def $(LIBFILES)

legacy-launcher-config.h: $(CONFIGPM) legacy-launcher-config.pl
	$(MINIPERL) -I..\lib legacy-launcher-config.pl "$(ARCHNAME)" "$(PERLDLLBASE)" $@

..\perl-launcher.exe: legacy-launcher.c legacy-launcher-config.h $(PERLEXE_RES)
	$(CC) -Os -march=pentium -mno-sse -mno-sse2 -fno-builtin -nostdlib -s \
	    -Wall -Wextra -Wl,--entry,_PerlRuntimeEntry,--major-os-version,3,--minor-os-version,10,--major-subsystem-version,3,--minor-subsystem-version,10 \
	    -o $@ legacy-launcher.c $(PERLEXE_RES) -lkernel32 -luser32

..\wperl-launcher.exe: ..\perl-launcher.exe
	copy ..\perl-launcher.exe $@
	$(MINIPERL) -I..\lib bin\exetype.pl $@ WINDOWS

..\perlglob-launcher.exe: legacy-launcher.c legacy-launcher-config.h $(PERLEXE_RES)
	$(CC) -Os -march=pentium -mno-sse -mno-sse2 -fno-builtin -nostdlib -s \
	    -Wall -Wextra -DPERL_RUNTIME_GLOB -Wl,--entry,_PerlRuntimeEntry,--major-os-version,3,--minor-os-version,10,--major-subsystem-version,3,--minor-subsystem-version,10 \
	    -o $@ legacy-launcher.c $(PERLEXE_RES) -lkernel32 -luser32

legacy-check$(o): ..\t\win32\runtime-startup.cpp
	$(LINK32) $(filter-out -std=c99,$(CFLAGS_O)) -std=c++11 -DNO_NATIVE_TLS -c -o $@ $<

legacy-tls-check$(o): ..\t\win32\runtime-startup.cpp
	$(LINK32) $(filter-out -std=c99,$(CFLAGS_O)) -std=c++11 -c -o $@ $<

..\runtime-check.exe: legacy-check$(o) $(PERLIMPLIB)
	$(LINK32) -mconsole -o $@ $(BLINK_FLAGS) -Wl,-u,__imp__RunPerl $< $(PERLIMPLIB) $(LIBFILES) -lpthread

..\runtime-tls-check.exe: legacy-tls-check$(o) $(PERLIMPLIB)
	$(LINK32) -mconsole -o $@ $(BLINK_FLAGS) -Wl,-u,__imp__RunPerl $< $(PERLIMPLIB) $(LIBFILES) -lpthread

..\runtime-check.dll: legacy-check$(o) legacy-dllmain$(o) legacy-entry.def legacy-exe.specs
	$(LINK32) -shared -specs=legacy-exe.specs -o $@ $(BLINK_FLAGS) \
	    -Wl,--entry,_PerlExeDllMain@12 $< legacy-dllmain$(o) legacy-entry.def $(LIBFILES) -lpthread

..\runtime-tls-check.dll: legacy-tls-check$(o) legacy-dllmain$(o) legacy-entry.def legacy-exe.specs
	$(LINK32) -shared -specs=legacy-exe.specs -o $@ $(BLINK_FLAGS) \
	    -Wl,--entry,_PerlExeDllMain@12 $< legacy-dllmain$(o) legacy-entry.def $(LIBFILES) -lpthread
