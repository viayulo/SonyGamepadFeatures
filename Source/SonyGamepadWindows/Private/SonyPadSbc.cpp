#include "SonyPadSbc.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace SonyPad
{
namespace
{
// Bluetooth A2DP 1.4.1, Appendix B, table 8.24 (Proto_8_80). The signs already
// fold alternate groups of 16 taps into the same cosine modulation matrix.
constexpr float Prototype[80]{
	0.f, .000156575398f, .000343256425f, .000554620202f, .000823919506f, .00113992507f, .00147640169f, .00178371725f,
	.00201182542f, .00210371989f, .00199454554f, .00161656283f, .000902154502f, -.000178805361f, -.00164973098f, -.00349717454f,
	.00565949473f, .00802941163f, .0104584443f, .0127472335f, .0146525263f, .0159045603f, .0162208471f, .0153184106f,
	.0129371806f, .00885757540f, .00292408442f, -.00491578024f, -.0146404076f, -.0261098752f, -.0390751381f, -.0531873032f,
	.0679989431f, .0829847578f, .0975753918f, .111196689f, .123264548f, .133264415f, .140753505f, .145389847f,
	.146955068f, .145389847f, .140753505f, .133264415f, .123264548f, .111196689f, .0975753918f, .0829847578f,
	-.0679989431f, -.0531873032f, -.0390751381f, -.0261098752f, -.0146404076f, -.00491578024f, .00292408442f, .00885757540f,
	.0129371806f, .0153184106f, .0162208471f, .0159045603f, .0146525263f, .0127472335f, .0104584443f, .00802941163f,
	-.00565949473f, -.00349717454f, -.00164973098f, -.000178805361f, .000902154502f, .00161656283f, .00199454554f, .00210371989f,
	.00201182542f, .00178371725f, .00147640169f, .00113992507f, .000823919506f, .000554620202f, .000343256425f, .000156575398f
};

struct FModulation
{
	float Coefficients[8][16]{};
	FModulation()
	{
		for (int Band = 0; Band < 8; ++Band)
		{
			for (int Tap = 0; Tap < 16; ++Tap)
			{
				Coefficients[Band][Tap] = static_cast<float>(std::cos((Band + .5) * (Tap - 4) * std::numbers::pi / 8));
			}
		}
	}
};

constexpr int BitPool = 48;

// SNR allocation. Find the lowest threshold whose complete bit slices fit,
// then distribute the remainder in alternating left/right subband order.
void AllocateSbcBits(const int (&Scale)[16], int (&Bits)[16])
{
	int Remaining = BitPool;
	int Threshold = 15;
	for (;;)
	{
		int Used = 0;
		for (int Level : Scale)
		{
			const int Width = Level - Threshold + 1;
			Used += Width < 2 ? 0 : std::min(Width, 16);
		}
		if (Used > BitPool)
		{
			break;
		}
		Remaining = BitPool - Used;
		--Threshold;
		if (!Remaining)
		{
			break;
		}
	}
	for (int I = 0; I < 16; ++I)
	{
		const int Width = Scale[I] - Threshold;
		Bits[I] = Width < 2 ? 0 : std::min(Width, 16);
	}
	for (int Pass = 0; Pass < 2 && Remaining; ++Pass)
	{
		for (int Step = 0; Step < 16 && Remaining; ++Step)
		{
			const int I = Step / 2 + 8 * (Step % 2);
			if (Bits[I] < 16 && (Pass || Bits[I] >= 2))
			{
				++Bits[I];
				--Remaining;
			}
			else if (Scale[I] == Threshold + 1 && Remaining >= 2)
			{
				Bits[I] = 2;
				Remaining -= 2;
			}
		}
	}
}

[[nodiscard]] std::uint8_t HeaderCrc(const std::uint8_t* Frame)
{
	unsigned Value = 0x0f;
	for (int Byte = 1; Byte < 13; ++Byte)
	{
		if (Byte != 3)
		{
			Value ^= Frame[Byte];
			for (int Bit = 0; Bit < 8; ++Bit)
			{
				Value = ((Value << 1) ^ ((Value & 0x80) ? 0x1d : 0)) & 255;
			}
		}
	}
	return static_cast<std::uint8_t>(Value);
}
}

void FSbcEncoder::Encode(const float* Mono32k, std::uint8_t* Frame)
{
	static const FModulation Matrix;
	float Bands[16][16]{};
	int Scale[16]{};
	for (auto& Block : Bands)
	{
		std::memmove(History + 8, History, 72 * sizeof(float));
		for (int I = 7; I >= 0; --I)
		{
			History[I] = *Mono32k++ * 32767.f;
		}
		float Folded[16]{};
		for (int I = 0; I < 80; ++I)
		{
			Folded[I % 16] += History[I] * Prototype[I];
		}
		for (int Band = 0; Band < 8; ++Band)
		{
			for (int I = 0; I < 16; ++I)
			{
				Block[Band] += Folded[I] * Matrix.Coefficients[Band][I];
			}
			while (Scale[Band] < 15 && std::abs(Block[Band]) >= (2 << Scale[Band]))
			{
				++Scale[Band];
			}
		}
		// Identical L/R: mid = mono, side = zero. SBC never joins the highest subband.
		Block[15] = Block[7];
	}
	Scale[15] = Scale[7];
	int Bits[16]{};
	AllocateSbcBits(Scale, Bits);

	Frame[0] = 0x9c;
	Frame[1] = 0x7f; // 32 kHz, 16 blocks, joint stereo, SNR, 8 subbands.
	Frame[2] = BitPool;
	Frame[4] = 0xfe;
	for (int I = 0; I < 8; ++I)
	{
		Frame[5 + I] = static_cast<std::uint8_t>((Scale[2 * I] << 4) | Scale[2 * I + 1]);
	}
	Frame[3] = HeaderCrc(Frame);

	// Each block is exactly 48 bits, most significant bit first.
	static_assert(Bytes == 13 + 16 * BitPool / 8);
	auto* Dest = Frame + 13;
	for (const auto& Block : Bands)
	{
		std::uint64_t Packed = 0;
		for (int I = 0; I < 16; ++I)
		{
			const int Levels = (1 << Bits[I]) - 1;
			const float Unit = std::clamp(Block[I] / (2 << Scale[I]), -1.f, 1.f);
			Packed = (Packed << Bits[I]) | static_cast<unsigned>((Unit + 1.f) * .5f * Levels);
		}
		for (int Shift = 40; Shift >= 0; Shift -= 8)
		{
			*Dest++ = static_cast<std::uint8_t>(Packed >> Shift);
		}
	}
}
}
