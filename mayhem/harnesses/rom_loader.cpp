// File-input harness: loads one ROM through Emulator::loadROM (the same entry point the SDL/Qt/libretro
// frontends use) and, if the loader accepts it, runs the guest program for a few frames so the kernel
// SVCs, HLE services, GPU command processing and the PICA shader interpreter see guest-controlled data.
//
// This is a file-input AFL target (not libFuzzer) on purpose: Helpers::panic() calls exit(1) on every
// unimplemented SVC/service/instruction, which an in-process fuzzer would report as a crash. Each
// execution is its own process, so no state survives between inputs.
//
// loadROM dispatches on the file extension, so the input is copied to a scratch file named
// "rom<ROM_EXT>" inside a per-process directory $TMPDIR/p3ds-<pid>. That directory is also the cwd (the
// emulator reads ./config.toml) and HOME (save data goes under ~/.local/share/Alber).
//
// Cleanup does not depend on how the process ends: the directory is wiped before use (so one left by
// a SIGKILLed run whose pid is reused is cleared, which bounds leftovers by the pid space), and removed
// again from atexit / at_quick_exit (normal return and Helpers::panic's exit(1)) and from the
// sanitizer death callback (ASan/UBSan reports).
#include <stdlib.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "emulator.hpp"

#ifndef ROM_EXT
#error "ROM_EXT must be defined (e.g. -DROM_EXT=\".elf\")"
#endif

static const char kConfig[] =
	"[General]\n"
	"EnableFastmem = false\n"
	"EnableDiscordRPC = false\n"
	"[GPU]\n"
	"Renderer = \"null\"\n"
	"EnableShaderJIT = false\n"
	"[Audio]\n"
	"EnableAudio = false\n"
	"DSPEmulation = \"HLE\"\n";

static constexpr int kFrames = 3;

// Weak so a build with SANITIZER_FLAGS empty (no sanitizer runtime) still links.
extern "C" void __sanitizer_set_death_callback(void (*callback)(void)) __attribute__((weak));

static std::string gScratch;

static void removeScratch() {
	if (gScratch.empty()) return;
	std::error_code ec;
	std::filesystem::remove_all(gScratch, ec);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s <rom file>\n", argv[0]);
		return 2;
	}

	std::vector<char> data;
	{
		std::ifstream in(argv[1], std::ios::binary);
		if (!in) {
			fprintf(stderr, "cannot read %s\n", argv[1]);
			return 2;
		}
		data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	const char* tmp = getenv("TMPDIR");
	if (tmp == nullptr || *tmp == '\0') tmp = "/tmp";
	const std::filesystem::path dir = std::filesystem::path(tmp) / ("p3ds-" + std::to_string(getpid()));
	{
		std::error_code ec;
		std::filesystem::remove_all(dir, ec);
		if (!std::filesystem::create_directories(dir, ec)) {
			fprintf(stderr, "cannot create %s: %s\n", dir.c_str(), ec.message().c_str());
			return 2;
		}
	}
	gScratch = dir.string();
	atexit(removeScratch);
	at_quick_exit(removeScratch);
	if (__sanitizer_set_death_callback) __sanitizer_set_death_callback(removeScratch);
	if (chdir(dir.c_str()) != 0) {
		perror("chdir");
		return 2;
	}
	setenv("HOME", dir.c_str(), 1);
	setenv("XDG_DATA_HOME", (dir / "share").c_str(), 1);

	{
		std::ofstream cfg(dir / "config.toml", std::ios::binary);
		cfg << kConfig;
	}
	const std::filesystem::path rom = dir / (std::string("rom") + ROM_EXT);
	{
		std::ofstream out(rom, std::ios::binary);
		out.write(data.data(), std::streamsize(data.size()));
	}

	// The Emulator is deliberately never destroyed: ~Emulator -> ~KFcram frees a new[] buffer through
	// std::unique_ptr<u32> (scalar delete, include/kernel/fcram.hpp), an alloc-dealloc mismatch that
	// ASan reports on EVERY run regardless of the input. The process exits right after, so nothing
	// carries over to another input.
	Emulator* emu = new Emulator();
	emu->initGraphicsContext(nullptr);
	if (emu->loadROM(rom)) {
		for (int i = 0; i < kFrames; i++) emu->runFrame();
	}

	std::error_code ec;
	std::filesystem::current_path(tmp, ec);
	return 0;  // removeScratch runs from atexit
}
