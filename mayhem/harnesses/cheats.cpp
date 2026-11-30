// File-input harness for the Action Replay cheat interpreter (src/core/cheats.cpp,
// src/core/action_replay.cpp), through the public Cheats::addCheat(const u8*, size_t) entry point that
// the libretro core's retro_cheat_set and the Qt cheat window feed with user-supplied cheat codes.
// The input is the raw big-endian cheat code (pairs of 32-bit words). The cheat is then run for a few
// frames' worth of Cheats::run() calls against a freshly reset Emulator, whose guest memory reads and
// writes go through Memory::read*/write*. File-input (not libFuzzer) because the interpreter calls
// Helpers::panic() -> exit(1) on unimplemented opcodes. Setup mirrors rom_loader.cpp.
//
// It is an AFL target (Mayhemfile `afl: true`, AFL++'s afl-compiler-rt linked in) with a DEFERRED fork
// server: the costly Emulator construction (FCRAM, kernel, services) runs once, then
// __afl_manual_init() starts the fork server and every input runs in a fresh forked child, which gets
// its own copy-on-write copy of the freshly reset Emulator, so no state carries between inputs. The
// input file is only read after the fork point.
//
// The scratch directory ($TMPDIR/p3ds-<pid>: config.toml, HOME) is only needed while the Emulator is
// constructed (that is when config.toml is read; nothing else touches the filesystem, and the Emulator
// is never destroyed, so config.save() never runs). It is removed again BEFORE the fork point, so no
// input, however its process ends, leaves anything behind.
#include <stdlib.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "emulator.hpp"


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

// AFL++ deferred fork server: afl-fuzz finds this signature in the binary and sets
// __AFL_DEFER_FORKSRV, so afl-compiler-rt waits for __afl_manual_init() instead of forking before
// main(). Without afl-fuzz (standalone run, other Mayhem engines) __afl_manual_init() just returns.
// Weak, so the harness still links if the runtime is absent.
extern "C" void __afl_manual_init(void) __attribute__((weak));
__attribute__((used)) static volatile const char* const kAflDeferSig = "##SIG_AFL_DEFER_FORKSRV##";

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s <cheat file>\n", argv[0]);
		return 2;
	}

	// Resolved now: the cwd changes below, and the file is only read after the fork point.
	std::error_code pathEc;
	const std::filesystem::path input = std::filesystem::absolute(argv[1], pathEc);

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
	// The Emulator is deliberately never destroyed (see rom_loader.cpp: ~KFcram alloc-dealloc mismatch
	// on every run). The process exits right after.
	Emulator* emu = new Emulator();
	emu->initGraphicsContext(nullptr);
	{
		std::error_code ec;
		std::filesystem::current_path(tmp, ec);
		std::filesystem::remove_all(dir, ec);
	}

	if (__afl_manual_init) __afl_manual_init();
	(void)kAflDeferSig;

	std::vector<char> data;
	{
		std::ifstream in(input, std::ios::binary);
		if (!in) {
			fprintf(stderr, "cannot read %s\n", argv[1]);
			return 2;
		}
		data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	Cheats& cheats = emu->getCheats();
	if (cheats.addCheat(reinterpret_cast<const u8*>(data.data()), data.size()) != Cheats::badCheatHandle) {
		for (int i = 0; i < kFrames; i++) cheats.run();
	}
	return 0;
}
