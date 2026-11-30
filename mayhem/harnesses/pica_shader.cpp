// File-input harness for the PICA200 vertex-shader interpreter (src/core/PICA/shader_interpreter.cpp),
// driven through the same PICAShader setters the GPU register writes in src/core/PICA/regs.cpp use.
// File-input (not libFuzzer) because the interpreter calls Helpers::panic() -> exit(1) on unimplemented
// opcodes, which an in-process fuzzer would report as a crash.
//
// Input: a little-endian u32 stream (missing words read as 0)
//   w0          bits 0-11 code word count, bits 12-19 operand-descriptor count
//   w1          entrypoint (masked & 0xffff, as regs.cpp does for the VSH entrypoint register)
//   w2          bool uniforms
//   w3..w6      int uniforms i0..i3
//   code words, then operand-descriptor words
//   one word: float-uniform index register value, one word: number N (& 0x1ff) of float uniform words,
//   then N float uniform data words
//   rest: shader input registers, 16 x 4 raw f24 values (& 0xffffff)
#include <stdio.h>

#include <fstream>
#include <iterator>
#include <memory>
#include <vector>

#include "PICA/shader.hpp"

namespace {
struct Reader {
	const std::vector<unsigned char>& d;
	size_t pos = 0;
	u32 next() {
		u32 v = 0;
		for (int i = 0; i < 4; i++) {
			const u32 b = pos < d.size() ? d[pos] : 0;
			pos++;
			v |= b << (8 * i);
		}
		return v;
	}
	bool more() const { return pos < d.size(); }
};
}  // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "usage: %s <shader blob>\n", argv[0]);
		return 2;
	}
	std::vector<unsigned char> data;
	{
		std::ifstream in(argv[1], std::ios::binary);
		if (!in) {
			fprintf(stderr, "cannot read %s\n", argv[1]);
			return 2;
		}
		data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}

	Reader r{data};
	auto shader = std::make_unique<PICAShader>(ShaderType::Vertex);
	shader->reset();

	const u32 header = r.next();
	const u32 codeCount = header & 0xfff;
	const u32 descCount = (header >> 12) & 0xff;
	shader->entrypoint = r.next() & 0xffff;
	shader->uploadBoolUniform(r.next() & 0xffff);
	for (int i = 0; i < 4; i++) shader->uploadIntUniform(i, r.next());

	shader->setBufferIndex(0);
	for (u32 i = 0; i < codeCount && r.more(); i++) shader->uploadWord(r.next());
	shader->setOpDescriptorIndex(0);
	for (u32 i = 0; i < descCount && r.more(); i++) shader->uploadDescriptor(r.next());

	shader->setFloatUniformIndex(r.next());
	const u32 floatWords = r.next() & 0x1ff;
	for (u32 i = 0; i < floatWords && r.more(); i++) shader->uploadFloatUniform(r.next());

	for (auto& reg : shader->inputs) {
		for (auto& c : reg) c = Floats::f24::fromRaw(r.next() & 0xffffff);
	}

	shader->run();

	// Print the first output register so the result is observable.
	const auto& o = shader->outputs[0];
	printf("o0 = %g %g %g %g\n", o[0].toFloat32(), o[1].toFloat32(), o[2].toFloat32(), o[3].toFloat32());
	return 0;
}
