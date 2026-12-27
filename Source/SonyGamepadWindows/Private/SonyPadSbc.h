#pragma once

#include <cstdint>

namespace SonyPad
{
// One DualShock 4 speaker stream. Per-cue filter history, no process-global codec state.
class FSbcEncoder
{
public:
	static constexpr int Samples = 128;
	static constexpr int Bytes = 109;
	void Encode(const float* Mono32k, std::uint8_t* Frame);

private:
	float History[80]{};
};
}
