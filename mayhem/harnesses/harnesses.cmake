# Injected via -DCMAKE_PROJECT_Alber_INCLUDE (no upstream file is edited). It runs right after
# project(Alber), before AlberCore exists, so the harness targets are added with a deferred call that
# runs at the end of the top-level CMakeLists.txt.
set(MAYHEM_HARNESS_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(MAYHEM_AFL_RT "/usr/lib/afl/afl-compiler-rt.o" CACHE FILEPATH "AFL++ compiler runtime linked into the rom_* and cheats targets")

function(mayhem_add_harnesses)
	add_library(mayhem_lsan_off OBJECT "${MAYHEM_HARNESS_DIR}/../lsan_off.cc")
	foreach(fmt elf 3dsx cxi 3ds)
		add_executable(rom_${fmt} "${MAYHEM_HARNESS_DIR}/rom_loader.cpp")
		target_compile_definitions(rom_${fmt} PRIVATE "ROM_EXT=\".${fmt}\"")
		# AFL target (Mayhemfile `afl: true`): AFL++'s runtime provides the trace-pc-guard callbacks and
		# the fork server, so every input runs in a fresh forked child (Helpers::panic's exit(1) is not a
		# crash) and Mayhem never has to trace the dynarmic JIT code the guest program runs in.
		target_link_libraries(rom_${fmt} PRIVATE AlberCore mayhem_lsan_off ${MAYHEM_AFL_RT})
	endforeach()
	add_executable(cheats "${MAYHEM_HARNESS_DIR}/cheats.cpp")
	# AFL target too, with a deferred fork server after Emulator setup (see cheats.cpp).
	target_link_libraries(cheats PRIVATE AlberCore mayhem_lsan_off ${MAYHEM_AFL_RT})
	add_executable(pica_shader "${MAYHEM_HARNESS_DIR}/pica_shader.cpp")
	target_link_libraries(pica_shader PRIVATE AlberCore mayhem_lsan_off)
endfunction()

cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL mayhem_add_harnesses)
